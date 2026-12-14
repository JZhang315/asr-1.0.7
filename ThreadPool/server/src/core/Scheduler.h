// Scheduler.h - single timer thread. Callbacks must be cheap; they normally
// just post() to a strand or submit() to the pool.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

namespace arena {

using TimerId = uint64_t;

class Scheduler {
public:
    using Callback = std::function<void()>;

    Scheduler() = default;
    ~Scheduler();

    void start();
    void stop();

    // Fires once after delayMs. Returns an id usable with cancel().
    TimerId scheduleOnce(int64_t delayMs, Callback cb);
    // Fires every intervalMs until cancelled. First firing after intervalMs.
    TimerId scheduleRepeat(int64_t intervalMs, Callback cb);
    // Returns true if the timer existed (and was not already fired/cancelled).
    bool cancel(TimerId id);

    size_t pending() const;

private:
    struct Entry {
        TimerId id;
        int64_t interval; // 0 = one shot
        Callback cb;
    };
    void run();

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::multimap<int64_t, Entry> byTime_;        // deadline(ms) -> entry
    std::map<TimerId, int64_t> deadlines_;        // id -> deadline for cancel
    std::atomic<TimerId> nextId_{1};
    std::atomic<bool> running_{false};
    bool stopping_ = false;
    std::thread thread_;
};

} // namespace arena
