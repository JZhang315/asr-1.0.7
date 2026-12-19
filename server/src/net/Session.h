#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>

namespace vc::net {
namespace asio = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = asio::ip::tcp;

class Session;

// Callbacks invoked on IO threads. Implementations must be thread-safe (they post to the logic thread).
class SessionHandler {
public:
    virtual ~SessionHandler() = default;
    virtual void onOpen(const std::shared_ptr<Session>& s) = 0;
    virtual void onFrame(uint64_t sessionId, uint16_t type, std::string payload) = 0;
    virtual void onClose(uint64_t sessionId, const std::string& reason) = 0;
};

struct SessionOptions {
    size_t maxFrameBytes = 262144;
    size_t maxReliableQueueBytes = 1 << 20;
    int pingIntervalMs = 2000;
    int idleTimeoutSec = 45;
    int handshakeTimeoutSec = 10;
};

struct SessionStatsView {
    double rttMs = -1, rttAvgMs = -1, jitterMs = 0, lossPercent = 0;
    double rxBytesPerSec = 0, txBytesPerSec = 0;
    int64_t pendingBytes = 0;
    uint64_t bytesIn = 0, bytesOut = 0;
    int64_t tcpRetrans = -1;
    double connectedSec = 0;
    std::string quality = "good";
};

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(asio::io_context& io, tcp::socket sock, ssl::context& ctx, uint64_t id, SessionHandler& h, SessionOptions opt);
    ~Session();

    void start();
    uint64_t id() const { return id_; }
    const std::string& remote() const { return remote_; }
    const std::string& remoteIp() const { return remoteIp_; }

    // Thread-safe senders
    void send(uint16_t type, std::string payload);
    void sendSnapshot(std::string payload); // coalesced: replaces an unsent snapshot
    bool snapshotPending() const { return snapshotPending_.load(std::memory_order_acquire); }
    void close(const std::string& reason);
    void closeAfterFlush(const std::string& reason);

    SessionStatsView stats() const;
    double rttMs() const { return rttMs_.load(); }
    int64_t pendingBytes() const { return pending_.load(); }
    bool isClosed() const { return closed_.load(); }

private:
    void doHandshake();
    void readHeader();
    void readBody(uint32_t len, uint16_t type);
    void handleFrame(uint16_t type, std::string payload);
    void enqueue(std::string frame, bool snapshot);
    void writeNext();
    void doClose(const std::string& reason);
    void onPingTimer();
    void schedulePing();

    asio::io_context& io_;
    ssl::stream<tcp::socket> stream_;
    asio::strand<asio::io_context::executor_type> strand_;
    asio::steady_timer pingTimer_, handshakeTimer_;
    uint64_t id_;
    SessionHandler& handler_;
    SessionOptions opt_;
    std::string remote_, remoteIp_;

    std::array<char, 6> header_{};
    std::string body_;

    std::deque<std::string> reliable_;
    std::string snapshot_;
    bool hasSnapshot_ = false;
    std::string writeBuf_;
    bool writing_ = false;
    bool writeIncludesSnapshot_ = false;
    size_t reliableBytes_ = 0;
    bool closeAfterFlush_ = false;
    std::string closeReason_;
    bool opened_ = false;

    std::atomic<bool> snapshotPending_{false};
    std::atomic<bool> closed_{false};
    std::atomic<int64_t> pending_{0};
    std::atomic<uint64_t> bytesIn_{0}, bytesOut_{0};
    std::atomic<double> rttMs_{-1}, rttAvgMs_{-1}, jitterMs_{0}, lossPercent_{0};
    std::atomic<double> rxRate_{0}, txRate_{0};
    std::atomic<int64_t> retrans_{-1};

    // ping bookkeeping (strand only)
    uint32_t pingSeq_ = 0;
    std::map<uint32_t, uint64_t> outstanding_; // seq -> sent time us
    uint64_t pingsSent_ = 0, pingsLost_ = 0;
    double lastRtt_ = -1;
    uint64_t lastRecvUs_ = 0;
    uint64_t lastRateBytesIn_ = 0, lastRateBytesOut_ = 0, lastRateUs_ = 0;
    uint64_t startUs_ = 0;
};

} // namespace vc::net
