#include "game/Lobby.h"
#include "app/Session.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"
#include "db/FileAccountRepository.h"

#include <chrono>
#include <future>
#include <sstream>

namespace arena::game {

using namespace proto;

namespace {
std::string jsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o.push_back((char)c);
        }
    }
    return o;
}
} // namespace

Lobby::Lobby(ThreadPool& pool, BattleWorkerPool& workers, Scheduler& sched, db::AccountRepository& repo, const ServerSettings& settings,
             std::string nodeId, bool localBattles)
    : pool_(pool), workers_(workers), sched_(sched), repo_(repo), settings_(settings), nodeId_(std::move(nodeId)),
      strand_(Strand::create(pool)), registry_(repo, nodeId_), logins_(*this), matchmaker_(settings.matchBotFillSec),
      coordinator_(*this, workers, localBattles) {}

Lobby::~Lobby() { stop(); }

bool Lobby::start(std::string* err) {
    (void)err;
    Stats::instance().accountsTotal.store((int64_t)repo_.accountCount());
    timers_.push_back(sched_.scheduleRepeat(500, [this] { strand_->post([this] { runMatchmaking(); }); }));
    timers_.push_back(sched_.scheduleRepeat(5000, [this] { strand_->post([this] { logins_.sweepGrace(platform::monotonicMs()); }); }));
    timers_.push_back(sched_.scheduleRepeat(1000, [this] { strand_->post([this] { refreshDashboard(); }); }));
    if (auto* file = dynamic_cast<db::FileAccountRepository*>(&repo_)) {
        timers_.push_back(sched_.scheduleRepeat((int64_t)settings_.accountSaveIntervalSec * 1000,
                                                [this, file] { strand_->post([file] { file->saveIfDirty(); }); }));
    }
    // Sessions written by the previous incarnation of this node: let their
    // owners resume with ReconnectReq instead of logging in again.
    registry_.load((int64_t)settings_.reconnectGraceSec * 1000, *strand_, [this](std::vector<SessionLocation> rows) { restoreSessions(std::move(rows)); });
    LOG_INFO() << "lobby '" << nodeId_ << "' started: storage=" << repo_.describe() << " accounts=" << repo_.accountCount()
               << " auto_register=" << (settings_.autoRegister ? "on" : "off")
               << " local_battles=" << (coordinator_.canAllocate() ? "yes" : "no") << " battle_workers=" << workers_.size();
    return true;
}

void Lobby::restoreSessions(std::vector<SessionLocation> rows) {
    size_t restored = 0;
    for (auto& r : rows) {
        if (logins_.find(r.accountId)) continue;
        restored += logins_.restore(r) ? 1 : 0;
    }
    size_t seated = 0;
    for (auto& kv : logins_.players()) if (kv.second->roomId && !kv.second->connected) ++seated;
    if (restored) {
        LOG_INFO() << "session registry: restored " << restored << " sessions, " << seated
                   << " seated in rooms on battle nodes (clients resume with their tokens)";
    }
}

void Lobby::stop() {
    for (auto t : timers_) sched_.cancel(t);
    timers_.clear();
}

// ---------------------------------------------------------------- posting shims

void Lobby::handleLogin(std::shared_ptr<Session> s, LoginReq req) {
    strand_->post([this, s, req = std::move(req)] { logins_.login(s, req); });
}
void Lobby::handleReconnect(std::shared_ptr<Session> s, ReconnectReq req) {
    strand_->post([this, s, req = std::move(req)] { logins_.reconnect(s, req); });
}
void Lobby::handleLogout(std::shared_ptr<Session> s) {
    strand_->post([this, s] { logins_.logout(s); });
}
void Lobby::handleMatch(std::shared_ptr<Session> s, MatchReq req) {
    strand_->post([this, s, req] { doMatch(s, req); });
}
void Lobby::handleMatchCancel(std::shared_ptr<Session> s) {
    strand_->post([this, s] { doMatchCancel(s); });
}
void Lobby::handleLeaveRoom(std::shared_ptr<Session> s) {
    strand_->post([this, s] { doLeaveRoom(s); });
}
void Lobby::handleReady(std::shared_ptr<Session> s) {
    strand_->post([this, s] { doReady(s); });
}
void Lobby::onSessionClosed(std::shared_ptr<Session> s) {
    strand_->post([this, s] { logins_.sessionClosed(s); });
}
void Lobby::onRoomRunning(uint32_t roomId) {
    strand_->post([this, roomId] { coordinator_.onRoomRunning(roomId); });
}
void Lobby::onRoomFinished(uint32_t roomId, BattleEndMsg end, db::BattleRecord rec) {
    strand_->post([this, roomId, end = std::move(end), rec = std::move(rec)] { coordinator_.onRoomFinished(roomId, end, rec); });
}

