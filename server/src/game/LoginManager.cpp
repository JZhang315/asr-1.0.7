#include "game/LoginManager.h"
#include "game/Lobby.h"
#include "app/Session.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Random.h"
#include "core/Sha256.h"
#include "core/Stats.h"
#include "core/ThreadPool.h"
#include "game/AccountStore.h"

namespace arena::game {

using namespace proto;

namespace {
std::atomic<int64_t>& stateCounter(PlayerState st) {
    auto& S = Stats::instance();
    switch (st) {
        case PlayerState::Lobby:    return S.playersInLobby;
        case PlayerState::Matching: return S.playersMatching;
        case PlayerState::InRoom:   return S.playersInBattle;
        case PlayerState::InBattle: return S.playersInBattle;
        default:                    return S.playersOnline;
    }
}
} // namespace

LoginManager::LoginManager(Lobby& lobby) : lobby_(lobby) {}

std::string LoginManager::flightKey(const Session& s) {
    return s.ownerNode() + "#" + std::to_string(s.connectionId());
}

// ---------------------------------------------------------------- helpers

std::shared_ptr<Player> LoginManager::playerOf(const Session& s) {
    uint64_t aid = s.accountId();
    if (!aid) return nullptr;
    auto it = players_.find(aid);
    if (it == players_.end() || it->second->session.get() != &s) return nullptr;
    return it->second;
}

std::shared_ptr<Player> LoginManager::find(uint64_t accountId) {
    auto it = players_.find(accountId);
    return it == players_.end() ? nullptr : it->second;
}

void LoginManager::setState(Player& p, PlayerState st) {
    if (p.state == st) return;
    auto& S = Stats::instance();
    if (p.state != PlayerState::Offline) stateCounter(p.state).fetch_sub(1);
    if (st != PlayerState::Offline) stateCounter(st).fetch_add(1);
    if (p.state == PlayerState::Offline && st != PlayerState::Offline) S.playersOnline.fetch_add(1);
    if (p.state != PlayerState::Offline && st == PlayerState::Offline) S.playersOnline.fetch_sub(1);
    LOG_DEBUG() << "player " << p.name << " " << toString(p.state) << " -> " << toString(st);
    p.state = st;
}

void LoginManager::markDisconnectedInBattle(Player& p, bool on) {
    if (on == p.countedDcInBattle) return;
    p.countedDcInBattle = on;
    Stats::instance().playersDisconnectedInBattle.fetch_add(on ? 1 : -1);
}

void LoginManager::removePlayer(Player& p) {
    markDisconnectedInBattle(p, false);
    lobby_.matchmaker().remove(p.accountId);
    setState(p, PlayerState::Offline);
    lobby_.registry().remove(p.accountId);
    players_.erase(p.accountId);   // p is dangling after this line
}

void LoginManager::syncRegistry(Player& p) {
    SessionLocation loc;
    loc.accountId = p.accountId;
    loc.name = p.name;
    if (p.session) { loc.ownerNode = p.session->ownerNode(); loc.connId = p.session->connectionId(); }
    loc.token = p.token;
    loc.state = p.state;
    loc.roomId = p.roomId;
    loc.battleNode = p.battleNode;
    loc.connected = p.connected;
    lobby_.registry().upsert(loc);
}

bool LoginManager::restore(const SessionLocation& row) {
    if (row.token.empty() || row.accountId == 0) return false;
    auto p = std::make_shared<Player>();
    p->accountId = row.accountId;
    p->name = row.name;
    p->token = row.token;
    p->tokenIssuedMs = platform::monotonicMs();
    p->connected = false;
    p->disconnectedAtMs = platform::monotonicMs();   // grace restarts now
    p->restoredOwner = row.ownerNode;
    p->restoredConnId = row.connId;
    players_[p->accountId] = p;
    bool seated = row.roomId != 0 && !row.battleNode.empty() && (row.state == PlayerState::InRoom || row.state == PlayerState::InBattle);
    if (seated) {
        // The room lives on a battle node and survived our restart; the coordinator links the
        // seat once (or if) the node reports the room.
        p->roomId = row.roomId;
        p->battleNode = row.battleNode;
        setState(*p, row.state);
        lobby_.coordinator().attachRestored(*p);
    } else {
        setState(*p, PlayerState::Lobby);
    }
    syncRegistry(*p);
    return true;
}

void LoginManager::bindSession(Player& p, const std::shared_ptr<Session>& s) {
    p.session = s;
    p.connected = true;
    markDisconnectedInBattle(p, false);
    s->bind(p.accountId, p.name);
    s->setRoom(p.room);
}

void LoginManager::kickOtherSession(Player& p, const std::shared_ptr<Session>& s, const char* why) {
    if (p.session && p.session != s && !p.session->isClosed()) {
        LOG_INFO() << "duplicate login for '" << p.name << "': kicking connection " << p.session->connectionId() << " (" << why << ")";
        p.session->unbind();
        p.session->kick(KickReason::DuplicateLogin, "logged in from another connection");
    }
    p.session.reset();
}

// ---------------------------------------------------------------- login

void LoginManager::failLogin(const std::shared_ptr<Session>& s, Result r, const std::string& user) {
    LoginRes res;
    res.result = r;
    Stats::instance().loginsFailed.fetch_add(1);
    s->sendMsg(res);
    LOG_INFO() << "login failed user=" << user << " from " << s->peer() << ": " << toString(r);
}

void LoginManager::login(const std::shared_ptr<Session>& s, const LoginReq& req) {
    if (s->isClosed()) return;
    if (lobby_.stopping()) return failLogin(s, Result::InternalError, req.username);
    if (s->accountId() != 0 || inFlight_.count(flightKey(*s))) return failLogin(s, Result::InvalidState, req.username);
    if (!AccountStore::validUsername(req.username) || req.password.empty() || req.password.size() > 128)
        return failLogin(s, Result::InvalidParameter, req.username);
    if (req.clientVersion != 1) return failLogin(s, Result::VersionMismatch, req.username);

    inFlight_.insert(flightKey(*s));
    // Storage round trip happens on the DB threads; we continue on the lobby strand.
    lobby_.repo().findByName(req.username, *lobby_.strand(), [this, s, req](bool ok, std::optional<db::AccountRecord> rec) {
        if (!ok) { inFlight_.erase(flightKey(*s)); return failLogin(s, Result::InternalError, req.username); }
        if (rec) return verifyAndFinish(s, req, std::move(*rec));
        if (!lobby_.settings().autoRegister) { inFlight_.erase(flightKey(*s)); return failLogin(s, Result::AccountNotFound, req.username); }
        registerAndFinish(s, req);
    });
}

void LoginManager::verifyAndFinish(const std::shared_ptr<Session>& s, const LoginReq& req, db::AccountRecord acc) {
    // Password hashing is CPU work (iterated SHA-256): do it on the general
    // pool so a login storm cannot stall the lobby strand.
    auto strand = lobby_.strand();
    std::string password = req.password;
    std::string salt = acc.salt, hash = acc.passHash;
    lobby_.pool().submit([this, s, req, acc = std::move(acc), password, salt, hash, strand] {
        std::string h = hashPassword(password, salt);
        bool match = h.size() == hash.size();
        unsigned char diff = 0;
        for (size_t i = 0; match && i < h.size(); ++i) diff |= (unsigned char)(h[i] ^ hash[i]);
        match = match && diff == 0;
        strand->post([this, s, req, acc, match] {
            inFlight_.erase(flightKey(*s));
            if (!match) return failLogin(s, Result::InvalidCredentials, req.username);
            finishLogin(s, acc);
        });
    });
}

void LoginManager::registerAndFinish(const std::shared_ptr<Session>& s, const LoginReq& req) {
    auto strand = lobby_.strand();
    std::string password = req.password;
    lobby_.pool().submit([this, s, req, password, strand] {
        db::AccountRecord rec;
        rec.username = req.username;
        rec.salt = randomToken().substr(0, 16);
        rec.passHash = hashPassword(password, rec.salt);
        rec.createdMs = platform::wallClockMs();
        strand->post([this, s, req, rec] {
            lobby_.repo().create(rec, *lobby_.strand(), [this, s, req](bool ok, std::optional<db::AccountRecord> created) {
                if (!ok) { inFlight_.erase(flightKey(*s)); return failLogin(s, Result::InternalError, req.username); }
                if (created) {
                    LOG_INFO() << "registered new account '" << created->username << "' id=" << created->id;
                    Stats::instance().accountsTotal.store((int64_t)lobby_.repo().accountCount());
                    inFlight_.erase(flightKey(*s));
                    return finishLogin(s, *created);
                }
                // Somebody created the same name a moment ago: verify against it.
                lobby_.repo().findByName(req.username, *lobby_.strand(), [this, s, req](bool ok2, std::optional<db::AccountRecord> rec2) {
                    if (!ok2 || !rec2) { inFlight_.erase(flightKey(*s)); return failLogin(s, Result::InternalError, req.username); }
                    verifyAndFinish(s, req, std::move(*rec2));
                });
            });
        });
    });
}

void LoginManager::finishLogin(const std::shared_ptr<Session>& s, const db::AccountRecord& acc) {
    if (s->isClosed()) return;                       // dropped while we were hashing
    if (s->accountId() != 0) return;                 // already bound by a concurrent request
    if (auto* ps = lobby_.playerServices(); ps && !ps->loginAllowed(acc.id)) return failLogin(s, Result::AccountBanned, acc.username);
    int64_t now = platform::monotonicMs();

    std::shared_ptr<Player> p;
    auto it = players_.find(acc.id);
    if (it == players_.end()) {
        p = std::make_shared<Player>();
        p->accountId = acc.id;
        p->name = acc.username;
        players_[acc.id] = p;
    } else {
        p = it->second;
    }

    kickOtherSession(*p, s, "login");
    bindSession(*p, s);
    p->token = randomToken();
    p->tokenIssuedMs = now;
    p->loginAtMs = now;
    p->wins = acc.wins;
    p->losses = acc.losses;
    lobby_.repo().touchLogin(p->accountId, platform::wallClockMs());

    if (p->state == PlayerState::Offline) setState(*p, PlayerState::Lobby);
    if (p->state == PlayerState::Matching) {         // defensive: a disconnect always leaves the queue
        lobby_.matchmaker().remove(p->accountId);
        setState(*p, PlayerState::Lobby);
    }

    LoginRes res;
    res.result = Result::Ok;
    res.accountId = p->accountId;
    res.sessionToken = p->token;
    res.state = p->state;
    res.roomId = p->roomId;
    res.wins = p->wins;
    res.losses = p->losses;
    s->sendMsg(res);
    Stats::instance().loginsOk.fetch_add(1);
    LOG_INFO() << "login ok user=" << p->name << " id=" << p->accountId << " state=" << toString(p->state) << " from " << s->peer();

    if (auto* ps = lobby_.playerServices()) ps->onPlayerOnline(p->accountId, p->name, /*freshLogin=*/true, s);

    syncRegistry(*p);
    lobby_.onPlayerBound(*p, s);
    // The socket may have died between the isClosed() check and bind(); if
    // onClosed() ran before bind() it could not notify us, so check again.
    if (s->isClosed()) sessionClosed(s);
}

// ---------------------------------------------------------------- reconnect

void LoginManager::reconnect(const std::shared_ptr<Session>& s, const ReconnectReq& req) {
    if (s->isClosed()) return;
    auto& S = Stats::instance();
    ReconnectRes res;
    auto fail = [&](Result r) {
        res.result = r;
        S.reconnectsFailed.fetch_add(1);
        s->sendMsg(res);
        LOG_INFO() << "reconnect failed account=" << req.accountId << " from " << s->peer() << ": " << toString(r);
    };
    if (lobby_.stopping()) return fail(Result::InternalError);
    if (s->accountId() != 0 || inFlight_.count(flightKey(*s))) return fail(Result::InvalidState);

    auto it = players_.find(req.accountId);
    if (it == players_.end() || it->second->state == PlayerState::Offline) return fail(Result::TokenExpired);
    auto p = it->second;
    if (p->token.empty() || p->token != req.sessionToken) return fail(Result::InvalidToken);
    if (auto* ps = lobby_.playerServices(); ps && !ps->loginAllowed(p->accountId)) return fail(Result::AccountBanned);   // e.g. restored after a lobby restart

    kickOtherSession(*p, s, "reconnect");
    bindSession(*p, s);
    p->reconnects++;

    res.result = Result::Ok;
    res.state = p->state;
    res.roomId = p->roomId;
    s->sendMsg(res);
    S.reconnectsOk.fetch_add(1);
    if (auto* ps = lobby_.playerServices()) ps->onPlayerOnline(p->accountId, p->name, /*freshLogin=*/false, s);
    LOG_INFO() << "reconnect ok user=" << p->name << " state=" << toString(p->state) << " room=" << p->roomId << " from " << s->peer();

    syncRegistry(*p);
    lobby_.onPlayerBound(*p, s);
    if (s->isClosed()) sessionClosed(s);
}

// ---------------------------------------------------------------- logout / close

void LoginManager::logout(const std::shared_ptr<Session>& s) {
    auto p = playerOf(*s);
    if (!p) return;
    LOG_INFO() << "logout user=" << p->name;
    lobby_.onPlayerLogout(*p);
    s->unbind();
    p->session.reset();
    p->connected = false;
    removePlayer(*p);
    s->close("logout");
}

void LoginManager::expel(uint64_t accountId, KickReason reason, const std::string& message) {
    auto p = find(accountId);
    if (!p) return;
    LOG_INFO() << "expelling user=" << p->name << ": " << message;
    lobby_.onPlayerLogout(*p);
    if (auto s = p->session) {
        s->unbind();
        p->session.reset();
        s->kick(reason, message);
    }
    p->connected = false;
    removePlayer(*p);
}

void LoginManager::sessionClosed(const std::shared_ptr<Session>& s) {
    uint64_t aid = s->accountId();
    if (!aid) return;
    auto it = players_.find(aid);
    if (it == players_.end()) return;
    auto p = it->second;
    if (p->session != s) return;   // a newer connection already took over
    p->session.reset();
    p->connected = false;
    p->disconnectedAtMs = platform::monotonicMs();
    lobby_.onPlayerDisconnected(*p);
    syncRegistry(*p);
    LOG_INFO() << "player " << p->name << " disconnected (state=" << toString(p->state)
               << ", grace " << lobby_.settings().reconnectGraceSec << "s)";
}

void LoginManager::sweepGrace(int64_t now) {
    // Restored seats whose battle node never reported the room: the room is gone.
    lobby_.coordinator().releaseStaleRestored(now, (int64_t)lobby_.settings().battleLobbyGraceSec * 1000 + 20000);
    std::vector<uint64_t> expired;
    for (auto& kv : players_) {
        auto& p = *kv.second;
        if (p.connected || p.roomId) continue;   // seats in remote rooms count too
        if (now - p.disconnectedAtMs > (int64_t)lobby_.settings().reconnectGraceSec * 1000) expired.push_back(p.accountId);
    }
    for (uint64_t aid : expired) {
        auto it = players_.find(aid);
        if (it == players_.end()) continue;
        LOG_INFO() << "player " << it->second->name << " reconnect grace expired -> offline";
        removePlayer(*it->second);
    }
}

void LoginManager::kickAll(KickReason reason, const std::string& message, bool directOnly) {
    for (auto& kv : players_) {
        auto& p = *kv.second;
        if (!p.session) continue;
        if (directOnly && !p.session->ownerNode().empty()) continue;   // gateway client: survives the restart
        p.session->kick(reason, message);
    }
}

} // namespace arena::game
