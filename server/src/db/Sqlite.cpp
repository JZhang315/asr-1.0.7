// SQLite backend (development / single-node).
#include <sqlite3.h>

#include <filesystem>
#include <unordered_map>

#include "db/Db.h"

namespace vc::db {
namespace {

class SqliteConnection : public Connection {
public:
    explicit SqliteConnection(const std::string& path) {
        std::error_code ec;
        auto parent = std::filesystem::path(path).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, ec);
        if (sqlite3_open_v2(path.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK)
            throw DbError("cannot open sqlite database " + path);
        exec("PRAGMA journal_mode=WAL");
        exec("PRAGMA synchronous=NORMAL");
        exec("PRAGMA busy_timeout=5000");
    }
    ~SqliteConnection() override {
        for (auto& [k, s] : cache_) sqlite3_finalize(s);
        sqlite3_close(db_);
    }
    Dialect dialect() const override { return Dialect::Sqlite; }
    void begin() override { exec("BEGIN IMMEDIATE"); }
    void commit() override { exec("COMMIT"); }
    void rollback() override { exec("ROLLBACK"); }

    Result query(const std::string& sql, const Params& p) override {
        sqlite3_stmt* s = nullptr;
        auto it = cache_.find(sql);
        if (it == cache_.end()) {
            if (sqlite3_prepare_v2(db_, sql.c_str(), static_cast<int>(sql.size()), &s, nullptr) != SQLITE_OK)
                throw DbError("prepare: " + std::string(sqlite3_errmsg(db_)) + " in: " + sql);
            cache_[sql] = s;
        } else {
            s = it->second;
            sqlite3_reset(s);
            sqlite3_clear_bindings(s);
        }
        for (size_t i = 0; i < p.size(); ++i) {
            int idx = static_cast<int>(i + 1);
            std::visit([&](auto&& x) {
                using T = std::decay_t<decltype(x)>;
                if constexpr (std::is_same_v<T, std::nullptr_t>) sqlite3_bind_null(s, idx);
                else if constexpr (std::is_same_v<T, int64_t>) sqlite3_bind_int64(s, idx, x);
                else if constexpr (std::is_same_v<T, double>) sqlite3_bind_double(s, idx, x);
                else if constexpr (std::is_same_v<T, std::string>) sqlite3_bind_text(s, idx, x.data(), static_cast<int>(x.size()), SQLITE_TRANSIENT);
                else sqlite3_bind_blob(s, idx, x.data.data(), static_cast<int>(x.data.size()), SQLITE_TRANSIENT);
            }, p[i].v);
        }
        Result r;
        for (;;) {
            int rc = sqlite3_step(s);
            if (rc == SQLITE_DONE) break;
            if (rc != SQLITE_ROW) {
                int ext = sqlite3_extended_errcode(db_);
                std::string msg = sqlite3_errmsg(db_);
                sqlite3_reset(s);
                throw DbError("sqlite: " + msg, (ext & 0xff) == SQLITE_CONSTRAINT);
            }
            Row row;
            int n = sqlite3_column_count(s);
            row.cols.reserve(static_cast<size_t>(n));
            for (int c = 0; c < n; ++c) {
                switch (sqlite3_column_type(s, c)) {
                case SQLITE_INTEGER: row.cols.emplace_back(static_cast<int64_t>(sqlite3_column_int64(s, c))); break;
                case SQLITE_FLOAT: row.cols.emplace_back(sqlite3_column_double(s, c)); break;
                case SQLITE_NULL: row.cols.emplace_back(nullptr); break;
                case SQLITE_BLOB: {
                    auto ptr = static_cast<const char*>(sqlite3_column_blob(s, c));
                    row.cols.emplace_back(Blob{std::string(ptr ? ptr : "", static_cast<size_t>(sqlite3_column_bytes(s, c)))});
                    break;
                }
                default: {
                    auto ptr = reinterpret_cast<const char*>(sqlite3_column_text(s, c));
                    row.cols.emplace_back(std::string(ptr ? ptr : "", static_cast<size_t>(sqlite3_column_bytes(s, c))));
                }
                }
            }
            r.rows.push_back(std::move(row));
        }
        r.lastInsertId = sqlite3_last_insert_rowid(db_);
        r.affected = sqlite3_changes(db_);
        sqlite3_reset(s);
        return r;
    }

private:
    void exec(const char* sql) {
        char* err = nullptr;
        if (sqlite3_exec(db_, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            std::string m = err ? err : "?";
            sqlite3_free(err);
            throw DbError("sqlite: " + m);
        }
    }
    sqlite3* db_ = nullptr;
    std::unordered_map<std::string, sqlite3_stmt*> cache_;
};

} // namespace

std::unique_ptr<Connection> connectSqlite(const DbConfig& cfg) { return std::make_unique<SqliteConnection>(cfg.path); }

} // namespace vc::db
