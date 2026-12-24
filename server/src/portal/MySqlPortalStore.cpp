#include "portal/MySqlPortalStore.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"
#include "db/MySqlConn.h"

#include <algorithm>
#include <functional>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace arena::portal {

namespace {
const char* kPortalSchema[] = {
    "CREATE TABLE IF NOT EXISTS portal_profiles ("
    "  account_id BIGINT UNSIGNED NOT NULL PRIMARY KEY,"
    "  username VARCHAR(24) NOT NULL DEFAULT '',"
    "  role TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  status TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  ban_reason VARCHAR(200) NOT NULL DEFAULT '',"
    "  nickname VARCHAR(32) NOT NULL DEFAULT '',"
    "  email VARCHAR(120) NOT NULL DEFAULT '',"
    "  birthday CHAR(10) NOT NULL DEFAULT '',"
    "  coins BIGINT NOT NULL DEFAULT 0,"
    "  logins INT UNSIGNED NOT NULL DEFAULT 0,"
    "  last_login_ms BIGINT NOT NULL DEFAULT 0,"
    "  last_login_day INT NOT NULL DEFAULT -1,"
    "  streak INT UNSIGNED NOT NULL DEFAULT 0,"
    "  best_streak INT UNSIGNED NOT NULL DEFAULT 0,"
    "  KEY ix_role (role), KEY ix_status (status)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_logins ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  account_id BIGINT UNSIGNED NOT NULL,"
    "  at_ms BIGINT NOT NULL,"
    "  day INT NOT NULL,"
    "  source TINYINT UNSIGNED NOT NULL,"
    "  ip VARCHAR(45) NOT NULL DEFAULT '',"
    "  KEY ix_account (account_id, id), KEY ix_day (day, account_id)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_battles ("
    "  account_id BIGINT UNSIGNED NOT NULL,"
    "  room_id INT UNSIGNED NOT NULL,"
    "  started_ms BIGINT NOT NULL,"
    "  at_ms BIGINT NOT NULL,"
    "  day INT NOT NULL,"
    "  won TINYINT UNSIGNED NOT NULL,"
    "  kills SMALLINT UNSIGNED NOT NULL,"
    "  deaths SMALLINT UNSIGNED NOT NULL,"
    "  PRIMARY KEY (account_id, room_id, started_ms), KEY ix_day (day, account_id)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_rewards ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  account_id BIGINT UNSIGNED NOT NULL,"
    "  kind TINYINT UNSIGNED NOT NULL,"
    "  ref VARCHAR(40) NOT NULL,"
    "  amount BIGINT NOT NULL,"
    "  balance BIGINT NOT NULL,"
    "  at_ms BIGINT NOT NULL,"
    "  day INT NOT NULL,"
    "  UNIQUE KEY uq_occasion (account_id, kind, ref), KEY ix_day (day, kind)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_settings ("
    "  name VARCHAR(40) NOT NULL PRIMARY KEY,"
    "  value TEXT NOT NULL"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_files ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  kind TINYINT UNSIGNED NOT NULL,"
    "  name VARCHAR(255) NOT NULL,"
    "  disk_name VARCHAR(80) NOT NULL,"
    "  content_type VARCHAR(100) NOT NULL,"
    "  size BIGINT UNSIGNED NOT NULL,"
    "  sha256 CHAR(64) NOT NULL,"
    "  shared TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  uploaded_by VARCHAR(24) NOT NULL DEFAULT '',"
    "  created_ms BIGINT NOT NULL,"
    "  KEY ix_kind (kind, id)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_ads ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  type TINYINT UNSIGNED NOT NULL,"
    "  title VARCHAR(120) NOT NULL DEFAULT '',"
    "  body VARCHAR(500) NOT NULL DEFAULT '',"
    "  image_id BIGINT UNSIGNED NOT NULL DEFAULT 0,"
    "  sort_order BIGINT NOT NULL DEFAULT 0,"
    "  active TINYINT UNSIGNED NOT NULL DEFAULT 1,"
    "  start_ms BIGINT NOT NULL DEFAULT 0,"
    "  end_ms BIGINT NOT NULL DEFAULT 0,"
    "  created_ms BIGINT NOT NULL,"
    "  updated_ms BIGINT NOT NULL"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_news ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  title VARCHAR(200) NOT NULL,"
    "  body MEDIUMTEXT NOT NULL,"
    "  image_id BIGINT UNSIGNED NOT NULL DEFAULT 0,"
    "  pinned TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  published TINYINT UNSIGNED NOT NULL DEFAULT 1,"
    "  publish_ms BIGINT NOT NULL,"
    "  created_ms BIGINT NOT NULL,"
    "  updated_ms BIGINT NOT NULL,"
    "  KEY ix_order (pinned, publish_ms)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_releases ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  platform VARCHAR(20) NOT NULL,"
    "  version VARCHAR(40) NOT NULL,"
    "  notes TEXT NOT NULL,"
    "  file_id BIGINT UNSIGNED NOT NULL,"
    "  mandatory TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  published TINYINT UNSIGNED NOT NULL DEFAULT 1,"
    "  downloads BIGINT UNSIGNED NOT NULL DEFAULT 0,"
    "  created_ms BIGINT NOT NULL"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    "CREATE TABLE IF NOT EXISTS portal_feedback ("
    "  id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,"
    "  account_id BIGINT UNSIGNED NOT NULL,"
    "  username VARCHAR(24) NOT NULL,"
    "  category VARCHAR(20) NOT NULL,"
    "  title VARCHAR(120) NOT NULL,"
    "  message TEXT NOT NULL,"
    "  status TINYINT UNSIGNED NOT NULL DEFAULT 0,"
    "  reply TEXT NOT NULL,"
    "  replied_by VARCHAR(24) NOT NULL DEFAULT '',"
    "  replied_ms BIGINT NOT NULL DEFAULT 0,"
    "  created_ms BIGINT NOT NULL,"
    "  KEY ix_account (account_id, id), KEY ix_status (status, id)"
    ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4",
    nullptr};
} // namespace

