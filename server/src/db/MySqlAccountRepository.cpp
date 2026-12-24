#include "db/MySqlAccountRepository.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <sstream>
#include <thread>

#include "db/MySqlConn.h"

namespace arena::db {

namespace {
const char* kSchema[] = {
    "CREATE TABLE IF NOT EXISTS accounts ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  username VARCHAR(24) NOT NULL,"
    "  salt CHAR(16) NOT NULL,"
    "  pass_hash CHAR(64) NOT NULL,"
    "  wins INT UNSIGNED NOT NULL DEFAULT 0,"
    "  losses INT UNSIGNED NOT NULL DEFAULT 0,"
    "  kills INT UNSIGNED NOT NULL DEFAULT 0,"
    "  deaths INT UNSIGNED NOT NULL DEFAULT 0,"
    "  battles INT UNSIGNED NOT NULL DEFAULT 0,"
    "  created_ms BIGINT NOT NULL,"
    "  last_login_ms BIGINT NOT NULL DEFAULT 0,"
    "  UNIQUE KEY uq_username (username)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS battles ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  room_id INT UNSIGNED NOT NULL,"
    "  room_size TINYINT UNSIGNED NOT NULL,"
    "  winner_team TINYINT UNSIGNED NOT NULL,"
    "  reason TINYINT UNSIGNED NOT NULL,"
    "  duration_sec INT UNSIGNED NOT NULL,"
    "  started_ms BIGINT NOT NULL,"
    "  ended_ms BIGINT NOT NULL,"
    "  KEY ix_ended (ended_ms)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS battle_players ("
    "  battle_id BIGINT UNSIGNED NOT NULL,"
    "  account_id BIGINT UNSIGNED NOT NULL,"
    "  slot TINYINT UNSIGNED NOT NULL,"
    "  team TINYINT UNSIGNED NOT NULL,"
    "  kills SMALLINT UNSIGNED NOT NULL DEFAULT 0,"
    "  deaths SMALLINT UNSIGNED NOT NULL DEFAULT 0,"
    "  level SMALLINT UNSIGNED NOT NULL DEFAULT 1,"
    "  won TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  is_bot TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  PRIMARY KEY (battle_id, slot),"
    "  KEY ix_account (account_id)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS sessions ("
    "  account_id BIGINT UNSIGNED NOT NULL PRIMARY KEY,"
    "  username VARCHAR(24) NOT NULL,"
    "  lobby_node VARCHAR(64) NOT NULL,"
    "  owner_node VARCHAR(64) NOT NULL DEFAULT '',"
    "  conn_id BIGINT UNSIGNED NOT NULL DEFAULT 0,"
    "  token CHAR(32) NOT NULL,"
    "  state TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  room_id INT UNSIGNED NOT NULL DEFAULT 0,"
    "  battle_node VARCHAR(64) NOT NULL DEFAULT '',"
    "  connected TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  updated_ms BIGINT NOT NULL,"
    "  KEY ix_lobby (lobby_node, updated_ms)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    nullptr};
} // namespace

const char* const* MySqlAccountRepository::schemaStatements() { return kSchema; }

#if ARENA_HAS_MYSQL
// =====================================================================
// real implementation
// =====================================================================

namespace {

bool rowToRecord(MYSQL_ROW row, AccountRecord& r) {
    if (!row) return false;
    r.id = toU64(row[0]);
    r.username = row[1] ? row[1] : "";
    r.salt = row[2] ? row[2] : "";
    r.passHash = row[3] ? row[3] : "";
    r.wins = (uint32_t)toU64(row[4]);
    r.losses = (uint32_t)toU64(row[5]);
    r.kills = (uint32_t)toU64(row[6]);
    r.deaths = (uint32_t)toU64(row[7]);
    r.battles = (uint32_t)toU64(row[8]);
    r.createdMs = toI64(row[9]);
    r.lastLoginMs = toI64(row[10]);
    return true;
}

const char* kSelectCols = "id, username, salt, pass_hash, wins, losses, kills, deaths, battles, created_ms, last_login_ms";

} // namespace

class MySqlAccountRepository::Impl {
public:
    using Conn = MySqlConn;
    using Job = std::function<void(Conn&)>;

