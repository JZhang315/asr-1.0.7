// MySqlConn.h - one MySQL connection with charset-aware escaping, statement
// timing and a safe reconnect rule. Used by one thread at a time. Shared by the
// account repository and the portal store; empty without a MySQL client library.
#pragma once

#include "db/MySqlAccountRepository.h"

#if ARENA_HAS_MYSQL

#include "core/Stats.h"

#include <chrono>
#include <cstdlib>
#include <mysql.h>
#include <errmsg.h>
#include <stdexcept>
#include <string>

namespace arena::db {

class MySqlConn {
public:
    explicit MySqlConn(const MySqlConfig& cfg) : cfg_(cfg) {}
    ~MySqlConn() { close(); }

    bool connected() const { return m_ != nullptr; }

    bool connect(std::string* err) {
        close();
        m_ = mysql_init(nullptr);
        if (!m_) { if (err) *err = "mysql_init failed"; return false; }
        unsigned timeout = (unsigned)(cfg_.connectTimeoutSec > 0 ? cfg_.connectTimeoutSec : 5);
        unsigned ioTimeout = 30;   // a slow statement must not look like a lost connection
        mysql_options(m_, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
        mysql_options(m_, MYSQL_OPT_READ_TIMEOUT, &ioTimeout);
        mysql_options(m_, MYSQL_OPT_WRITE_TIMEOUT, &ioTimeout);
        mysql_options(m_, MYSQL_SET_CHARSET_NAME, "utf8mb4");
        // No CLIENT_MULTI_STATEMENTS: a stray ';' in a value can never run a second statement.
        if (!mysql_real_connect(m_, cfg_.host.c_str(), cfg_.user.c_str(), cfg_.password.c_str(),
                                cfg_.database.c_str(), (unsigned)cfg_.port, nullptr, 0)) {
            if (err) *err = std::string("mysql connect: ") + mysql_error(m_);
            mysql_close(m_);
            m_ = nullptr;
            return false;
        }
        return true;
    }

    void close() {
        if (m_) { mysql_close(m_); m_ = nullptr; }
    }

    // Runs a statement. Only idempotent statements are retried after a lost
    // connection: CR_SERVER_LOST means the statement may already have been
    // applied, and re-running "wins = wins + 1" would double count.
    bool query(const std::string& sql, std::string* err, bool idempotent = true) {
        if (offline_) { if (err) *err = "database unavailable"; return false; }
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!m_) { if (err) *err = "not connected"; return false; }
            auto t0 = std::chrono::steady_clock::now();
            int rc = mysql_real_query(m_, sql.data(), (unsigned long)sql.size());
            Stats::instance().dbQueries.fetch_add(1);
            Stats::instance().dbTimeUsTotal.fetch_add(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
            if (rc == 0) return true;
            unsigned e = mysql_errno(m_);
            if (err) *err = std::string(mysql_error(m_)) + " (" + std::to_string(e) + ")";
            lastErrno_ = e;
            if (e == CR_SERVER_GONE_ERROR || e == CR_SERVER_LOST) {
                Stats::instance().dbReconnects.fetch_add(1);
                close();
                std::string cerr;
                if (!idempotent || attempt == 1 || !connect(&cerr)) {
                    if (err && !cerr.empty()) *err += "; reconnect: " + cerr;
                    return false;
                }
                continue;
            }
            return false;
        }
        return false;
    }

    unsigned lastErrno() const { return lastErrno_; }
    void setOffline(bool v) { offline_ = v; }
    bool usable() const { return m_ != nullptr && !offline_; }

    // Requires a live connection (charset-aware escaping); callers check usable() first.
    std::string escape(const std::string& s) {
        if (!m_) throw std::runtime_error("escape() without a connection");
        std::string out;
        out.resize(s.size() * 2 + 1);
        unsigned long n = mysql_real_escape_string(m_, &out[0], s.data(), (unsigned long)s.size());
        out.resize(n);
        return out;
    }

    MYSQL* raw() { return m_; }

private:
    const MySqlConfig& cfg_;
    MYSQL* m_ = nullptr;
    unsigned lastErrno_ = 0;
    bool offline_ = false;
};

inline uint64_t toU64(const char* s) { return s ? std::strtoull(s, nullptr, 10) : 0; }
inline int64_t  toI64(const char* s) { return s ? std::strtoll(s, nullptr, 10) : 0; }

} // namespace arena::db

#endif // ARENA_HAS_MYSQL
