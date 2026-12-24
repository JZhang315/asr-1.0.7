// AccountRepository.h - the data storage layer seen from the game. Every call
// is asynchronous: the work happens on the storage layer's own threads (or
// inline for the file backend) and the result is delivered by submitting the
// callback to `replyTo`, which is always the lobby strand. The lobby therefore
// never blocks on a database round trip.
#pragma once

#include "core/Executor.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace arena::db {

struct AccountRecord {
    uint64_t id = 0;
    std::string username;
    std::string salt;
    std::string passHash;
    uint32_t wins = 0, losses = 0, kills = 0, deaths = 0, battles = 0;
    int64_t createdMs = 0;
    int64_t lastLoginMs = 0;
};

struct BattleRecord {
    uint32_t roomId = 0;
    uint8_t roomSize = 0;
    uint8_t winnerTeam = 255;
    uint8_t reason = 0;
    uint32_t durationSec = 0;
    int64_t startedMs = 0;
    int64_t endedMs = 0;
    struct Participant {
        uint64_t accountId = 0;
        uint8_t slot = 0, team = 0;
        uint16_t kills = 0, deaths = 0, level = 1;
        bool won = false;
        bool isBot = false;
    };
    std::vector<Participant> players;
};

struct BattleStatsDelta {
    uint64_t accountId = 0;
    bool counted = true;     // false for a draw: battles+1 but no win/loss
    bool won = false;
    uint16_t kills = 0, deaths = 0;
};

// One row of the distributed session registry (see game/SessionRegistry.h).
struct SessionRow {
    uint64_t accountId = 0;
    std::string username;
    std::string lobbyNode;      // lobby that owns the session
    std::string ownerNode;      // node holding the socket (gateway id), empty = lobby itself
    uint64_t connId = 0;
    std::string token;
    uint8_t state = 0;          // proto::PlayerState
    uint32_t roomId = 0;
    std::string battleNode;
    bool connected = false;
    int64_t updatedMs = 0;
};

// Selection for the account administration page.
struct AccountQuery {
    std::string nameContains;                      // case-insensitive; empty = all
    std::optional<std::vector<uint64_t>> onlyIds;  // restrict to these accounts
    int64_t offset = 0, limit = 20;
};

class AccountRepository {
public:
    // ok == false means a storage error (not "not found").
    using FindCallback = std::function<void(bool ok, std::optional<AccountRecord> rec)>;

    virtual ~AccountRepository() = default;

    virtual bool start(std::string* err) = 0;
    virtual void stop() = 0;

    virtual void findByName(const std::string& username, Executor& replyTo, FindCallback cb) = 0;
    // rec.id is ignored; the created record (with id) is returned. A duplicate
    // username yields ok=true, rec=nullopt.
    virtual void create(const AccountRecord& rec, Executor& replyTo, FindCallback cb) = 0;

    // ---- account administration (portal)
    using ListCallback = std::function<void(bool ok, std::vector<AccountRecord> rows, int64_t total)>;
    using DoneCallback = std::function<void(bool ok)>;
    virtual void findById(uint64_t accountId, Executor& replyTo, FindCallback cb) = 0;
    virtual void list(const AccountQuery& query, Executor& replyTo, ListCallback cb) = 0;   // by id, oldest first
    virtual void updatePassword(uint64_t accountId, const std::string& salt, const std::string& passHash, Executor& replyTo, DoneCallback cb) = 0;

    // Fire-and-forget updates.
    virtual void touchLogin(uint64_t accountId, int64_t whenMs) = 0;
    virtual void applyBattleResult(const std::vector<BattleStatsDelta>& deltas) = 0;
    virtual void recordBattle(const BattleRecord& battle) = 0;

    // ---- session registry persistence (write-behind). Backends without a
    // shared store keep the defaults: sessions then live only in lobby memory.
    using SessionsCallback = std::function<void(bool ok, std::vector<SessionRow> rows)>;
    virtual void upsertSession(const SessionRow& row) { (void)row; }
    virtual void removeSession(uint64_t accountId) { (void)accountId; }
    virtual void loadSessions(const std::string& lobbyNode, int64_t sinceMs, Executor& replyTo, SessionsCallback cb) {
        (void)lobbyNode; (void)sinceMs;
        replyTo.submit([cb] { cb(true, {}); });
    }

    // Dashboard
    virtual std::string describe() const = 0;         // e.g. "file:data/accounts.tsv" or "mysql://host/db"
    virtual size_t accountCount() const = 0;          // may be cached
    virtual size_t pendingJobs() const = 0;
    virtual uint64_t errorCount() const = 0;
};

} // namespace arena::db
