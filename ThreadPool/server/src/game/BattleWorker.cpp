#include "game/BattleWorker.h"
#include "core/Logger.h"
#include "core/Platform.h"

namespace arena::game {

BattleWorker::BattleWorker(int index) : index_(index) {}
BattleWorker::~BattleWorker() { stop(); }

void BattleWorker::start() {
    if (running_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopping_ = false;
    }
    thread_ = std::thread([this] { run(); });
}

void BattleWorker::stop() {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool BattleWorker::submit(Task task) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (stopping_ || !running_.load()) return false;
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
}

size_t BattleWorker::queued() const {
    std::lock_guard<std::mutex> lk(mu_);
    return queue_.size();
}

void BattleWorker::run() {
    threadId_ = std::this_thread::get_id();
    std::string tn = "battle-" + std::to_string(index_);
    platform::setThreadName(tn.c_str());
    for (;;) {
        Task task;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) return;          // stopping and drained
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        try {
            task();
        } catch (const std::exception& e) {
            LOG_ERROR() << tn << ": unhandled exception: " << e.what();
        } catch (...) {
            LOG_ERROR() << tn << ": unhandled non-standard exception";
        }
        executed_.fetch_add(1);
    }
}

BattleWorkerPool::BattleWorkerPool(int count) {
    if (count < 1) count = 1;
    for (int i = 0; i < count; ++i) workers_.push_back(std::make_unique<BattleWorker>(i));
}

void BattleWorkerPool::start() {
    for (auto& w : workers_) w->start();
    LOG_INFO() << "battle workers started: " << workers_.size();
}

void BattleWorkerPool::stop() {
    for (auto& w : workers_) w->stop();
    LOG_INFO() << "battle workers stopped";
}

BattleWorker& BattleWorkerPool::leastLoaded() {
    BattleWorker* best = workers_[0].get();
    for (auto& w : workers_) if (w->rooms() < best->rooms()) best = w.get();
    return *best;
}

} // namespace arena::game
