#include "cluster/GatewayService.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <sstream>

namespace arena::cluster {

using namespace proto;
using mesh::MeshType;
using mesh::NodeRole;

GatewayService::GatewayService(mesh::MeshNode& mesh, const ServerSettings& settings, Scheduler& sched)
    : mesh_(mesh), settings_(settings), sched_(sched) {}

GatewayService::~GatewayService() { stop(); }

void GatewayService::start() {
    graceTimer_ = sched_.scheduleRepeat(1000, [this] { checkLobbyGrace(); });
}

void GatewayService::stop() {
    if (graceTimer_) { sched_.cancel(graceTimer_); graceTimer_ = 0; }
}

std::shared_ptr<net::ConnectionHandler> GatewayService::makeClientHandler() {
    return std::make_shared<GatewayClientHandler>(*this);
}

size_t GatewayService::clientCount() const {
    std::lock_guard<std::mutex> lk(mu_);
    return clients_.size();
}

std::string GatewayService::lobbyId() const {
    std::lock_guard<std::mutex> lk(mu_);
    return lobbyId_;
}

GatewayService::Metrics GatewayService::metrics() const {
    Metrics m;
    { std::lock_guard<std::mutex> lk(mu_); m.clients = clients_.size(); }
    m.toLobby = toLobby_.load(); m.toBattle = toBattle_.load(); m.toClients = toClients_.load();
    m.dropped = droppedNoLobby_.load() + droppedNoRoute_.load();
    return m;
}

// ---------------------------------------------------------------- clients

void GatewayService::clientOpened(uint64_t connId, const std::shared_ptr<net::Connection>& c) {
    std::lock_guard<std::mutex> lk(mu_);
    Client& cl = clients_[connId];
    cl.conn = c;
    cl.peer = c->peer();
}

void GatewayService::ensureOpen(Client& c, uint64_t connId) {
    if (c.openSent || lobbyId_.empty()) return;
    mesh::ClientOpenMsg o;
    o.connId = connId;
    o.peer = c.peer;
    mesh_.send(lobbyId_, mesh::meshPack(MeshType::ClientOpen, o));
    c.openSent = true;
}

void GatewayService::sendToLobby(uint64_t connId, MsgId id, const uint8_t* body, size_t len) {
    std::string lobby;
    std::shared_ptr<net::Connection> conn;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = clients_.find(connId);
        if (it == clients_.end()) return;
        lobby = lobbyId_;
        if (!lobby.empty()) ensureOpen(it->second, connId);
        else conn = it->second.conn.lock();
    }
    if (lobby.empty()) {
        droppedNoLobby_.fetch_add(1);
        if (!conn) return;
        // Answer the requests clients wait on, so they retry instead of timing out.
        if (id == MsgId::C2S_LoginReq) { LoginRes r; r.result = Result::InternalError; conn->send(pack(r)); }
        else if (id == MsgId::C2S_ReconnectReq) { ReconnectRes r; r.result = Result::InternalError; conn->send(pack(r)); }
        else { ErrorMsg e; e.code = (uint16_t)Result::InternalError; e.message = "lobby unavailable"; conn->send(pack(e)); }
        return;
    }
    toLobby_.fetch_add(1);
    mesh_.send(lobby, mesh::wrapClientFrame(connId, id, body, len));
}

void GatewayService::clientFrame(uint64_t connId, MsgId id, const uint8_t* body, size_t len) {
    if (id == MsgId::C2S_BattleInput) {
        std::string node;
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = clients_.find(connId);
            if (it == clients_.end()) return;
            node = it->second.routeNode;
        }
        if (node.empty()) { droppedNoRoute_.fetch_add(1); return; }
        toBattle_.fetch_add(1);
        mesh_.send(node, mesh::wrapClientFrame(connId, id, body, len));
        return;
    }
    sendToLobby(connId, id, body, len);
}

void GatewayService::clientRtt(uint64_t connId, uint16_t rttMs) {
    std::string lobby;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = clients_.find(connId);
        if (it == clients_.end()) return;
        it->second.rtt = rttMs;
        int64_t now = platform::monotonicMs();
        if (!it->second.openSent || now - it->second.rttSentMs < 10000) return;
        it->second.rttSentMs = now;
        lobby = lobbyId_;
    }
    if (lobby.empty()) return;
    mesh::ClientRttMsg m;
    m.connId = connId;
    m.rttMs = rttMs;
    mesh_.send(lobby, mesh::meshPack(MeshType::ClientRtt, m));
}

