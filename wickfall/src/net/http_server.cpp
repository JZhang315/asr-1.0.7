#include "net/http_server.hpp"

#include <algorithm>
#include <boost/beast.hpp>

namespace wf {
namespace {

namespace beast = boost::beast;
namespace http = beast::http;
using boost::system::error_code;

constexpr int kMostConnections = 64;
constexpr std::chrono::seconds kPatience{15};

bool plain(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
}

HttpRequest understand(std::string_view target, std::string_view authorization) {
  HttpRequest request;
  // By way of a proxy it can be the whole address: http://host:port/path
  if (target.starts_with("http://") || target.starts_with("https://")) {
    const std::size_t path = target.find('/', target.find("//") + 2);
    target = path == std::string_view::npos ? "/" : target.substr(path);
  }
  const std::size_t question = target.find('?');
  request.path = target.substr(0, question);
  request.authorization = authorization;
  if (question == std::string_view::npos) return request;
  for (std::string_view rest = target.substr(question + 1); !rest.empty();) {
    const std::string_view pair = rest.substr(0, rest.find('&'));
    rest.remove_prefix(std::min(rest.size(), pair.size() + 1));
    const std::size_t equals = pair.find('=');
    if (equals == std::string_view::npos) continue;
    const std::string_view value = pair.substr(equals + 1);
    if (std::all_of(value.begin(), value.end(), plain)) request.query.emplace(pair.substr(0, equals), value);
  }
  return request;
}

class Visitor : public std::enable_shared_from_this<Visitor> {
 public:
  Visitor(tcp::socket socket, const HttpServer::Handler& handler, std::shared_ptr<int> open)
      : stream_(std::move(socket)), timer_(stream_.get_executor()), handler_(handler), open_(std::move(open)) {
    ++*open_;
  }
  ~Visitor() { --*open_; }

  void read() {
    parser_.emplace();
    parser_->header_limit(8192);
    parser_->body_limit(8192);
    stream_.expires_after(kPatience);
    http::async_read(stream_, buffer_, *parser_, [self = shared_from_this()](error_code ec, std::size_t) {
      if (!ec) self->answer();
    });
  }

 private:
  void answer() {
    const auto& message = parser_->get();
    const bool isPost = message.method() == http::verb::post;
    HttpResponse r{.status = 405, .body = "only GET and POST"};
    if (isPost || message.method() == http::verb::get || message.method() == http::verb::head) {
      HttpRequest request = understand(std::string_view(message.target()), std::string_view(message[http::field::authorization]));
      request.isPost = isPost;
      if (isPost) request.body = message.body();
      r = handler_(request);
    }
    reply_ = {};
    reply_.version(message.version());
    reply_.result(static_cast<unsigned>(r.status));
    reply_.set(http::field::content_type, r.type);
    if (!r.location.empty()) reply_.set(http::field::location, r.location);
    reply_.set(http::field::cache_control, r.cacheable ? "public, max-age=31536000, immutable" : "no-store");
    // The page uses only what comes from here, and nobody else may put it into a frame.
    reply_.set("Content-Security-Policy", "default-src 'self'; img-src 'self' data:; frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
    reply_.set("X-Content-Type-Options", "nosniff");
    reply_.set("Referrer-Policy", "no-referrer");
    reply_.keep_alive(message.keep_alive() && r.status < 400);
    reply_.body() = std::move(r.body);
    reply_.prepare_payload();
    if (message.method() == http::verb::head) reply_.body().clear();  // the length stays
    if (r.delay.count() == 0) return write();
    stream_.expires_never();
    timer_.expires_after(r.delay);
    timer_.async_wait([self = shared_from_this()](error_code ec) {
      if (!ec) self->write();
    });
  }

  void write() {
    stream_.expires_after(kPatience);
    http::async_write(stream_, reply_, [self = shared_from_this()](error_code ec, std::size_t) {
      if (ec) return;
      if (self->reply_.keep_alive()) return self->read();
      error_code ignored;
      self->stream_.socket().shutdown(tcp::socket::shutdown_send, ignored);
    });
  }

  beast::tcp_stream stream_;
  asio::steady_timer timer_;
  const HttpServer::Handler& handler_;
  std::shared_ptr<int> open_;
  beast::flat_buffer buffer_;
  std::optional<http::request_parser<http::string_body>> parser_;
  http::response<http::string_body> reply_;
};

}  // namespace

HttpServer::HttpServer(asio::io_context& io, const std::string& address, unsigned short port, Handler handler)
    : handler_(std::move(handler)), listener_(io, address, port, [this](tcp::socket socket) {
        if (*open_ < kMostConnections) std::make_shared<Visitor>(std::move(socket), handler_, open_)->read();
      }) {}

}  // namespace wf
