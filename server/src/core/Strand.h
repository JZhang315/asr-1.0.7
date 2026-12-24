// Strand.h - serial executor on top of ThreadPool.
//
// Tasks posted to a strand run one at a time, in order, but on whichever pool
// thread is free. This lets the lobby and each battle room own their state
// without any locks: everything that touches a room goes through its strand.
#pragma once

#include "core/Executor.h"

#include <deque>
#include <functional>
#include <memory>
#include <mutex>

namespace arena {

class Strand : public Executor, public std::enable_shared_from_this<Strand> {
public:
    using Task = Executor::Task;

    // `exec` must outlive the strand (ThreadPool or BattleWorker owned by GameServer).
    static std::shared_ptr<Strand> create(Executor& exec) { return std::shared_ptr<Strand>(new Strand(exec)); }

    // Thread-safe. The task is executed later, on a thread of the underlying
    // executor, after every previously posted task has finished.
    void post(Task task);
    bool submit(Task task) override { post(std::move(task)); return true; }

    size_t pending() const;
    Executor& executor() { return exec_; }

    // Max tasks run per pool slot before yielding so one busy strand cannot
    // starve the others.
    static constexpr int kBatch = 32;

private:
    explicit Strand(Executor& exec) : exec_(exec) {}
    void drain();
    void drainInline();

    Executor& exec_;
    mutable std::mutex mu_;
    std::deque<Task> queue_;
    bool scheduled_ = false;
};

} // namespace arena
