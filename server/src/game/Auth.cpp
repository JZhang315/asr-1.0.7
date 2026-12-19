// Registration, authentication, session resume, profiles (SRS 2, 23.3).
// All database work runs on DB workers; password hashing runs on the crypto pool.
#include <algorithm>
#include <cctype>
#include <functional>

#include "common/Crypto.h"
#include "common/Log.h"
#include "game/GameServer.h"
#include "net/Frame.h"

namespace vc::game {

namespace {
bool validUsername(const std::string& u) {
    if (u.size() < 3 || u.size() > 24) return false;
    return std::all_of(u.begin(), u.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}
bool validDisplay(const std::string& s, size_t maxLen) {
    if (s.empty() || s.size() > maxLen) return false;
    for (unsigned char c : s) if (c < 0x20 || c == 0x7f) return false;
    return true;
}
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
uint64_t keyOf(const std::string& s) { return std::hash<std::string>{}(s); }
} // namespace

bool GameServer::ipRateLimited(std::map<std::string, std::deque<time::TimePoint>>& m, const std::string& ip, int perMin) {
    auto& q = m[ip];
    auto now = time::now();
    while (!q.empty() && time::seconds(q.front(), now) > 60) q.pop_front();
    if (static_cast<int>(q.size()) >= perMin) return true;
    q.push_back(now);
    return false;
}

json::object GameServer::opHello(Ctx& c, const json::object&) {
    c.sc.helloDone = true;
    return {{"protocol", 1}, {"serverId", cfg_.serverId}, {"serverTimeMs", time::wallMs()}, {"devMode", cfg_.devMode},
            {"pingIntervalMs", cfg_.pingIntervalMs}, {"version", VC_VERSION}, {"maintenance", maintenance_}};
}

json::object GameServer::opRegister(Ctx& c, const json::object& req) {
    if (cfg_.cluster.enabled && !cfg_.cluster.allowDirectLogin) throw ApiError("USE_GATEWAY", "register at the login gateway");
    if (c.sc.userId) throw ApiError("ALREADY_AUTHENTICATED");
    if (c.sc.authBusy) throw ApiError("RATE_LIMITED", "authentication already in progress");
    auto username = ju::str(req, "username");
    auto password = ju::str(req, "password");
    auto nickname = ju::str(req, "nickname", username);
    if (!validUsername(username)) throw ApiError("BAD_REQUEST", "username must be 3-24 chars [A-Za-z0-9_]");
    if (password.size() < 8 || password.size() > 128) throw ApiError("BAD_REQUEST", "password must be 8-128 characters");
    if (!validDisplay(nickname, 24)) throw ApiError("BAD_REQUEST", "nickname must be 1-24 printable characters");
    if (ipRateLimited(registerByIp_, c.sc.session->remoteIp(), cfg_.registerPerIpPerMin)) throw ApiError("RATE_LIMITED", "too many registrations");
    c.deferred = true;
    c.sc.authBusy = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid;
    std::string salt = crypto::randomHex(16);
    int iters = cfg_.pbkdf2Iterations;
    int64_t startCurrency = world_.startCurrency;
    asio::post(crypto_, [=, this] {
        std::string hash = crypto::pbkdf2(password, salt, iters);
        post([=, this] {
            dbDo(keyOf(lower(username)), [=](db::Connection& cn) {
                int64_t now = time::wallMs();
                db::Tx tx(cn);
                if (!cn.query("SELECT id FROM users WHERE username=?", {username}).empty()) throw ApiError("USERNAME_TAKEN", "username already exists");
                int64_t id = 0;
                try {
                    id = cn.query("INSERT INTO users(username,nickname,pass_hash,salt,iterations,level,exp,currency,created_at) VALUES(?,?,?,?,?,0,0,?,?)",
                                  {username, nickname, hash, salt, iters, startCurrency, now}).lastInsertId;
                } catch (const db::DbError& e) {
                    if (e.duplicateKey) throw ApiError("USERNAME_TAKEN", "username already exists");
                    throw;
                }
                cn.query("INSERT INTO transactions(user_id,kind,amount,balance_after,ref,created_at) VALUES(?,?,?,?,?,?)",
                         {id, "initial_grant", startCurrency, startCurrency, "register", now});
                tx.commit();
                return json::object{{"userId", id}};
            }, [=, this](json::object* r, const std::string& err, const std::string& msg) {
                auto sc = sessionCtx(sid);
                if (!sc) return;
                sc->authBusy = false;
                if (!r) { sendError(*sc, rid, err, msg); return; }
                log::info("registered user {} '{}'", r->at("userId").as_int64(), username);
                sendResponse(*sc, rid, std::move(*r));
            });
        });
    });
    return {};
}

json::object GameServer::opLogin(Ctx& c, const json::object& req) {
    if (cfg_.cluster.enabled && !cfg_.cluster.allowDirectLogin) throw ApiError("USE_GATEWAY", "log in at the login gateway");
    if (c.sc.userId) throw ApiError("ALREADY_AUTHENTICATED");
    if (c.sc.authBusy) throw ApiError("RATE_LIMITED", "authentication already in progress");
    if (maintenance_) throw ApiError("MAINTENANCE", "server is in maintenance mode");
    if (shuttingDown_) throw ApiError("MAINTENANCE", "server is shutting down");
    auto username = ju::str(req, "username");
    auto password = ju::str(req, "password");
    if (username.empty() || password.empty() || password.size() > 128 || username.size() > 64)
        throw ApiError("INVALID_CREDENTIALS", "invalid username or password");
    if (ipRateLimited(loginByIp_, c.sc.session->remoteIp(), cfg_.loginPerIpPerMin)) throw ApiError("RATE_LIMITED", "too many login attempts");
    auto key = lower(username);
    auto fl = failedLogins_.find(key);
    if (fl != failedLogins_.end() && fl->second.first >= cfg_.maxFailedLogins &&
        time::now() < fl->second.second + std::chrono::seconds(cfg_.lockoutSec))
        throw ApiError("RATE_LIMITED", "account temporarily locked after failed logins");

    c.deferred = true;
    c.sc.authBusy = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid;
    int defaultIters = cfg_.pbkdf2Iterations;
    auto fail = [this, sid, rid](const std::string& code, const std::string& msg) {
        if (auto sc = sessionCtx(sid)) { sc->authBusy = false; sendError(*sc, rid, code, msg); }
    };
    // 1) credentials lookup (DB worker)
    dbDo(keyOf(key), [username](db::Connection& cn) {
        auto r = cn.query("SELECT id, pass_hash, salt, iterations, banned_until, COALESCE(ban_reason,'') FROM users WHERE username=?", {username});
        if (r.empty()) return json::object{{"found", false}};
        auto& row = r.first();
        return json::object{{"found", true}, {"id", row.i64(0)}, {"hash", row.str(1)}, {"salt", row.str(2)},
                            {"iters", row.i64(3)}, {"bannedUntil", row.i64(4)}, {"banReason", row.str(5)}};
    }, [=, this](json::object* r, const std::string& err, const std::string& msg) {
        if (!r) { fail(err, msg); return; }
        bool found = r->at("found").as_bool();
        int64_t userId = found ? r->at("id").as_int64() : 0;
        std::string hash = found ? std::string(r->at("hash").as_string()) : std::string();
        std::string salt = found ? std::string(r->at("salt").as_string()) : std::string(32, '0');
        int iters = found ? static_cast<int>(r->at("iters").as_int64()) : defaultIters;
        int64_t bannedUntil = found ? r->at("bannedUntil").as_int64() : 0;
        std::string banReason = found ? std::string(r->at("banReason").as_string()) : std::string();
        // 2) password check (crypto pool). Always hash, even for unknown users (no user-enumeration timing oracle).
        asio::post(crypto_, [=, this] {
            std::string computed = crypto::pbkdf2(password, salt, iters); // computed first: same cost for unknown users
            bool ok = crypto::constantTimeEquals(computed, found ? hash : std::string(computed.size(), 'x')) && found;
            post([=, this] {
                if (!sessionCtx(sid)) return;
                if (!ok) {
                    auto& f = failedLogins_[key];
                    f.first++;
                    f.second = time::now();
                    fail("INVALID_CREDENTIALS", "invalid username or password");
                    return;
                }
                failedLogins_.erase(key);
                if (bannedUntil > time::wallMs()) { fail("ACCOUNT_BANNED", "account suspended: " + banReason); return; }
                releaseElsewhere(userId, [this, sid, rid, userId] {
                    if (sessionCtx(sid)) completeLogin(sid, rid, userId, "", false);
                });
            });
        });
    });
    return {};
}

void GameServer::completeLogin(uint64_t sid, int64_t rid, int64_t userId, std::string cityId, bool transfer) {
    auto fail = [this, sid, rid](const std::string& code, const std::string& msg) {
        if (auto sc = sessionCtx(sid)) { sc->authBusy = false; sendError(*sc, rid, code, msg); }
    };
    if (auto existing = player(userId)) {
        // Fresh login replaces any previous session (use 'resume' to keep in-world state).
        if (existing->sessionId && existing->sessionId != sid)
            if (auto old = sessionCtx(existing->sessionId)) { old->userId = 0; kickSession(*old, "LOGGED_IN_ELSEWHERE"); }
        removePlayer(existing, "relogin"); // queues the flush on this user's worker before the load below
    }
    // load the player + issue resume token (user's DB worker -> ordered after any pending flush)
    std::string token = crypto::randomHex(32);
    std::string tokenHash = crypto::sha256Hex(token);
    int64_t expires = time::wallMs() + static_cast<int64_t>(cfg_.resumeTokenTtlSec) * 1000;
    auto data = std::make_shared<PlayerData>();
    dbDo(static_cast<uint64_t>(userId), [=](db::Connection& cn) {
        *data = loadPlayerData(cn, userId);
        cn.query("UPDATE users SET last_login=? WHERE id=?", {time::wallMs(), userId});
        cn.query("INSERT INTO resume_tokens(token_hash,user_id,expires_at) VALUES(?,?,?)", {tokenHash, userId, expires});
        return json::object{};
    }, [=, this](json::object* r2, const std::string& err2, const std::string& msg2) {
        if (!r2) { fail(err2, msg2); return; }
        auto sc = sessionCtx(sid);
        if (!sc) return;
        sc->authBusy = false;
        if (auto dup = player(userId)) { // a concurrent login won the race
            if (dup->sessionId) if (auto old = sessionCtx(dup->sessionId)) { old->userId = 0; kickSession(*old, "LOGGED_IN_ELSEWHERE"); }
            removePlayer(dup, "relogin");
        }
        auto p = installPlayer(std::move(*data));
        attachSession(p, *sc);
        if (!transfer) notifyPresence(p, true); // a transfer is not a new login for friends
        presenceSet(p);
        log::info("user {} ({}) {} from {}", userId, p->nickname, transfer ? "transferred in" : "logged in", sc->session->remote());
        json::object resp{{"userId", userId}, {"resumeToken", token}, {"profile", profileJson(p, true)}, {"needCharacter", p->modelId.empty()}};
        if (cfg_.cluster.enabled) resp["serverId"] = cfg_.serverId;
        if (!cityId.empty() && !p->modelId.empty()) {
            Ctx c2{*sc, p, rid};
            try {
                resp["city"] = enterCity(c2, *p, cityId, false);
            } catch (const ApiError& e) {
                resp["cityError"] = json::object{{"code", e.code}, {"message", e.what()}};
            }
        }
        sendResponse(*sc, rid, std::move(resp));
    });
}

json::object GameServer::opResume(Ctx& c, const json::object& req) {
    if (c.sc.userId) throw ApiError("ALREADY_AUTHENTICATED");
    if (c.sc.authBusy) throw ApiError("RATE_LIMITED", "authentication already in progress");
    if (shuttingDown_) throw ApiError("MAINTENANCE", "server is shutting down");
    ++reconnectAttempts_;
    auto token = ju::str(req, "resumeToken");
    if (token.size() != 64) { ++failedRecoveries_; throw ApiError("RESUME_INVALID", "invalid resume token"); }
    c.deferred = true;
    c.sc.authBusy = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid;
    std::string oldHash = crypto::sha256Hex(token);
    std::string newToken = crypto::randomHex(32);
    std::string newHash = crypto::sha256Hex(newToken);
    int64_t expires = time::wallMs() + static_cast<int64_t>(cfg_.resumeTokenTtlSec) * 1000;
    auto fail = [this, sid, rid](const std::string& code, const std::string& msg) {
        ++failedRecoveries_;
        if (auto sc = sessionCtx(sid)) { sc->authBusy = false; sendError(*sc, rid, code, msg); }
    };
    // 1) validate + rotate the token atomically (only one resume can win with a given token)
    dbDo(keyOf(oldHash), [=](db::Connection& cn) {
        db::Tx tx(cn);
        auto r = cn.query("SELECT user_id, expires_at FROM resume_tokens WHERE token_hash=?", {oldHash});
        if (r.empty() || r.first().i64(1) <= time::wallMs()) throw ApiError("RESUME_INVALID", "resume token unknown or expired");
        int64_t uid = r.first().i64(0);
        if (cn.query("DELETE FROM resume_tokens WHERE token_hash=?", {oldHash}).affected != 1)
            throw ApiError("RESUME_INVALID", "resume token already used");
        auto u = cn.query("SELECT banned_until FROM users WHERE id=?", {uid});
        if (u.empty()) throw ApiError("RESUME_INVALID", "user not found");
        if (u.first().i64(0) > time::wallMs()) {
            cn.query("DELETE FROM resume_tokens WHERE user_id=?", {uid});
            tx.commit();
            throw ApiError("ACCOUNT_BANNED", "account suspended");
        }
        cn.query("INSERT INTO resume_tokens(token_hash,user_id,expires_at) VALUES(?,?,?)", {newHash, uid, expires});
        tx.commit();
        return json::object{{"userId", uid}};
    }, [=, this](json::object* r, const std::string& err, const std::string& msg) {
        if (!r) { fail(err, msg); return; }
        int64_t userId = r->at("userId").as_int64();
        auto finish = [=, this](Player* p, bool restored) {
            auto sc = sessionCtx(sid);
            if (!sc) return;
            sc->authBusy = false;
            ++reconnectSucceeded_;
            if (restored) ++reconnectRestored_;
            log::info("user {} ({}) resumed session (restored={})", userId, p->nickname, restored);
            sendResponse(*sc, rid, {{"userId", userId}, {"resumeToken", newToken}, {"profile", profileJson(p, true)},
                                    {"restored", restored}, {"state", stateJson(p)}});
        };
        auto sc = sessionCtx(sid);
        if (!sc) return;
        if (Player* p = player(userId)) {
            // still in memory: re-attach to the same in-world state
            if (p->sessionId && p->sessionId != sid)
                if (auto old = sessionCtx(p->sessionId)) { old->userId = 0; old->session->close("superseded by resume"); }
            if (p->linkdead) {
                reconnectDurationSumMs_ += time::seconds(p->linkdeadSince, time::now()) * 1000.0;
                ++reconnectDurationCount_;
            }
            p->linkdead = false;
            p->known.clear();
            if (p->matchId) if (auto it = matches_.find(p->matchId); it != matches_.end()) it->second->disconnected.erase(userId);
            bool restored = p->city != nullptr;
            attachSession(p, *sc);
            presenceSet(p);
            if (p->city) p->correction = true; // client must snap to the authoritative position
            finish(p, restored);
            return;
        }
        // not on this server (grace period over, or the user was on another server of the cluster):
        // make sure no other server still holds the player, then load fresh (user's worker -> after any flush)
        auto data = std::make_shared<PlayerData>();
        releaseElsewhere(userId, [=, this] {
        if (!sessionCtx(sid)) return;
        dbDo(static_cast<uint64_t>(userId), [=](db::Connection& cn) { *data = loadPlayerData(cn, userId); return json::object{}; },
             [=, this](json::object* r2, const std::string& err2, const std::string& msg2) {
                 if (!r2) { fail(err2, msg2); return; }
                 auto sc2 = sessionCtx(sid);
                 if (!sc2) return;
                 if (auto dup = player(userId)) {
                     if (dup->sessionId) if (auto old = sessionCtx(dup->sessionId)) { old->userId = 0; old->session->close("superseded by resume"); }
                     removePlayer(dup, "superseded");
                 }
                 auto p = installPlayer(std::move(*data));
                 attachSession(p, *sc2);
                 notifyPresence(p, true);
                 presenceSet(p);
                 finish(p, false);
             });
        });
    });
    return {};
}

json::object GameServer::opLogout(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    int64_t uid = p.userId;
    dbExec(static_cast<uint64_t>(uid), "DELETE FROM resume_tokens WHERE user_id=?", {uid});
    removePlayer(&p, "logout");
    c.sc.userId = 0;
    return {};
}

void GameServer::attachSession(Player* p, SessionCtx& sc) {
    p->session = sc.session;
    p->sessionId = sc.session->id();
    p->linkdead = false;
    sc.userId = p->userId;
}

// DB worker: everything needed to put a user into the game, in one round of queries.
PlayerData GameServer::loadPlayerData(db::Connection& c, int64_t userId) {
    PlayerData d;
    auto u = c.query("SELECT username, nickname, level, exp, currency, COALESCE(model_id,''), COALESCE(appearance,'') FROM users WHERE id=?", {userId});
    if (u.empty()) throw ApiError("INTERNAL", "user not found");
    auto& r = u.first();
    d.userId = userId;
    d.username = r.str(0); d.nickname = r.str(1); d.level = static_cast<int>(r.i64(2)); d.exp = r.i64(3); d.currency = r.i64(4);
    d.modelId = r.str(5); d.appearance = r.str(6);
    for (auto& x : c.query("SELECT product_id, qty FROM inventory WHERE user_id=?", {userId}).rows) d.inventory[x.str(0)] = x.i64(1);
    for (auto& x : c.query("SELECT product_id, qty FROM purchase_counts WHERE user_id=?", {userId}).rows) d.purchaseCounts[x.str(0)] = x.i64(1);
    for (auto& x : c.query("SELECT sport, skill, value FROM skills WHERE user_id=?", {userId}).rows) d.skills[x.str(0)][x.str(1)] = x.dbl(2);
    for (auto& x : c.query("SELECT sport, rating, wins, losses, matches FROM ranks WHERE user_id=?", {userId}).rows)
        d.ranks[x.str(0)] = RankRow{x.dbl(1), static_cast<int>(x.i64(2)), static_cast<int>(x.i64(3)), static_cast<int>(x.i64(4))};
    for (auto& x : c.query("SELECT code FROM achievements WHERE user_id=?", {userId}).rows) d.achievements.insert(x.str(0));
    for (auto& x : c.query("SELECT blocked_id FROM blocks WHERE user_id=?", {userId}).rows) d.blocked.insert(x.i64(0));
    for (auto& x : c.query("SELECT f.friend_id, u.nickname, u.level FROM friends f JOIN users u ON u.id=f.friend_id "
                           "WHERE f.user_id=? AND f.status='accepted'", {userId}).rows)
        d.friends[x.i64(0)] = Player::FriendInfo{x.str(1), static_cast<int>(x.i64(2))};
    for (auto& x : c.query("SELECT f.user_id, u.nickname FROM friends f JOIN users u ON u.id=f.user_id "
                           "WHERE f.friend_id=? AND f.status='pending'", {userId}).rows)
        d.incomingFriends[x.i64(0)] = x.str(1);
    return d;
}

Player* GameServer::installPlayer(PlayerData d) {
    auto pl = std::make_unique<Player>();
    auto p = pl.get();
    p->userId = d.userId;
    p->username = d.username;
    p->nickname = d.nickname;
    p->level = d.level;
    p->exp = d.exp;
    p->currency = d.currency;
    p->modelId = d.modelId;
    p->appearance = world_.defaultAppearance;
    if (!d.appearance.empty()) {
        boost::system::error_code ec;
        auto v = json::parse(d.appearance, ec);
        if (!ec && v.is_object()) for (auto& [k, val] : v.as_object()) p->appearance[k] = val;
    }
    p->inventory = std::move(d.inventory);
    p->purchaseCounts = std::move(d.purchaseCounts);
    p->skills = std::move(d.skills);
    p->ranks = std::move(d.ranks);
    p->achievements = std::move(d.achievements);
    p->blocked = std::move(d.blocked);
    p->friends = std::move(d.friends);
    p->incomingFriends = std::move(d.incomingFriends);
    p->chatBucket = TokenBucket(cfg_.chatBurst, cfg_.chatBurst / std::max(1.0, cfg_.chatWindowSec));
    int lv = levelForExp(p->exp); // keep level consistent with the configured formula
    if (lv != p->level) { p->level = lv; markProgress(p); }
    players_[p->userId] = std::move(pl);
    return p;
}

json::object GameServer::profileJson(Player* p, bool full) {
    json::object o{{"userId", p->userId}, {"nickname", p->nickname}, {"level", p->level},
                   {"modelId", ju::nullable(p->modelId)}, {"appearance", p->appearance}};
    json::array ach;
    for (auto& a : p->achievements) ach.push_back(json::value(a));
    o["achievements"] = ach;
    json::object ranks;
    for (auto& [sport, r] : p->ranks)
        ranks[sport] = json::object{{"rating", std::llround(r.rating)}, {"wins", r.wins}, {"losses", r.losses}, {"matches", r.matches}};
    o["ranks"] = ranks;
    if (full) {
        o["username"] = p->username;
        o["exp"] = p->exp;
        o["currency"] = p->currency;
        int64_t nextLevelExp = static_cast<int64_t>(world_.expPerLevelFactor * (p->level + 1) * (p->level + 1));
        o["nextLevelExp"] = nextLevelExp;
        json::object skills;
        for (auto& [sport, m] : p->skills) {
            json::object so;
            for (auto& [k, v] : m) so[k] = std::round(v * 100.0) / 100.0;
            skills[sport] = so;
        }
        o["skills"] = skills;
        o["friends"] = friendsJson(p);
        o["inventory"] = inventoryJson(p);
    }
    return o;
}

json::object GameServer::opGetProfile(Ctx& c, const json::object& req) {
    auto& me = requirePlayer(c);
    auto uid = ju::optInt(req, "userId");
    if (!uid || *uid == me.userId) return {{"profile", profileJson(&me, true)}};
    if (auto other = player(*uid)) return {{"profile", profileJson(other, false)}};
    // offline user: public profile from the database
    int64_t target = *uid;
    json::object defApp = world_.defaultAppearance;
    dbRespond(c, static_cast<uint64_t>(target), [target, defApp](db::Connection& cn) {
        auto u = cn.query("SELECT nickname, level, COALESCE(model_id,''), COALESCE(appearance,'') FROM users WHERE id=?", {target});
        if (u.empty()) throw ApiError("TARGET_NOT_FOUND", "user not found");
        auto& s = u.first();
        json::object o{{"userId", target}, {"nickname", s.str(0)}, {"level", s.i64(1)}, {"modelId", ju::nullable(s.str(2))}};
        json::object app = defApp;
        boost::system::error_code ec;
        auto v = json::parse(s.str(3), ec);
        if (!ec && v.is_object()) for (auto& [k, val] : v.as_object()) app[k] = val;
        o["appearance"] = app;
        json::array ach;
        for (auto& a : cn.query("SELECT code FROM achievements WHERE user_id=?", {target}).rows) ach.push_back(json::value(a.str(0)));
        o["achievements"] = ach;
        json::object ranks;
        for (auto& r : cn.query("SELECT sport, rating, wins, losses, matches FROM ranks WHERE user_id=?", {target}).rows)
            ranks[r.str(0)] = json::object{{"rating", std::llround(r.dbl(1))}, {"wins", r.i64(2)}, {"losses", r.i64(3)}, {"matches", r.i64(4)}};
        o["ranks"] = ranks;
        return json::object{{"profile", o}};
    });
    return {};
}

json::object GameServer::stateJson(Player* p) {
    json::object st;
    st["cityId"] = p->city ? json::value(p->city->cfg.id) : json::value(nullptr);
    st["playerId"] = p->city ? json::value(p->playerId) : json::value(nullptr);
    if (p->city) st["pos"] = json::object{{"x", p->x}, {"y", p->y}, {"z", p->z}, {"yaw", p->yaw}};
    else st["pos"] = nullptr;
    st["facilityId"] = p->facility ? json::value(p->facility->cfg.id) : json::value(nullptr);
    st["vehicleId"] = p->vehicle ? json::value(p->vehicle->id) : json::value(nullptr);
    json::array rooms;
    for (auto& r : p->rooms) rooms.push_back(json::value(r));
    if (p->partyId) rooms.push_back(json::value("party:" + std::to_string(p->partyId)));
    if (p->matchId) rooms.push_back(json::value("match:" + std::to_string(p->matchId)));
    st["roomIds"] = rooms;
    st["partyId"] = p->partyId ? json::value(p->partyId) : json::value(nullptr);
    if (p->partyId && parties_.contains(p->partyId)) st["party"] = partyJson(parties_[p->partyId].get());
    if (p->queueFac) {
        std::string mode;
        for (auto& e : p->queueFac->queue)
            if (std::find(e.members.begin(), e.members.end(), p->userId) != e.members.end()) mode = e.mode;
        st["queue"] = json::object{{"facilityId", p->queueFac->cfg.id}, {"mode", mode}};
    } else st["queue"] = nullptr;
    st["matchId"] = p->matchId ? json::value(p->matchId) : json::value(nullptr);
    if (p->matchId && matches_.contains(p->matchId)) st["match"] = matchJson(matches_[p->matchId].get());
    st["players"] = p->city ? spawnsFor(p) : json::array();
    if (p->city) {
        json::array vs;
        for (auto& v : p->city->vehicles) vs.push_back(v->toJson());
        st["vehicles"] = vs;
    }
    json::array orders;
    for (auto& [id, o] : orders_) if (o.userId == p->userId && o.status == "preparing") orders.push_back(o.toJson());
    st["pendingOrders"] = orders;
    json::array res;
    for (auto& [rid, r] : roomById_) if (r->owner == p->userId || r->members.contains(p->userId)) res.push_back(reservationJson(r));
    st["reservations"] = res;
    return st;
}

} // namespace vc::game