void Lobby::forwardBattleFrame(const std::shared_ptr<Session>& s, const std::string& battleNode, MsgId id, const uint8_t* body, size_t len) {
    if (!cluster_) return;
    std::vector<uint8_t> copy(body, body + len);
    strand_->post([this, s, battleNode, id, copy = std::move(copy)] {
        if (cluster_) cluster_->forwardBattleFrame(*s, battleNode, id, copy.data(), copy.size());
    });
}

// ---------------------------------------------------------------- cross-manager hooks

void Lobby::onPlayerBound(Player& p, const std::shared_ptr<Session>& s) {
    if (p.roomId) coordinator_.attach(p, s);
    p.restoredOwner.clear();
    p.restoredConnId = 0;
}

void Lobby::onPlayerDisconnected(Player& p) {
    if (p.state == PlayerState::Matching) {
        matchmaker_.remove(p.accountId);
        logins_.setState(p, PlayerState::Lobby);
    }
    if (p.roomId) coordinator_.detach(p);
}

void Lobby::onPlayerLogout(Player& p) {
    matchmaker_.remove(p.accountId);
    if (p.roomId) coordinator_.leave(p);
}

// ---------------------------------------------------------------- matchmaking / rooms

void Lobby::doMatch(const std::shared_ptr<Session>& s, const MatchReq& req) {
    auto p = logins_.playerOf(*s);
    MatchRes res;
    res.roomSize = req.roomSize;
    if (!p) { res.result = Result::NotLoggedIn; res.state = PlayerState::Offline; s->sendMsg(res); return; }
    res.state = p->state;
    if (!Matchmaker::validSize(req.roomSize)) { res.result = Result::InvalidParameter; s->sendMsg(res); return; }
    if (p->state != PlayerState::Lobby) { res.result = Result::InvalidState; s->sendMsg(res); return; }

    p->matchSize = req.roomSize;
    p->matchQueuedAtMs = platform::monotonicMs();
    matchmaker_.enqueue(p->accountId, req.roomSize, p->matchQueuedAtMs);
    logins_.setState(*p, PlayerState::Matching);
    logins_.syncRegistry(*p);
    res.result = Result::Ok;
    res.state = PlayerState::Matching;
    s->sendMsg(res);
    runMatchmaking();
}

void Lobby::doMatchCancel(const std::shared_ptr<Session>& s) {
    auto p = logins_.playerOf(*s);
    MatchRes res;
    res.roomSize = 0;
    if (!p) { res.result = Result::NotLoggedIn; res.state = PlayerState::Offline; s->sendMsg(res); return; }
    res.state = p->state;
    if (p->state != PlayerState::Matching) { res.result = Result::InvalidState; s->sendMsg(res); return; }
    matchmaker_.remove(p->accountId);
    p->matchSize = 0;
    logins_.setState(*p, PlayerState::Lobby);
    logins_.syncRegistry(*p);
    res.result = Result::Ok;
    res.state = PlayerState::Lobby;
    s->sendMsg(res);
}

void Lobby::runMatchmaking() {
    if (stopping_ || !coordinator_.canAllocate()) return;   // no battle host: players stay queued
    auto groups = matchmaker_.run(platform::monotonicMs(), [this](uint64_t aid) {
        auto p = logins_.find(aid);
        return p && p->state == PlayerState::Matching;
    });
    for (auto& g : groups) {
        std::vector<std::shared_ptr<Player>> players;
        for (uint64_t aid : g.accountIds) {
            auto p = logins_.find(aid);
            if (p) players.push_back(p);
        }
        if (players.empty()) continue;
        coordinator_.createRoom(g.size, players, g.bots + (int)(g.accountIds.size() - players.size()));
    }
}

void Lobby::doLeaveRoom(const std::shared_ptr<Session>& s) {
    auto p = logins_.playerOf(*s);
    if (!p) return;
    RoomLeftMsg left;
    left.roomId = p->roomId;
    if (!p->roomId) {
        left.result = Result::InvalidState;
        s->sendMsg(left);
        return;
    }
    coordinator_.leave(*p);
    left.result = Result::Ok;
    s->sendMsg(left);   // after this the client may ignore frames of that room still in flight
}

void Lobby::doReady(const std::shared_ptr<Session>& s) {
    auto p = logins_.playerOf(*s);
    if (!p) return;
    if (!p->roomId) {                 // roomId covers local and remote rooms; p->room is local only
        ErrorMsg e;
        e.code = (uint16_t)Result::InvalidState;
        e.message = "not in a room";
        s->sendMsg(e);
        return;
    }
    coordinator_.ready(*p);
}

// ---------------------------------------------------------------- shutdown

