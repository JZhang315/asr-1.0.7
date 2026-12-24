#include "core/ThreadPool.h"
#include "core/Logger.h"
#include "core/Platform.h"

#include <exception>

namespace arena {

ThreadPool::ThreadPool(int threads, std::string name)
    : name_(std::move(name)), threadCount_(threads < 1 ? 1 : threads) {}

ThreadPool::~ThreadPool() { stop(false); }

void ThreadPool::start() {
    if (running_.exchange(true)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopping_ = false;
    }
    threads_.reserve(threadCount_);
    for (int i = 0; i < threadCount_; ++i) threads_.emplace_back([this, i] { workerLoop(i); });
    LOG_INFO() << "thread pool '" << name_ << "' started with " << threadCount_ << " threads";
}

void ThreadPool::stop(bool drain) {
    if (!running_.exchange(false)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        stopping_ = true;
        drain_ = drain;
        if (!drain) queue_.clear();
    }
    cv_.notify_all();
    for (auto& t : threads_) if (t.joinable()) t.join();
    threads_.clear();
    LOG_INFO() << "thread pool '" << name_ << "' stopped (completed=" << completed_.load() << ")";
}

bool ThreadPool::submit(Task task) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (stopping_ || !running_.load()) return false;
        queue_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
}

size_t ThreadPool::queued() const {
    std::lock_guard<std::mutex> lk(mu_);
    return queue_.size();
}

void ThreadPool::workerLoop(int index) {
    std::string tn = name_ + "-" + std::to_string(index);
    platform::setThreadName(tn.c_str());
    for (;;) {
        Task task;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return stopping_ || !queue_.empty(); });
            if (stopping_ && (!drain_ || queue_.empty())) return;
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        active_.fetch_add(1);
        try {
            task();
        } catch (const std::exception& e) {
            LOG_ERROR() << "unhandled exception in " << tn << ": " << e.what();
        } catch (...) {
            LOG_ERROR() << "unhandled non-standard exception in " << tn;
        }
        active_.fetch_sub(1);
        completed_.fetch_add(1);
    }
}

} // namespace arena
