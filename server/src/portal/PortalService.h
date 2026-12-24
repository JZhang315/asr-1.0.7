// PortalService.h - the rules of the player portal: accounts, web sessions,
// login statistics and rewards. HTTP details live in PortalApi.
//
// Rewards are decided here and only here, in the one process that owns the
// accounts (role all or lobby). An occasion can be rewarded once: every reward
// names its occasion (day, birthday year, battle) and storage keeps
// (account, kind, occasion) unique, so repeating a request never pays twice.
//
// Threading: public methods run on portal worker threads and may block on
// storage. The PlayerServices callbacks come from the lobby strand and only
// queue work.
#pragma once

#include "core/Calendar.h"
#include "core/Config.h"
#include "core/Executor.h"
#include "db/AccountRepository.h"
#include "game/PlayerServices.h"
#include "portal/PortalStore.h"
#include "proto/Messages.h"

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace arena::portal {

// The portal's view of the running game (implemented on the Lobby, faked in tests).
class GameLink {
public:
    virtual ~GameLink() = default;
    virtual void notifyReward(uint64_t accountId, const proto::RewardNoticeMsg& m) = 0;
    virtual void kickAccount(uint64_t accountId, const std::string& reason) = 0;
    // "offline", "lobby", "matching", "in_room" or "in_battle" per id.
    virtual std::vector<std::string> presence(const std::vector<uint64_t>& ids) = 0;
};

struct WebSession {
    uint64_t accountId = 0;
    std::string username;
    bool admin = false;
    bool fromGame = false;           // token handed to a game client, not a browser sign-in
    int64_t expiresMs = 0;
};

// Allows `limit` events per key within a time window.
class RateLimiter {
public:
    RateLimiter(int limit, int64_t windowMs) : limit_(limit), windowMs_(windowMs) {}
    bool allowed(const std::string& key, int64_t nowMs);
    void hit(const std::string& key, int64_t nowMs);
    void clear(const std::string& key);
private:
    void trim(std::deque<int64_t>& q, int64_t nowMs) const;
    int limit_;
    int64_t windowMs_;
    std::mutex mu_;
    std::unordered_map<std::string, std::deque<int64_t>> events_;
};

class PortalService final : public game::PlayerServices {
public:
    using Clock = std::function<int64_t()>;                     // wall clock, milliseconds

    // accountsExec is the executor the account repository must be called on (the lobby strand);
    // jobs runs the portal's own background work.
    PortalService(const ServerSettings& settings, PortalStore& store, db::AccountRepository& accounts, Executor& accountsExec,
                  Executor& jobs, GameLink& game, Clock clock = {});

    // Loads settings and bans and makes sure an administrator exists.
    bool start(std::string* err);

    // ---- game::PlayerServices (lobby strand)
    bool loginAllowed(uint64_t accountId) override;
    void onPlayerOnline(uint64_t accountId, const std::string& name, bool freshLogin, const std::shared_ptr<Session>& s) override;
    void onBattleFinished(uint32_t roomId, int64_t startedMs, std::vector<game::PlayerBattleResult> players) override;

    // ---- accounts. `ok` = false means the storage did not answer.
    std::optional<db::AccountRecord> accountByName(const std::string& username, bool& ok);
    std::optional<db::AccountRecord> accountById(uint64_t id, bool& ok);
    std::vector<db::AccountRecord> listAccounts(const db::AccountQuery& q, int64_t& total, bool& ok);
    std::optional<db::AccountRecord> createAccount(const std::string& username, const std::string& password, bool& ok);   // nullopt + ok = name taken
    bool setPassword(uint64_t accountId, const std::string& password);
    static bool passwordMatches(const db::AccountRecord& rec, const std::string& password);
    // Applies the edit and its consequences: a ban ends the player's sessions, a role change the web sessions.
    bool editAccount(uint64_t accountId, const std::string& username, const ProfileEdit& e);

    // ---- web sessions (in memory: a server restart signs everybody out of the web page)
    std::string openSession(uint64_t accountId, const std::string& username, bool admin, bool fromGame);
    std::optional<WebSession> session(const std::string& token);  // also extends it
    void closeSession(const std::string& token);
    void closeSessionsOf(uint64_t accountId, const std::string& exceptToken = "");

    // ---- rewards
    // Counts today for the streak and pays what is due. `login` is set for a real sign-in, not
    // for a resumed session. Returns the rewards granted now.
    std::vector<RewardRow> checkIn(uint64_t accountId, const std::string& username, std::optional<LoginSource> login, const std::string& ip);
    std::vector<RewardRow> recordBattle(uint32_t roomId, int64_t startedMs, const game::PlayerBattleResult& r);
    RewardSettings rewardSettings();
    bool setRewardSettings(const RewardSettings& s);

    PortalStore& store() { return store_; }
    GameLink& game() { return game_; }
    const ServerSettings& settings() const { return settings_; }
    int64_t now() const { return clock_(); }
    int64_t today() const { return days_.dayOf(clock_()); }

    static constexpr int64_t kSessionMs = 24 * 3600 * 1000;       // since the last request

private:
    void dropSession(const std::string& token);                   // sessionsMu_ held
    bool ensureAdministrator(std::string* err);
    std::mutex& lockOf(uint64_t accountId) { return accountLocks_[accountId % accountLocks_.size()]; }
    void notify(uint64_t accountId, const std::vector<RewardRow>& rewards, uint32_t streak);

    ServerSettings settings_;
    PortalStore& store_;
    db::AccountRepository& accounts_;
    Executor& accountsExec_;
    Executor& jobs_;
    GameLink& game_;
    Clock clock_;
    DayClock days_;

    std::array<std::mutex, 64> accountLocks_;                     // serialise check-ins and battles of one account

    std::mutex settingsMu_;
    RewardSettings rewards_;

    std::mutex bannedMu_;
    std::unordered_set<uint64_t> banned_;

    std::mutex sessionsMu_;
    std::unordered_map<std::string, WebSession> sessions_;
    std::unordered_map<uint64_t, std::deque<std::string>> sessionsByAccount_;
};

// "Daily login reward", ... shown by both clients.
std::string rewardTitle(const RewardRow& r, uint32_t streak);

} // namespace arena::portal