    explicit Impl(MySqlConfig cfg) : cfg_(std::move(cfg)) {}

    bool start(std::string* err) {
        static std::once_flag once;
        std::call_once(once, [] { mysql_library_init(0, nullptr, nullptr); });

        // Validate the configuration synchronously so a bad password fails fast at startup.
        Conn probe(cfg_);
        if (!probe.connect(err)) return false;
        if (cfg_.autoSchema) {
            for (const char* const* st = kSchema; *st; ++st) {
                if (!probe.query(*st, err, true)) return false;
            }
        }
        if (!probe.query("SELECT COUNT(*) FROM accounts", err, true)) return false;
        if (MYSQL_RES* res = mysql_store_result(probe.raw())) {
            MYSQL_ROW row = mysql_fetch_row(res);
            accountCount_.store((size_t)toU64(row ? row[0] : nullptr));
            mysql_free_result(res);
        }
        probe.close();

        running_ = true;
        for (int i = 0; i < cfg_.poolSize; ++i) threads_.emplace_back([this, i] { threadMain(i); });
        return true;
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!running_) return;
            running_ = false;
            stopping_.store(true);
        }
        cv_.notify_all();
        for (auto& t : threads_) if (t.joinable()) t.join();
        threads_.clear();
    }

    std::atomic<bool> stopping_{false};

    static constexpr size_t kMaxQueue = 20000;

    // Returns false (and drops the job) when the repository is stopped or the
    // queue is saturated, so a dead database cannot grow memory without bound.
    bool post(Job job) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (!running_ || jobs_.size() >= kMaxQueue) {
                if (running_) { errors_.fetch_add(1); Stats::instance().dbErrors.fetch_add(1); }
                return false;
            }
            jobs_.push_back(std::move(job));
            pending_.store(jobs_.size());
        }
        cv_.notify_one();
        return true;
    }

    void fail(const char* what, const std::string& err) {
        errors_.fetch_add(1);
        Stats::instance().dbErrors.fetch_add(1);
        LOG_ERROR() << "mysql " << what << " failed: " << err;
    }

    MySqlConfig cfg_;
    std::vector<std::thread> threads_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    bool running_ = false;
    std::atomic<size_t> pending_{0};
    std::atomic<uint64_t> errors_{0};
    std::atomic<size_t> accountCount_{0};

private:
    void threadMain(int idx) {
        std::string tn = "db-" + std::to_string(idx);
        platform::setThreadName(tn.c_str());
        mysql_thread_init();
        {
            Conn conn(cfg_);
            int64_t nextConnectMs_ = 0;   // this thread's connect back-off
            for (;;) {
                Job job;
                {
                    std::unique_lock<std::mutex> lk(mu_);
                    cv_.wait(lk, [&] { return !running_ || !jobs_.empty(); });
                    if (jobs_.empty()) break;      // stopping and drained
                    job = std::move(jobs_.front());
                    jobs_.pop_front();
                    pending_.store(jobs_.size());
                }
                int64_t now = platform::monotonicMs();
                if (!conn.connected() && now >= nextConnectMs_) {
                    std::string err;
                    if (!conn.connect(&err)) {
                        fail("connect", err);
                        // Back off: while the DB is down every job fails fast (offline mode)
                        // instead of paying a connect timeout each; one retry per second.
                        nextConnectMs_ = now + (stopping_.load() ? 60000 : 1000);
                    }
                }
                conn.setOffline(!conn.connected());
                try {
                    job(conn);
                } catch (const std::exception& e) {
                    fail("job", e.what());
                }
            }
        }
        mysql_thread_end();
    }
};