const char* const* MySqlPortalStore::schemaStatements() { return kPortalSchema; }

#if ARENA_HAS_MYSQL

using db::MySqlConn;
using db::toI64;
using db::toU64;

class MySqlPortalStore::Impl {
public:
    explicit Impl(db::MySqlConfig c) : cfg(std::move(c)) {}

    using RowFn = std::function<void(MYSQL_ROW)>;

    // Runs `fn` with a connection; connects on demand. False when the database is unreachable.
    bool with(const char* what, const std::function<bool(MySqlConn&, std::string&)>& fn) {
        // Portal calls run on plain threads; the client library needs per-thread state.
        struct ThreadInit { ThreadInit() { mysql_thread_init(); } ~ThreadInit() { mysql_thread_end(); } };
        thread_local ThreadInit threadInit;
        (void)threadInit;

        std::unique_ptr<MySqlConn> c;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (!idle.empty()) { c = std::move(idle.back()); idle.pop_back(); }
        }
        if (!c) c = std::make_unique<MySqlConn>(cfg);
        std::string err;
        bool ok = (c->connected() || c->connect(&err)) && fn(*c, err);
        if (!ok) {
            Stats::instance().dbErrors.fetch_add(1);
            LOG_ERROR() << "portal mysql " << what << " failed: " << err;
        }
        std::lock_guard<std::mutex> lk(mu);
        if (!stopped && idle.size() < 16) idle.push_back(std::move(c));
        return ok;
    }

    static bool select(MySqlConn& c, const std::string& sql, std::string& err, const RowFn& row) {
        if (!c.query(sql, &err, true)) return false;
        MYSQL_RES* res = mysql_store_result(c.raw());
        if (!res) { err = mysql_error(c.raw()); return false; }
        while (MYSQL_ROW r = mysql_fetch_row(res)) row(r);
        mysql_free_result(res);
        return true;
    }

    bool select(const char* what, const std::string& sql, const RowFn& row) {
        return with(what, [&](MySqlConn& c, std::string& err) { return select(c, sql, err, row); });
    }
    bool exec(const char* what, const std::string& sql, bool idempotent) {
        return with(what, [&](MySqlConn& c, std::string& err) { return c.query(sql, &err, idempotent); });
    }

    db::MySqlConfig cfg;
    std::mutex mu;
    std::vector<std::unique_ptr<MySqlConn>> idle;
    bool stopped = false;
};

