// Executor.h - "something that runs tasks". Implemented by ThreadPool (shared
// pool), BattleWorker (one pinned thread) and Strand (serial queue on top of
// another executor). Lets a Room be created on whichever executor the
// BattleCoordinator chooses without the Room knowing the difference.
#pragma once

#include <functional>

namespace arena {

class Executor {
public:
    using Task = std::function<void()>;
    virtual ~Executor() = default;
    // Thread-safe. Returns false if the executor is stopped (task dropped).
    virtual bool submit(Task task) = 0;
};

} // namespace arena