MySqlAccountRepository::MySqlAccountRepository(MySqlConfig cfg) : impl_(std::make_unique<Impl>(std::move(cfg))) {}
MySqlAccountRepository::~MySqlAccountRepository() { stop(); }
bool MySqlAccountRepository::available() { return true; }
bool MySqlAccountRepository::start(std::string* err) { return impl_->start(err); }
void MySqlAccountRepository::stop() { impl_->stop(); }

std::string MySqlAccountRepository::describe() const {
    return "mysql://" + impl_->cfg_.user + "@" + impl_->cfg_.host + ":" + std::to_string(impl_->cfg_.port) + "/" + impl_->cfg_.database;
}
size_t MySqlAccountRepository::accountCount() const { return impl_->accountCount_.load(); }
size_t MySqlAccountRepository::pendingJobs() const { return impl_->pending_.load(); }
uint64_t MySqlAccountRepository::errorCount() const { return impl_->errors_.load(); }

void MySqlAccountRepository::findByName(const std::string& username, Executor& replyTo, FindCallback cb) {
    Impl* impl = impl_.get();
    bool queued = impl->post([impl, username, &replyTo, cb](MySqlConn& c) {
        std::string err;
        if (!c.usable()) { replyTo.submit([cb] { cb(false, std::nullopt); }); return; }
        std::string sql = std::string("SELECT ") + kSelectCols + " FROM accounts WHERE username='" + c.escape(username) + "'";
        bool ok = c.query(sql, &err, true);
        std::optional<AccountRecord> rec;
        if (ok) {
            if (MYSQL_RES* res = mysql_store_result(c.raw())) {
                AccountRecord r;
                if (rowToRecord(mysql_fetch_row(res), r)) rec = std::move(r);
                mysql_free_result(res);
            }
        } else {
            impl->fail("findByName", err);
        }
        replyTo.submit([cb, ok, rec = std::move(rec)] { cb(ok, rec); });
    });
    if (!queued) replyTo.submit([cb] { cb(false, std::nullopt); });
}

void MySqlAccountRepository::create(const AccountRecord& in, Executor& replyTo, FindCallback cb) {
    Impl* impl = impl_.get();
    bool queued = impl->post([impl, in, &replyTo, cb](MySqlConn& c) {
        std::string err;
        if (!c.usable()) { replyTo.submit([cb] { cb(false, std::nullopt); }); return; }
        std::ostringstream sql;
        sql << "INSERT INTO accounts (username, salt, pass_hash, created_ms, last_login_ms) VALUES ('"
            << c.escape(in.username) << "','" << c.escape(in.salt) << "','" << c.escape(in.passHash) << "',"
            << in.createdMs << "," << in.lastLoginMs << ")";
        bool ok = c.query(sql.str(), &err, false);   // INSERT: never retried (unique key would reject a duplicate anyway)
        std::optional<AccountRecord> rec;
        if (ok) {
            AccountRecord r = in;
            r.id = mysql_insert_id(c.raw());
            rec = std::move(r);
            impl->accountCount_.fetch_add(1);
        } else if (c.lastErrno() == 1062) {   // ER_DUP_ENTRY: somebody registered the name first
            ok = true;
        } else {
            impl->fail("create", err);
        }
        replyTo.submit([cb, ok, rec = std::move(rec)] { cb(ok, rec); });
    });
    if (!queued) replyTo.submit([cb] { cb(false, std::nullopt); });
}

void MySqlAccountRepository::findById(uint64_t accountId, Executor& replyTo, FindCallback cb) {
    Impl* impl = impl_.get();
    bool queued = impl->post([impl, accountId, &replyTo, cb](MySqlConn& c) {
        std::string err;
        std::optional<AccountRecord> rec;
        bool ok = c.usable() && c.query(std::string("SELECT ") + kSelectCols + " FROM accounts WHERE id=" + std::to_string(accountId), &err, true);
        if (ok) {
            if (MYSQL_RES* res = mysql_store_result(c.raw())) {
                AccountRecord r;
                if (rowToRecord(mysql_fetch_row(res), r)) rec = std::move(r);
                mysql_free_result(res);
            }
        } else if (c.usable()) {
            impl->fail("findById", err);
        }
        replyTo.submit([cb, ok, rec = std::move(rec)] { cb(ok, rec); });
    });
    if (!queued) replyTo.submit([cb] { cb(false, std::nullopt); });
}