void GatewayService::clientClosed(uint64_t connId, const std::string& reason) {
    std::string lobby, battle;
    bool known = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = clients_.find(connId);
        if (it != clients_.end()) {
            known = it->second.openSent;
            battle = it->second.routeNode;
            clients_.erase(it);
        }
        lobby = lobbyId_;
    }
    mesh::ClientCloseMsg m;
    m.connId = connId;
    m.reason = reason;
    auto frame = mesh::meshPack(MeshType::ClientClose, m);
    if (known && !lobby.empty()) mesh_.send(lobby, frame);
    if (!battle.empty()) mesh_.send(battle, frame);
}

void GatewayService::closeAllClients(const std::string& reason, KickReason kick) {
    std::vector<std::shared_ptr<net::Connection>> conns;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : clients_) if (auto c = kv.second.conn.lock()) conns.push_back(c);
    }
    KickMsg k;
    k.reason = kick;
    k.message = reason;
    auto frame = pack(k);
    for (auto& c : conns) { c->send(frame); c->close(reason); }
    if (!conns.empty()) { LOG_WARN() << "gateway: closed " << conns.size() << " clients: " << reason; }
}

void GatewayService::resetAllClients(const std::string& reason) {
    std::vector<std::shared_ptr<net::Connection>> conns;
    {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : clients_) if (auto c = kv.second.conn.lock()) conns.push_back(c);
    }
    SessionResetMsg m;
    m.message = reason;
    auto frame = pack(m);
    for (auto& c : conns) c->send(frame);
    if (!conns.empty()) { LOG_WARN() << "gateway: asked " << conns.size() << " clients to resume their sessions: " << reason; }
}

void GatewayService::checkLobbyGrace() {
    bool expired = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!lobbyId_.empty() || lobbyDownSinceMs_ == 0) return;
        int64_t grace = (int64_t)settings_.gatewayLobbyGraceSec * 1000;
        if (platform::monotonicMs() - lobbyDownSinceMs_ >= grace) { expired = true; lobbyDownSinceMs_ = 0; }
    }
    if (expired) closeAllClients("lobby unavailable", KickReason::ServerShutdown);
}

// ---------------------------------------------------------------- mesh

void GatewayService::onPeerUp(const std::string& nodeId, NodeRole role, const std::string& addr) {
    (void)addr;
    if (role == NodeRole::Lobby || role == NodeRole::All) {
        bool restarted = false;
        {
            std::lock_guard<std::mutex> lk(mu_);
            restarted = hadLobby_;
            hadLobby_ = true;
            lobbyId_ = nodeId;
            lobbyDownSinceMs_ = 0;
            for (auto& kv : clients_) kv.second.openSent = false;   // the lobby has no record of our clients
        }
        LOG_INFO() << "gateway: lobby " << nodeId << " is up";
        // The new lobby incarnation has no binding for our clients: they keep their sockets
        // (battles continue through the battle-node routes) and resume with ReconnectReq.
        if (restarted) resetAllClients("lobby restarted, resume your session");
    }
}

void GatewayService::onPeerDown(const std::string& nodeId, NodeRole role) {
    if (role == NodeRole::Lobby || role == NodeRole::All) {
        std::lock_guard<std::mutex> lk(mu_);
        if (lobbyId_ == nodeId) {
            lobbyId_.clear();
            lobbyDownSinceMs_ = platform::monotonicMs();
        }
        return;
    }
    if (role == NodeRole::Battle) {
        size_t cleared = 0;
        std::lock_guard<std::mutex> lk(mu_);
        for (auto& kv : clients_) {
            if (kv.second.routeNode == nodeId) { kv.second.routeNode.clear(); kv.second.roomId = 0; ++cleared; }
        }
        if (cleared) { LOG_WARN() << "gateway: battle node " << nodeId << " down, " << cleared << " routes cleared"; }
    }
}