namespace {
std::string q(MySqlConn& c, const std::string& s) { return "'" + c.escape(s) + "'"; }
std::string str(const char* s) { return s ? s : ""; }
std::string limits(Page p) { return " LIMIT " + std::to_string(p.limit) + " OFFSET " + std::to_string(p.offset); }

const char* kProfileCols = "account_id, username, role, status, ban_reason, nickname, email, birthday, coins, logins, last_login_ms, last_login_day, streak, best_streak";
Profile profileFrom(MYSQL_ROW r) {
    Profile p;
    p.accountId = toU64(r[0]); p.username = str(r[1]); p.role = toU64(r[2]) == 1 ? Role::Admin : Role::User;
    p.status = toU64(r[3]) == 1 ? AccountStatus::Banned : AccountStatus::Active; p.banReason = str(r[4]); p.nickname = str(r[5]);
    p.email = str(r[6]); p.birthday = str(r[7]); p.coins = toI64(r[8]); p.logins = (uint32_t)toU64(r[9]); p.lastLoginMs = toI64(r[10]);
    p.lastLoginDay = toI64(r[11]); p.streak = (uint32_t)toU64(r[12]); p.bestStreak = (uint32_t)toU64(r[13]);
    return p;
}
const char* kFileCols = "id, kind, name, disk_name, content_type, size, sha256, shared, uploaded_by, created_ms";
StoredFile fileFrom(MYSQL_ROW r) {
    StoredFile f;
    f.id = toU64(r[0]); f.kind = (FileKind)std::min<uint64_t>(toU64(r[1]), 2); f.name = str(r[2]); f.diskName = str(r[3]); f.contentType = str(r[4]);
    f.size = toU64(r[5]); f.sha256 = str(r[6]); f.shared = toU64(r[7]) != 0; f.uploadedBy = str(r[8]); f.createdMs = toI64(r[9]);
    return f;
}
const char* kFeedbackCols = "id, account_id, username, category, title, message, status, reply, replied_by, replied_ms, created_ms";
Feedback feedbackFrom(MYSQL_ROW r) {
    Feedback f;
    f.id = toU64(r[0]); f.accountId = toU64(r[1]); f.username = str(r[2]); f.category = str(r[3]); f.title = str(r[4]); f.message = str(r[5]);
    f.status = (FeedbackStatus)std::min<uint64_t>(toU64(r[6]), 2); f.reply = str(r[7]); f.repliedBy = str(r[8]); f.repliedMs = toI64(r[9]); f.createdMs = toI64(r[10]);
    return f;
}
} // namespace

MySqlPortalStore::MySqlPortalStore(db::MySqlConfig cfg) : impl_(std::make_unique<Impl>(std::move(cfg))) {}
MySqlPortalStore::~MySqlPortalStore() { stop(); }
std::string MySqlPortalStore::describe() const { return "mysql://" + impl_->cfg.host + ":" + std::to_string(impl_->cfg.port) + "/" + impl_->cfg.database + " (portal_*)"; }

bool MySqlPortalStore::start(std::string* err) {
    impl_->stopped = false;
    MySqlConn probe(impl_->cfg);
    if (!probe.connect(err)) return false;
    if (impl_->cfg.autoSchema)
        for (const char* const* st = kPortalSchema; *st; ++st) if (!probe.query(*st, err, true)) return false;
    std::string why;
    if (!Impl::select(probe, "SELECT COUNT(*) FROM portal_profiles", why, [](MYSQL_ROW) {})) {
        if (err) *err = why + " - create the portal tables with tools/schema.sql or set mysql_auto_schema=true";
        return false;
    }
    return true;
}

void MySqlPortalStore::stop() {
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->stopped = true;
    impl_->idle.clear();
}

// ---------------------------------------------------------------- accounts

bool MySqlPortalStore::getProfile(uint64_t id, Profile& out) {
    out = Profile{};
    out.accountId = id;
    return impl_->select("getProfile", std::string("SELECT ") + kProfileCols + " FROM portal_profiles WHERE account_id=" + std::to_string(id),
                         [&](MYSQL_ROW r) { out = profileFrom(r); });
}

bool MySqlPortalStore::getProfiles(const std::vector<uint64_t>& ids, std::vector<Profile>& out) {
    out.clear();
    if (ids.empty()) return true;
    std::string sql = std::string("SELECT ") + kProfileCols + " FROM portal_profiles WHERE account_id IN (";
    for (size_t i = 0; i < ids.size(); ++i) sql += (i ? "," : "") + std::to_string(ids[i]);
    std::unordered_map<uint64_t, Profile> by;
    if (!impl_->select("getProfiles", sql + ")", [&](MYSQL_ROW r) { Profile p = profileFrom(r); by[p.accountId] = p; })) return false;
    for (uint64_t id : ids) { Profile& p = by[id]; p.accountId = id; out.push_back(p); }
    return true;
}

bool MySqlPortalStore::editProfile(uint64_t id, const std::string& username, const ProfileEdit& e) {
    return impl_->with("editProfile", [&](MySqlConn& c, std::string& err) {
        std::string cols = "account_id", vals = std::to_string(id), upd = "account_id=account_id";
        auto add = [&](const char* col, const std::string& v) {
            cols += std::string(",") + col; vals += "," + v; upd += std::string(",") + col + "=VALUES(" + col + ")";
        };
        if (!username.empty()) add("username", q(c, username));
        if (e.nickname) add("nickname", q(c, *e.nickname));
        if (e.email) add("email", q(c, *e.email));
        if (e.birthday) add("birthday", q(c, *e.birthday));
        if (e.banReason) add("ban_reason", q(c, *e.banReason));
        if (e.role) add("role", std::to_string((int)*e.role));
        if (e.status) add("status", std::to_string((int)*e.status));
        return c.query("INSERT INTO portal_profiles (" + cols + ") VALUES (" + vals + ") ON DUPLICATE KEY UPDATE " + upd, &err, true);
    });
}

