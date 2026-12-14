#include "net/Acceptor.h"
#include "core/Logger.h"
#include "core/Stats.h"

#include <chrono>

namespace arena::net {

Acceptor::Acceptor(std::vector<IoLoop*> loops, int maxConnections)
    : loops_(std::move(loops)), maxConnections_(maxConnections) {}

Acceptor::~Acceptor() { stop(); }

bool Acceptor::addListener(const ListenerConfig& cfg, std::string* err) {
    socket_t fd = platform::listenTcp(cfg.bindAddress, cfg.port, cfg.backlog, err);
    if (fd == kInvalidSocket) return false;
    auto l = std::make_unique<Listener>();
    l->cfg = cfg;
    l->fd = fd;
    if (!poller_.add(fd, PollIn, l.get())) {
        if (err) *err = "poller add failed";
        platform::closeSocket(fd);
        return false;
    }
    LOG_INFO() << "listening [" << cfg.name << "] on " << cfg.bindAddress << ":" << cfg.port << (cfg.tls ? " (TLS)" : " (plain)");
    listeners_.push_back(std::move(l));
    return true;
}

void Acceptor::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread([this] { run(); });
}

void Acceptor::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
    for (auto& l : listeners_) {
        poller_.remove(l->fd);
        platform::closeSocket(l->fd);
        l->fd = kInvalidSocket;
    }
    listeners_.clear();
}

size_t Acceptor::totalConnections() const {
    size_t n = 0;
    for (auto* l : loops_) n += l->connectionCount();
    return n;
}

void Acceptor::run() {
    platform::setThreadName("acceptor");
    std::vector<PollEvent> evs;
    while (running_.load()) {
        int n = poller_.wait(evs, 16, 500);
        if (n < 0) {
            LOG_ERROR() << "acceptor poll failed: " << platform::errorString(platform::lastError());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        for (auto& e : evs) {
            if (e.events & PollIn) acceptAll(*static_cast<Listener*>(e.ud));
        }
    }
}

void Acceptor::acceptAll(Listener& l) {
    for (int i = 0; i < 256; ++i) {
        sockaddr_in addr{};
#ifdef _WIN32
        int alen = sizeof(addr);
        socket_t s = ::accept(l.fd, (sockaddr*)&addr, &alen);
#else
        socklen_t alen = sizeof(addr);
        socket_t s = ::accept4(l.fd, (sockaddr*)&addr, &alen, SOCK_NONBLOCK | SOCK_CLOEXEC);
#endif
        if (s == kInvalidSocket) {
            int err = platform::lastError();
            if (platform::wouldBlock(err) || platform::isInterrupted(err)) return;
#ifndef _WIN32
            if (err == EMFILE || err == ENFILE) {
                LOG_WARN() << "accept: out of file descriptors (raise ulimit -n)";
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
                return;
            }
#endif
            LOG_ERROR() << "accept on [" << l.cfg.name << "] failed: " << platform::errorString(err);
            return;
        }
        Stats::instance().connectionsAccepted.fetch_add(1);
        if (maxConnections_ > 0 && (int)totalConnections() >= maxConnections_) {
            Stats::instance().connectionsRejected.fetch_add(1);
            platform::closeSocket(s);
            continue;
        }
        platform::setNonBlocking(s, true);
        platform::setNoDelay(s, true);
        platform::setKeepAlive(s, true);
        std::shared_ptr<ConnectionHandler> handler = l.cfg.handlerFactory ? l.cfg.handlerFactory() : nullptr;
        if (!handler) {
            platform::closeSocket(s);
            continue;
        }
        IoLoop* loop = loops_[nextLoop_++ % loops_.size()];
        loop->adopt(s, l.cfg.tls, std::move(handler), l.cfg.limits);
    }
}

} // namespace arena::net
