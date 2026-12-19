#pragma once
// Minimal asynchronous Redis client (RESP2; also works with Valkey) on Boost.Asio. No external library.
//  * one TCP connection, pipelined commands, automatic reconnect with backoff
//  * AUTH (user/password) and SELECT on connect
//  * subscriber mode: setSubscriptions() before start(); messages are delivered to a callback
//  * commands issued while disconnected fail immediately (no unbounded buffering); in-flight commands
//    fail when the connection drops or a command exceeds commandTimeoutMs
// Callbacks run on the client's strand (an IO thread). Post to your own thread if needed.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/asio.hpp>

namespace vc::cluster {
namespace asio = boost::asio;

struct Reply {
    enum class Type { Nil, Status, Error, Int, Str, Array };
    Type type = Type::Nil;
    std::string str; // Status, Error, Str
    int64_t num = 0;  // Int
    std::vector<Reply> arr;
    bool isErr() const { return type == Type::Error; }
    bool isNil() const { return type == Type::Nil; }
    bool isStr() const { return type == Type::Str || type == Type::Status; }
    static Reply error(std::string msg) { Reply r; r.type = Type::Error; r.str = std::move(msg); return r; }
};

// RESP2 parser. Returns a reply and sets `consumed` when a full reply is available, nullopt if more data is needed.
// Throws std::runtime_error on protocol violations.
std::optional<Reply> parseReply(std::string_view data, size_t& consumed);
std::string encodeCommand(const std::vector<std::string>& args);

struct RedisOptions {
    std::string host = "127.0.0.1";
    int port = 6379;
    std::string user, password; // AUTH [user] password when password is set
    int db = 0;
    int connectTimeoutMs = 2000;
    int commandTimeoutMs = 3000;
};

class Redis : public std::enable_shared_from_this<Redis> {
public:
    using Cb = std::function<void(Reply)>;
    using MsgCb = std::function<void(const std::string& channel, const std::string& message)>;

    static std::shared_ptr<Redis> create(asio::io_context& io, RedisOptions opt, std::string name) {
        return std::shared_ptr<Redis>(new Redis(io, std::move(opt), std::move(name)));
    }
    // Subscriber connection: must be called before start().
    void setSubscriptions(std::vector<std::string> channels, MsgCb onMessage);
    void onConnected(std::function<void()> f) { onConnected_ = std::move(f); } // after AUTH/SELECT(/SUBSCRIBE)
    void start();
    void stop();

    // Thread-safe. `cb` (optional) runs on the client's strand.
    void command(std::vector<std::string> args, Cb cb = {});
    // Blocking call for worker threads (never call it from the io_context that runs this client).
    Reply call(std::vector<std::string> args, int timeoutMs = 0);

    bool connected() const { return ready_.load(); }
    uint64_t reconnects() const { return reconnects_.load(); }
    uint64_t commandsTotal() const { return commands_.load(); }
    uint64_t errorsTotal() const { return errors_.load(); }
    const std::string& name() const { return name_; }

private:
    Redis(asio::io_context& io, RedisOptions opt, std::string name);
    struct Pending {
        Cb cb;
        std::chrono::steady_clock::time_point sent;
        bool internal = false; // handshake command
        bool ping = false;     // keep-alive on subscriber connections
    };
    void connect();
    void onConnect();
    void scheduleReconnect();
    void fail(const std::string& why);
    void enqueue(std::vector<std::string> args, Cb cb, bool internal);
    void flushWrites();
    void readMore();
    void handleReply(Reply r);
    void watchdog();

    asio::io_context& io_;
    asio::strand<asio::io_context::executor_type> strand_;
    asio::ip::tcp::resolver resolver_;
    asio::ip::tcp::socket socket_;
    asio::steady_timer retryTimer_, watchTimer_;
    RedisOptions opt_;
    std::string name_;
    std::vector<std::string> channels_;
    MsgCb onMessage_;
    std::function<void()> onConnected_;

    bool stopped_ = false, connecting_ = false, socketOpen_ = false, writing_ = false;
    std::atomic<bool> ready_{false};
    int handshakeLeft_ = 0;
    int backoffMs_ = 250;
    std::string outbuf_, writingBuf_;
    std::string inbuf_;
    std::array<char, 16384> rbuf_{};
    uint64_t gen_ = 0; // connection generation: handlers of an old connection are ignored
    std::deque<Pending> pending_;
    std::chrono::steady_clock::time_point connectStarted_, lastPing_;
    std::atomic<uint64_t> reconnects_{0}, commands_{0}, errors_{0};
    bool everConnected_ = false;
    bool loggedDown_ = false;
};

} // namespace vc::cluster