bool MySqlPortalStore::profileIds(ProfileFilter f, std::vector<uint64_t>& out) {
    out.clear();
    return impl_->select("profileIds", std::string("SELECT account_id FROM portal_profiles WHERE ") + (f == ProfileFilter::Banned ? "status=1" : "role=1") + " ORDER BY account_id",
                         [&](MYSQL_ROW r) { out.push_back(toU64(r[0])); });
}

bool MySqlPortalStore::commit(Commit& commit) {
    constexpr unsigned kDuplicate = 1062, kDeadlock = 1213, kLockTimeout = 1205;
    const std::string id = std::to_string(commit.accountId);
    return impl_->with("commit", [&](MySqlConn& c, std::string& err) {
        for (int attempt = 0;; ++attempt) {
            Commit w = commit;                                 // only copied back when the transaction committed
            auto run = [&](const std::string& sql) { return c.query(sql, &err, false); };   // never re-run half a transaction
            auto body = [&]() -> bool {
                // Takes the row lock that serialises commits of one account.
                if (!run("INSERT INTO portal_profiles (account_id, username) VALUES (" + id + "," + q(c, w.username) + ") ON DUPLICATE KEY UPDATE username=IF(VALUES(username)='', username, VALUES(username))")) return false;
                int64_t coins = 0;
                if (!Impl::select(c, "SELECT coins FROM portal_profiles WHERE account_id=" + id + " FOR UPDATE", err, [&](MYSQL_ROW r) { coins = toI64(r[0]); })) return false;
                std::string set;
                if (w.login) {
                    const LoginRow& l = *w.login;
                    if (!run("INSERT INTO portal_logins (account_id, at_ms, day, source, ip) VALUES (" + id + "," + std::to_string(l.atMs) + "," + std::to_string(l.day) + "," +
                             std::to_string((int)l.source) + "," + q(c, l.ip) + ")")) return false;
                    set += ",logins=logins+1,last_login_ms=" + std::to_string(l.atMs);
                }
                if (w.dailyChanged)
                    set += ",last_login_day=" + std::to_string(w.lastLoginDay) + ",streak=" + std::to_string(w.streak) + ",best_streak=" + std::to_string(w.bestStreak);
                if (w.battle) {
                    const BattleRow& b = *w.battle;
                    if (!run("INSERT INTO portal_battles (account_id, room_id, started_ms, at_ms, day, won, kills, deaths) VALUES (" + id + "," + std::to_string(b.roomId) + "," +
                             std::to_string(b.startedMs) + "," + std::to_string(b.atMs) + "," + std::to_string(b.day) + "," + (b.won ? "1" : "0") + "," + std::to_string(b.kills) + "," +
                             std::to_string(b.deaths) + ")") && c.lastErrno() != kDuplicate) return false;
                    if (!c.connected()) return false;
                }
                for (auto& r : w.rewards) {
                    r.accountId = w.accountId;
                    bool ok = run("INSERT INTO portal_rewards (account_id, kind, ref, amount, balance, at_ms, day) VALUES (" + id + "," + std::to_string((int)r.kind) + "," + q(c, r.ref) + "," +
                                  std::to_string(r.amount) + "," + std::to_string(coins + r.amount) + "," + std::to_string(r.atMs) + "," + std::to_string(r.day) + ")");
                    if (!ok && (!c.connected() || c.lastErrno() != kDuplicate)) return false;
                    r.granted = ok;                            // a duplicate = this occasion was rewarded before
                    if (ok) { r.id = mysql_insert_id(c.raw()); coins += r.amount; }
                    r.balance = coins;
                }
                set += ",coins=" + std::to_string(coins);
                return run("UPDATE portal_profiles SET " + set.substr(1) + " WHERE account_id=" + id);
            };
            if (!c.query("START TRANSACTION", &err, true)) return false;
            if (body() && run("COMMIT")) { commit = std::move(w); return true; }
            if (!c.connected()) return false;                  // the server rolls back when a connection is lost
            unsigned code = c.lastErrno();
            std::string ignored;
            c.query("ROLLBACK", &ignored, false);
            if ((code != kDeadlock && code != kLockTimeout) || attempt >= 4) return false;
        }
    });
}

// ---------------------------------------------------------------- history and statistics

