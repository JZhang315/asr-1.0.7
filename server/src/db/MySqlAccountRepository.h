// MySqlAccountRepository.h - storage backend on MySQL (libmysqlclient / MySQL
// Connector C / MariaDB Connector C). Owns a small pool of DB threads, one
// connection each; jobs are queued and results are posted back to the lobby
// strand. Compiled to a stub that fails start() when ARENA_HAS_MYSQL=0.
#pragma once

#include "db/AccountRepository.h"

#include <memory>
#include <string>

namespace arena::db {

struct MySqlConfig {
    std::string host = "127.0.0.1";
    int port = 3306;
    std::string user = "arena";
    std::string password = "arena";
    std::string database = "arena";
    int poolSize = 4;
    int connectTimeoutSec = 5;
    bool autoSchema = true;
};

class MySqlAccountRepository final : public AccountRepository {
public:
    explicit MySqlAccountRepository(MySqlConfig cfg);
    ~MySqlAccountRepository() override;

    static bool available();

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
    void upsertSession(const SessionRow& row) override;
    void removeSession(uint64_t accountId) override;
    void loadSessions(const std::string& lobbyNode, int64_t sinceMs, Executor& replyTo, SessionsCallback cb) override;

    std::string describe() const override;
    size_t accountCount() const override;
    size_t pendingJobs() const override;
    uint64_t errorCount() const override;

    // DDL used by auto-schema; also in tools/schema.sql.
    static const char* const* schemaStatements();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace arena::db
