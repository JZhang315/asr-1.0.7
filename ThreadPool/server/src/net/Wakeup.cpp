#include "net/Wakeup.h"
#include "core/Logger.h"

#ifndef _WIN32
  #include <sys/eventfd.h>
#endif

namespace arena::net {

#ifdef _WIN32
Wakeup::Wakeup() {
    fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ == kInvalidSocket) return;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (::bind(fd_, (sockaddr*)&addr, sizeof(addr)) != 0) { platform::closeSocket(fd_); fd_ = kInvalidSocket; return; }
    int len = sizeof(addr);
    if (getsockname(fd_, (sockaddr*)&addr, &len) != 0) { platform::closeSocket(fd_); fd_ = kInvalidSocket; return; }
    if (::connect(fd_, (sockaddr*)&addr, sizeof(addr)) != 0) { platform::closeSocket(fd_); fd_ = kInvalidSocket; return; }
    platform::setNonBlocking(fd_, true);
}
Wakeup::~Wakeup() { platform::closeSocket(fd_); }
void Wakeup::notify() {
    if (fd_ == kInvalidSocket) return;
    char b = 1;
    ::send(fd_, &b, 1, 0);
}
void Wakeup::drain() {
    if (fd_ == kInvalidSocket) return;
    char buf[64];
    while (::recv(fd_, buf, sizeof(buf), 0) > 0) {}
}
#else
Wakeup::Wakeup() { fd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC); }
Wakeup::~Wakeup() { if (fd_ >= 0) ::close(fd_); }
void Wakeup::notify() {
    if (fd_ < 0) return;
    uint64_t one = 1;
    ssize_t r = ::write(fd_, &one, sizeof(one));
    (void)r;
}
void Wakeup::drain() {
    if (fd_ < 0) return;
    uint64_t v;
    while (::read(fd_, &v, sizeof(v)) > 0) {}
}
#endif

} // namespace arena::net