bool MySqlPortalStore::logins(uint64_t id, Page p, std::vector<LoginRow>& out, int64_t& total) {
    out.clear();
    total = 0;
    std::string where = " FROM portal_logins WHERE account_id=" + std::to_string(id);
    return impl_->select("logins", "SELECT COUNT(*)" + where, [&](MYSQL_ROW r) { total = toI64(r[0]); }) &&
           impl_->select("logins", "SELECT at_ms, day, source, ip" + where + " ORDER BY id DESC" + limits(p), [&](MYSQL_ROW r) {
               LoginRow l;
               l.accountId = id; l.atMs = toI64(r[0]); l.day = toI64(r[1]); l.source = toU64(r[2]) == 1 ? LoginSource::Web : LoginSource::Game; l.ip = str(r[3]);
               out.push_back(std::move(l));
           });
}

bool MySqlPortalStore::rewards(uint64_t id, const RewardKind* kind, Page p, std::vector<RewardRow>& out, int64_t& total) {
    out.clear();
    total = 0;
    std::string where = " WHERE 1=1";
    if (id) where += " AND r.account_id=" + std::to_string(id);
    if (kind) where += " AND r.kind=" + std::to_string((int)*kind);
    return impl_->select("rewards", "SELECT COUNT(*) FROM portal_rewards r" + where, [&](MYSQL_ROW r) { total = toI64(r[0]); }) &&
           impl_->select("rewards", "SELECT r.id, r.account_id, p.username, r.kind, r.ref, r.amount, r.balance, r.at_ms, r.day FROM portal_rewards r"
                                    " LEFT JOIN portal_profiles p ON p.account_id=r.account_id" + where + " ORDER BY r.id DESC" + limits(p), [&](MYSQL_ROW r) {
               RewardRow w;
               w.id = toU64(r[0]); w.accountId = toU64(r[1]); w.username = str(r[2]); w.kind = (RewardKind)toU64(r[3]); w.ref = str(r[4]);
               w.amount = toI64(r[5]); w.balance = toI64(r[6]); w.atMs = toI64(r[7]); w.day = toI64(r[8]); w.granted = true;
               out.push_back(std::move(w));
           });
}

bool MySqlPortalStore::rewardSums(uint64_t id, int64_t (&coins)[kRewardKinds]) {
    std::fill(std::begin(coins), std::end(coins), 0);
    return impl_->select("rewardSums", "SELECT kind, SUM(amount) FROM portal_rewards" + (id ? " WHERE account_id=" + std::to_string(id) : std::string()) + " GROUP BY kind", [&](MYSQL_ROW r) {
        uint64_t k = toU64(r[0]);
        if (k >= 1 && k <= (uint64_t)kRewardKinds) coins[k - 1] = toI64(r[1]);
    });
}

bool MySqlPortalStore::daily(int64_t from, int64_t to, std::vector<DailyStats>& out) {
    out.assign((size_t)std::max<int64_t>(0, to - from + 1), {});
    for (size_t i = 0; i < out.size(); ++i) out[i].day = from + (int64_t)i;
    auto at = [&](const char* s) { return &out[(size_t)(toI64(s) - from)]; };
    std::string range = " WHERE day BETWEEN " + std::to_string(from) + " AND " + std::to_string(to);
    return impl_->select("daily logins", "SELECT day, COUNT(*), COUNT(DISTINCT account_id) FROM portal_logins" + range + " GROUP BY day",
                         [&](MYSQL_ROW r) { auto* d = at(r[0]); d->logins = toI64(r[1]); d->players = toI64(r[2]); }) &&
           impl_->select("daily battles", "SELECT day, COUNT(*), SUM(won) FROM portal_battles" + range + " GROUP BY day",
                         [&](MYSQL_ROW r) { auto* d = at(r[0]); d->battles = toI64(r[1]); d->wins = toI64(r[2]); }) &&
           impl_->select("daily rewards", "SELECT day, kind, SUM(amount), COUNT(*) FROM portal_rewards" + range + " GROUP BY day, kind", [&](MYSQL_ROW r) {
               uint64_t k = toU64(r[1]);
               if (k < 1 || k > (uint64_t)kRewardKinds) return;
               auto* d = at(r[0]);
               d->rewardCoins[k - 1] = toI64(r[2]); d->rewardCount[k - 1] = toI64(r[3]);
           });
}

bool MySqlPortalStore::leaders(int64_t from, int64_t to, int limit, std::vector<LeaderRow>& out) {
    out.clear();
    return impl_->select("leaders", "SELECT b.account_id, p.username, p.nickname, b.battles, b.wins, b.kills FROM (SELECT account_id, COUNT(*) AS battles, SUM(won) AS wins, SUM(kills) AS kills"
                                    " FROM portal_battles WHERE day BETWEEN " + std::to_string(from) + " AND " + std::to_string(to) + " GROUP BY account_id HAVING wins > 0"
                                    " ORDER BY wins DESC, battles ASC, account_id ASC LIMIT " + std::to_string(limit) + ") b LEFT JOIN portal_profiles p ON p.account_id=b.account_id"
                                    " ORDER BY b.wins DESC, b.battles ASC, b.account_id ASC", [&](MYSQL_ROW r) {
        LeaderRow l;
        l.accountId = toU64(r[0]); l.username = str(r[1]); l.nickname = str(r[2]); l.battles = toI64(r[3]); l.wins = toI64(r[4]); l.kills = toI64(r[5]);
        out.push_back(std::move(l));
    });
}

