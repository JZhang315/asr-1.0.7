// Cluster mode (PROTOCOL.md §9): server registry + presence in Redis, join tickets, transfers between servers,
// cross-server events via pub/sub. All functions run on the logic thread unless noted.
#include <algorithm>

#include "cluster/Ticket.h"
#include "cluster/Redis.h"
#include "common/Crypto.h"
#include "common/Log.h"
#include "game/GameServer.h"
#include "net/Frame.h"

namespace vc::game {
using cluster::Reply;

namespace {
constexpr int kPresenceTtlSec = 180;
constexpr int kPresenceRefreshSec = 60;
constexpr int kReleaseWaitMs = 3000;
std::string presenceKey(int64_t uid) { return "vc:presence:" + std::to_string(uid); }
std::string serverKey(const std::string& id) { return "vc:server:" + id; }
std::string channelOf(const std::string& serverId) { return "vc:srv:" + serverId; }
} // namespace

// ------------------------------------------------------------------------------------------------
// Redis plumbing

void GameServer::vcmd(std::vector<std::string> args, std::function<void(Reply)> onLogic) {
    if (!redis_) {
        if (onLogic) onLogic(Reply::error("ERR cluster disabled"));
        return;
    }
    if (!onLogic) { redis_->command(std::move(args)); ++clusterMsgsOut_; return; }
    redis_->command(std::move(args), [this, f = std::move(onLogic)](Reply r) mutable {
        post([f = std::move(f), r = std::move(r)]() mutable { f(std::move(r)); });
    });
}

void GameServer::onRedisConnected() {
    post([this] {
        // Redis may have restarted (keys lost): re-register immediately.
        sendHeartbeat();
        presenceRefreshAll();
        refreshRegistry();
    });
}

void GameServer::onClusterMessage(std::string channel, std::string message) {
    post([this, channel = std::move(channel), message = std::move(message)] {
        ++clusterMsgsIn_;
        boost::system::error_code ec;
        auto v = json::parse(message, ec);
        if (ec || !v.is_object()) { log::warn("cluster: bad message on {}", channel); return; }
        handleClusterMessage(v.as_object());
    });
}

void GameServer::publishTo(const std::string& serverId, const json::object& msg) {
    if (serverId == cfg_.serverId) { handleClusterMessage(msg); return; } // local short-cut
    ++clusterMsgsOut_;
    vcmd({"PUBLISH", channelOf(serverId), json::serialize(msg)});
}

void GameServer::publishToUser(int64_t uid, json::object msg) {
    withPresence({uid}, [this, uid, msg = std::move(msg)](std::map<int64_t, Presence> m) {
        auto it = m.find(uid);
        if (it != m.end()) publishTo(it->second.serverId, msg);
    });
}

// ------------------------------------------------------------------------------------------------
// Registry (servers) and presence (users)

void GameServer::clusterTick() {
    if (!clusterOn()) return;
    auto now = time::now();
    if (time::seconds(lastHeartbeat_, now) >= cfg_.cluster.heartbeatSec) sendHeartbeat();
    if (time::seconds(lastRegistry_, now) >= 1.0) refreshRegistry();
    if (time::seconds(lastPresenceRefresh_, now) >= kPresenceRefreshSec) presenceRefreshAll();
    // forget expired join-ticket nonces
    int64_t wall = time::wallMs();
    for (auto it = usedNonces_.begin(); it != usedNonces_.end();) it = it->second < wall ? usedNonces_.erase(it) : std::next(it);
}

void GameServer::sendHeartbeat() {
    if (!clusterOn()) return;
    lastHeartbeat_ = time::now();
    json::object cities;
    for (auto& c : cities_)
        cities[c->cfg.id] = json::object{{"users", c->players.size()}, {"capacity", c->capacity}, {"minLevel", c->minLevel},
                                         {"status", maintenance_ ? "maintenance" : c->status}};
    std::string status = shuttingDown_ ? "draining" : maintenance_ ? "maintenance" : "online";
    json::object info{{"id", cfg_.serverId}, {"host", cfg_.cluster.publicHost}, {"port", cfg_.cluster.publicPort},
                      {"status", status}, {"players", players_.size()}, {"maxPlayers", cfg_.maxConnections},
                      {"ts", time::wallMs()}, {"cities", cities}, {"version", VC_VERSION}};
    vcmd({"SET", serverKey(cfg_.serverId), json::serialize(info), "EX", std::to_string(cfg_.cluster.serverTtlSec)});
    vcmd({"SADD", "vc:servers", cfg_.serverId});
    // keep our own registry entry current without waiting for the next refresh
    RemoteServer self{cfg_.serverId, cfg_.cluster.publicHost, status, cfg_.cluster.publicPort, time::wallMs(), cities};
    servers_[cfg_.serverId] = self;
}

void GameServer::refreshRegistry() {
    if (!clusterOn()) return;
    lastRegistry_ = time::now();
    vcmd({"SMEMBERS", "vc:servers"}, [this](Reply r) {
        if (r.type != Reply::Type::Array) { registryOk_ = false; return; }
        std::vector<std::string> ids;
        for (auto& e : r.arr) if (e.isStr()) ids.push_back(e.str);
        if (ids.empty()) { registryOk_ = true; return; }
        std::vector<std::string> args{"MGET"};
        for (auto& id : ids) args.push_back(serverKey(id));
        vcmd(std::move(args), [this, ids](Reply r2) {
            if (r2.type != Reply::Type::Array || r2.arr.size() != ids.size()) { registryOk_ = false; return; }
            registryOk_ = true;
            std::map<std::string, RemoteServer> next;
            for (size_t i = 0; i < ids.size(); ++i) {
                auto& e = r2.arr[i];
                if (!e.isStr()) {
                    // heartbeat key expired: the server is gone -> drop it from the set
                    if (ids[i] != cfg_.serverId) vcmd({"SREM", "vc:servers", ids[i]});
                    continue;
                }
                boost::system::error_code ec;
                auto v = json::parse(e.str, ec);
                if (ec || !v.is_object()) continue;
                auto& o = v.as_object();
                RemoteServer s;
                s.id = ids[i];
                s.host = ju::str(o, "host");
                s.port = static_cast<int>(ju::i64(o, "port", 0));
                s.status = ju::str(o, "status", "online");
                s.ts = ju::i64(o, "ts", 0);
                if (auto c = ju::obj(o, "cities")) s.cities = *c;
                next[s.id] = std::move(s);
            }
            if (auto it = servers_.find(cfg_.serverId); it != servers_.end() && !next.contains(cfg_.serverId)) next[cfg_.serverId] = it->second;
            servers_ = std::move(next);
        });
    });
}

void GameServer::presenceSetRaw(int64_t uid, const std::string& serverId, const std::string& cityId) {
    if (!clusterOn()) return;
    vcmd({"SET", presenceKey(uid), serverId + "|" + (cityId.empty() ? "-" : cityId), "EX", std::to_string(kPresenceTtlSec)});
}

void GameServer::presenceSet(Player* p) {
    presenceSetRaw(p->userId, cfg_.serverId, p->city ? p->city->cfg.id : "");
}

void GameServer::presenceDel(int64_t uid) {
    if (!clusterOn()) return;
    // delete only if the key still points to this server (the user may already be on another one)
    static const std::string lua =
        "local v=redis.call('GET',KEYS[1]) if v and string.sub(v,1,string.len(ARGV[1]))==ARGV[1] then "
        "return redis.call('DEL',KEYS[1]) end return 0";
    vcmd({"EVAL", lua, "1", presenceKey(uid), cfg_.serverId + "|"});
}

void GameServer::presenceRefreshAll() {
    if (!clusterOn()) return;
    lastPresenceRefresh_ = time::now();
    for (auto& [uid, p] : players_) presenceSet(p.get());
}

void GameServer::withPresence(std::vector<int64_t> uids, std::function<void(std::map<int64_t, Presence>)> cb) {
    std::map<int64_t, Presence> out;
    if (!clusterOn() || uids.empty()) { cb(std::move(out)); return; }
    std::vector<std::string> args{"MGET"};
    for (auto u : uids) args.push_back(presenceKey(u));
    vcmd(std::move(args), [this, uids, cb = std::move(cb)](Reply r) mutable {
        std::map<int64_t, Presence> res;
        int64_t now = time::wallMs();
        if (r.type == Reply::Type::Array && r.arr.size() == uids.size()) {
            for (size_t i = 0; i < uids.size(); ++i) {
                if (!r.arr[i].isStr()) continue;
                auto& v = r.arr[i].str;
                auto bar = v.find('|');
                Presence pr{v.substr(0, bar), bar == std::string::npos ? "" : v.substr(bar + 1)};
                if (pr.cityId == "-") pr.cityId.clear();
                if (pr.serverId == cfg_.serverId) {
                    if (!player(uids[i])) continue; // stale key for a user that is no longer here
                } else {
                    auto s = servers_.find(pr.serverId);
                    if (s == servers_.end() || !s->second.alive(now, cfg_.cluster.serverTtlSec)) continue; // dead server
                }
                res[uids[i]] = std::move(pr);
            }
        }
        cb(std::move(res));
    });
}

void GameServer::sendEventCluster(const std::vector<int64_t>& uids, const char* ev, const json::object& data) {
    std::vector<int64_t> remote;
    for (auto u : uids) {
        if (auto p = player(u)) sendEvent(p, ev, data);
        else if (clusterOn()) remote.push_back(u);
    }
    if (remote.empty()) return;
    std::string evName = ev;
    withPresence(remote, [this, evName, data](std::map<int64_t, Presence> m) {
        std::map<std::string, json::array> byServer;
        for (auto& [uid, pr] : m) if (pr.serverId != cfg_.serverId) byServer[pr.serverId].push_back(uid);
        for (auto& [sid, to] : byServer) publishTo(sid, json::object{{"t", "event"}, {"to", to}, {"ev", evName}, {"data", data}});
    });
}

// ------------------------------------------------------------------------------------------------
// Messages from other servers

void GameServer::handleClusterMessage(const json::object& m) {
    auto t = ju::str(m, "t");
    if (t == "event") {
        auto ev = ju::str(m, "ev");
        auto data = ju::obj(m, "data") ? *ju::obj(m, "data") : json::object{};
        if (auto to = m.if_contains("to"); to && to->is_array())
            for (auto& u : to->as_array())
                if (u.is_int64())
                    if (auto p = player(u.as_int64())) sendEvent(p, ev.c_str(), data);
        return;
    }
    if (t == "announce") {
        broadcastAnnouncement(ju::str(m, "text"));
        return;
    }
    if (t == "kick") {
        int64_t uid = ju::i64(m, "uid", 0);
        auto reason = ju::str(m, "reason", "LOGGED_IN_ELSEWHERE");
        auto replyTo = ju::str(m, "replyTo");
        auto reply = [this, uid, replyTo] {
            if (!replyTo.empty()) publishTo(replyTo, json::object{{"t", "released"}, {"uid", uid}});
        };
        Player* p = player(uid);
        if (!p) { reply(); return; }
        ++remoteKicks_;
        if (p->sessionId) if (auto sc = sessionCtx(p->sessionId)) { sc->userId = 0; kickSession(*sc, reason); }
        removePlayer(p, "released to another server (" + reason + ")");
        // answer after the flush queued by removePlayer has reached the database (same worker -> FIFO)
        dbDo(static_cast<uint64_t>(uid), [](db::Connection&) { return json::object{}; },
             [reply](json::object*, const std::string&, const std::string&) { reply(); });
        return;
    }
    if (t == "released") {
        int64_t uid = ju::i64(m, "uid", 0);
        auto it = waitingRelease_.find(uid);
        if (it == waitingRelease_.end()) return;
        auto conts = std::move(it->second);
        waitingRelease_.erase(it);
        for (auto& f : conts) f();
        return;
    }
    if (t == "friend") {
        int64_t uid = ju::i64(m, "uid", 0), from = ju::i64(m, "from", 0);
        Player* p = player(uid);
        if (!p) return;
        auto op = ju::str(m, "op");
        auto nick = ju::str(m, "nickname");
        int level = static_cast<int>(ju::i64(m, "level", 0));
        if (op == "request") {
            p->incomingFriends[from] = nick;
            sendEvent(p, "friendRequest", {{"fromUserId", from}, {"nickname", nick}, {"level", level}});
        } else if (op == "accepted") {
            p->friends[from] = Player::FriendInfo{nick, level};
            p->incomingFriends.erase(from);
            grantAchievement(p, "socialite");
            sendEvent(p, "friendResponse", {{"userId", from}, {"nickname", nick}, {"accepted", true}});
        } else if (op == "declined") {
            sendEvent(p, "friendResponse", {{"userId", from}, {"nickname", nick}, {"accepted", false}});
        } else if (op == "removed") {
            p->friends.erase(from);
        }
        return;
    }
    log::debug("cluster: unknown message type '{}'", t);
}

void GameServer::releaseElsewhere(int64_t uid, std::function<void()> then) {
    if (!clusterOn()) { then(); return; }
    withPresence({uid}, [this, uid, then = std::move(then)](std::map<int64_t, Presence> m) mutable {
        auto it = m.find(uid);
        if (it == m.end() || it->second.serverId == cfg_.serverId) { then(); return; }
        std::string other = it->second.serverId;
        bool first = !waitingRelease_.contains(uid);
        waitingRelease_[uid].push_back(std::move(then));
        if (!first) return;
        log::info("user {} is still on {}: asking it to save and release the player", uid, other);
        publishTo(other, json::object{{"t", "kick"}, {"uid", uid}, {"reason", "LOGGED_IN_ELSEWHERE"}, {"replyTo", cfg_.serverId}});
        auto timer = std::make_shared<asio::steady_timer>(logic_, std::chrono::milliseconds(kReleaseWaitMs));
        timer->async_wait([this, uid, other, timer](boost::system::error_code) {
            post([this, uid, other] {
                auto w = waitingRelease_.find(uid);
                if (w == waitingRelease_.end()) return;
                log::warn("user {}: no release from {} within {} ms, continuing", uid, other, kReleaseWaitMs);
                auto conts = std::move(w->second);
                waitingRelease_.erase(w);
                for (auto& f : conts) f();
            });
        });
    });
}

void GameServer::broadcastAnnouncement(const std::string& text, int* delivered) {
    json::object ev{{"ev", "announcement"}, {"text", text}, {"ts", time::wallMs()}};
    auto s = json::serialize(ev);
    int n = 0;
    for (auto& [uid, p] : players_) if (p->online()) { p->session->send(net::EVENT, s); ++n; }
    if (delivered) *delivered = n;
}

// ------------------------------------------------------------------------------------------------
// Tickets, join, transfers

std::string GameServer::makeTicket(int64_t uid, const std::string& serverId, const std::string& cityId, const char* reason) {
    cluster::Ticket t;
    t.userId = uid;
    t.serverId = serverId;
    t.cityId = cityId;
    t.expMs = time::wallMs() + cfg_.cluster.ticketTtlSec * 1000LL;
    t.nonce = crypto::randomHex(8);
    t.reason = reason;
    return cluster::signTicket(t, cfg_.cluster.ticketKey);
}

json::object GameServer::opJoin(Ctx& c, const json::object& req) {
    if (!clusterOn()) throw ApiError("BAD_REQUEST", "cluster mode is not enabled on this server");
    if (c.sc.userId) throw ApiError("ALREADY_AUTHENTICATED");
    if (c.sc.authBusy) throw ApiError("RATE_LIMITED", "authentication already in progress");
    if (maintenance_ || shuttingDown_) throw ApiError("MAINTENANCE", "server is not accepting players");
    std::string err;
    auto t = cluster::verifyTicket(ju::str(req, "ticket"), cfg_.cluster.ticketKey, time::wallMs(), err);
    auto reject = [this](const std::string& why) {
        ++joinsRejected_;
        throw ApiError("TICKET_INVALID", why);
    };
    if (!t) reject(err);
    if (t->serverId != cfg_.serverId) reject("ticket is for another server");
    if (usedNonces_.contains(t->nonce)) reject("ticket already used");
    usedNonces_[t->nonce] = t->expMs + 1000;
    ++joinsOk_;
    c.deferred = true;
    c.sc.authBusy = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid, uid = t->userId;
    std::string cityId = t->cityId;
    bool transfer = t->reason == "transfer";
    // Bans are checked by the gateway at login; re-check here (the ticket may be up to 30 s old).
    dbDo(static_cast<uint64_t>(uid), [uid](db::Connection& cn) {
        auto u = cn.query("SELECT banned_until FROM users WHERE id=?", {uid});
        if (u.empty()) throw ApiError("TICKET_INVALID", "unknown user");
        if (u.first().i64(0) > time::wallMs()) throw ApiError("ACCOUNT_BANNED", "account suspended");
        return json::object{};
    }, [this, sid, rid, uid, cityId, transfer](json::object* r, const std::string& e, const std::string& msg) {
        auto sc = sessionCtx(sid);
        if (!sc) return;
        if (!r) { sc->authBusy = false; sendError(*sc, rid, e, msg); return; }
        releaseElsewhere(uid, [this, sid, rid, uid, cityId, transfer] {
            if (!sessionCtx(sid)) return;
            completeLogin(sid, rid, uid, cityId, transfer);
        });
    });
    return {};
}

const GameServer::RemoteServer* GameServer::pickServerForCity(const std::string& cityId, bool excludeSelf) const {
    const RemoteServer* best = nullptr;
    int64_t bestUsers = -1;
    int64_t now = time::wallMs();
    for (auto& [id, s] : servers_) {
        if (excludeSelf && id == cfg_.serverId) continue;
        if (s.status != "online" || !s.alive(now, cfg_.cluster.serverTtlSec)) continue;
        auto ci = s.cities.if_contains(cityId);
        if (!ci || !ci->is_object()) continue;
        auto& o = ci->as_object();
        if (ju::str(o, "status", "online") != "online") continue;
        int64_t users = ju::i64(o, "users", 0), cap = ju::i64(o, "capacity", 0);
        if (users >= cap) continue;
        if (users > bestUsers) { best = &s; bestUsers = users; } // fill-first: friends end up together
    }
    return best;
}

json::object GameServer::transferPlayer(Ctx& c, Player& p, const RemoteServer& s, const std::string& cityId) {
    int64_t uid = p.userId, rid = c.rid;
    uint64_t sid = c.sc.session->id();
    json::object tr{{"serverId", s.id}, {"host", s.host}, {"port", s.port},
                    {"ticket", makeTicket(uid, s.id, cityId, "transfer")}, {"cityId", cityId}};
    ++transfersOut_;
    log::info("user {} ({}) transfers to {} for {}", uid, p.nickname, s.id, cityId);
    removePlayer(&p, "transfer");   // queues the write-behind flush on the user's DB worker
    presenceSetRaw(uid, s.id, ""); // logins during the hand-over go to the target server
    c.sc.userId = 0;
    c.deferred = true;
    // respond only after the flush is in the database: the target server loads the player from there
    dbDo(static_cast<uint64_t>(uid), [](db::Connection&) { return json::object{}; },
         [this, sid, rid, tr](json::object*, const std::string&, const std::string&) {
             auto sc = sessionCtx(sid);
             if (!sc) return;
             sendResponse(*sc, rid, json::object{{"transfer", tr}});
             sc->session->closeAfterFlush("transferred");
         });
    return {};
}

const CityCfg* GameServer::cityCfg(const std::string& id) const {
    for (auto& c : world_.cities) if (c.id == id) return &c;
    return nullptr;
}

json::object GameServer::clusterCitiesJson() {
    json::array a;
    int64_t now = time::wallMs();
    for (auto& cc : world_.cities) {
        int64_t users = 0, cap = 0;
        json::array inst;
        for (auto& [id, s] : servers_) {
            if (!s.alive(now, cfg_.cluster.serverTtlSec)) continue;
            auto ci = s.cities.if_contains(cc.id);
            if (!ci || !ci->is_object()) continue;
            auto& o = ci->as_object();
            int64_t u = ju::i64(o, "users", 0), cp = ju::i64(o, "capacity", 0);
            if (id == cfg_.serverId)
                if (auto local = city(cc.id)) { u = static_cast<int64_t>(local->players.size()); cp = local->capacity; }
            std::string st = s.status == "online" ? ju::str(o, "status", "online") : s.status;
            if (st == "online") { users += u; cap += cp; }
            inst.push_back(json::object{{"serverId", id}, {"users", u}, {"capacity", cp}, {"status", st}});
        }
        std::string status = inst.empty() ? "closed" : cap > 0 ? "online" : "maintenance";
        City* local = city(cc.id);
        a.push_back(json::object{{"id", cc.id}, {"name", cc.name}, {"status", maintenance_ && local ? "maintenance" : status},
                                 {"users", users}, {"capacity", cap}, {"minLevel", local ? local->minLevel : cc.minLevel},
                                 {"instances", inst}, {"local", local != nullptr}});
    }
    return {{"cities", a}};
}

} // namespace vc::game