void MySqlAccountRepository::list(const AccountQuery& query, Executor& replyTo, ListCallback cb) {
    Impl* impl = impl_.get();
    bool queued = impl->post([impl, query, &replyTo, cb](MySqlConn& c) {
        std::vector<AccountRecord> rows;
        int64_t total = 0;
        bool ok = c.usable();
        if (ok) {
            std::string where = " FROM accounts WHERE 1=1", err;
            if (!query.nameContains.empty()) {
                std::string like;                       // the search text is literal: escape LIKE wildcards
                for (char ch : query.nameContains) { if (ch == '%' || ch == '_' || ch == '|') like += '|'; like += ch; }
                where += " AND username LIKE '%" + c.escape(like) + "%' ESCAPE '|'";
            }
            if (query.onlyIds) {
                where += " AND id IN (0";
                for (uint64_t id : *query.onlyIds) where += "," + std::to_string(id);
                where += ")";
            }
            ok = c.query("SELECT COUNT(*)" + where, &err, true);
            if (ok) {
                if (MYSQL_RES* res = mysql_store_result(c.raw())) {
                    MYSQL_ROW row = mysql_fetch_row(res);
                    total = toI64(row ? row[0] : nullptr);
                    mysql_free_result(res);
                }
                ok = c.query(std::string("SELECT ") + kSelectCols + where + " ORDER BY id LIMIT " + std::to_string(query.limit) + " OFFSET " + std::to_string(query.offset), &err, true);
            }
            if (ok) {
                if (MYSQL_RES* res = mysql_store_result(c.raw())) {
                    AccountRecord r;
                    while (rowToRecord(mysql_fetch_row(res), r)) rows.push_back(r);
                    mysql_free_result(res);
                }
            } else {
                impl->fail("list", err);
            }
        }
        replyTo.submit([cb, ok, rows = std::move(rows), total] { cb(ok, rows, total); });
    });
    if (!queued) replyTo.submit([cb] { cb(false, {}, 0); });
}

void MySqlAccountRepository::updatePassword(uint64_t accountId, const std::string& salt, const std::string& passHash, Executor& replyTo, DoneCallback cb) {
    Impl* impl = impl_.get();
    bool queued = impl->post([impl, accountId, salt, passHash, &replyTo, cb](MySqlConn& c) {
        std::string err;
        bool ok = c.usable() && c.query("UPDATE accounts SET salt='" + c.escape(salt) + "', pass_hash='" + c.escape(passHash) + "' WHERE id=" + std::to_string(accountId), &err, true);
        if (!ok && c.usable()) impl->fail("updatePassword", err);
        replyTo.submit([cb, ok] { cb(ok); });
    });
    if (!queued) replyTo.submit([cb] { cb(false); });
}

void MySqlAccountRepository::touchLogin(uint64_t accountId, int64_t whenMs) {
    Impl* impl = impl_.get();
    impl->post([impl, accountId, whenMs](MySqlConn& c) {
        std::string err;
        if (!c.usable()) return;
        if (!c.query("UPDATE accounts SET last_login_ms=" + std::to_string(whenMs) + " WHERE id=" + std::to_string(accountId), &err, true))
            impl->fail("touchLogin", err);
    });
}

void MySqlAccountRepository::applyBattleResult(const std::vector<BattleStatsDelta>& deltas) {
    if (deltas.empty()) return;
    Impl* impl = impl_.get();
    impl->post([impl, deltas](MySqlConn& c) {
        if (!c.usable()) { impl->fail("applyBattleResult", "database unavailable"); return; }
        for (const auto& d : deltas) {
            std::ostringstream sql;
            sql << "UPDATE accounts SET battles=battles+1, wins=wins+" << ((d.counted && d.won) ? 1 : 0)
                << ", losses=losses+" << ((d.counted && !d.won) ? 1 : 0)
                << ", kills=kills+" << d.kills << ", deaths=deaths+" << d.deaths
                << " WHERE id=" << d.accountId;
            std::string err;
            if (!c.query(sql.str(), &err, false)) impl->fail("applyBattleResult", err);   // increments: never retried
        }
    });
}