void GatewayService::onPeerMessage(const std::string& nodeId, NodeRole role, MeshType type, const uint8_t* body, size_t len) {
    (void)role;
    ByteReader r(body, len);
    switch (type) {
        case MeshType::ClientFrame: {
            mesh::ClientFrameMsg m;
            if (!decode(r, m)) return;
            std::shared_ptr<net::Connection> conn;
            {
                std::lock_guard<std::mutex> lk(mu_);
                auto it = clients_.find(m.connId);
                if (it != clients_.end()) conn = it->second.conn.lock();
            }
            if (!conn) return;
            toClients_.fetch_add(1);
            Stats::instance().messagesOut.fetch_add(1);
            conn->send(makeFrame((MsgId)m.msgId, m.body));
            return;
        }
        case MeshType::ClientClose: {
            mesh::ClientCloseMsg m;
            if (!decode(r, m)) return;
            std::shared_ptr<net::Connection> conn;
            {
                std::lock_guard<std::mutex> lk(mu_);
                auto it = clients_.find(m.connId);
                if (it != clients_.end()) conn = it->second.conn.lock();
            }
            closesFromNodes_.fetch_add(1);
            if (conn) conn->close(m.reason.empty() ? "closed by " + nodeId : m.reason);
            return;
        }
        case MeshType::RouteSet: {
            mesh::RouteSetMsg m;
            if (!decode(r, m)) return;
            std::lock_guard<std::mutex> lk(mu_);
            auto it = clients_.find(m.connId);
            if (it == clients_.end()) return;
            it->second.routeNode = m.battleNode;
            it->second.roomId = m.roomId;
            routesSet_.fetch_add(1);
            return;
        }
        case MeshType::NodeList: {
            mesh::NodeListMsg m;
            if (!decode(r, m)) return;
            std::unordered_set<std::string> fresh;
            for (const auto& n : m.nodes) if (n.role == NodeRole::Battle && !n.addr.empty()) fresh.insert(n.addr);
            std::lock_guard<std::mutex> lk(mu_);
            for (const auto& a : fresh) if (!battleAddrs_.count(a)) { mesh_.dial(a); LOG_INFO() << "gateway: dialing battle node " << a; }
            for (const auto& a : battleAddrs_) if (!fresh.count(a)) mesh_.undial(a);
            battleAddrs_ = std::move(fresh);
            return;
        }
        default:
            return;
    }
}

std::string GatewayService::statsJson() const {
    size_t n, routed = 0;
    std::string lobby;
    {
        std::lock_guard<std::mutex> lk(mu_);
        n = clients_.size();
        for (auto& kv : clients_) if (!kv.second.routeNode.empty()) ++routed;
        lobby = lobbyId_;
    }
    std::ostringstream o;
    o << "{\"role\":\"gateway\",\"node\":\"" << mesh_.selfId() << "\",\"clients\":" << n << ",\"routedToBattle\":" << routed
      << ",\"lobby\":\"" << lobby << "\",\"framesToLobby\":" << toLobby_.load() << ",\"framesToBattle\":" << toBattle_.load()
      << ",\"framesToClients\":" << toClients_.load() << ",\"droppedNoLobby\":" << droppedNoLobby_.load()
      << ",\"droppedNoRoute\":" << droppedNoRoute_.load() << ",\"routesSet\":" << routesSet_.load()
      << ",\"closesFromNodes\":" << closesFromNodes_.load() << ",\"peers\":" << mesh_.peersJson() << "}";
    return o.str();
}

// ---------------------------------------------------------------- client handler

void GatewayClientHandler::onConnected(net::Connection& c) {
    connId_ = c.id();
    svc_.clientOpened(connId_, c.shared_from_this());
}

void GatewayClientHandler::onData(net::Connection& c, std::vector<uint8_t>& in) {
    std::string err;
    bool ok = parser_.consume(in, [&](MsgId id, const uint8_t* body, size_t len) {
        if (c.isClosed()) return;
        Stats::instance().messagesIn.fetch_add(1);
        if (id == MsgId::C2S_Ping) {
            ByteReader r(body, len);
            PingMsg ping;
            if (!decode(r, ping)) { c.abort("bad Ping"); return; }
            if (ping.lastRttMs) svc_.clientRtt(connId_, ping.lastRttMs);
            PongMsg pong;
            pong.clientTimeMs = ping.clientTimeMs;
            pong.serverTimeMs = (uint64_t)platform::wallClockMs();
            Stats::instance().messagesOut.fetch_add(1);
            c.send(pack(pong));
            return;
        }
        svc_.clientFrame(connId_, id, body, len);
    }, &err);
    if (!ok) {
        Stats::instance().protocolErrors.fetch_add(1);
        c.abort("protocol error: " + err);
    }
}

void GatewayClientHandler::onClosed(net::Connection& c, const std::string& reason) {
    (void)c;
    svc_.clientClosed(connId_, reason);
}

} // namespace arena::cluster
