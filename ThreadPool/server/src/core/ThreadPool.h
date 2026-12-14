// ThreadPool.h - fixed-size worker pool with a shared task queue.
//
// This is the "thread pool management" layer: it owns the worker threads,
// the task queue, start/stop lifecycle and the statistics shown on the
// dashboard. Workers never touch sockets; they only run tasks that the
// network layer or the scheduler hands them.
#pragma once

#include "core/Executor.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace arena {

class ThreadPool : public Executor {
public:
    using Task = Executor::Task;

    explicit ThreadPool(int threads, std::string name = "worker");
    ~ThreadPool() override;

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    void start();
    // Stops accepting tasks, finishes what is queued if `drain`, and joins the workers.
    void stop(bool drain = true);

    // Thread-safe. Tasks submitted after stop() are dropped (returns false).
    bool submit(Task task) override;

    int    threadCount() const { return (int)threads_.size(); }
    size_t queued()  const;
    int    active()  const { return active_.load(); }
    uint64_t completed() const { return completed_.load(); }
    bool   running() const { return running_.load(); }

private:
    void workerLoop(int index);

    std::string name_;
    int threadCount_;
    std::vector<std::thread> threads_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Task> queue_;
    bool stopping_ = false;
    bool drain_ = true;

    std::atomic<bool> running_{false};
    std::atomic<int> active_{0};
    std::atomic<uint64_t> completed_{0};
};

} // namespace arena