void MySqlAccountRepository::recordBattle(const BattleRecord& b) {
    Impl* impl = impl_.get();
    impl->post([impl, b](MySqlConn& c) {
        if (!c.usable()) { impl->fail("recordBattle", "database unavailable"); return; }
        std::ostringstream sql;
        sql << "INSERT INTO battles (room_id, room_size, winner_team, reason, duration_sec, started_ms, ended_ms) VALUES ("
            << b.roomId << "," << (int)b.roomSize << "," << (int)b.winnerTeam << "," << (int)b.reason << ","
            << b.durationSec << "," << b.startedMs << "," << b.endedMs << ")";
        std::string err;
        if (!c.query(sql.str(), &err, false)) { impl->fail("recordBattle", err); return; }
        uint64_t battleId = mysql_insert_id(c.raw());
        if (b.players.empty()) return;
        std::ostringstream ins;
        ins << "INSERT INTO battle_players (battle_id, account_id, slot, team, kills, deaths, level, won, is_bot) VALUES ";
        for (size_t i = 0; i < b.players.size(); ++i) {
            const auto& p = b.players[i];
            ins << (i ? "," : "") << "(" << battleId << "," << p.accountId << "," << (int)p.slot << "," << (int)p.team << ","
                << p.kills << "," << p.deaths << "," << p.level << "," << (p.won ? 1 : 0) << "," << (p.isBot ? 1 : 0) << ")";
        }
        if (!c.query(ins.str(), &err, false)) impl->fail("recordBattle players", err);
    });
}

void MySqlAccountRepository::upsertSession(const SessionRow& row) {
    Impl* impl = impl_.get();
    impl->post([impl, row](MySqlConn& c) {
        if (!c.usable()) return;
        std::ostringstream sql;
        sql << "INSERT INTO sessions (account_id, username, lobby_node, owner_node, conn_id, token, state, room_id, battle_node, connected, updated_ms) VALUES ("
            << row.accountId << ",'" << c.escape(row.username) << "','" << c.escape(row.lobbyNode) << "','" << c.escape(row.ownerNode) << "',"
            << row.connId << ",'" << c.escape(row.token) << "'," << (int)row.state << "," << row.roomId << ",'" << c.escape(row.battleNode) << "',"
            << (row.connected ? 1 : 0) << "," << row.updatedMs << ")"
            << " ON DUPLICATE KEY UPDATE username=VALUES(username), lobby_node=VALUES(lobby_node), owner_node=VALUES(owner_node),"
            << " conn_id=VALUES(conn_id), token=VALUES(token), state=VALUES(state), room_id=VALUES(room_id), battle_node=VALUES(battle_node),"
            << " connected=VALUES(connected), updated_ms=VALUES(updated_ms)";
        std::string err;
        if (!c.query(sql.str(), &err, true)) impl->fail("upsertSession", err);   // idempotent upsert: retry is safe
    });
}

void MySqlAccountRepository::removeSession(uint64_t accountId) {
    Impl* impl = impl_.get();
    impl->post([impl, accountId](MySqlConn& c) {
        if (!c.usable()) return;
        std::string err;
        if (!c.query("DELETE FROM sessions WHERE account_id=" + std::to_string(accountId), &err, true)) impl->fail("removeSession", err);
    });
}

