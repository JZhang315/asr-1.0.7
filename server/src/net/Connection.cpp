#include "net/Connection.h"
#include "net/IoLoop.h"
#include "core/Logger.h"
#include "core/Stats.h"

#include <algorithm>
#include <climits>

namespace arena::net {

Connection::Connection(IoLoop& loop, socket_t fd, SSL* ssl, std::shared_ptr<ConnectionHandler> handler,
                       uint64_t id, const Limits& limits)
    : loop_(loop), fd_(fd), ssl_(ssl), handler_(std::move(handler)), id_(id), limits_(limits),
      state_(ssl ? State::Handshaking : State::Connected),
      createdAtMs_(platform::monotonicMs()), lastActivityMs_(createdAtMs_) {
    peer_ = platform::peerAddress(fd);
}

Connection::~Connection() {
    if (!closed_.load()) {
        TlsContext::freeSession(ssl_);
        platform::closeSocket(fd_);
    }
}

// ---------------------------------------------------------------- any thread

bool Connection::send(const uint8_t* data, size_t len) {
    return send(std::vector<uint8_t>(data, data + len));
}

bool Connection::send(std::vector<uint8_t> frame) {
    if (closed_.load() || closing_.load()) return false;
    if (frame.empty()) return true;
    bool schedule = false;
    bool overflow = false;
    {
        std::lock_guard<std::mutex> lk(outMu_);
        // fetch_add/fetch_sub on both sides: doWrite() subtracts on the loop
        // thread without taking outMu_, so a load/store pair here would race.
        size_t total = pendingOutBytes_.fetch_add(frame.size()) + frame.size();
        if (total > limits_.maxOutBuffer) {
            pendingOutBytes_.fetch_sub(frame.size());
            overflow = true;
        } else {
            pending_.push_back(std::move(frame));
            if (!flushScheduled_) {
                flushScheduled_ = true;
                schedule = true;
            }
        }
    }
    if (overflow) {
        // The client is not draining (slow 3G link or stalled app). Dropping it
        // is better than growing memory: it will reconnect and get a fresh snapshot.
        Stats::instance().sendBufferOverflows.fetch_add(1);
        abort("send buffer overflow");
        return false;
    }
    if (schedule) {
        auto self = shared_from_this();
        loop_.post([self] { self->flushQueued(); });
    }
    return true;
}

void Connection::close(const std::string& reason) {
    auto self = shared_from_this();
    loop_.post([self, reason] {
        if (self->state_ == State::Closed || self->closing_.load()) return;
        if (self->state_ != State::Connected) {        // handshake not done: nothing can be flushed
            self->doClose(reason);
            return;
        }
        self->closing_.store(true);
        self->closeReason_ = reason;
        self->closeDeadlineMs_ = platform::monotonicMs() + self->limits_.closeFlushTimeoutMs;
        self->flushQueued();                           // closes itself when the buffer is empty
    });
}

void Connection::abort(const std::string& reason) {
    auto self = shared_from_this();
    loop_.post([self, reason] { self->doClose(reason); });
}

// ---------------------------------------------------------------- loop thread

void Connection::start() {
    interest_ = PollIn;
    if (!loop_.poller().add(fd_, interest_, this)) {
        doClose("poller add failed: " + platform::errorString(platform::lastError()));
        return;
    }
    registered_ = true;
    if (state_ == State::Handshaking) {
        doHandshake();
    } else {
        handler_->onConnected(*this);
        if (state_ != State::Closed) flushQueued();
    }
}

void Connection::handleEvents(uint32_t ev) {
    if (state_ == State::Closed) return;

    if (state_ == State::Handshaking) {
        if (ev & (PollErr | PollHup)) {
            Stats::instance().tlsHandshakesFailed.fetch_add(1);
            doClose("connection closed during tls handshake");
            return;
        }
        doHandshake();
        return;   // level-triggered: any pending application data triggers the next event
    }

    if (ev & PollIn) {
        doRead();
        if (state_ == State::Closed) return;
        if (writeWantsRead_) doWrite();          // SSL_write was waiting for inbound bytes
        if (state_ == State::Closed) return;
    }
    if (ev & PollOut) {
        if (readWantsWrite_) doRead();           // SSL_read was waiting to flush
        if (state_ == State::Closed) return;
        doWrite();
        if (state_ == State::Closed) return;
    }
    if (ev & (PollErr | PollHup)) {
        int soerr = 0;
#ifdef _WIN32
        int len = sizeof(soerr);
#else
        socklen_t len = sizeof(soerr);
#endif
        getsockopt(fd_, SOL_SOCKET, SO_ERROR, (char*)&soerr, &len);
        doClose(soerr ? ("socket error: " + platform::errorString(soerr)) : "peer hung up");
    }
}

void Connection::checkTimeouts(int64_t now) {
    if (state_ == State::Closed) return;
    if (state_ == State::Handshaking && now - createdAtMs_ > limits_.handshakeTimeoutMs) {
        Stats::instance().timeouts.fetch_add(1);
        Stats::instance().tlsHandshakesFailed.fetch_add(1);
        doClose("tls handshake timeout");
        return;
    }
    if (closing_.load() && now > closeDeadlineMs_) {
        doClose(closeReason_ + " (flush timeout)");
        return;
    }
    if (state_ == State::Connected && limits_.idleTimeoutMs > 0 && now - lastActivityMs_.load() > limits_.idleTimeoutMs) {
        Stats::instance().timeouts.fetch_add(1);
        doClose("idle timeout");
    }
}

void Connection::doHandshake() {
#if ARENA_HAS_TLS
    ERR_clear_error();
    int r = SSL_do_handshake(ssl_);
    if (r == 1) {
        state_ = State::Connected;
        hsWantWrite_ = false;
        lastActivityMs_.store(platform::monotonicMs());
        Stats::instance().tlsHandshakesOk.fetch_add(1);
        updateInterest();
        LOG_DEBUG() << "conn " << id_ << " " << peer_ << " tls " << SSL_get_version(ssl_) << " " << SSL_get_cipher(ssl_);
        handler_->onConnected(*this);
        if (state_ != State::Closed) flushQueued();
        return;
    }
    int e = SSL_get_error(ssl_, r);
    if (e == SSL_ERROR_WANT_READ) { hsWantWrite_ = false; updateInterest(); return; }
    if (e == SSL_ERROR_WANT_WRITE) { hsWantWrite_ = true; updateInterest(); return; }
    Stats::instance().tlsHandshakesFailed.fetch_add(1);
    std::string why;
    if (e == SSL_ERROR_SYSCALL) {
        int se = platform::lastError();
        why = se ? platform::errorString(se) : "unexpected eof";
    } else if (e == SSL_ERROR_ZERO_RETURN) {
        why = "closed by peer";
    } else {
        why = TlsContext::lastErrorString();
    }
    doClose("tls handshake failed: " + why);
#else
    doClose("tls not available in this build");
#endif
}

void Connection::doRead() {
    uint8_t tmp[16384];
    bool gotData = false;
    int64_t got = 0;
    for (int iter = 0; iter < 64; ++iter) {
        int n;
        if (ssl_) {
#if ARENA_HAS_TLS
            ERR_clear_error();
            n = SSL_read(ssl_, tmp, (int)sizeof(tmp));
            if (n <= 0) {
                int e = SSL_get_error(ssl_, n);
                if (e == SSL_ERROR_WANT_READ) { readWantsWrite_ = false; break; }
                if (e == SSL_ERROR_WANT_WRITE) { readWantsWrite_ = true; break; }
                if (e == SSL_ERROR_ZERO_RETURN) { doClose("peer closed"); return; }
                if (e == SSL_ERROR_SYSCALL) {
                    int se = platform::lastError();
                    if (se == 0) { doClose("peer closed"); return; }
                    if (platform::wouldBlock(se) || platform::isInterrupted(se)) break;
                    doClose("read error: " + platform::errorString(se));
                    return;
                }
                doClose("tls read error: " + TlsContext::lastErrorString());
                return;
            }
#else
            doClose("tls not available");
            return;
#endif
        } else {
            n = platform::recvBytes(fd_, tmp, (int)sizeof(tmp));
            if (n == 0) { doClose("peer closed"); return; }
            if (n < 0) {
                int se = platform::lastError();
                if (platform::wouldBlock(se) || platform::isInterrupted(se)) break;
                doClose("read error: " + platform::errorString(se));
                return;
            }
        }
        readWantsWrite_ = false;
        inBuf_.insert(inBuf_.end(), tmp, tmp + n);
        gotData = true;
        got += n;
        if (inBuf_.size() > limits_.maxInBuffer) {
            Stats::instance().protocolErrors.fetch_add(1);
            doClose("inbound buffer overflow");
            return;
        }
        if (n < (int)sizeof(tmp)) break;   // drained for now
    }
    if (gotData) {
        Stats::instance().bytesIn.fetch_add(got);
        lastActivityMs_.store(platform::monotonicMs());
        handler_->onData(*this, inBuf_);
        if (state_ == State::Closed) return;
    }
#if ARENA_HAS_TLS
    // Decrypted bytes may be buffered inside OpenSSL with nothing left in the
    // kernel; the poller would never tell us about those.
    if (ssl_ && SSL_pending(ssl_) > 0) {
        auto self = shared_from_this();
        loop_.post([self] { if (self->state_ == State::Connected) self->doRead(); });
    }
#endif
    updateInterest();
}

void Connection::flushQueued() {
    if (state_ == State::Closed) return;
    {
        std::lock_guard<std::mutex> lk(outMu_);
        flushScheduled_ = false;
        while (!pending_.empty()) {
            auto& f = pending_.front();
            outBuf_.insert(outBuf_.end(), f.begin(), f.end());
            pending_.pop_front();
        }
    }
    if (state_ == State::Connected) doWrite();
    else updateInterest();
}

void Connection::doWrite() {
    if (state_ != State::Connected) return;
    int64_t sent = 0;
    while (outPos_ < outBuf_.size()) {
        const uint8_t* p = outBuf_.data() + outPos_;
        size_t len = outBuf_.size() - outPos_;
        int chunk = (int)std::min(len, (size_t)(1 << 20));
        int n;
        if (ssl_) {
#if ARENA_HAS_TLS
            ERR_clear_error();
            n = SSL_write(ssl_, p, chunk);
            if (n <= 0) {
                int e = SSL_get_error(ssl_, n);
                if (e == SSL_ERROR_WANT_WRITE) { writeWantsRead_ = false; break; }   // PollOut via non-empty outBuf_
                if (e == SSL_ERROR_WANT_READ) { writeWantsRead_ = true; break; }     // retry when readable
                if (e == SSL_ERROR_SYSCALL) {
                    int se = platform::lastError();
                    if (platform::wouldBlock(se) || platform::isInterrupted(se)) { writeWantsRead_ = false; break; }
                    doClose("write error: " + platform::errorString(se));
                    return;
                }
                doClose("tls write error: " + TlsContext::lastErrorString());
                return;
            }
            writeWantsRead_ = false;
#else
            doClose("tls not available");
            return;
#endif
        } else {
            n = platform::sendBytes(fd_, p, chunk);
            if (n < 0) {
                int se = platform::lastError();
                if (platform::wouldBlock(se) || platform::isInterrupted(se)) break;
                doClose("write error: " + platform::errorString(se));
                return;
            }
        }
        outPos_ += (size_t)n;
        sent += n;
        pendingOutBytes_.fetch_sub((size_t)n);
    }
    if (sent) Stats::instance().bytesOut.fetch_add(sent);

    if (outPos_ >= outBuf_.size()) {
        outBuf_.clear();
        outPos_ = 0;
        if (closing_.load()) { doClose(closeReason_); return; }
        if (sent) handler_->onDrained(*this);      // may queue more: send() posts, it never re-enters doWrite()
        if (state_ == State::Closed) return;
    } else if (outPos_ > 64 * 1024) {
        outBuf_.erase(outBuf_.begin(), outBuf_.begin() + (std::ptrdiff_t)outPos_);
        outPos_ = 0;
    }
    updateInterest();
}

void Connection::updateInterest() {
    if (state_ == State::Closed || !registered_) return;
    uint32_t want = PollIn;
    bool dataToWrite = outPos_ < outBuf_.size() && !writeWantsRead_;   // a write blocked on WANT_READ must not spin on PollOut
    if (hsWantWrite_ || readWantsWrite_ || dataToWrite) want |= PollOut;
    if (want != interest_) {
        interest_ = want;
        loop_.poller().modify(fd_, want, this);
    }
}

void Connection::doClose(const std::string& reason) {
    if (state_ == State::Closed) return;
    state_ = State::Closed;
    closed_.store(true);
    if (registered_) {
        loop_.poller().remove(fd_);
        registered_ = false;
    }
#if ARENA_HAS_TLS
    if (ssl_) {
        if (SSL_is_init_finished(ssl_)) {
            ERR_clear_error();
            SSL_shutdown(ssl_);   // best effort close_notify; non-blocking so we never wait
        }
        TlsContext::freeSession(ssl_);
        ssl_ = nullptr;
    }
#endif
    platform::closeSocket(fd_);
    fd_ = kInvalidSocket;
    {
        std::lock_guard<std::mutex> lk(outMu_);
        pending_.clear();
    }
    outBuf_.clear();
    outPos_ = 0;
    pendingOutBytes_.store(0);
    LOG_DEBUG() << "conn " << id_ << " " << peer_ << " closed: " << reason;
    if (handler_) handler_->onClosed(*this, reason);
    loop_.onConnectionClosed(this);
}

} // namespace arena::net
