#include "net/Poller.h"
#include "core/Logger.h"

#ifndef _WIN32
  #include <sys/epoll.h>
#endif

namespace arena::net {

#ifdef _WIN32
// ------------------------------------------------------------------ Windows
Poller::Poller() {}
Poller::~Poller() {}

static SHORT toNative(uint32_t ev) {
    SHORT r = 0;
    if (ev & PollIn)  r |= POLLRDNORM;
    if (ev & PollOut) r |= POLLWRNORM;
    return r;
}

bool Poller::add(socket_t fd, uint32_t events, void* ud) {
    if (index_.count(fd)) return modify(fd, events, ud);
    WSAPOLLFD p{};
    p.fd = fd;
    p.events = toNative(events);
    index_[fd] = fds_.size();
    fds_.push_back(p);
    uds_.push_back(ud);
    return true;
}

bool Poller::modify(socket_t fd, uint32_t events, void* ud) {
    auto it = index_.find(fd);
    if (it == index_.end()) return false;
    fds_[it->second].events = toNative(events);
    uds_[it->second] = ud;
    return true;
}

bool Poller::remove(socket_t fd) {
    auto it = index_.find(fd);
    if (it == index_.end()) return false;
    size_t i = it->second, last = fds_.size() - 1;
    if (i != last) {
        fds_[i] = fds_[last];
        uds_[i] = uds_[last];
        index_[fds_[i].fd] = i;
    }
    fds_.pop_back();
    uds_.pop_back();
    index_.erase(it);
    return true;
}

int Poller::wait(std::vector<PollEvent>& out, int maxEvents, int timeoutMs) {
    out.clear();
    if (fds_.empty()) {
        if (timeoutMs > 0) Sleep((DWORD)timeoutMs);
        return 0;
    }
    int n = WSAPoll(fds_.data(), (ULONG)fds_.size(), timeoutMs);
    if (n == SOCKET_ERROR) return -1;
    if (n == 0) return 0;
    for (size_t i = 0; i < fds_.size() && (int)out.size() < maxEvents; ++i) {
        SHORT re = fds_[i].revents;
        if (!re) continue;
        uint32_t ev = 0;
        if (re & (POLLRDNORM | POLLRDBAND | POLLIN)) ev |= PollIn;
        if (re & (POLLWRNORM | POLLOUT)) ev |= PollOut;
        if (re & POLLERR)  ev |= PollErr;
        if (re & (POLLHUP | POLLNVAL)) ev |= PollHup;
        out.push_back(PollEvent{uds_[i], ev});
    }
    return (int)out.size();
}

size_t Poller::size() const { return fds_.size(); }

#else
// ------------------------------------------------------------------ Linux
Poller::Poller() { epfd_ = epoll_create1(EPOLL_CLOEXEC); }
Poller::~Poller() { if (epfd_ >= 0) ::close(epfd_); }

static uint32_t toNative(uint32_t ev) {
    uint32_t r = 0;
    if (ev & PollIn)  r |= EPOLLIN | EPOLLRDHUP;
    if (ev & PollOut) r |= EPOLLOUT;
    return r;
}

bool Poller::add(socket_t fd, uint32_t events, void* ud) {
    epoll_event e{};
    e.events = toNative(events);
    e.data.ptr = ud;
    if (epoll_ctl(epfd_, EPOLL_CTL_ADD, fd, &e) != 0) return false;
    ++count_;
    return true;
}

bool Poller::modify(socket_t fd, uint32_t events, void* ud) {
    epoll_event e{};
    e.events = toNative(events);
    e.data.ptr = ud;
    return epoll_ctl(epfd_, EPOLL_CTL_MOD, fd, &e) == 0;
}

bool Poller::remove(socket_t fd) {
    if (epoll_ctl(epfd_, EPOLL_CTL_DEL, fd, nullptr) != 0) return false;
    if (count_) --count_;
    return true;
}

int Poller::wait(std::vector<PollEvent>& out, int maxEvents, int timeoutMs) {
    out.clear();
    static thread_local std::vector<epoll_event> evs;
    if ((int)evs.size() < maxEvents) evs.resize(maxEvents);
    int n = epoll_wait(epfd_, evs.data(), maxEvents, timeoutMs);
    if (n < 0) return errno == EINTR ? 0 : -1;
    out.reserve(n);
    for (int i = 0; i < n; ++i) {
        uint32_t ev = 0, ne = evs[i].events;
        if (ne & EPOLLIN)  ev |= PollIn;
        if (ne & EPOLLOUT) ev |= PollOut;
        if (ne & EPOLLERR) ev |= PollErr;
        if (ne & (EPOLLHUP | EPOLLRDHUP)) ev |= PollHup;
        out.push_back(PollEvent{evs[i].data.ptr, ev});
    }
    return n;
}

size_t Poller::size() const { return count_; }
#endif

} // namespace arena::net
