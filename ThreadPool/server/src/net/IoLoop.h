// IoLoop.h - one event loop = one thread = one poller. The server runs
// `io_threads` of these; the acceptor hands new sockets out round-robin.
#pragma once

#include "net/Connection.h"
#include "net/Poller.h"
#include "net/Wakeup.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace arena::net {

class IoLoop {
public:
    using Task = std::function<void()>;

    IoLoop(int index, TlsContext* tls);
    ~IoLoop();
    IoLoop(const IoLoop&) = delete;
    IoLoop& operator=(const IoLoop&) = delete;

    void start();
    void stop();      // asks the loop to exit; closes every connection with "server shutdown"
    void join();

    // Thread-safe: run `t` on the loop thread.
    void post(Task t);

    // Thread-safe: hand a freshly accepted socket to this loop.
    void adopt(socket_t fd, bool tls, std::shared_ptr<ConnectionHandler> handler, const Connection::Limits& limits);

    // Thread-safe: close every connection on this loop (used at shutdown).
    void closeAll(const std::string& reason);

    int index() const { return index_; }
    size_t connectionCount() const { return connCount_.load(); }
    bool inLoopThread() const { return std::this_thread::get_id() == threadId_; }
    Poller& poller() { return poller_; }

    // Loop-thread only. Called by Connection when it is fully closed.
    void onConnectionClosed(Connection* c);

private:
    void run();
    void runPosted();
    void sweepTimeouts(int64_t now);

    int index_;
    TlsContext* tls_;
    Poller poller_;
    Wakeup wakeup_;
    std::thread thread_;
    std::thread::id threadId_;
    std::atomic<bool> running_{false};

    std::mutex postMu_;
    std::vector<Task> posted_;
    bool wakePending_ = false;

    std::unordered_map<Connection*, std::shared_ptr<Connection>> conns_;
    std::vector<std::shared_ptr<Connection>> graveyard_;   // closed during this batch, freed after
    std::atomic<size_t> connCount_{0};
    std::atomic<uint64_t> nextConnId_;
    int64_t lastSweepMs_ = 0;
};

} // namespace arena::net
