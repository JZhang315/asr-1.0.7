// Connection.h - one TCP (or TLS) client connection owned by an IoLoop.
//
// Threading contract:
//   * send(), close(), abort(), isClosed(), peer(), id() : any thread
//   * everything else                                   : IoLoop thread only
#pragma once

#include "core/Platform.h"
#include "net/TlsContext.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace arena::net {

class IoLoop;
class Connection;

// Protocol layer plugs in here. One handler instance per connection.
class ConnectionHandler {
public:
    virtual ~ConnectionHandler() = default;
    // Called once the connection is usable (after the TLS handshake if any).
    virtual void onConnected(Connection& c) { (void)c; }
    // Called on the loop thread after new bytes were appended to `in`.
    // The handler must erase what it consumed from the front of `in`.
    virtual void onData(Connection& c, std::vector<uint8_t>& in) = 0;
    // Called on the loop thread when everything queued so far was handed to the
    // kernel. Lets a handler stream a large file chunk by chunk (web/HttpServer).
    virtual void onDrained(Connection& c) { (void)c; }
    // Called exactly once when the socket is gone.
    virtual void onClosed(Connection& c, const std::string& reason) { (void)c; (void)reason; }
};

class Connection : public std::enable_shared_from_this<Connection> {
public:
    struct Limits {
        size_t maxInBuffer   = 256 * 1024;
        size_t maxOutBuffer  = 1024 * 1024;
        int    idleTimeoutMs = 30000;        // no inbound bytes for this long -> close
        int    handshakeTimeoutMs = 10000;
        int    closeFlushTimeoutMs = 2000;   // graceful close waits this long for the send buffer
    };

    Connection(IoLoop& loop, socket_t fd, SSL* ssl, std::shared_ptr<ConnectionHandler> handler,
               uint64_t id, const Limits& limits);
    ~Connection();

    // ------------------------------------------------------------ any thread
    uint64_t id() const { return id_; }
    const std::string& peer() const { return peer_; }
    IoLoop& loop() { return loop_; }
    bool isTls() const { return ssl_ != nullptr; }
    bool isClosed() const { return closed_.load(); }
    int64_t lastActivityMs() const { return lastActivityMs_.load(); }
    int64_t connectedAtMs() const { return createdAtMs_; }
    size_t pendingOutBytes() const { return pendingOutBytes_.load(); }

    // Queues bytes for sending. Returns false if the connection is closed or
    // the outgoing buffer limit was exceeded (connection is then aborted).
    bool send(std::vector<uint8_t> frame);
    bool send(const uint8_t* data, size_t len);

    // Flushes queued data (bounded by closeFlushTimeoutMs) then closes.
    void close(const std::string& reason);
    // Closes immediately, dropping queued data.
    void abort(const std::string& reason);

    // Opaque slot for the protocol layer (e.g. session pointer). Loop thread only.
    void setUserData(void* p) { userData_ = p; }
    void* userData() const { return userData_; }

    // ------------------------------------------------------------ loop thread
    void start();                                 // register with poller, begin handshake
    void handleEvents(uint32_t events);
    void checkTimeouts(int64_t nowMs);
    void setIdleTimeoutMs(int ms) { limits_.idleTimeoutMs = ms; }
    // Outbound progress does not count as activity by default (a game client must send
    // heartbeats); a handler that streams a download reports it here.
    void noteActivity() { lastActivityMs_.store(platform::monotonicMs()); }

private:
    friend class IoLoop;   // IoLoop closes connections directly on its own thread at shutdown
    enum class State { Handshaking, Connected, Closed };

    void doHandshake();
    void doRead();
    void doWrite();
    void flushQueued();                           // move pending (thread-shared) -> outBuf (loop-owned)
    void doClose(const std::string& reason);
    void updateInterest();
    socket_t fd() const { return fd_; }

    IoLoop& loop_;
    socket_t fd_;
    SSL* ssl_;
    std::shared_ptr<ConnectionHandler> handler_;
    uint64_t id_;
    Limits limits_;
    std::string peer_;
    State state_;
    uint32_t interest_ = 0;
    bool registered_ = false;
    // OpenSSL on a non-blocking socket can need the *other* direction:
    //   SSL_do_handshake -> WANT_WRITE : hsWantWrite_
    //   SSL_read         -> WANT_WRITE : readWantsWrite_ (retry the read when writable)
    //   SSL_write        -> WANT_READ  : writeWantsRead_ (retry the write when readable)
    bool hsWantWrite_ = false;
    bool readWantsWrite_ = false;
    bool writeWantsRead_ = false;
    std::atomic<bool> closing_{false};
    int64_t closeDeadlineMs_ = 0;
    std::string closeReason_;
    int64_t createdAtMs_;
    std::atomic<int64_t> lastActivityMs_;
    std::atomic<bool> closed_{false};
    void* userData_ = nullptr;

    // inbound (loop thread only)
    std::vector<uint8_t> inBuf_;

    // outbound: pending_ is shared with sender threads, outBuf_ is loop-only.
    std::mutex outMu_;
    std::deque<std::vector<uint8_t>> pending_;
    bool flushScheduled_ = false;
    std::atomic<size_t> pendingOutBytes_{0};
    std::vector<uint8_t> outBuf_;
    size_t outPos_ = 0;
};

} // namespace arena::net
