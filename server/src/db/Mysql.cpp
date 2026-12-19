// MySQL 8.x backend (libmysqlclient). Uses server-side prepared statements for every query
// (parameters are never concatenated into SQL).
#include "db/Db.h"

#ifdef VC_WITH_MYSQL
#include <mysql.h>

#include <cstring>
#include <mutex>
#include <unordered_map>

#include "common/Log.h"

namespace vc::db {
namespace {

bool isConnLost(unsigned e) { return e == 2006 /*CR_SERVER_GONE_ERROR*/ || e == 2013 /*CR_SERVER_LOST*/ || e == 2055 || e == 4031; }

// libmysqlclient must be initialised once before any thread uses it, and every thread must call
// mysql_thread_init() (connections are created and used on their own worker thread).
std::once_flag g_libInit;

class MysqlConnection : public Connection {
public:
    explicit MysqlConnection(const DbConfig& cfg) : cfg_(cfg) {
        std::call_once(g_libInit, [] { mysql_library_init(0, nullptr, nullptr); });
        mysql_thread_init();
        open();
    }
    ~MysqlConnection() override {
        close();
        mysql_thread_end();
    }
    Dialect dialect() const override { return Dialect::Mysql; }

    void begin() override { simple("START TRANSACTION"); }
    void commit() override { simple("COMMIT"); }
    void rollback() override { simple("ROLLBACK"); }

    Result query(const std::string& sql, const Params& p) override {
        if (!m_) open();
        MYSQL_STMT* st = prepare(sql);
        if (mysql_stmt_param_count(st) != p.size()) throw DbError("parameter count mismatch in: " + sql);

        // --- bind parameters
        std::vector<MYSQL_BIND> pb(p.size());
        std::vector<int64_t> ints(p.size());
        std::vector<double> dbls(p.size());
        std::vector<unsigned long> lens(p.size());
        if (!pb.empty()) std::memset(pb.data(), 0, sizeof(MYSQL_BIND) * pb.size());
        for (size_t i = 0; i < p.size(); ++i) {
            auto& b = pb[i];
            std::visit([&](auto&& x) {
                using T = std::decay_t<decltype(x)>;
                if constexpr (std::is_same_v<T, std::nullptr_t>) {
                    b.buffer_type = MYSQL_TYPE_NULL;
                } else if constexpr (std::is_same_v<T, int64_t>) {
                    ints[i] = x;
                    b.buffer_type = MYSQL_TYPE_LONGLONG;
                    b.buffer = &ints[i];
                } else if constexpr (std::is_same_v<T, double>) {
                    dbls[i] = x;
                    b.buffer_type = MYSQL_TYPE_DOUBLE;
                    b.buffer = &dbls[i];
                } else if constexpr (std::is_same_v<T, std::string>) {
                    lens[i] = static_cast<unsigned long>(x.size());
                    b.buffer_type = MYSQL_TYPE_STRING;
                    b.buffer = const_cast<char*>(x.data());
                    b.buffer_length = lens[i];
                    b.length = &lens[i];
                } else {
                    lens[i] = static_cast<unsigned long>(x.data.size());
                    b.buffer_type = MYSQL_TYPE_BLOB;
                    b.buffer = const_cast<char*>(x.data.data());
                    b.buffer_length = lens[i];
                    b.length = &lens[i];
                }
            }, p[i].v);
        }
        if (!pb.empty() && mysql_stmt_bind_param(st, pb.data())) fail(st, sql);
        if (mysql_stmt_execute(st)) fail(st, sql);

        Result r;
        if (mysql_stmt_field_count(st) == 0) {
            r.affected = static_cast<int64_t>(mysql_stmt_affected_rows(st));
            r.lastInsertId = static_cast<int64_t>(mysql_stmt_insert_id(st));
            return r;
        }
        // Result buffers live in the cache entry for the statement's whole life: libmysqlclient keeps pointers to
        // bound buffers, so they must never be freed while the prepared statement exists.
        Entry& e = *entries_.at(st);
        if (!e.resultBound) bindResult(e, sql);
        if (mysql_stmt_store_result(st)) fail(st, sql);
        for (;;) {
            int rc = mysql_stmt_fetch(st);
            if (rc == MYSQL_NO_DATA) break;
            if (rc == 1) { mysql_stmt_free_result(st); fail(st, sql); }
            Row row;
            row.cols.reserve(e.n);
            for (unsigned c = 0; c < e.n; ++c) {
                if (e.rnull[c]) { row.cols.emplace_back(nullptr); continue; }
                if (e.kinds[c] == K_INT) { row.cols.emplace_back(e.ri[c]); continue; }
                if (e.kinds[c] == K_DBL) { row.cols.emplace_back(e.rd[c]); continue; }
                std::string v;
                if (e.rl[c] > e.rs[c].size()) { // truncated -> fetch the full column into a temporary buffer
                    v.resize(e.rl[c]);
                    MYSQL_BIND fb;
                    std::memset(&fb, 0, sizeof fb);
                    unsigned long fl = 0;
                    fb.buffer_type = MYSQL_TYPE_STRING;
                    fb.buffer = v.data();
                    fb.buffer_length = e.rl[c];
                    fb.length = &fl;
                    if (mysql_stmt_fetch_column(st, &fb, c, 0)) { mysql_stmt_free_result(st); fail(st, sql); }
                } else {
                    v.assign(e.rs[c].data(), e.rl[c]);
                }
                if (e.binary[c]) row.cols.emplace_back(Blob{std::move(v)});
                else row.cols.emplace_back(std::move(v));
            }
            r.rows.push_back(std::move(row));
        }
        mysql_stmt_free_result(st);
        return r;
    }

private:
    enum Kind { K_INT, K_DBL, K_STR };
    struct Entry {
        MYSQL_STMT* st = nullptr;
        bool resultBound = false;
        unsigned n = 0;
        std::vector<Kind> kinds;
        std::vector<MYSQL_BIND> rb;
        std::vector<int64_t> ri;
        std::vector<double> rd;
        std::vector<std::string> rs;
        std::vector<unsigned long> rl;
        std::unique_ptr<bool[]> rnull, rerr;
        std::vector<char> binary;
    };