void MySqlAccountRepository::loadSessions(const std::string& lobbyNode, int64_t sinceMs, Executor& replyTo, SessionsCallback cb) {
    Impl* impl = impl_.get();
    bool queued = impl->post([impl, lobbyNode, sinceMs, &replyTo, cb](MySqlConn& c) {
        std::vector<SessionRow> rows;
        if (!c.usable()) { replyTo.submit([cb] { cb(false, {}); }); return; }
        std::string err;
        std::string sql = "SELECT account_id, username, lobby_node, owner_node, conn_id, token, state, room_id, battle_node, connected, updated_ms "
                          "FROM sessions WHERE lobby_node='" + c.escape(lobbyNode) + "' AND updated_ms >= " + std::to_string(sinceMs);
        bool ok = c.query(sql, &err, true);
        if (ok) {
            if (MYSQL_RES* res = mysql_store_result(c.raw())) {
                while (MYSQL_ROW row = mysql_fetch_row(res)) {
                    SessionRow sr;
                    sr.accountId = toU64(row[0]); sr.username = row[1] ? row[1] : ""; sr.lobbyNode = row[2] ? row[2] : "";
                    sr.ownerNode = row[3] ? row[3] : ""; sr.connId = toU64(row[4]); sr.token = row[5] ? row[5] : "";
                    sr.state = (uint8_t)toU64(row[6]); sr.roomId = (uint32_t)toU64(row[7]); sr.battleNode = row[8] ? row[8] : "";
                    sr.connected = toU64(row[9]) != 0; sr.updatedMs = toI64(row[10]);
                    rows.push_back(std::move(sr));
                }
                mysql_free_result(res);
            }
        } else {
            impl->fail("loadSessions", err);
        }
        replyTo.submit([cb, ok, rows = std::move(rows)] { cb(ok, rows); });
    });
    if (!queued) replyTo.submit([cb] { cb(false, {}); });
}

#else
// =====================================================================
// stub (built without a MySQL client library)
// =====================================================================
class MySqlAccountRepository::Impl { public: MySqlConfig cfg_; };
MySqlAccountRepository::MySqlAccountRepository(MySqlConfig cfg) : impl_(std::make_unique<Impl>()) { impl_->cfg_ = std::move(cfg); }
MySqlAccountRepository::~MySqlAccountRepository() = default;
bool MySqlAccountRepository::available() { return false; }
bool MySqlAccountRepository::start(std::string* err) {
    if (err) *err = "db_type=mysql but the server was built without a MySQL client library (ARENA_HAS_MYSQL=0)";
    return false;
}
void MySqlAccountRepository::stop() {}
void MySqlAccountRepository::findByName(const std::string&, Executor& replyTo, FindCallback cb) { replyTo.submit([cb] { cb(false, std::nullopt); }); }
void MySqlAccountRepository::create(const AccountRecord&, Executor& replyTo, FindCallback cb) { replyTo.submit([cb] { cb(false, std::nullopt); }); }
void MySqlAccountRepository::findById(uint64_t, Executor& replyTo, FindCallback cb) { replyTo.submit([cb] { cb(false, std::nullopt); }); }
void MySqlAccountRepository::list(const AccountQuery&, Executor& replyTo, ListCallback cb) { replyTo.submit([cb] { cb(false, {}, 0); }); }
void MySqlAccountRepository::updatePassword(uint64_t, const std::string&, const std::string&, Executor& replyTo, DoneCallback cb) { replyTo.submit([cb] { cb(false); }); }
void MySqlAccountRepository::touchLogin(uint64_t, int64_t) {}
void MySqlAccountRepository::applyBattleResult(const std::vector<BattleStatsDelta>&) {}
void MySqlAccountRepository::recordBattle(const BattleRecord&) {}
void MySqlAccountRepository::upsertSession(const SessionRow&) {}
void MySqlAccountRepository::removeSession(uint64_t) {}
void MySqlAccountRepository::loadSessions(const std::string&, int64_t, Executor& replyTo, SessionsCallback cb) { replyTo.submit([cb] { cb(false, {}); }); }
std::string MySqlAccountRepository::describe() const { return "mysql (not compiled in)"; }
size_t MySqlAccountRepository::accountCount() const { return 0; }
size_t MySqlAccountRepository::pendingJobs() const { return 0; }
uint64_t MySqlAccountRepository::errorCount() const { return 0; }
#endif

} // namespace arena::db
