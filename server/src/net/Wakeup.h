// Wakeup.h - cross-thread "please wake up the poller" signal.
//   Linux   -> eventfd
//   Windows -> UDP socket connected to itself on loopback
#pragma once

#include "core/Platform.h"

namespace arena::net {

class Wakeup {
public:
    Wakeup();
    ~Wakeup();
    Wakeup(const Wakeup&) = delete;
    Wakeup& operator=(const Wakeup&) = delete;

    bool valid() const { return fd_ != kInvalidSocket; }
    socket_t fd() const { return fd_; }

    void notify();   // thread-safe
    void drain();    // loop thread: consume pending notifications

private:
    socket_t fd_ = kInvalidSocket;
};

} // namespace arena::net