    void bindResult(Entry& e, const std::string& sql) {
        MYSQL_RES* meta = mysql_stmt_result_metadata(e.st);
        if (!meta) fail(e.st, sql);
        unsigned n = mysql_num_fields(meta);
        MYSQL_FIELD* fields = mysql_fetch_fields(meta);
        e.n = n;
        e.kinds.assign(n, K_STR);
        e.rb.assign(n, MYSQL_BIND{});
        if (n) std::memset(e.rb.data(), 0, sizeof(MYSQL_BIND) * n);
        e.ri.assign(n, 0);
        e.rd.assign(n, 0);
        e.rs.assign(n, std::string());
        e.rl.assign(n, 0);
        e.rnull.reset(new bool[n ? n : 1]());
        e.rerr.reset(new bool[n ? n : 1]());
        e.binary.assign(n, 0);
        for (unsigned c = 0; c < n; ++c) {
            auto& b = e.rb[c];
            switch (fields[c].type) {
            case MYSQL_TYPE_TINY: case MYSQL_TYPE_SHORT: case MYSQL_TYPE_INT24: case MYSQL_TYPE_LONG:
            case MYSQL_TYPE_LONGLONG: case MYSQL_TYPE_YEAR:
                e.kinds[c] = K_INT;
                b.buffer_type = MYSQL_TYPE_LONGLONG;
                b.buffer = &e.ri[c];
                break;
            case MYSQL_TYPE_FLOAT: case MYSQL_TYPE_DOUBLE: case MYSQL_TYPE_DECIMAL: case MYSQL_TYPE_NEWDECIMAL:
                e.kinds[c] = K_DBL;
                b.buffer_type = MYSQL_TYPE_DOUBLE;
                b.buffer = &e.rd[c];
                break;
            default:
                e.kinds[c] = K_STR;
                e.rs[c].resize(256);
                b.buffer_type = MYSQL_TYPE_STRING;
                b.buffer = e.rs[c].data();
                b.buffer_length = static_cast<unsigned long>(e.rs[c].size());
                e.binary[c] = (fields[c].flags & BINARY_FLAG) && fields[c].charsetnr == 63;
            }
            b.length = &e.rl[c];
            b.is_null = &e.rnull[c];
            b.error = &e.rerr[c];
        }
        mysql_free_result(meta);
        if (mysql_stmt_bind_result(e.st, e.rb.data())) fail(e.st, sql);
        e.resultBound = true;
    }

