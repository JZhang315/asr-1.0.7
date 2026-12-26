#pragma once
#include <boost/asio.hpp>
#include <functional>
#include <memory>
#include <string>

#include "net/tls.hpp"
#include "net/util.hpp"

namespace wf {

namespace asio = boost::asio;
using asio::ip::tcp;

// One TCP connection carrying newline-delimited JSON objects. Used on every
// link: client <-> coordinator, client <-> match server, and between services.
// With a certificate it finds out by itself whether the other side wants to encrypt.
// Not thread safe: only the network thread may touch it. Match workers go
// through PlayerLink.
class LineConn : public std::enable_shared_from_this<LineConn> {
 public:
  struct Limits {
    std::size_t maxLine = 4096;
    std::size_t maxQueuedBytes = 1 << 20;  // a peer that reads too slowly is dropped
    double messagesPerSecond = 40;         // 0 disables rate limiting
    double burst = 80;
    std::chrono::seconds idle{40};         // clients ask for a sign of life far more often
  };
  static Limits internalLimits() { return {1 << 20, 16 << 20, 0, 0, std::chrono::seconds(10)}; }

  using OnMessage = std::function<void(const json::object&)>;
  using OnClose = std::function<void()>;

  // `tls`: what to encrypt with if the peer wants to, or null. It has to outlive the connection's
  // first message. `mustEncrypt`: turn away those who do not.
  LineConn(tcp::socket socket, Limits limits, const TlsServer* tls = nullptr, bool mustEncrypt = false);
  // The one that dials: encrypt from the start. Call before start().
  void encrypt(const TlsClient& tls, const std::string& host);

  void start(OnMessage onMessage, OnClose onClose);
  void setIdleLimit(std::chrono::seconds idle);
  void send(const json::object& message) { sendLine(toLine(message)); }
  void sendLine(std::string line);  // already serialized, newline included
  static std::string toLine(const json::object& message) { return json::serialize(message) + '\n'; }
  void close();            // onClose always runs later, exactly once
  void closeAfterFlush();  // ignore further input, deliver what is queued, then close
  bool isOpen() const { return !closed_ && !closing_; }
  bool isEncrypted() const { return ssl_ != nullptr; }

 private:
  void read();
  void onReadable();
  bool settleEncryption();
  void readEncrypted();
  void take(const char* data, std::size_t size);
  void takeLines();
  void handleLine(std::string_view line);
  void write();
  void writeEncrypted();
  void written();
  void whenWritable(void (LineConn::*next)());
  void finishSending();
  void logDrop(std::string_view reason);
  void armIdleTimer();
  bool withinRate();

  tcp::socket socket_;
  asio::steady_timer idleTimer_;
  Limits limits_;
  std::string inbox_;
  std::string outbox_;   // waiting to be written, any number of lines
  std::string writing_;  // on its way out
  std::size_t written_ = 0;       // of it, when encrypted
  const TlsServer* tls_;
  bool mustEncrypt_;
  bool undecided_;                // whether to encrypt: the first byte will tell
  bool writeWaitsForPeer_ = false;  // both sides still have to agree on keys
  SslPtr ssl_;
  bool writeActive_ = false;
  Clock::time_point lastHeard_ = Clock::now();
  double allowance_;
  Clock::time_point lastRefill_ = Clock::now();
  OnMessage onMessage_;
  OnClose onClose_;
  bool closing_ = false;
  bool closed_ = false;
};

// Which running game client a connection comes from, and a number that rises with each of its
// connections. On a bad network a client may give up on a connection whose first message is
// still under way. That one must not push out the newer connection when it finally arrives.
struct Origin {
  std::string client;  // empty if the client does not say
  std::int64_t attempt = 0;

  static Origin of(const json::object& firstMessage);
  bool sameClient(const Origin& other) const { return !client.empty() && client == other.client; }
  bool isOlderThan(const Origin& other) const { return sameClient(other) && attempt < other.attempt; }
};

class Listener {
 public:
  using OnAccept = std::function<void(tcp::socket)>;
  Listener(asio::io_context& io, const std::string& address, unsigned short port, OnAccept onAccept);
  unsigned short port() const { return acceptor_.local_endpoint().port(); }
  void stop();

 private:
  void accept();
  tcp::acceptor acceptor_;
  asio::steady_timer retry_;
  OnAccept onAccept_;
};

json::object errorMessage(std::string_view code);

}  // namespace wf