bool MySqlPortalStore::totals(PortalTotals& t) {
    t = PortalTotals{};
    return impl_->select("totals", "SELECT SUM(status=1), SUM(role=1), SUM(coins) FROM portal_profiles",
                         [&](MYSQL_ROW r) { t.banned = toI64(r[0]); t.admins = toI64(r[1]); t.coins = toI64(r[2]); }) &&
           impl_->select("totals", "SELECT COUNT(*) FROM portal_feedback WHERE status<>2", [&](MYSQL_ROW r) { t.openFeedback = toI64(r[0]); });
}

// ---------------------------------------------------------------- settings

bool MySqlPortalStore::getSetting(const std::string& name, std::string& json) {
    json.clear();
    return impl_->with("getSetting", [&](MySqlConn& c, std::string& err) {
        return Impl::select(c, "SELECT value FROM portal_settings WHERE name=" + q(c, name), err, [&](MYSQL_ROW r) { json = str(r[0]); });
    });
}
bool MySqlPortalStore::putSetting(const std::string& name, const std::string& json) {
    return impl_->with("putSetting", [&](MySqlConn& c, std::string& err) {
        return c.query("INSERT INTO portal_settings (name, value) VALUES (" + q(c, name) + "," + q(c, json) + ") ON DUPLICATE KEY UPDATE value=VALUES(value)", &err, true);
    });
}

// ---------------------------------------------------------------- content

namespace {
using Columns = std::vector<std::pair<const char*, std::string>>;   // column -> SQL literal

// INSERT (id == 0, sets id) or UPDATE. The insert is not repeated after a lost connection.
bool save(MySqlConn& c, const char* table, uint64_t& id, const Columns& cols, std::string& err) {
    std::string sql;
    if (id) {
        for (const auto& kv : cols) sql += (sql.empty() ? "" : ",") + std::string(kv.first) + "=" + kv.second;
        return c.query("UPDATE " + std::string(table) + " SET " + sql + " WHERE id=" + std::to_string(id), &err, true);
    }
    std::string names;
    for (const auto& kv : cols) { names += (names.empty() ? "" : ",") + std::string(kv.first); sql += (sql.empty() ? "" : ",") + kv.second; }
    if (!c.query("INSERT INTO " + std::string(table) + " (" + names + ") VALUES (" + sql + ")", &err, false)) return false;
    id = mysql_insert_id(c.raw());
    return true;
}
std::string n(int64_t v) { return std::to_string(v); }
std::string n(uint64_t v) { return std::to_string(v); }
std::string n(bool v) { return v ? "1" : "0"; }
std::string removeSql(const char* table, uint64_t id) { return "DELETE FROM " + std::string(table) + " WHERE id=" + std::to_string(id); }
} // namespace

bool MySqlPortalStore::files(const FileKind* kind, std::vector<StoredFile>& out) {
    out.clear();
    return impl_->select("files", std::string("SELECT ") + kFileCols + " FROM portal_files" + (kind ? " WHERE kind=" + std::to_string((int)*kind) : std::string()) + " ORDER BY id DESC",
                         [&](MYSQL_ROW r) { out.push_back(fileFrom(r)); });
}
bool MySqlPortalStore::file(uint64_t id, StoredFile& out) {
    out = StoredFile{};
    return impl_->select("file", std::string("SELECT ") + kFileCols + " FROM portal_files WHERE id=" + std::to_string(id), [&](MYSQL_ROW r) { out = fileFrom(r); });
}
bool MySqlPortalStore::putFile(StoredFile& f) {
    return impl_->with("putFile", [&](MySqlConn& c, std::string& err) {
        return save(c, "portal_files", f.id, {{"kind", std::to_string((int)f.kind)}, {"name", q(c, f.name)}, {"disk_name", q(c, f.diskName)}, {"content_type", q(c, f.contentType)},
                    {"size", n(f.size)}, {"sha256", q(c, f.sha256)}, {"shared", n(f.shared)}, {"uploaded_by", q(c, f.uploadedBy)}, {"created_ms", n(f.createdMs)}}, err);
    });
}
bool MySqlPortalStore::removeFile(uint64_t id) { return impl_->exec("removeFile", removeSql("portal_files", id), true); }

