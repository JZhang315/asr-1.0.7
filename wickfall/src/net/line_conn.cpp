#include "net/line_conn.hpp"

#include "net/messages.hpp"
#include "net/usage.hpp"

#include <openssl/err.h>

#include <algorithm>
#include <array>
#include <utility>

namespace wf {

LineConn::LineConn(tcp::socket socket, Limits limits, const TlsServer* tls, bool mustEncrypt)
    : socket_(std::move(socket)),
      idleTimer_(socket_.get_executor()),
      limits_(limits),
      tls_(tls),
      mustEncrypt_(mustEncrypt),
      undecided_(tls != nullptr || mustEncrypt),
      allowance_(limits.burst) {
  boost::system::error_code ignored;
  socket_.set_option(tcp::no_delay(true), ignored);
  socket_.non_blocking(true, ignored);
}

void LineConn::encrypt(const TlsClient& tls, const std::string& host) { ssl_ = tls.connect(socket_.native_handle(), host); }

void LineConn::start(OnMessage onMessage, OnClose onClose) {
  onMessage_ = std::move(onMessage);
  onClose_ = std::move(onClose);
  armIdleTimer();
  read();
}

void LineConn::setIdleLimit(std::chrono::seconds idle) {
  limits_.idle = idle;
  lastHeard_ = Clock::now();
  if (!closed_) armIdleTimer();
}

// Messages only note the time. The timer is not touched for each one, which would
// cost a system call; when it goes off early, it sets itself again.
void LineConn::armIdleTimer() {
  idleTimer_.expires_at(lastHeard_ + limits_.idle);
  idleTimer_.async_wait([self = shared_from_this()](boost::system::error_code ec) {
    if (ec || self->closed_ || self->idleTimer_.expiry() > Clock::now()) return;
    if (Clock::now() - self->lastHeard_ >= self->limits_.idle)
      self->close();
    else
      self->armIdleTimer();
  });
}

// Wait for data, then read it into a buffer all connections share, so that idle
// ones hold no memory for it.
void LineConn::read() {
  socket_.async_wait(tcp::socket::wait_read, [self = shared_from_this()](boost::system::error_code ec) {
    if (self->closed_) return;
    if (ec)
      self->close();
    else
      self->onReadable();
  });
}

void LineConn::onReadable() {
  if (undecided_ && !settleEncryption()) return;
  if (ssl_ && !closing_) return readEncrypted();
  static thread_local std::array<char, 16384> chunk;
  boost::system::error_code ec;
  const std::size_t size = socket_.read_some(asio::buffer(chunk), ec);
  if (ec && ec != asio::error::would_block && ec != asio::error::try_again) return close();
  // While closing, keep swallowing input until the peer hangs up: closing a socket
  // with unread data resets it, which can destroy our final message in transit.
  if (!ec && !closing_) take(chunk.data(), size);
  if (!closed_) read();
}

void LineConn::take(const char* data, std::size_t size) {
  lastHeard_ = Clock::now();
  inbox_.append(data, size);
  takeLines();
}

// An encrypted connection begins with the byte 22, a message with a brace. False if there is
// nothing to read yet, or never will be.
bool LineConn::settleEncryption() {
  constexpr char kHandshake = 22;
  char first = 0;
  boost::system::error_code ec;
  const std::size_t size = socket_.receive(asio::buffer(&first, 1), tcp::socket::message_peek, ec);
  if (ec == asio::error::would_block || ec == asio::error::try_again) {
    read();
    return false;
  }
  if (ec || size == 0) {
    close();
    return false;
  }
  undecided_ = false;
  if (first == kHandshake && tls_ != nullptr) {
    ssl_ = tls_->accept(socket_.native_handle());
    if (!ssl_) close();
    return ssl_ != nullptr;
  }
  if (mustEncrypt_) {
    send(errorMessage("encryption_required"));
    closeAfterFlush();
  }
  return true;
}

// Also carries on with the handshake, for as long as that takes.
void LineConn::readEncrypted() {
  static thread_local std::array<char, 16384> chunk;
  do {
    ERR_clear_error();
    std::size_t size = 0;
    if (SSL_read_ex(ssl_.get(), chunk.data(), chunk.size(), &size) == 1) {
      take(chunk.data(), size);
      continue;
    }
    const int why = SSL_get_error(ssl_.get(), 0);
    if (why == SSL_ERROR_WANT_WRITE) return whenWritable(&LineConn::readEncrypted);
    if (why != SSL_ERROR_WANT_READ) {
      if (!SSL_is_server(ssl_.get()) && !SSL_is_init_finished(ssl_.get())) logLine("cannot encrypt: " + tlsError(), Level::Warning);
      return close();
    }
    break;
  } while (!closed_ && !closing_ && SSL_has_pending(ssl_.get()) == 1);  // the system does not tell of what we hold already
  if (closed_) return;
  if (writeWaitsForPeer_ && SSL_is_init_finished(ssl_.get())) {
    writeWaitsForPeer_ = false;
    writeEncrypted();
  }
  if (!closed_) read();
}

void LineConn::whenWritable(void (LineConn::*next)()) {
  socket_.async_wait(tcp::socket::wait_write, [self = shared_from_this(), next](boost::system::error_code ec) {
    if (self->closed_) return;
    if (ec) return self->close();
    (*self.*next)();
  });
}

void LineConn::takeLines() {
  std::size_t start = 0;
  while (!closed_ && !closing_) {
    const std::size_t end = inbox_.find('\n', start);
    if ((end == std::string::npos ? inbox_.size() : end) - start >= limits_.maxLine) {
      logDrop("line too long");
      send(errorMessage("line_too_long"));
      closeAfterFlush();
      break;
    }
    if (end == std::string::npos) break;
    handleLine(std::string_view(inbox_).substr(start, end - start));
    start = end + 1;
  }
  inbox_.erase(0, start);
}

bool LineConn::withinRate() {
  if (limits_.messagesPerSecond <= 0) return true;
  const auto now = Clock::now();
  const double elapsed = std::chrono::duration<double>(now - lastRefill_).count();
  lastRefill_ = now;
  allowance_ = std::min(limits_.burst, allowance_ + elapsed * limits_.messagesPerSecond);
  if (allowance_ < 1) return false;
  allowance_ -= 1;
  return true;
}

void LineConn::handleLine(std::string_view line) {
  if (!withinRate()) {
    logDrop("rate limit");
    send(errorMessage("rate_limited"));
    closeAfterFlush();
    return;
  }
  if (line.ends_with('\r')) line.remove_suffix(1);
  if (line.empty()) return;
  netTotals().received.fetch_add(1, std::memory_order_relaxed);
  boost::system::error_code ec;
  const json::value message = json::parse(line, ec);
  if (ec || !message.is_object()) {
    send(errorMessage("bad_json"));
    return;
  }
  onMessage_(message.get_object());
}

void LineConn::sendLine(std::string line) {
  if (closed_ || closing_) return;
  if (outbox_.empty())
    outbox_ = std::move(line);
  else
    outbox_ += line;
  if (outbox_.size() + writing_.size() > limits_.maxQueuedBytes) {
    logDrop("reads too slowly");
    close();
    return;
  }
  if (writeActive_) return;
  writeActive_ = true;
  // Not right away: whatever else is sent in this turn goes out with it.
  asio::post(socket_.get_executor(), [self = shared_from_this()] {
    if (!self->closed_) self->write();
  });
}

void LineConn::write() {
  writing_ = std::exchange(outbox_, {});
  netTotals().sentBytes.fetch_add(writing_.size(), std::memory_order_relaxed);
  written_ = 0;
  if (ssl_) return writeEncrypted();
  asio::async_write(socket_, asio::buffer(writing_),
                    [self = shared_from_this()](boost::system::error_code ec, std::size_t) {
                      if (self->closed_) return;
                      if (ec) return self->close();
                      self->written();
                    });
}

void LineConn::writeEncrypted() {
  while (written_ < writing_.size()) {
    ERR_clear_error();
    std::size_t size = 0;
    if (SSL_write_ex(ssl_.get(), writing_.data() + written_, writing_.size() - written_, &size) == 1) {
      written_ += size;
      continue;
    }
    const int why = SSL_get_error(ssl_.get(), 0);
    if (why == SSL_ERROR_WANT_WRITE) return whenWritable(&LineConn::writeEncrypted);
    if (why != SSL_ERROR_WANT_READ) return close();
    writeWaitsForPeer_ = true;  // readEncrypted() continues
    return;
  }
  written();
}

void LineConn::written() {
  writing_.clear();
  if (!outbox_.empty()) return write();
  writeActive_ = false;
  if (closing_) finishSending();
}

void LineConn::closeAfterFlush() {
  if (closed_ || closing_) return;
  closing_ = true;
  // Bounded, in case the peer never reads or never hangs up. Not re-armed.
  limits_.idle = std::min(limits_.idle, std::chrono::seconds(5));
  lastHeard_ = Clock::now();
  armIdleTimer();
  if (!writeActive_) finishSending();
}

// Everything is sent: signal the end and let the peer close first.
void LineConn::finishSending() {
  if (ssl_) SSL_shutdown(ssl_.get());  // so that the peer knows that nothing was cut off
  boost::system::error_code ec;
  socket_.shutdown(tcp::socket::shutdown_send, ec);
  if (ec) close();
}

void LineConn::logDrop(std::string_view reason) {
  netTotals().dropped.fetch_add(1, std::memory_order_relaxed);
  boost::system::error_code ec;
  const auto peer = socket_.remote_endpoint(ec);
  logLine("dropped " + (ec ? std::string("a connection") : peer.address().to_string()) + ": " + std::string(reason));
}

void LineConn::close() {
  if (closed_) return;
  closed_ = true;
  idleTimer_.cancel();
  boost::system::error_code ignored;
  socket_.shutdown(tcp::socket::shutdown_both, ignored);
  socket_.close(ignored);
  // Deferred so callers never see their own state change underneath them, and so
  // the handlers are not destroyed while one of them is running.
  asio::post(socket_.get_executor(), [self = shared_from_this()] {
    const auto onClose = std::exchange(self->onClose_, nullptr);
    self->onMessage_ = nullptr;
    if (onClose) onClose();
  });
}

Listener::Listener(asio::io_context& io, const std::string& address, unsigned short port, OnAccept onAccept)
    : acceptor_(io, tcp::endpoint(asio::ip::make_address(address), port)),
      retry_(io),
      onAccept_(std::move(onAccept)) {
  accept();
}

void Listener::stop() {
  boost::system::error_code ignored;
  acceptor_.close(ignored);
  retry_.cancel();
}

void Listener::accept() {
  acceptor_.async_accept([this](boost::system::error_code ec, tcp::socket socket) {
    if (ec == asio::error::operation_aborted) return;
    if (ec) {
      // Usually out of file descriptors: back off instead of spinning.
      logLine("accept failed: " + ec.message());
      retry_.expires_after(milliseconds(200));
      retry_.async_wait([this](boost::system::error_code waitError) {
        if (!waitError) accept();
      });
      return;
    }
    onAccept_(std::move(socket));
    accept();
  });
}

Origin Origin::of(const json::object& firstMessage) {
  return {getString(firstMessage, "client", 64).value_or(""), getInt(firstMessage, "attempt").value_or(0)};
}

json::object errorMessage(std::string_view code) { return {{"msg", wire::Error}, {"code", code}}; }

}  // namespace wf
