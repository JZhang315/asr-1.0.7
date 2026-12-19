#pragma once
// Database abstraction: one interface, two backends (SQLite for development, MySQL 8.x for production),
// and a worker pool so that no database call ever runs on the game logic thread.
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

namespace vc::db {

struct Blob { std::string data; };

struct Value {
    std::variant<std::nullptr_t, int64_t, double, std::string, Blob> v;
    Value() : v(nullptr) {}
    Value(std::nullptr_t) : v(nullptr) {}
    // any integer type (int, long, long long, unsigned ...) -> 64-bit integer; portable across LP64/LLP64
    template <class T>
        requires(std::is_integral_v<T> && !std::is_same_v<T, bool>)
    Value(T x) : v(static_cast<int64_t>(x)) {}
    Value(bool x) : v(static_cast<int64_t>(x ? 1 : 0)) {}
    Value(double x) : v(x) {}
    Value(std::string s) : v(std::move(s)) {}
    Value(const char* s) : v(std::string(s)) {}
    Value(Blob b) : v(std::move(b)) {}
};
using Params = std::vector<Value>;

struct Row {
    std::vector<Value> cols;
    bool isNull(size_t i) const { return std::holds_alternative<std::nullptr_t>(cols.at(i).v); }
    int64_t i64(size_t i) const;
    double dbl(size_t i) const;
    std::string str(size_t i) const;
};

struct Result {
    std::vector<Row> rows;
    int64_t lastInsertId = 0;
    int64_t affected = 0;
    bool empty() const { return rows.empty(); }
    const Row& first() const { return rows.at(0); }
};

enum class Dialect { Sqlite, Mysql };

struct DbError : std::runtime_error {
    bool duplicateKey;
    DbError(const std::string& m, bool dup = false) : std::runtime_error(m), duplicateKey(dup) {}
};

// One connection = one thread. Never share between threads.
class Connection {
public:
    virtual ~Connection() = default;
    virtual Result query(const std::string& sql, const Params& p = {}) = 0;
    virtual void begin() = 0;
    virtual void commit() = 0;
    virtual void rollback() = 0;
    virtual Dialect dialect() const = 0;

    // ---- dialect helpers (write portable SQL with these)
    // INSERT ... VALUES(...) + upsert. `updates` uses NEW.col for the incoming row and must qualify existing
    // columns with the table name (MySQL treats a bare name as ambiguous), e.g. "qty=inventory.qty+NEW.qty".
    std::string upsert(const std::string& insertSql, const std::string& keyCols, std::string updates) const;
    std::string insertIgnore() const { return dialect() == Dialect::Mysql ? "INSERT IGNORE" : "INSERT OR IGNORE"; }
};

class Tx {
public:
    explicit Tx(Connection& c) : c_(c) { c_.begin(); }
    ~Tx() { if (!done_) { try { c_.rollback(); } catch (...) {} } }
    void commit() { c_.commit(); done_ = true; }
private:
    Connection& c_;
    bool done_ = false;
};

struct DbConfig {
    std::string type = "sqlite"; // sqlite | mysql
    std::string path = "data/virtualcity.db";
    std::string host = "127.0.0.1", user = "virtualcity", password, database = "virtualcity", socket;
    int port = 3306;
    int poolSize = 4;
    bool tls = false;           // require TLS to MySQL
    std::string tlsCaFile;
};

std::unique_ptr<Connection> connect(const DbConfig& cfg);
void migrate(Connection& c);

// Worker pool. Jobs with the same routing key run on the same worker in FIFO order, which keeps
// all writes for one user ordered (write-behind flushes, money transactions, reads after logout).
class Pool {
public:
    using Job = std::function<void(Connection&)>;
    Pool(const DbConfig& cfg, int threads);
    ~Pool();
    void submit(uint64_t key, Job job);
    void drain();   // wait until all queues are empty (shutdown)
    void stop();
    int size() const { return static_cast<int>(workers_.size()); }
    int64_t queued() const { return queued_.load(); }
    uint64_t errors() const { return errors_.load(); }
    uint64_t jobsDone() const { return done_.load(); }
    double avgJobMs() const { return avgMs_.load(); }
    void noteError() { errors_++; }
private:
    struct Worker {
        std::thread t;
        std::mutex m;
        std::condition_variable cv;
        std::deque<Job> q;
        bool busy = false;
    };
    void run(Worker& w);
    DbConfig cfg_;
    std::vector<std::unique_ptr<Worker>> workers_;
    std::atomic<bool> stop_{false};
    std::atomic<int64_t> queued_{0};
    std::atomic<uint64_t> errors_{0}, done_{0};
    std::atomic<double> avgMs_{0};
};

} // namespace vc::db