void Lobby::shutdownAll(bool preserveRemote) {
    auto done = std::make_shared<std::promise<void>>();   // shared: the task may outlive this call
    auto fut = done->get_future();
    strand_->post([this, done, preserveRemote] {
        stopping_ = true;
        if (preserveRemote) {
            size_t kept = 0;
            for (auto& kv : logins_.players()) if (kv.second->session && !kv.second->session->ownerNode().empty()) ++kept;
            LOG_INFO() << "lobby shutdown: keeping " << coordinator_.remoteRoomCount() << " rooms on battle nodes and " << kept
                       << " gateway sessions for the next incarnation (session registry)";
        }
        coordinator_.terminateAll(BattleEndReason::ServerStop, preserveRemote);
        logins_.kickAll(KickReason::ServerShutdown, "server shutting down", preserveRemote);
        if (auto* file = dynamic_cast<db::FileAccountRepository*>(&repo_)) file->saveIfDirty();
        done->set_value();
    });
    fut.wait_for(std::chrono::seconds(5));
}

// ---------------------------------------------------------------- dashboard

void Lobby::refreshDashboard() {
    const auto& players = logins_.players();

    int64_t rttSum = 0, rttMax = 0; int rttN = 0;
    for (auto& kv : players) {
        if (kv.second->session && kv.second->connected) {
            int r = kv.second->session->rttMs();
            if (r > 0) { rttSum += r; rttN++; if (r > rttMax) rttMax = r; }
        }
    }

    {
        auto& S = Stats::instance();
        S.rttAvgMs.store(rttN ? rttSum / rttN : -1);
        S.rttMaxMs.store(rttN ? rttMax : -1);
        S.dbPending.store((int64_t)repo_.pendingJobs());
        S.registrySessions.store((int64_t)registry_.size());
        S.registryConnected.store((int64_t)registry_.connectedCount());
        S.queue2.store((int64_t)matchmaker_.queued(2));
        S.queue4.store((int64_t)matchmaker_.queued(4));
        S.queue8.store((int64_t)matchmaker_.queued(8));
        S.loginsInFlight.store((int64_t)logins_.loginsInFlight());
    }

    std::ostringstream lobby;
    lobby << "{\"accounts\":" << repo_.accountCount()
          << ",\"players\":" << players.size()
          << ",\"loginsInFlight\":" << logins_.loginsInFlight()
          << ",\"queue2\":" << matchmaker_.queued(2) << ",\"queue4\":" << matchmaker_.queued(4) << ",\"queue8\":" << matchmaker_.queued(8)
          << ",\"rooms\":" << coordinator_.roomCount() << ",\"remoteRooms\":" << coordinator_.remoteRoomCount()
          << ",\"registrySessions\":" << registry_.size() << ",\"registryConnected\":" << registry_.connectedCount()
          << ",\"registryWrites\":" << registry_.writes() << ",\"nodeId\":\"" << jsonEscape(nodeId_) << "\""
          << ",\"rttAvgMs\":" << (rttN ? rttSum / rttN : 0) << ",\"rttMaxMs\":" << rttMax << ",\"rttSamples\":" << rttN
          << ",\"db\":\"" << jsonEscape(repo_.describe()) << "\",\"dbPending\":" << repo_.pendingJobs()
          << ",\"dbErrors\":" << repo_.errorCount() << "}";

    std::string roomsStr = coordinator_.roomsJson();

    std::ostringstream pj;
    pj << "[";
    bool first = true;
    int shown = 0;
    for (auto& kv : players) {
        if (shown++ >= 200) break;
        auto& p = *kv.second;
        if (!first) pj << ",";
        first = false;
        pj << "{\"accountId\":" << p.accountId << ",\"name\":\"" << jsonEscape(p.name) << "\""
           << ",\"state\":\"" << toString(p.state) << "\",\"connected\":" << (p.connected ? "true" : "false")
           << ",\"roomId\":" << p.roomId << ",\"battleNode\":\"" << jsonEscape(p.battleNode) << "\""
           << ",\"owner\":\"" << (p.session ? jsonEscape(p.session->ownerNode()) : "") << "\",\"reconnects\":" << p.reconnects
           << ",\"rttMs\":" << (p.session ? p.session->rttMs() : 0)
           << ",\"peer\":\"" << (p.session ? jsonEscape(p.session->peer()) : "") << "\"}";
    }
    pj << "]";

    std::ostringstream wj;
    wj << "[";
    for (size_t i = 0; i < workers_.size(); ++i) {
        auto& w = workers_.at(i);
        wj << (i ? "," : "") << "{\"index\":" << w.index() << ",\"rooms\":" << w.rooms()
           << ",\"queued\":" << w.queued() << ",\"executed\":" << w.executed() << "}";
    }
    wj << "]";

    std::string reg = registry_.json(500);

    std::lock_guard<std::mutex> lk(jsonMu_);
    lobbyJson_ = lobby.str();
    roomsJson_ = std::move(roomsStr);
    playersJson_ = pj.str();
    workersJson_ = wj.str();
    registryJson_ = std::move(reg);
}

std::string Lobby::registryJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return registryJson_; }

std::string Lobby::lobbyJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return lobbyJson_; }
std::string Lobby::roomsJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return roomsJson_; }
std::string Lobby::playersJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return playersJson_; }
std::string Lobby::workersJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return workersJson_; }

} // namespace arena::game
