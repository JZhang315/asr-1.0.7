#include "db/Db.h"

#include <chrono>
#include <string_view>

#include "common/Log.h"

namespace vc::db {

int64_t Row::i64(size_t i) const {
    const auto& v = cols.at(i).v;
    if (auto p = std::get_if<int64_t>(&v)) return *p;
    if (auto p = std::get_if<double>(&v)) return static_cast<int64_t>(*p);
    if (auto p = std::get_if<std::string>(&v)) { try { return std::stoll(*p); } catch (...) { return 0; } }
    return 0;
}
double Row::dbl(size_t i) const {
    const auto& v = cols.at(i).v;
    if (auto p = std::get_if<double>(&v)) return *p;
    if (auto p = std::get_if<int64_t>(&v)) return static_cast<double>(*p);
    if (auto p = std::get_if<std::string>(&v)) { try { return std::stod(*p); } catch (...) { return 0; } }
    return 0;
}
std::string Row::str(size_t i) const {
    const auto& v = cols.at(i).v;
    if (auto p = std::get_if<std::string>(&v)) return *p;
    if (auto p = std::get_if<Blob>(&v)) return p->data;
    if (auto p = std::get_if<int64_t>(&v)) return std::to_string(*p);
    if (auto p = std::get_if<double>(&v)) return std::to_string(*p);
    return {};
}

static std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    for (size_t pos = 0; (pos = s.find(from, pos)) != std::string::npos; pos += to.size()) s.replace(pos, from.size(), to);
    return s;
}

std::string Connection::upsert(const std::string& insertSql, const std::string& keyCols, std::string updates) const {
    if (dialect() == Dialect::Mysql)
        return insertSql + " AS new ON DUPLICATE KEY UPDATE " + replaceAll(std::move(updates), "NEW.", "new.");
    return insertSql + " ON CONFLICT(" + keyCols + ") DO UPDATE SET " + replaceAll(std::move(updates), "NEW.", "excluded.");
}

// ------------------------------------------------------------------------------------------------

Pool::Pool(const DbConfig& cfg, int threads) : cfg_(cfg) {
    int n = cfg.type == "sqlite" ? 1 : std::max(1, threads); // SQLite: single writer
    for (int i = 0; i < n; ++i) {
        auto w = std::make_unique<Worker>();
        auto* wp = w.get();
        workers_.push_back(std::move(w));
        wp->t = std::thread([this, wp] { run(*wp); });
    }
}

Pool::~Pool() { stop(); }

void Pool::submit(uint64_t key, Job job) {
    auto& w = *workers_[key % workers_.size()];
    {
        std::lock_guard lk(w.m);
        w.q.push_back(std::move(job));
    }
    queued_++;
    w.cv.notify_one();
}

void Pool::drain() {
    for (int i = 0; i < 3000; ++i) { // max ~30 s
        bool empty = true;
        for (auto& w : workers_) {
            std::lock_guard lk(w->m);
            if (!w->q.empty() || w->busy) empty = false;
        }
        if (empty) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    log::warn("database drain timed out with {} jobs queued", queued_.load());
}

void Pool::stop() {
    if (stop_.exchange(true)) return;
    for (auto& w : workers_) w->cv.notify_all();
    for (auto& w : workers_) if (w->t.joinable()) w->t.join();
}

void Pool::run(Worker& w) {
    std::unique_ptr<Connection> conn;
    int backoffMs = 100;
    for (;;) {
        Job job;
        {
            std::unique_lock lk(w.m);
            w.cv.wait(lk, [&] { return stop_ || !w.q.empty(); });
            if (w.q.empty() && stop_) return;
            job = std::move(w.q.front());
            w.q.pop_front();
            w.busy = true;
        }
        queued_--;
        while (!conn && !stop_) {
            try {
                conn = connect(cfg_);
                backoffMs = 100;
            } catch (const std::exception& e) {
                errors_++;
                log::error("database connect failed: {} (retry in {} ms)", e.what(), backoffMs);
                std::this_thread::sleep_for(std::chrono::milliseconds(backoffMs));
                backoffMs = std::min(backoffMs * 2, 5000);
            }
        }
        auto t0 = std::chrono::steady_clock::now();
        if (conn) {
            try {
                job(*conn);
            } catch (const std::exception& e) {
                errors_++;
                log::error("database job failed: {}", e.what());
            }
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        avgMs_ = avgMs_.load() * 0.98 + ms * 0.02;
        done_++;
        std::lock_guard lk(w.m);
        w.busy = false;
    }
}

} // namespace vc::db
