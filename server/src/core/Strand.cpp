#include "core/Strand.h"
#include "core/Logger.h"

namespace arena {

void Strand::post(Task task) {
    bool schedule = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.push_back(std::move(task));
        if (!scheduled_) {
            scheduled_ = true;
            schedule = true;
        }
    }
    if (schedule) {
        auto self = shared_from_this();
        if (!exec_.submit([self] { self->drain(); })) {
            // Executor is shutting down: run the queue to completion right here
            // (serialisation still holds because scheduled_ is set) so that
            // shutdown work such as saving results is not lost.
            drainInline();
        }
    }
}

void Strand::drainInline() {
    for (;;) {
        Task task;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (queue_.empty()) {
                scheduled_ = false;
                return;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        try {
            task();
        } catch (const std::exception& e) {
            LOG_ERROR() << "exception in strand task: " << e.what();
        } catch (...) {
            LOG_ERROR() << "non-standard exception in strand task";
        }
    }
}

size_t Strand::pending() const {
    std::lock_guard<std::mutex> lk(mu_);
    return queue_.size();
}

void Strand::drain() {
    for (int n = 0; n < kBatch; ++n) {
        Task task;
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (queue_.empty()) {
                scheduled_ = false;
                return;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        try {
            task();
        } catch (const std::exception& e) {
            LOG_ERROR() << "exception in strand task: " << e.what();
        } catch (...) {
            LOG_ERROR() << "non-standard exception in strand task";
        }
    }
    // Still work left: give other strands a turn, then continue.
    auto self = shared_from_this();
    if (!exec_.submit([self] { self->drain(); })) drainInline();
}

} // namespace arena
