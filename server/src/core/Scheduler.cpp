#include "core/Scheduler.h"
#include "core/Logger.h"
#include "core/Platform.h"

#include <chrono>

namespace arena {

Scheduler::~Scheduler() { stop(); }

void Scheduler::start() {
    if (running_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopping_ = false;
    }
    thread_ = std::thread([this] { run(); });
}

void Scheduler::stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> lk(mu_);
    byTime_.clear();
    deadlines_.clear();
}

TimerId Scheduler::scheduleOnce(int64_t delayMs, Callback cb) {
    TimerId id = nextId_.fetch_add(1);
    int64_t deadline = platform::monotonicMs() + (delayMs < 0 ? 0 : delayMs);
    {
        std::lock_guard<std::mutex> lk(mu_);
        byTime_.emplace(deadline, Entry{id, 0, std::move(cb)});
        deadlines_[id] = deadline;
    }
    cv_.notify_all();
    return id;
}

TimerId Scheduler::scheduleRepeat(int64_t intervalMs, Callback cb) {
    if (intervalMs < 1) intervalMs = 1;
    TimerId id = nextId_.fetch_add(1);
    int64_t deadline = platform::monotonicMs() + intervalMs;
    {
        std::lock_guard<std::mutex> lk(mu_);
        byTime_.emplace(deadline, Entry{id, intervalMs, std::move(cb)});
        deadlines_[id] = deadline;
    }
    cv_.notify_all();
    return id;
}

bool Scheduler::cancel(TimerId id) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = deadlines_.find(id);
    if (it == deadlines_.end()) return false;
    auto range = byTime_.equal_range(it->second);
    for (auto e = range.first; e != range.second; ++e) {
        if (e->second.id == id) {
            byTime_.erase(e);
            break;
        }
    }
    deadlines_.erase(it);
    return true;
}

size_t Scheduler::pending() const {
    std::lock_guard<std::mutex> lk(mu_);
    return byTime_.size();
}

void Scheduler::run() {
    platform::setThreadName("scheduler");
    std::unique_lock<std::mutex> lk(mu_);
    while (!stopping_) {
        if (byTime_.empty()) {
            cv_.wait(lk);
            continue;
        }
        int64_t now = platform::monotonicMs();
        auto first = byTime_.begin();
        if (first->first > now) {
            cv_.wait_for(lk, std::chrono::milliseconds(first->first - now));
            continue;
        }
        int64_t deadline = first->first;
        Entry e = std::move(first->second);
        byTime_.erase(first);
        if (e.interval > 0) {
            // Re-arm relative to the planned deadline, not "now", so the
            // tick rate does not drift when a callback is late. If we fell
            // far behind, skip the missed slots instead of firing in a burst.
            int64_t next = deadline + e.interval;
            if (next < now) next = now + e.interval;
            byTime_.emplace(next, Entry{e.id, e.interval, e.cb});
            deadlines_[e.id] = next;
        } else {
            deadlines_.erase(e.id);
        }
        lk.unlock();
        try {
            e.cb();
        } catch (const std::exception& ex) {
            LOG_ERROR() << "exception in timer callback: " << ex.what();
        } catch (...) {
            LOG_ERROR() << "non-standard exception in timer callback";
        }
        lk.lock();
    }
}

} // namespace arena
