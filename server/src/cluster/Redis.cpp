#include "cluster/Redis.h"

#include <charconv>
#include <future>
#include <stdexcept>

#include "common/Log.h"

namespace vc::cluster {

namespace {
constexpr int64_t kMaxBulk = 64LL * 1024 * 1024;
constexpr int64_t kMaxArray = 1'000'000;

bool parseInt(std::string_view s, int64_t& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc() && p == s.data() + s.size();
}

// Parses one reply starting at `pos`. Returns false if the data is incomplete.
bool parseAt(std::string_view d, size_t& pos, Reply& out, int depth) {
    if (depth > 8) throw std::runtime_error("RESP nesting too deep");
    if (pos >= d.size()) return false;
    size_t eol = d.find("\r\n", pos + 1);
    if (eol == std::string_view::npos) {
        if (d.size() - pos > 1024 * 1024) throw std::runtime_error("RESP line too long");
        return false;
    }
    char t = d[pos];
    std::string_view line = d.substr(pos + 1, eol - pos - 1);
    size_t next = eol + 2;
    switch (t) {
    case '+': out.type = Reply::Type::Status; out.str = std::string(line); pos = next; return true;
    case '-': out.type = Reply::Type::Error; out.str = std::string(line); pos = next; return true;
    case ':':
        out.type = Reply::Type::Int;
        if (!parseInt(line, out.num)) throw std::runtime_error("RESP bad integer");
        pos = next;
        return true;
    case '$': {
        int64_t n = 0;
        if (!parseInt(line, n) || n < -1 || n > kMaxBulk) throw std::runtime_error("RESP bad bulk length");
        if (n == -1) { out.type = Reply::Type::Nil; pos = next; return true; }
        if (d.size() < next + static_cast<size_t>(n) + 2) return false;
        out.type = Reply::Type::Str;
        out.str = std::string(d.substr(next, static_cast<size_t>(n)));
        pos = next + static_cast<size_t>(n) + 2;
        return true;
    }
    case '*': {
        int64_t n = 0;
        if (!parseInt(line, n) || n < -1 || n > kMaxArray) throw std::runtime_error("RESP bad array length");
        if (n == -1) { out.type = Reply::Type::Nil; pos = next; return true; }
        out.type = Reply::Type::Array;
        out.arr.clear();
        out.arr.resize(static_cast<size_t>(n));
        size_t p = next;
        for (auto& e : out.arr)
            if (!parseAt(d, p, e, depth + 1)) return false;
        pos = p;
        return true;
    }
    default: throw std::runtime_error("RESP unknown type byte");
    }
}
} // namespace

std::optional<Reply> parseReply(std::string_view data, size_t& consumed) {
    size_t pos = 0;
    Reply r;
    if (!parseAt(data, pos, r, 0)) return std::nullopt;
    consumed = pos;
    return r;
}

std::string encodeCommand(const std::vector<std::string>& args) {
    std::string s = "*" + std::to_string(args.size()) + "\r\n";
    for (auto& a : args) {
        s += "$" + std::to_string(a.size()) + "\r\n";
        s += a;
        s += "\r\n";
    }
    return s;
}

Redis::Redis(asio::io_context& io, RedisOptions opt, std::string name)
    : io_(io), strand_(asio::make_strand(io)), resolver_(strand_), socket_(strand_), retryTimer_(strand_), watchTimer_(strand_),
      opt_(std::move(opt)), name_(std::move(name)) {}

void Redis::setSubscriptions(std::vector<std::string> channels, MsgCb onMessage) {
    channels_ = std::move(channels);
    onMessage_ = std::move(onMessage);
}

void Redis::start() {
    asio::post(strand_, [self = shared_from_this()] {
        self->connect();
        self->watchdog();
    });
}

void Redis::stop() {
    asio::post(strand_, [self = shared_from_this()] {
        self->stopped_ = true;
        self->retryTimer_.cancel();
        self->watchTimer_.cancel();
        self->fail("stopped");
    });
}

void Redis::connect() {
    if (stopped_) return;
    uint64_t g = ++gen_;
    connecting_ = true;
    connectStarted_ = std::chrono::steady_clock::now();
    resolver_.async_resolve(opt_.host, std::to_string(opt_.port),
        [self = shared_from_this(), g](boost::system::error_code ec, asio::ip::tcp::resolver::results_type res) {
            if (g != self->gen_ || self->stopped_) return;
            if (ec) { self->connecting_ = false; self->fail("resolve: " + ec.message()); return; }
            asio::async_connect(self->socket_, res, [self, g](boost::system::error_code ec2, const asio::ip::tcp::endpoint&) {
                if (g != self->gen_ || self->stopped_) return;
                if (ec2) {
                    self->connecting_ = false;
                    self->socketOpen_ = true; // so that fail() cleans up and schedules a retry
                    self->fail("connect: " + ec2.message());
                    return;
                }
                self->onConnect();
            });
        });
}

void Redis::onConnect() {
    connecting_ = false;
    socketOpen_ = true;
    boost::system::error_code ec;
    socket_.set_option(asio::ip::tcp::no_delay(true), ec);
    socket_.set_option(asio::socket_base::keep_alive(true), ec);
    inbuf_.clear();
    handshakeLeft_ = 0;
    if (!opt_.password.empty()) {
        std::vector<std::string> a{"AUTH"};
        if (!opt_.user.empty()) a.push_back(opt_.user);
        a.push_back(opt_.password);
        enqueue(std::move(a), {}, true);
        ++handshakeLeft_;
    }
    if (opt_.db != 0) {
        enqueue({"SELECT", std::to_string(opt_.db)}, {}, true);
        ++handshakeLeft_;
    }
    {
        // name the connection (visible in CLIENT LIST) – ignore errors from old servers
        enqueue({"CLIENT", "SETNAME", name_}, {}, true);
        ++handshakeLeft_;
    }
    if (!channels_.empty()) {
        std::vector<std::string> a{"SUBSCRIBE"};
        for (auto& c : channels_) a.push_back(c);
        std::string cmd = encodeCommand(a);
        outbuf_ += cmd;
        for (size_t i = 0; i < channels_.size(); ++i) {
            pending_.push_back(Pending{{}, std::chrono::steady_clock::now(), true});
            ++handshakeLeft_;
        }
        flushWrites();
    }
    readMore();
}

void Redis::enqueue(std::vector<std::string> args, Cb cb, bool internal) {
    outbuf_ += encodeCommand(args);
    pending_.push_back(Pending{std::move(cb), std::chrono::steady_clock::now(), internal});
    if (!internal) ++commands_;
    flushWrites();
}

void Redis::command(std::vector<std::string> args, Cb cb) {
    asio::post(strand_, [self = shared_from_this(), args = std::move(args), cb = std::move(cb)]() mutable {
        if (!self->ready_ || !self->socketOpen_ || !self->channels_.empty()) {
            ++self->errors_;
            if (cb) cb(Reply::error(self->channels_.empty() ? "ERR not connected" : "ERR subscriber connection"));
            return;
        }
        self->enqueue(std::move(args), std::move(cb), false);
    });
}

Reply Redis::call(std::vector<std::string> args, int timeoutMs) {
    auto prom = std::make_shared<std::promise<Reply>>();
    auto fut = prom->get_future();
    command(std::move(args), [prom](Reply r) { prom->set_value(std::move(r)); });
    int t = timeoutMs > 0 ? timeoutMs : opt_.commandTimeoutMs + 500;
    if (fut.wait_for(std::chrono::milliseconds(t)) != std::future_status::ready) return Reply::error("ERR timeout");
    return fut.get();
}

void Redis::flushWrites() {
    if (writing_ || outbuf_.empty() || !socketOpen_) return;
    writing_ = true;
    writingBuf_.swap(outbuf_);
    outbuf_.clear();
    uint64_t g = gen_;
    asio::async_write(socket_, asio::buffer(writingBuf_), [self = shared_from_this(), g](boost::system::error_code ec, size_t) {
        self->writing_ = false;
        self->writingBuf_.clear();
        if (g != self->gen_) return;
        if (ec) { self->fail("write: " + ec.message()); return; }
        self->flushWrites();
    });
}

void Redis::readMore() {
    uint64_t g = gen_;
    socket_.async_read_some(asio::buffer(rbuf_), [self = shared_from_this(), g](boost::system::error_code ec, size_t n) {
        if (g != self->gen_) return;
        if (ec) { self->fail(ec == asio::error::eof ? "connection closed by server" : "read: " + ec.message()); return; }
        self->inbuf_.append(self->rbuf_.data(), n);
        size_t off = 0;
        try {
            for (;;) {
                size_t used = 0;
                auto r = parseReply(std::string_view(self->inbuf_).substr(off), used);
                if (!r) break;
                off += used;
                self->handleReply(std::move(*r));
                if (g != self->gen_) return; // handler failed the connection
            }
        } catch (const std::exception& e) {
            self->fail(std::string("protocol error: ") + e.what());
            return;
        }
        self->inbuf_.erase(0, off);
        self->readMore();
    });
}

void Redis::handleReply(Reply r) {
    // pub/sub push
    if (!channels_.empty() && r.type == Reply::Type::Array && r.arr.size() >= 3 && r.arr[0].str == "message") {
        if (onMessage_) {
            try { onMessage_(r.arr[1].str, r.arr[2].str); } catch (const std::exception& e) { log::error("redis {}: message handler: {}", name_, e.what()); }
        }
        return;
    }
    if (pending_.empty()) { fail("unexpected reply"); return; }
    Pending p = std::move(pending_.front());
    pending_.pop_front();
    if (p.ping) return;
    if (p.internal) {
        bool setname = r.isErr() && r.str.find("CLIENT") != std::string::npos;
        if (r.isErr() && !setname) {
            log::error("redis {}: handshake failed: {}", name_, r.str);
            fail("handshake: " + r.str);
            return;
        }
        if (--handshakeLeft_ == 0) {
            ready_ = true;
            backoffMs_ = 250;
            if (!everConnected_ || loggedDown_) log::info("redis {}: connected to {}:{}", name_, opt_.host, opt_.port);
            everConnected_ = true;
            loggedDown_ = false;
            if (onConnected_) {
                try { onConnected_(); } catch (const std::exception& e) { log::error("redis {}: onConnected: {}", name_, e.what()); }
            }
        }
        return;
    }
    if (r.isErr()) ++errors_;
    if (p.cb) {
        try { p.cb(std::move(r)); } catch (const std::exception& e) { log::error("redis {}: callback: {}", name_, e.what()); }
    }
}

void Redis::fail(const std::string& why) {
    bool wasUp = ready_.load();
    if (!socketOpen_ && !connecting_ && why != "stopped") {
        // already down (e.g. resolve failure): just make sure a retry is scheduled
        if (!stopped_) scheduleReconnect();
        return;
    }
    ++gen_;
    ready_ = false;
    socketOpen_ = false;
    connecting_ = false;
    boost::system::error_code ec;
    socket_.shutdown(asio::ip::tcp::socket::shutdown_both, ec);
    socket_.close(ec);
    resolver_.cancel();
    inbuf_.clear();
    outbuf_.clear();
    auto pend = std::move(pending_);
    pending_.clear();
    for (auto& p : pend)
        if (!p.internal && p.cb) {
            ++errors_;
            try { p.cb(Reply::error("ERR connection lost: " + why)); } catch (...) {}
        }
    if (stopped_) return;
    if (wasUp || !loggedDown_) {
        log::warn("redis {}: {}:{} unavailable ({}), retrying", name_, opt_.host, opt_.port, why);
        loggedDown_ = true;
    }
    scheduleReconnect();
}

void Redis::scheduleReconnect() {
    if (stopped_) return;
    ++reconnects_;
    retryTimer_.expires_after(std::chrono::milliseconds(backoffMs_));
    backoffMs_ = std::min(backoffMs_ * 2, 5000);
    retryTimer_.async_wait([self = shared_from_this()](boost::system::error_code ec) {
        if (ec || self->stopped_ || self->socketOpen_ || self->connecting_) return;
        self->connect();
    });
}

void Redis::watchdog() {
    if (stopped_) return;
    auto now = std::chrono::steady_clock::now();
    if (connecting_ && now - connectStarted_ > std::chrono::milliseconds(opt_.connectTimeoutMs)) {
        socketOpen_ = true; // make fail() close + retry
        fail("connect timeout");
    } else if (socketOpen_ && !pending_.empty() && now - pending_.front().sent > std::chrono::milliseconds(opt_.commandTimeoutMs)) {
        fail("command timeout");
    }
    if (ready_ && !channels_.empty() && socketOpen_ && now - lastPing_ > std::chrono::seconds(10)) {
        lastPing_ = now;
        outbuf_ += encodeCommand({"PING"});
        pending_.push_back(Pending{{}, now, false, true});
        flushWrites();
    }
    watchTimer_.expires_after(std::chrono::milliseconds(250));
    watchTimer_.async_wait([self = shared_from_this()](boost::system::error_code ec) {
        if (!ec) self->watchdog();
    });
}

} // namespace vc::cluster
