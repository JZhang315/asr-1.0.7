#include "web/Dashboard.h"
#include "web/StaticFiles.h"
#include "game/Lobby.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <sstream>

namespace arena::web {

namespace {

// Single-page dashboard. Polls /api/* every 2 s. Palette follows the shared
// data-viz reference (blue slot 1 for the one series; stat tiles for counts).
// The page itself lives in MonitorPage.cpp (shared by every node role).


} // namespace

Dashboard::Dashboard(const ServerSettings& settings, game::Lobby& lobby, ThreadPool& pool, std::vector<net::IoLoop*> loops)
    : settings_(settings), lobby_(lobby), pool_(pool), loops_(std::move(loops)) {}

std::string Dashboard::baseStatsJson(const ServerSettings& settings, const ThreadPool& pool, const std::vector<net::IoLoop*>& loops) {
    auto& S = Stats::instance();
    std::ostringstream o;
    int64_t up = (platform::wallClockMs() - S.startedAtMs.load()) / 1000;
    o << "\"uptimeSec\":" << up
      << ",\"tls\":" << (settings.tlsEnabled ? "true" : "false")
      << ",\"gamePort\":" << settings.gamePort
      << ",\"ioThreads\":" << loops.size()
      << ",\"workerThreads\":" << pool.threadCount()
      << ",\"connectionsCurrent\":" << S.connectionsCurrent.load()
      << ",\"connectionsAccepted\":" << S.connectionsAccepted.load()
      << ",\"tlsHandshakesOk\":" << S.tlsHandshakesOk.load()
      << ",\"tlsHandshakesFailed\":" << S.tlsHandshakesFailed.load()
      << ",\"bytesIn\":" << S.bytesIn.load()
      << ",\"bytesOut\":" << S.bytesOut.load()
      << ",\"messagesIn\":" << S.messagesIn.load()
      << ",\"messagesOut\":" << S.messagesOut.load()
      << ",\"protocolErrors\":" << S.protocolErrors.load()
      << ",\"timeouts\":" << S.timeouts.load()
      << ",\"sendBufferOverflows\":" << S.sendBufferOverflows.load()
      << ",\"meshPeers\":" << S.meshPeers.load()
      << ",\"meshFramesIn\":" << S.meshFramesIn.load()
      << ",\"meshFramesOut\":" << S.meshFramesOut.load()
      << ",\"meshLinkDrops\":" << S.meshLinkDrops.load()
      << ",\"poolQueued\":" << pool.queued()
      << ",\"poolActive\":" << pool.active()
      << ",\"poolCompleted\":" << pool.completed()
      << ",\"ioLoops\":[";
    for (size_t i = 0; i < loops.size(); ++i) o << (i ? "," : "") << loops[i]->connectionCount();
    o << "]";
    return o.str();
}

std::string Dashboard::statsJson() const {
    auto& S = Stats::instance();
    std::ostringstream o;
    int64_t up = (platform::wallClockMs() - S.startedAtMs.load()) / 1000;
    o << "{"
      << "\"uptimeSec\":" << up
      << ",\"tls\":" << (settings_.tlsEnabled ? "true" : "false")
      << ",\"gamePort\":" << settings_.gamePort
      << ",\"ioThreads\":" << loops_.size()
      << ",\"workerThreads\":" << pool_.threadCount()
      << ",\"battleWorkerThreads\":" << settings_.battleWorkers
      << ",\"tickMs\":" << settings_.tickMs
      << ",\"maxConnections\":" << settings_.maxConnections
      << ",\"connectionsCurrent\":" << S.connectionsCurrent.load()
      << ",\"connectionsAccepted\":" << S.connectionsAccepted.load()
      << ",\"connectionsRejected\":" << S.connectionsRejected.load()
      << ",\"tlsHandshakesOk\":" << S.tlsHandshakesOk.load()
      << ",\"tlsHandshakesFailed\":" << S.tlsHandshakesFailed.load()
      << ",\"bytesIn\":" << S.bytesIn.load()
      << ",\"bytesOut\":" << S.bytesOut.load()
      << ",\"messagesIn\":" << S.messagesIn.load()
      << ",\"messagesOut\":" << S.messagesOut.load()
      << ",\"protocolErrors\":" << S.protocolErrors.load()
      << ",\"timeouts\":" << S.timeouts.load()
      << ",\"sendBufferOverflows\":" << S.sendBufferOverflows.load()
      << ",\"loginsOk\":" << S.loginsOk.load()
      << ",\"loginsFailed\":" << S.loginsFailed.load()
      << ",\"reconnectsOk\":" << S.reconnectsOk.load()
      << ",\"reconnectsFailed\":" << S.reconnectsFailed.load()
      << ",\"playersOnline\":" << S.playersOnline.load()
      << ",\"playersInLobby\":" << S.playersInLobby.load()
      << ",\"playersMatching\":" << S.playersMatching.load()
      << ",\"playersInBattle\":" << S.playersInBattle.load()
      << ",\"playersDisconnectedInBattle\":" << S.playersDisconnectedInBattle.load()
      << ",\"accountsTotal\":" << S.accountsTotal.load()
      << ",\"roomsActive\":" << S.roomsActive.load()
      << ",\"battlesStarted\":" << S.battlesStarted.load()
      << ",\"battlesFinished\":" << S.battlesFinished.load()
      << ",\"ticksTotal\":" << S.ticksTotal.load()
      << ",\"tickTimeUsTotal\":" << S.tickTimeUsTotal.load()
      << ",\"tickTimeUsMax\":" << S.tickTimeUsMax.load()
      << ",\"httpRequests\":" << S.httpRequests.load()
      << ",\"meshPeers\":" << S.meshPeers.load()
      << ",\"meshFramesIn\":" << S.meshFramesIn.load()
      << ",\"meshFramesOut\":" << S.meshFramesOut.load()
      << ",\"meshLinkDrops\":" << S.meshLinkDrops.load()
      << ",\"dbQueries\":" << S.dbQueries.load()
      << ",\"dbErrorsTotal\":" << S.dbErrors.load()
      << ",\"dbReconnects\":" << S.dbReconnects.load()
      << ",\"dbTimeUsTotal\":" << S.dbTimeUsTotal.load()
      << ",\"battleWorkers\":" << lobby_.workersJson()
      << ",\"poolQueued\":" << pool_.queued()
      << ",\"poolActive\":" << pool_.active()
      << ",\"poolCompleted\":" << pool_.completed()
      << ",\"ioLoops\":[";
    for (size_t i = 0; i < loops_.size(); ++i) o << (i ? "," : "") << loops_[i]->connectionCount();
    o << "]";
    // lobby-side counters (queues etc.) are merged in from its cached JSON
    std::string lj = lobby_.lobbyJson();
    if (lj.size() > 2) o << "," << lj.substr(1, lj.size() - 2);
    o << "}";
    return o.str();
}

HttpResponse Dashboard::route(const std::string& method, const std::string& path, const std::string& query) {
    (void)method;
    HttpResponse r;
    if (path == "/" || path == "/index.html") {
        r = monitorPageResponse(settings_.webRoot);
    } else if (path == "/api/stats") {
        r.contentType = "application/json";
        r.body = statsJson();
    } else if (path == "/api/metrics") {
        r.contentType = "application/json";
        r.body = metricsJson_ ? metricsJson_(query) : "{}";
    } else if (path == "/api/rooms") {
        r.contentType = "application/json";
        r.body = lobby_.roomsJson();
    } else if (path == "/api/players") {
        r.contentType = "application/json";
        r.body = lobby_.playersJson();
    } else if (path == "/api/registry") {
        r.contentType = "application/json";
        r.body = lobby_.registryJson();
    } else if (path == "/api/nodes") {
        r.contentType = "application/json";
        r.body = nodesJson_ ? nodesJson_() : "{\"gateways\":[],\"battleNodes\":[]}";
    } else if (path == "/healthz") {
        r.body = "ok";
    } else if (serveStatic(settings_.webRoot, path, r)) {
        // css/js/images next to monitor.html in web_root
    } else {
        r.status = 404;
        r.body = "not found";
    }
    return r;
}

} // namespace arena::web