bool MySqlPortalStore::ads(std::vector<Ad>& out) {
    out.clear();
    return impl_->select("ads", "SELECT id, type, title, body, image_id, sort_order, active, start_ms, end_ms, created_ms, updated_ms FROM portal_ads ORDER BY sort_order, id", [&](MYSQL_ROW r) {
        Ad a;
        a.id = toU64(r[0]); a.type = toU64(r[1]) == 1 ? AdType::Text : AdType::Image; a.title = str(r[2]); a.text = str(r[3]); a.imageId = toU64(r[4]); a.sortOrder = toI64(r[5]);
        a.active = toU64(r[6]) != 0; a.startMs = toI64(r[7]); a.endMs = toI64(r[8]); a.createdMs = toI64(r[9]); a.updatedMs = toI64(r[10]);
        out.push_back(std::move(a));
    });
}
bool MySqlPortalStore::putAd(Ad& a) {
    return impl_->with("putAd", [&](MySqlConn& c, std::string& err) {
        return save(c, "portal_ads", a.id, {{"type", std::to_string((int)a.type)}, {"title", q(c, a.title)}, {"body", q(c, a.text)}, {"image_id", n(a.imageId)}, {"sort_order", n(a.sortOrder)},
                    {"active", n(a.active)}, {"start_ms", n(a.startMs)}, {"end_ms", n(a.endMs)}, {"created_ms", n(a.createdMs)}, {"updated_ms", n(a.updatedMs)}}, err);
    });
}
bool MySqlPortalStore::removeAd(uint64_t id) { return impl_->exec("removeAd", removeSql("portal_ads", id), true); }

bool MySqlPortalStore::news(std::vector<News>& out) {
    out.clear();
    return impl_->select("news", "SELECT id, title, body, image_id, pinned, published, publish_ms, created_ms, updated_ms FROM portal_news ORDER BY pinned DESC, publish_ms DESC, id DESC", [&](MYSQL_ROW r) {
        News x;
        x.id = toU64(r[0]); x.title = str(r[1]); x.body = str(r[2]); x.imageId = toU64(r[3]); x.pinned = toU64(r[4]) != 0; x.published = toU64(r[5]) != 0;
        x.publishMs = toI64(r[6]); x.createdMs = toI64(r[7]); x.updatedMs = toI64(r[8]);
        out.push_back(std::move(x));
    });
}
bool MySqlPortalStore::putNews(News& x) {
    return impl_->with("putNews", [&](MySqlConn& c, std::string& err) {
        return save(c, "portal_news", x.id, {{"title", q(c, x.title)}, {"body", q(c, x.body)}, {"image_id", n(x.imageId)}, {"pinned", n(x.pinned)}, {"published", n(x.published)},
                    {"publish_ms", n(x.publishMs)}, {"created_ms", n(x.createdMs)}, {"updated_ms", n(x.updatedMs)}}, err);
    });
}
bool MySqlPortalStore::removeNews(uint64_t id) { return impl_->exec("removeNews", removeSql("portal_news", id), true); }

bool MySqlPortalStore::releases(std::vector<AppRelease>& out) {
    out.clear();
    return impl_->select("releases", "SELECT id, platform, version, notes, file_id, mandatory, published, downloads, created_ms FROM portal_releases ORDER BY id DESC", [&](MYSQL_ROW r) {
        AppRelease x;
        x.id = toU64(r[0]); x.platform = str(r[1]); x.version = str(r[2]); x.notes = str(r[3]); x.fileId = toU64(r[4]); x.mandatory = toU64(r[5]) != 0; x.published = toU64(r[6]) != 0;
        x.downloads = toU64(r[7]); x.createdMs = toI64(r[8]);
        out.push_back(std::move(x));
    });
}
bool MySqlPortalStore::putRelease(AppRelease& x) {
    return impl_->with("putRelease", [&](MySqlConn& c, std::string& err) {
        return save(c, "portal_releases", x.id, {{"platform", q(c, x.platform)}, {"version", q(c, x.version)}, {"notes", q(c, x.notes)}, {"file_id", n(x.fileId)},
                    {"mandatory", n(x.mandatory)}, {"published", n(x.published)}, {"created_ms", n(x.createdMs)}}, err);
    });
}
bool MySqlPortalStore::removeRelease(uint64_t id) { return impl_->exec("removeRelease", removeSql("portal_releases", id), true); }
bool MySqlPortalStore::countDownload(uint64_t id) { return impl_->exec("countDownload", "UPDATE portal_releases SET downloads=downloads+1 WHERE id=" + std::to_string(id), false); }

// ---------------------------------------------------------------- feedback

