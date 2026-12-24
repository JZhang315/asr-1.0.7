// Poller.h - readiness notification. Level-triggered on every platform:
//   Linux   -> epoll
//   Windows -> WSAPoll (fine for development/testing; production target is Linux)
#pragma once

#include "core/Platform.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace arena::net {

enum PollFlag : uint32_t {
    PollIn  = 1u << 0,
    PollOut = 1u << 1,
    PollErr = 1u << 2,
    PollHup = 1u << 3,
};

struct PollEvent {
    void*    ud;
    uint32_t events;
};

class Poller {
public:
    Poller();
    ~Poller();
    Poller(const Poller&) = delete;
    Poller& operator=(const Poller&) = delete;

    bool add(socket_t fd, uint32_t events, void* ud);
    bool modify(socket_t fd, uint32_t events, void* ud);
    bool remove(socket_t fd);

    // Blocks up to timeoutMs (-1 = forever). Fills `out`, returns count or -1 on error.
    int wait(std::vector<PollEvent>& out, int maxEvents, int timeoutMs);

    size_t size() const;

private:
#ifdef _WIN32
    std::vector<WSAPOLLFD> fds_;
    std::vector<void*> uds_;
    std::unordered_map<socket_t, size_t> index_;
#else
    int epfd_ = -1;
    size_t count_ = 0;
#endif
};

} // namespace arena::net
