#include "app/GameServer.h"
#include "app/GameSession.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"
#include "db/RepositoryFactory.h"
#include "web/HttpHandler.h"
#include "web/HttpServer.h"
#include "web/NodeDashboard.h"

#include <filesystem>

#include <chrono>
#include <thread>

#ifdef _WIN32
  #include <process.h>
  #define ARENA_GETPID _getpid
#else
  #include <unistd.h>
  #define ARENA_GETPID getpid
#endif

namespace arena {

using mesh::NodeRole;

GameServer::GameServer(ServerSettings settings)
    : settings_(std::move(settings)), pool_(settings_.workerThreads, "worker"), battleWorkers_(settings_.battleWorkers) {}

GameServer::~GameServer() { teardown(); }

bool GameServer::addClientListener(const std::function<std::shared_ptr<net::ConnectionHandler>()>& factory, std::string* err) {
    net::ListenerConfig game;
    game.name = "game";
    game.bindAddress = settings_.bindAddress;
    game.port = settings_.gamePort;
    game.tls = settings_.tlsEnabled;
    game.backlog = settings_.listenBacklog;
    game.limits.idleTimeoutMs = settings_.heartbeatTimeoutSec * 1000;
    game.limits.handshakeTimeoutMs = settings_.handshakeTimeoutSec * 1000;
    game.limits.maxOutBuffer = (size_t)settings_.maxSendBufferBytes;
    game.handlerFactory = factory;
    return acceptor_->addListener(game, err);
}

bool GameServer::addDashboardListener(const web::HttpRouter& router, std::string* err) {
    if (settings_.dashboardPort == 0) return true;
    net::ListenerConfig http;
    http.name = "dashboard";
    http.bindAddress = settings_.bindAddress;
    http.port = settings_.dashboardPort;
    http.tls = false;
    http.backlog = 64;
    http.limits.idleTimeoutMs = 10000;
    http.limits.maxInBuffer = 32 * 1024;
    http.handlerFactory = [router] { return std::make_shared<web::HttpHandler>(router); };
    if (!acceptor_->addListener(http, err)) return false;
    LOG_INFO() << "dashboard: http://localhost:" << settings_.dashboardPort << "/";
    if (!settings_.webRoot.empty()) {
        std::error_code ec;
        if (std::filesystem::is_regular_file(std::filesystem::path(settings_.webRoot) / "monitor.html", ec))
            LOG_INFO() << "dashboard: web page served from web_root=" << settings_.webRoot << " (edits are live, no rebuild needed)";
        else
            LOG_WARN() << "dashboard: web_root=" << settings_.webRoot << " has no monitor.html, using the page embedded in the binary";
    }
    return true;
}

// Must run before clients are accepted: logins ask the portal about bans.
bool GameServer::startPortal(std::string* err) {
    if (settings_.portalPort == 0) return true;
    portalStore_ = portal::createPortalStore(settings_, err);
    if (!portalStore_ || !portalStore_->start(err)) return false;
    portalPool_ = std::make_unique<ThreadPool>(settings_.portalThreads, "portal");
    portalPool_->start();
    portalLink_ = std::make_unique<portal::LobbyLink>(*lobby_);
    portal_ = std::make_unique<portal::PortalService>(settings_, *portalStore_, *repo_, *lobby_->strand(), *portalPool_, *portalLink_);
    if (!portal_->start(err)) return false;
    portalApi_ = std::make_unique<portal::PortalApi>(*portal_, *portalPool_);
    if (!portalApi_->start(err)) return false;

    portalLoop_ = std::make_unique<net::IoLoop>(settings_.ioThreads, settings_.portalTls ? &tls_ : nullptr);
    portalLoop_->start();
    portalAcceptor_ = std::make_unique<net::Acceptor>(std::vector<net::IoLoop*>{portalLoop_.get()}, settings_.portalMaxConnections);
    net::ListenerConfig http;
    http.name = "portal";
    http.bindAddress = settings_.bindAddress;
    http.port = settings_.portalPort;
    http.tls = settings_.portalTls;
    http.backlog = settings_.listenBacklog;
    http.limits.handshakeTimeoutMs = settings_.handshakeTimeoutSec * 1000;
    http.limits.maxInBuffer = 4 * 1024 * 1024;             // one read burst of an upload; the handler drains it at once
    http.limits.maxOutBuffer = 16 * 1024 * 1024;
    http.limits.closeFlushTimeoutMs = 15000;
    portal::PortalApi* api = portalApi_.get();
    http.handlerFactory = [api] { return std::make_shared<web::HttpServerConnection>(*api); };
    if (!portalAcceptor_->addListener(http, err)) return false;
    lobby_->setPlayerServices(portal_.get());
    LOG_INFO() << "portal: " << (settings_.portalPublicUrl.empty() ? (settings_.portalTls ? "https://localhost:" : "http://localhost:") + std::to_string(settings_.portalPort) : settings_.portalPublicUrl) << "/";
    return true;
}

bool GameServer::start(std::string* err) {
    if (running_) return true;
    platform::init();
    Stats::instance().startedAtMs.store(platform::wallClockMs());

    if (!mesh::parseRole(settings_.nodeRole, role_)) {
        if (err) *err = "unknown node_role '" + settings_.nodeRole + "' (all|gateway|lobby|battle)";
        return false;
    }
    nodeId_ = settings_.nodeId.empty() ? std::string(mesh::toString(role_)) + "-" + std::to_string((int)ARENA_GETPID()) : settings_.nodeId;
    LOG_INFO() << "starting node '" << nodeId_ << "': " << settings_.describe();

    const bool hasLobby = role_ == NodeRole::All || role_ == NodeRole::Lobby;
    const bool hasBattles = role_ == NodeRole::All || role_ == NodeRole::Battle;
    const bool servesClients = role_ == NodeRole::Gateway || role_ == NodeRole::All || (role_ == NodeRole::Lobby && settings_.lobbyAcceptsClients);
    const bool useMesh = role_ != NodeRole::All || settings_.meshListenPort != 0;

    const bool portalTls = hasLobby && settings_.portalPort != 0 && settings_.portalTls;
    if ((servesClients && settings_.tlsEnabled) || portalTls) {
        if (!net::TlsContext::available()) {
            if (err) *err = std::string(portalTls ? "portal_tls=true" : "tls_enabled=true") + " but the server was built without OpenSSL (ARENA_ENABLE_TLS=OFF)";
            return false;
        }
        if (!tls_.init(settings_.tlsCert, settings_.tlsKey, err)) return false;
        LOG_INFO() << "TLS enabled: cert=" << settings_.tlsCert;
    }
    if (servesClients && !settings_.tlsEnabled) { LOG_WARN() << "TLS disabled: game traffic is plain TCP"; }
    if (hasLobby && settings_.portalPort != 0 && !portalTls) { LOG_WARN() << "TLS disabled for the portal: passwords travel in plain text unless a reverse proxy adds TLS"; }

    // 1. storage layer (lobby roles only; fails fast on a bad DB configuration)
    if (hasLobby) {
        repo_ = db::createAccountRepository(settings_, err);
        if (!repo_ || !repo_->start(err)) { teardown(); return false; }
        LOG_INFO() << "storage: " << repo_->describe() << " (" << repo_->accountCount() << " accounts)";
    }

    // 2. threads
    pool_.start();
    if (hasBattles) battleWorkers_.start();
    sched_.start();

    // 2b. metrics history behind /api/metrics (host + game time series, every role)
    metrics_ = std::make_unique<monitor::MetricsHistory>(nodeId_, mesh::toString(role_), "1.0.0", settings_.metricsSampleSec, settings_.metricsHistoryHours * 3600);
    monitor::MetricsHistory* metrics = metrics_.get();
    auto metricsJson = [metrics](const std::string& q) { return metrics->queryJson(q); };

    // 3. I/O loops + acceptor
    for (int i = 0; i < settings_.ioThreads; ++i) {
        loops_.push_back(std::make_unique<net::IoLoop>(i, servesClients && settings_.tlsEnabled ? &tls_ : nullptr));
        loopPtrs_.push_back(loops_.back().get());
    }
    for (auto& l : loops_) l->start();
    acceptor_ = std::make_unique<net::Acceptor>(loopPtrs_, settings_.maxConnections);

    // 4. mesh
    if (useMesh) {
        std::string advertise = settings_.meshAdvertise.empty()
            ? "127.0.0.1:" + std::to_string(settings_.meshListenPort) : settings_.meshAdvertise;
        mesh_ = std::make_unique<mesh::MeshNode>(nodeId_, role_, advertise, loopPtrs_, sched_);
    }

    // 5. role services
    if (hasLobby) {
        lobby_ = std::make_unique<game::Lobby>(pool_, battleWorkers_, sched_, *repo_, settings_, nodeId_, /*localBattles=*/hasBattles);
        if (!lobby_->start(err)) { teardown(); return false; }
        if (!startPortal(err)) { teardown(); return false; }
        dashboard_ = std::make_unique<web::Dashboard>(settings_, *lobby_, pool_, loopPtrs_);
        if (mesh_) {
            lobbyCluster_ = std::make_unique<cluster::LobbyClusterService>(*mesh_, *lobby_, sched_, settings_);
            mesh_->setHandler(lobbyCluster_.get());
            lobby_->coordinator().setRemoteHost(lobbyCluster_.get());
            lobby_->setClusterHooks(lobbyCluster_.get());
            cluster::LobbyClusterService* lc = lobbyCluster_.get();
            dashboard_->setClusterJson([lc] { return lc->nodesJson(); });
            if (settings_.meshListenPort && !mesh_->listen(*acceptor_, settings_.meshBindAddress, settings_.meshListenPort, err)) { teardown(); return false; }
        }
        if (servesClients) {
            game::Lobby* lobby = lobby_.get();
            if (!addClientListener([lobby] { return std::make_shared<GameSession>(*lobby); }, err)) { teardown(); return false; }
        }
        dashboard_->setMetrics(metricsJson);
        web::Dashboard* dash = dashboard_.get();
        if (!addDashboardListener([dash](const std::string& m, const std::string& p, const std::string& q) { return dash->route(m, p, q); }, err)) { teardown(); return false; }
    } else if (role_ == NodeRole::Battle) {
        battleNode_ = std::make_unique<cluster::BattleNodeService>(*mesh_, battleWorkers_, pool_, sched_, settings_);
        mesh_->setHandler(battleNode_.get());
        if (!settings_.meshListenPort) { if (err) *err = "battle role needs mesh_listen_port"; teardown(); return false; }
        if (!mesh_->listen(*acceptor_, settings_.meshBindAddress, settings_.meshListenPort, err)) { teardown(); return false; }
        mesh_->dial(settings_.lobbyMeshAddr);
        cluster::BattleNodeService* bn = battleNode_.get();
        auto base = [this] { return web::Dashboard::baseStatsJson(settings_, pool_, loopPtrs_); };
        const std::string webRoot = settings_.webRoot;
        if (!addDashboardListener([bn, base, metricsJson, webRoot](const std::string&, const std::string& p, const std::string& q) {
                return web::nodeRoute(webRoot, p, q, [bn, base] { std::string s = bn->statsJson(); return s.substr(0, s.size() - 1) + "," + base() + "}"; }, [bn] { return bn->roomsJson(); }, metricsJson);
            }, err)) { teardown(); return false; }
    } else if (role_ == NodeRole::Gateway) {
        gateway_ = std::make_unique<cluster::GatewayService>(*mesh_, settings_, sched_);
        mesh_->setHandler(gateway_.get());
        mesh_->dial(settings_.lobbyMeshAddr);
        {
            std::string list = settings_.battleMeshAddrs, item;
            for (size_t i = 0; i <= list.size(); ++i) {
                if (i == list.size() || list[i] == ',' || list[i] == ' ') { if (!item.empty()) mesh_->dial(item); item.clear(); }
                else item.push_back(list[i]);
            }
        }
        cluster::GatewayService* gw = gateway_.get();
        if (!addClientListener([gw] { return gw->makeClientHandler(); }, err)) { teardown(); return false; }
        auto base = [this] { return web::Dashboard::baseStatsJson(settings_, pool_, loopPtrs_); };
        const std::string webRoot = settings_.webRoot;
        if (!addDashboardListener([gw, base, metricsJson, webRoot](const std::string&, const std::string& p, const std::string& q) {
                return web::nodeRoute(webRoot, p, q, [gw, base] { std::string s = gw->statsJson(); return s.substr(0, s.size() - 1) + "," + base() + "}"; }, nullptr, metricsJson);
            }, err)) { teardown(); return false; }
    }

    // 6. go
    metrics_->setExtraProvider([this](monitor::SampleBuilder& b) {   // pool thread: atomics and snapshots only
        b.gauge("pool_queued", (double)pool_.queued());
        if (gateway_) {
            auto m = gateway_->metrics();
            b.gauge("gw_clients", (double)m.clients);
            b.counter("gw_to_lobby_rate", (double)m.toLobby);
            b.counter("gw_to_battle_rate", (double)m.toBattle);
            b.counter("gw_to_clients_rate", (double)m.toClients);
            b.counter("gw_dropped_rate", (double)m.dropped, 60.0);
        }
        if (battleNode_) {
            auto s = battleNode_->snapshot();
            b.gauge("bn_rooms", s.rooms);
            b.gauge("bn_members", s.members);
            b.gauge("bn_queued", s.queued);
            b.counter("bn_inputs_rate", (double)s.inputs);
            b.counter("bn_inputs_dropped_rate", (double)s.inputsDropped, 60.0);
        }
    });
    metrics_->start(sched_, pool_);
    if (mesh_) mesh_->start();
    if (lobbyCluster_) lobbyCluster_->start();
    if (battleNode_) battleNode_->start();
    if (gateway_) gateway_->start();
    acceptor_->start();
    if (portalAcceptor_) portalAcceptor_->start();
    running_ = true;
    LOG_INFO() << "node '" << nodeId_ << "' (" << mesh::toString(role_) << ") ready";
    return true;
}

void GameServer::stop() {
    if (!running_) return;
    running_ = false;
    LOG_INFO() << "stopping...";
    teardown();
    LOG_INFO() << "stopped";
}

// Works on whatever was started, so a failed start() and a normal stop() share
// one path and no thread can outlive the objects it references. Order matters:
// see docs/architecture.md (teardown).
void GameServer::teardown() {
    if (metrics_) metrics_->stop(sched_);                   // 0. no new samples
    if (acceptor_) acceptor_->stop();                       // 1. no new sockets
    if (portalAcceptor_) portalAcceptor_->stop();
    if (gateway_) gateway_->stop();
    if (battleNode_) battleNode_->stop();
    if (lobbyCluster_) lobbyCluster_->stop();
    if (lobby_) {                                           // 2. kick clients, end rooms (waits for the lobby strand)
        lobby_->shutdownAll(/*preserveRemote=*/role_ == NodeRole::Lobby);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    if (mesh_) mesh_->stop();                               // 3. close internal links
    for (auto& l : loops_) l->closeAll("server shutdown");  // 4. close sockets, stop I/O threads
    if (!loops_.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    for (auto& l : loops_) l->stop();
    for (auto& l : loops_) l->join();
    if (portalLoop_) { portalLoop_->stop(); portalLoop_->join(); }
    sched_.stop();                                          // 5. timers first, then drain workers and the pool
    battleWorkers_.stop();
    if (portalPool_) portalPool_->stop(true);               // before pool_: portal jobs wait for the lobby strand
    pool_.stop(true);
    metrics_.reset();                                       // sampling tasks are drained
    if (lobby_) lobby_->stop();
    if (repo_) repo_->stop();                               // 6. storage last (drained strands queued their updates)
    if (portalStore_) portalStore_->stop();
    acceptor_.reset();
    gateway_.reset();
    battleNode_.reset();
    lobbyCluster_.reset();
    dashboard_.reset();
    portalAcceptor_.reset();
    portalLoop_.reset();
    portalApi_.reset();
    portal_.reset();
    portalLink_.reset();
    portalPool_.reset();
    portalStore_.reset();
    lobby_.reset();
    mesh_.reset();
    loops_.clear();
    loopPtrs_.clear();
    repo_.reset();
}

} // namespace arena
