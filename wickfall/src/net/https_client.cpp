#include "net/https_client.hpp"

#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <memory>

namespace wf {
namespace {

namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using boost::system::error_code;

constexpr std::chrono::seconds kTimeout{10};
constexpr std::size_t kMaxBody = 64 * 1024;

class Exchange : public std::enable_shared_from_this<Exchange> {
 public:
  Exchange(asio::io_context& io, asio::ssl::context& tls, const std::string& host, const std::string& target,
           HttpsClient::Done done)
      : resolver_(io), stream_(io, tls), host_(host), done_(std::move(done)) {
    request_.method(http::verb::get);
    request_.target(target);
    request_.version(11);
    request_.set(http::field::host, host);
    request_.set(http::field::user_agent, "wickfall-coordinator");
    request_.set(http::field::connection, "close");
    parser_.body_limit(kMaxBody);
  }

  void run(const std::string& port) {
    if (!SSL_set_tlsext_host_name(stream_.native_handle(), host_.c_str())) return fail("cannot set the server name");
    stream_.set_verify_callback(asio::ssl::host_name_verification(host_));
    resolver_.async_resolve(host_, port, [self = shared_from_this()](error_code ec, auto endpoints) {
      if (ec) return self->fail(ec.message());
      self->connect(endpoints);
    });
  }

 private:
  void connect(const asio::ip::tcp::resolver::results_type& endpoints) {
    beast::get_lowest_layer(stream_).expires_after(kTimeout);  // for everything from here on
    beast::get_lowest_layer(stream_).async_connect(endpoints, [self = shared_from_this()](error_code ec, auto&&) {
      if (ec) return self->fail(ec.message());
      self->handshake();
    });
  }
  void handshake() {
    stream_.async_handshake(asio::ssl::stream_base::client, [self = shared_from_this()](error_code ec) {
      if (ec) return self->fail(ec.message());
      http::async_write(self->stream_, self->request_, [self](error_code writeError, std::size_t) {
        if (writeError) return self->fail(writeError.message());
        self->read();
      });
    });
  }
  void read() {
    http::async_read(stream_, buffer_, parser_, [self = shared_from_this()](error_code ec, std::size_t) {
      if (ec) return self->fail(ec.message());
      auto& message = self->parser_.get();
      self->done_({static_cast<int>(message.result_int()), std::move(message.body())});
    });
  }
  void fail(const std::string& why) { done_({0, why}); }

  asio::ip::tcp::resolver resolver_;
  beast::ssl_stream<beast::tcp_stream> stream_;
  std::string host_;
  http::request<http::empty_body> request_;
  beast::flat_buffer buffer_;
  http::response_parser<http::string_body> parser_;
  HttpsClient::Done done_;
};

}  // namespace

HttpsClient::HttpsClient(asio::io_context& io, std::string host, std::string port)
    : io_(io), host_(std::move(host)), port_(std::move(port)), tls_(asio::ssl::context::tls_client) {
  SSL_CTX_set_min_proto_version(tls_.native_handle(), TLS1_2_VERSION);
  tls_.set_default_verify_paths();
  tls_.set_verify_mode(asio::ssl::verify_peer);
}

void HttpsClient::get(const std::string& target, Done done) {
  asio::post(io_, [exchange = std::make_shared<Exchange>(io_, tls_, host_, target, std::move(done)), port = port_] {
    exchange->run(port);
  });
}

}  // namespace wf
