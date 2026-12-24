// LoginManager.h - accounts, sessions and tokens: the "client status" owner.
// Runs on the lobby strand. Talks to the storage layer asynchronously and to
// the other managers through the Lobby facade.
#pragma once

#include "db/AccountRepository.h"
#include "game/Player.h"
#include "game/SessionRegistry.h"
#include "proto/Messages.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace arena { class Session; }

namespace arena::game {

class Lobby;

class LoginManager {
public:
    explicit LoginManager(Lobby& lobby);

    // ---- requests from sessions (lobby strand)
    void login(const std::shared_ptr<Session>& s, const proto::LoginReq& req);
    void reconnect(const std::shared_ptr<Session>& s, const proto::ReconnectReq& req);
    void logout(const std::shared_ptr<Session>& s);
    void sessionClosed(const std::shared_ptr<Session>& s);

    // ---- queries / state changes used by the other managers
    std::shared_ptr<Player> playerOf(const Session& s);   // null if not the bound session
    std::shared_ptr<Player> find(uint64_t accountId);
    void setState(Player& p, proto::PlayerState st);
    void removePlayer(Player& p);                              // -> Offline, forgets token
    void markDisconnectedInBattle(Player& p, bool on);
    void sweepGrace(int64_t nowMs);
    // Ends the player's session for good: leaves the room, forgets the token (no reconnect).
    void expel(uint64_t accountId, proto::KickReason reason, const std::string& message);
    // directOnly: leave sessions held by gateways alone (lobby restart in a cluster).
    void kickAll(proto::KickReason reason, const std::string& message, bool directOnly = false);
    // Mirrors the player's location/state into the session registry.
    void syncRegistry(Player& p);
    // Recreates a disconnected player from a registry row (lobby restart), including its seat
    // in a room on a battle node when the row has one. False if ignored.
    bool restore(const struct SessionLocation& row);

    const std::unordered_map<uint64_t, std::shared_ptr<Player>>& players() const { return players_; }
    size_t loginsInFlight() const { return inFlight_.size(); }

private:
    void failLogin(const std::shared_ptr<Session>& s, proto::Result r, const std::string& user);
    void verifyAndFinish(const std::shared_ptr<Session>& s, const proto::LoginReq& req, db::AccountRecord acc);
    void registerAndFinish(const std::shared_ptr<Session>& s, const proto::LoginReq& req);
    void finishLogin(const std::shared_ptr<Session>& s, const db::AccountRecord& acc);
    void bindSession(Player& p, const std::shared_ptr<Session>& s);
    void kickOtherSession(Player& p, const std::shared_ptr<Session>& s, const char* why);

    Lobby& lobby_;
    std::unordered_map<uint64_t, std::shared_ptr<Player>> players_;
    // Connections with a login/reconnect in progress, keyed by owner node + connection id
    // (connection ids are only unique within one gateway process).
    std::unordered_set<std::string> inFlight_;
    static std::string flightKey(const Session& s);
};

} // namespace arena::game
