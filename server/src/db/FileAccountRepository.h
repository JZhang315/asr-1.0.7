// FileAccountRepository.h - storage backend for development and offline use:
// wraps AccountStore (a TSV file). Operations run inline on the caller's thread
// (the lobby strand) and callbacks are posted back, so the Lobby sees exactly
// the same asynchronous contract as with MySQL.
#pragma once

#include "db/AccountRepository.h"
#include "game/AccountStore.h"

#include <atomic>
#include <string>

namespace arena::db {

class FileAccountRepository final : public AccountRepository {
public:
    explicit FileAccountRepository(std::string dataDir);

    bool start(std::string* err) override;
    void stop() override;

    void findByName(const std::string& username, Executor& replyTo, FindCallback cb) override;
    void create(const AccountRecord& rec, Executor& replyTo, FindCallback cb) override;
    void findById(uint64_t accountId, Executor& replyTo, FindCallback cb) override;
    void list(const AccountQuery& query, Executor& replyTo, ListCallback cb) override;
    void updatePassword(uint64_t accountId, const std::string& salt, const std::string& passHash, Executor& replyTo, DoneCallback cb) override;
    void touchLogin(uint64_t accountId, int64_t whenMs) override;
    void applyBattleResult(const std::vector<BattleStatsDelta>& deltas) override;
    void recordBattle(const BattleRecord& battle) override;

    std::string describe() const override { return "file:" + store_.path(); }
    size_t accountCount() const override { return store_.count(); }
    size_t pendingJobs() const override { return 0; }
    uint64_t errorCount() const override { return errors_.load(); }

    // Called by the lobby timer on the lobby strand.
    void saveIfDirty();

private:
    static AccountRecord toRecord(const game::Account& a);
    std::string dataDir_;
    game::AccountStore store_;
    std::atomic<uint64_t> errors_{0};
};

} // namespace arena::db
