#include "net/Session.h"

#include <cstring>

#include "common/Log.h"
#include "common/Time.h"
#include "net/Frame.h"
#include "net/NetMetrics.h"

#ifdef __linux__
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#endif

namespace vc::net {

Session::Session(asio::io_context& io, tcp::socket sock, ssl::context& ctx, uint64_t id, SessionHandler& h, SessionOptions opt)
    : io_(io), stream_(std::move(sock), ctx), strand_(asio::make_strand(io)), pingTimer_(strand_), handshakeTimer_(strand_),
      id_(id), handler_(h), opt_(opt) {
    boost::system::error_code ec;
    auto ep = stream_.lowest_layer().remote_endpoint(ec);
    if (!ec) {
        remoteIp_ = ep.address().to_string();
        remote_ = remoteIp_ + ":" + std::to_string(ep.port());
    }
    stream_.lowest_layer().set_option(tcp::no_delay(true), ec);
    stream_.lowest_layer().set_option(asio::socket_base::keep_alive(true), ec);
    startUs_ = time::monoUs();
    lastRecvUs_ = startUs_;
    lastRateUs_ = startUs_;
    NetMetrics::get().connections++;
}

Session::~Session() { NetMetrics::get().connections--; }

void Session::start() {
    asio::dispatch(strand_, [self = shared_from_this()] { self->doHandshake(); });
}

void Session::doHandshake() {
    handshakeTimer_.expires_after(std::chrono::seconds(opt_.handshakeTimeoutSec));
    handshakeTimer_.async_wait([self = shared_from_this()](boost::system::error_code ec) {
        if (!ec && !self->opened_) {
            NetMetrics::get().tlsHandshakeFailures++;
            self->doClose("tls handshake timeout");
        }
    });
    stream_.async_handshake(ssl::stream_base::server,
        asio::bind_executor(strand_, [self = shared_from_this()](boost::system::error_code ec) {
            self->handshakeTimer_.cancel();
            if (self->closed_) return;
            if (ec) {
                NetMetrics::get().tlsHandshakeFailures++;
                log::debug("session {} TLS handshake failed from {}: {}", self->id_, self->remote_, ec.message());
                self->doClose("tls handshake failed");
                return;
            }
            self->opened_ = true;
            NetMetrics::get().connects++;
            self->lastRecvUs_ = time::monoUs();
            self->handler_.onOpen(self);
            self->readHeader();
            self->schedulePing();
        }));
}

void Session::readHeader() {
    asio::async_read(stream_, asio::buffer(header_),
        asio::bind_executor(strand_, [self = shared_from_this()](boost::system::error_code ec, size_t n) {
            if (ec) { self->doClose(ec == asio::error::eof || ec == ssl::error::stream_truncated ? "peer closed" : "read error: " + ec.message()); return; }
            uint32_t len; uint16_t type;
            std::memcpy(&len, self->header_.data(), 4);
            std::memcpy(&type, self->header_.data() + 4, 2);
            if (len < 2 || len > self->opt_.maxFrameBytes) {
                NetMetrics::get().protocolErrors++;
                self->doClose("invalid frame length");
                return;
            }
            self->bytesIn_ += n;
            NetMetrics::get().bytesIn += n;
            self->readBody(len - 2, type);
        }));
}

void Session::readBody(uint32_t len, uint16_t type) {
    body_.resize(len);
    if (len == 0) { handleFrame(type, {}); readHeader(); return; }
    asio::async_read(stream_, asio::buffer(body_),
        asio::bind_executor(strand_, [self = shared_from_this(), type](boost::system::error_code ec, size_t n) {
            if (ec) { self->doClose("read error: " + ec.message()); return; }
            self->bytesIn_ += n;
            NetMetrics::get().bytesIn += n;
            self->handleFrame(type, std::move(self->body_));
            self->body_ = {};
            self->readHeader();
        }));
}

void Session::handleFrame(uint16_t type, std::string payload) {
    lastRecvUs_ = time::monoUs();
    NetMetrics::get().framesIn++;
    switch (type) {
    case PONG: {
        if (payload.size() < 12) break;
        ByteReader r(payload);
        uint32_t seq = r.u32();
        auto it = outstanding_.find(seq);
        if (it == outstanding_.end()) break;
        double rtt = static_cast<double>(lastRecvUs_ - it->second) / 1000.0;
        outstanding_.erase(it);
        if (lastRtt_ >= 0) {
            double j = jitterMs_.load();
            j += (std::abs(rtt - lastRtt_) - j) / 16.0; // RFC 3550 style
            jitterMs_ = j;
            NetMetrics::get().jitterWindow.add(std::abs(rtt - lastRtt_));
        }
        lastRtt_ = rtt;
        rttMs_ = rtt;
        double avg = rttAvgMs_.load();
        rttAvgMs_ = avg < 0 ? rtt : avg * 0.875 + rtt * 0.125;
        NetMetrics::get().rttWindow.add(rtt);
        return;
    }
    case CPING: {
        if (payload.size() < 12) break;
        ByteWriter w(20);
        w.bytes(std::string_view(payload).substr(0, 12));
        w.u64(time::monoUs());
        enqueue(makeFrame(CPONG, w.str()), false);
        return;
    }
    default:
        handler_.onFrame(id_, type, std::move(payload));
    }
}

void Session::send(uint16_t type, std::string payload) {
    if (closed_) return;
    auto frame = makeFrame(type, payload);
    asio::post(strand_, [self = shared_from_this(), f = std::move(frame)]() mutable { self->enqueue(std::move(f), false); });
}

void Session::sendSnapshot(std::string payload) {
    if (closed_) return;
    snapshotPending_.store(true, std::memory_order_release);
    auto frame = makeFrame(SNAPSHOT, payload);
    asio::post(strand_, [self = shared_from_this(), f = std::move(frame)]() mutable { self->enqueue(std::move(f), true); });
}

void Session::enqueue(std::string frame, bool snapshot) {
    if (closed_) return;
    if (snapshot) {
        if (hasSnapshot_) pending_ -= static_cast<int64_t>(snapshot_.size());
        snapshot_ = std::move(frame);
        hasSnapshot_ = true;
        pending_ += static_cast<int64_t>(snapshot_.size());
    } else {
        reliableBytes_ += frame.size();
        pending_ += static_cast<int64_t>(frame.size());
        reliable_.push_back(std::move(frame));
        if (reliableBytes_ > opt_.maxReliableQueueBytes) {
            NetMetrics::get().queueOverflows++;
            doClose("send queue overflow (slow client)");
            return;
        }
    }
    writeNext();
}

void Session::writeNext() {
    if (writing_ || closed_) return;
    if (reliable_.empty() && !hasSnapshot_) {
        if (closeAfterFlush_) doClose(closeReason_);
        return;
    }
    writeBuf_.clear();
    // Reliable frames first (spawn events must precede snapshots that reference them), batch up to 64 KiB.
    while (!reliable_.empty() && (writeBuf_.empty() || writeBuf_.size() + reliable_.front().size() <= 65536)) {
        reliableBytes_ -= reliable_.front().size();
        writeBuf_ += reliable_.front();
        reliable_.pop_front();
    }
    writeIncludesSnapshot_ = false;
    if (hasSnapshot_) {
        writeBuf_ += snapshot_;
        snapshot_.clear();
        hasSnapshot_ = false;
        writeIncludesSnapshot_ = true;
    }
    writing_ = true;
    asio::async_write(stream_, asio::buffer(writeBuf_),
        asio::bind_executor(strand_, [self = shared_from_this()](boost::system::error_code ec, size_t n) {
            self->writing_ = false;
            self->pending_ -= static_cast<int64_t>(n);
            self->bytesOut_ += n;
            NetMetrics::get().bytesOut += n;
            NetMetrics::get().framesOut++;
            if (self->writeIncludesSnapshot_ && !self->hasSnapshot_) self->snapshotPending_.store(false, std::memory_order_release);
            if (ec) { self->doClose("write error: " + ec.message()); return; }
            self->writeNext();
        }));
}

void Session::close(const std::string& reason) {
    asio::post(strand_, [self = shared_from_this(), reason] { self->doClose(reason); });
}

void Session::closeAfterFlush(const std::string& reason) {
    asio::post(strand_, [self = shared_from_this(), reason] {
        self->closeAfterFlush_ = true;
        self->closeReason_ = reason;
        if (!self->writing_ && self->reliable_.empty() && !self->hasSnapshot_) self->doClose(reason);
        // safety net
        auto t = std::make_shared<asio::steady_timer>(self->strand_, std::chrono::seconds(3));
        t->async_wait([self, t, reason](boost::system::error_code) { self->doClose(reason); });
    });
}

void Session::doClose(const std::string& reason) {
    if (closed_.exchange(true)) return;
    boost::system::error_code ec;
    pingTimer_.cancel();
    handshakeTimer_.cancel();
    stream_.lowest_layer().shutdown(tcp::socket::shutdown_both, ec);
    stream_.lowest_layer().close(ec);
    pending_ = 0;
    snapshotPending_ = false;
    if (opened_) {
        NetMetrics::get().disconnects++;
        handler_.onClose(id_, reason);
    }
}

void Session::schedulePing() {
    pingTimer_.expires_after(std::chrono::milliseconds(opt_.pingIntervalMs));
    pingTimer_.async_wait([self = shared_from_this()](boost::system::error_code ec) {
        if (ec || self->closed_) return;
        self->onPingTimer();
    });
}

void Session::onPingTimer() {
    uint64_t now = time::monoUs();
    if (now - lastRecvUs_ > static_cast<uint64_t>(opt_.idleTimeoutSec) * 1000000ULL) {
        NetMetrics::get().timeouts++;
        doClose("timeout");
        return;
    }
    // expire outstanding pings older than 10 s -> counted as lost
    for (auto it = outstanding_.begin(); it != outstanding_.end();) {
        if (now - it->second > 10000000ULL) { ++pingsLost_; NetMetrics::get().pongsLost++; it = outstanding_.erase(it); }
        else ++it;
    }
    while (outstanding_.size() > 32) { outstanding_.erase(outstanding_.begin()); ++pingsLost_; }
    ByteWriter w(12);
    w.u32(++pingSeq_);
    w.u64(now);
    outstanding_[pingSeq_] = now;
    ++pingsSent_;
    NetMetrics::get().pingsSent++;
    enqueue(makeFrame(PING, w.str()), false);
    if (closed_) return;
    {
        uint64_t resolved = pingsSent_ - outstanding_.size(); // answered + lost
        if (resolved > 0) lossPercent_ = 100.0 * static_cast<double>(pingsLost_) / static_cast<double>(resolved);
    }
    // per-session byte rates
    double dt = static_cast<double>(now - lastRateUs_) / 1e6;
    if (dt > 0.5) {
        uint64_t bi = bytesIn_, bo = bytesOut_;
        rxRate_ = static_cast<double>(bi - lastRateBytesIn_) / dt;
        txRate_ = static_cast<double>(bo - lastRateBytesOut_) / dt;
        lastRateBytesIn_ = bi; lastRateBytesOut_ = bo; lastRateUs_ = now;
    }
#ifdef __linux__
    {
        tcp_info ti{};
        socklen_t len = sizeof ti;
        if (getsockopt(stream_.lowest_layer().native_handle(), IPPROTO_TCP, TCP_INFO, &ti, &len) == 0)
            retrans_ = static_cast<int64_t>(ti.tcpi_total_retrans);
    }
#endif
    schedulePing();
}

SessionStatsView Session::stats() const {
    SessionStatsView v;
    v.rttMs = rttMs_;
    v.rttAvgMs = rttAvgMs_;
    v.jitterMs = jitterMs_;
    v.lossPercent = lossPercent_;
    v.rxBytesPerSec = rxRate_;
    v.txBytesPerSec = txRate_;
    v.pendingBytes = pending_;
    v.bytesIn = bytesIn_;
    v.bytesOut = bytesOut_;
    v.tcpRetrans = retrans_;
    v.connectedSec = static_cast<double>(time::monoUs() - startUs_) / 1e6;
    double r = v.rttAvgMs < 0 ? 0 : v.rttAvgMs;
    double l = v.lossPercent;
    if (r < 150 && l < 2) v.quality = "good";
    else if (r < 400 && l < 5) v.quality = "fair";
    else if (r < 1000 && l < 10) v.quality = "poor";
    else v.quality = "bad";
    return v;
}

} // namespace vc::net
