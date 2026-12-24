// BattleWorker.h - "worker thread mode" for battles. Each BattleWorker is one
// thread with its own queue; the BattleCoordinator pins every room to exactly
// one worker for the room's whole life, so a battle never migrates between
// threads and a worker can host many battles.
#pragma once

#include "core/Executor.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace arena::game {

class BattleWorker final : public Executor {
public:
    explicit BattleWorker(int index);
    ~BattleWorker() override;

    void start();
    void stop();     // finishes queued tasks, then joins

    bool submit(Task task) override;

    int index() const { return index_; }
    size_t queued() const;
    uint64_t executed() const { return executed_.load(); }
    // Rooms currently pinned here (maintained by the coordinator).
    int rooms() const { return rooms_.load(); }
    void addRoom() { rooms_.fetch_add(1); }
    void removeRoom() { rooms_.fetch_sub(1); }
    bool inWorkerThread() const { return std::this_thread::get_id() == threadId_; }

private:
    void run();

    int index_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Task> queue_;
    bool stopping_ = false;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> executed_{0};
    std::atomic<int> rooms_{0};
    std::thread thread_;
    std::thread::id threadId_;
};

class BattleWorkerPool {
public:
    explicit BattleWorkerPool(int count);
    void start();
    void stop();

    size_t size() const { return workers_.size(); }
    BattleWorker& at(size_t i) { return *workers_[i]; }
    // Worker with the fewest rooms (ties -> lowest index).
    BattleWorker& leastLoaded();

private:
    std::vector<std::unique_ptr<BattleWorker>> workers_;
};

} // namespace arena::game