bool MySqlPortalStore::feedback(uint64_t accountId, const FeedbackStatus* status, Page p, std::vector<Feedback>& out, int64_t& total) {
    out.clear();
    total = 0;
    std::string from = " FROM portal_feedback WHERE 1=1";
    if (accountId) from += " AND account_id=" + std::to_string(accountId);
    if (status) from += " AND status=" + std::to_string((int)*status);
    return impl_->select("feedback", "SELECT COUNT(*)" + from, [&](MYSQL_ROW r) { total = toI64(r[0]); }) &&
           impl_->select("feedback", std::string("SELECT ") + kFeedbackCols + from + " ORDER BY id DESC" + limits(p), [&](MYSQL_ROW r) { out.push_back(feedbackFrom(r)); });
}
bool MySqlPortalStore::feedbackById(uint64_t id, Feedback& out) {
    out = Feedback{};
    return impl_->select("feedbackById", std::string("SELECT ") + kFeedbackCols + " FROM portal_feedback WHERE id=" + std::to_string(id), [&](MYSQL_ROW r) { out = feedbackFrom(r); });
}
bool MySqlPortalStore::putFeedback(Feedback& f) {
    return impl_->with("putFeedback", [&](MySqlConn& c, std::string& err) {
        return save(c, "portal_feedback", f.id, {{"account_id", n(f.accountId)}, {"username", q(c, f.username)}, {"category", q(c, f.category)}, {"title", q(c, f.title)}, {"message", q(c, f.message)},
                    {"status", std::to_string((int)f.status)}, {"reply", q(c, f.reply)}, {"replied_by", q(c, f.repliedBy)}, {"replied_ms", n(f.repliedMs)}, {"created_ms", n(f.createdMs)}}, err);
    });
}

#else
// Built without a MySQL client library: start() fails, so nothing else is ever called.
class MySqlPortalStore::Impl {};
MySqlPortalStore::MySqlPortalStore(db::MySqlConfig) {}
MySqlPortalStore::~MySqlPortalStore() = default;
bool MySqlPortalStore::start(std::string* err) { if (err) *err = "the server was built without a MySQL client library"; return false; }
void MySqlPortalStore::stop() {}
std::string MySqlPortalStore::describe() const { return "mysql (not compiled in)"; }
bool MySqlPortalStore::getProfile(uint64_t, Profile&) { return false; }
bool MySqlPortalStore::getProfiles(const std::vector<uint64_t>&, std::vector<Profile>&) { return false; }
bool MySqlPortalStore::editProfile(uint64_t, const std::string&, const ProfileEdit&) { return false; }
bool MySqlPortalStore::profileIds(ProfileFilter, std::vector<uint64_t>&) { return false; }
bool MySqlPortalStore::commit(Commit&) { return false; }
bool MySqlPortalStore::logins(uint64_t, Page, std::vector<LoginRow>&, int64_t&) { return false; }
bool MySqlPortalStore::rewards(uint64_t, const RewardKind*, Page, std::vector<RewardRow>&, int64_t&) { return false; }
bool MySqlPortalStore::rewardSums(uint64_t, int64_t (&)[kRewardKinds]) { return false; }
bool MySqlPortalStore::daily(int64_t, int64_t, std::vector<DailyStats>&) { return false; }
bool MySqlPortalStore::leaders(int64_t, int64_t, int, std::vector<LeaderRow>&) { return false; }
bool MySqlPortalStore::totals(PortalTotals&) { return false; }
bool MySqlPortalStore::getSetting(const std::string&, std::string&) { return false; }
bool MySqlPortalStore::putSetting(const std::string&, const std::string&) { return false; }
bool MySqlPortalStore::files(const FileKind*, std::vector<StoredFile>&) { return false; }
bool MySqlPortalStore::file(uint64_t, StoredFile&) { return false; }
bool MySqlPortalStore::putFile(StoredFile&) { return false; }
bool MySqlPortalStore::removeFile(uint64_t) { return false; }
bool MySqlPortalStore::ads(std::vector<Ad>&) { return false; }
bool MySqlPortalStore::putAd(Ad&) { return false; }
bool MySqlPortalStore::removeAd(uint64_t) { return false; }
bool MySqlPortalStore::news(std::vector<News>&) { return false; }
bool MySqlPortalStore::putNews(News&) { return false; }
bool MySqlPortalStore::removeNews(uint64_t) { return false; }
bool MySqlPortalStore::releases(std::vector<AppRelease>&) { return false; }
bool MySqlPortalStore::putRelease(AppRelease&) { return false; }
bool MySqlPortalStore::removeRelease(uint64_t) { return false; }
bool MySqlPortalStore::countDownload(uint64_t) { return false; }
bool MySqlPortalStore::feedback(uint64_t, const FeedbackStatus*, Page, std::vector<Feedback>&, int64_t&) { return false; }
bool MySqlPortalStore::feedbackById(uint64_t, Feedback&) { return false; }
bool MySqlPortalStore::putFeedback(Feedback&) { return false; }
#endif

} // namespace arena::portal