    void open() {
        m_ = mysql_init(nullptr);
        if (!m_) throw DbError("mysql_init failed");
        unsigned timeout = 5, rw = 30;
        mysql_options(m_, MYSQL_SET_CHARSET_NAME, "utf8mb4");
        mysql_options(m_, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
        mysql_options(m_, MYSQL_OPT_READ_TIMEOUT, &rw);
        mysql_options(m_, MYSQL_OPT_WRITE_TIMEOUT, &rw);
        unsigned sslMode = cfg_.tls ? (cfg_.tlsCaFile.empty() ? SSL_MODE_REQUIRED : SSL_MODE_VERIFY_IDENTITY) : SSL_MODE_PREFERRED;
        mysql_options(m_, MYSQL_OPT_SSL_MODE, &sslMode);
        if (!cfg_.tlsCaFile.empty()) mysql_options(m_, MYSQL_OPT_SSL_CA, cfg_.tlsCaFile.c_str());
        if (!mysql_real_connect(m_, cfg_.host.c_str(), cfg_.user.c_str(), cfg_.password.c_str(), cfg_.database.c_str(),
                                static_cast<unsigned>(cfg_.port), cfg_.socket.empty() ? nullptr : cfg_.socket.c_str(), CLIENT_FOUND_ROWS)) {
            std::string e = mysql_error(m_);
            mysql_close(m_);
            m_ = nullptr;
            throw DbError("mysql connect to " + cfg_.host + ":" + std::to_string(cfg_.port) + " failed: " + e);
        }
        simple("SET SESSION sql_mode='STRICT_TRANS_TABLES,NO_ZERO_IN_DATE,NO_ZERO_DATE,ERROR_FOR_DIVISION_BY_ZERO,NO_ENGINE_SUBSTITUTION'");
        simple("SET SESSION TRANSACTION ISOLATION LEVEL READ COMMITTED");
    }
    void close() {
        for (auto& [k, s] : cache_) mysql_stmt_close(s);
        cache_.clear();
        entries_.clear();
        if (m_) mysql_close(m_);
        m_ = nullptr;
    }
    MYSQL_STMT* prepare(const std::string& sql) {
        auto it = cache_.find(sql);
        if (it != cache_.end()) return it->second;
        MYSQL_STMT* st = mysql_stmt_init(m_);
        if (!st) throw DbError("mysql_stmt_init failed");
        if (mysql_stmt_prepare(st, sql.c_str(), static_cast<unsigned long>(sql.size()))) {
            std::string e = mysql_stmt_error(st);
            unsigned code = mysql_stmt_errno(st);
            mysql_stmt_close(st);
            if (isConnLost(code)) close();
            throw DbError("mysql prepare: " + e + " in: " + sql);
        }
        cache_[sql] = st;
        auto e = std::make_unique<Entry>();
        e->st = st;
        entries_[st] = std::move(e);
        return st;
    }
    void simple(const char* sql) {
        if (!m_) open();
        if (mysql_query(m_, sql)) {
            unsigned code = mysql_errno(m_);
            std::string e = mysql_error(m_);
            if (isConnLost(code)) close();
            throw DbError(std::string("mysql: ") + e);
        }
    }
    [[noreturn]] void fail(MYSQL_STMT* st, const std::string& sql) {
        unsigned code = mysql_stmt_errno(st);
        std::string e = mysql_stmt_error(st);
        if (isConnLost(code)) close(); // reconnect lazily on the next query
        throw DbError("mysql (" + std::to_string(code) + "): " + e, code == 1062 /*ER_DUP_ENTRY*/);
    }

    DbConfig cfg_;
    MYSQL* m_ = nullptr;
    std::unordered_map<std::string, MYSQL_STMT*> cache_;
    std::unordered_map<MYSQL_STMT*, std::unique_ptr<Entry>> entries_;
};

} // namespace

std::unique_ptr<Connection> connectMysql(const DbConfig& cfg) { return std::make_unique<MysqlConnection>(cfg); }

} // namespace vc::db

#else
namespace vc::db {
std::unique_ptr<Connection> connectMysql(const DbConfig&) {
    throw DbError("this build has no MySQL support (configure with -DVC_WITH_MYSQL=ON)");
}
} // namespace vc::db
#endif
