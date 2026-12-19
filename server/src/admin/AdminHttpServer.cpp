#include "admin/AdminHttpServer.h"

#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include "common/Crypto.h"
#include "common/Json.h"
#include "common/Log.h"
#include "common/Time.h"
#include "game/GameServer.h"

namespace vc::admin {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;

namespace {

std::string queryParam(std::string_view target, std::string_view key) {
    auto q = target.find('?');
    if (q == std::string_view::npos) return {};
    auto qs = target.substr(q + 1);
    while (!qs.empty()) {
        auto amp = qs.find('&');
        auto part = qs.substr(0, amp);
        auto eq = part.find('=');
        if (eq != std::string_view::npos && part.substr(0, eq) == key) {
            std::string v;
            auto raw = part.substr(eq + 1);
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i] == '+') v.push_back(' ');
                else if (raw[i] == '%' && i + 2 < raw.size()) { v.push_back(static_cast<char>(std::stoi(std::string(raw.substr(i + 1, 2)), nullptr, 16))); i += 2; }
                else v.push_back(raw[i]);
            }
            return v;
        }
        if (amp == std::string_view::npos) break;
        qs = qs.substr(amp + 1);
    }
    return {};
}

class HttpSession : public std::enable_shared_from_this<HttpSession> {
public:
    HttpSession(tcp::socket s, ssl::context& ctx, AdminHttpServer* owner, const std::string& serverId,
                const std::string& readToken, const std::string& adminToken, game::GameServer& game)
        : stream_(std::move(s), ctx), serverId_(serverId), readToken_(readToken), adminToken_(adminToken), game_(game) {
        (void)owner;
        boost::system::error_code ec;
        auto ep = beast::get_lowest_layer(stream_).socket().remote_endpoint(ec);
        if (!ec) remote_ = ep.address().to_string();
    }
    void start() {
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(15));
        stream_.async_handshake(ssl::stream_base::server, [self = shared_from_this()](beast::error_code ec) {
            if (ec) return;
            self->read();
        });
    }
private:
    void read() {
        req_ = {};
        parser_.emplace();
        parser_->body_limit(64 * 1024);
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(30));
        http::async_read(stream_, buffer_, *parser_, [self = shared_from_this()](beast::error_code ec, size_t) {
            if (ec) { self->close(); return; }
            self->req_ = self->parser_->release();
            self->handle();
        });
    }
    void reply(http::status st, std::string body) {
        auto res = std::make_shared<http::response<http::string_body>>(st, req_.version());
        res->set(http::field::server, "virtualcity-admin");
        res->set(http::field::content_type, "application/json");
        res->set(http::field::cache_control, "no-store");
        res->set("X-Content-Type-Options", "nosniff");
        res->keep_alive(req_.keep_alive());
        res->body() = std::move(body);
        res->prepare_payload();
        // responses may be produced on the logic thread -> hop back to this stream's executor
        asio::dispatch(stream_.get_executor(), [self = shared_from_this(), res] {
            http::async_write(self->stream_, *res, [self, res](beast::error_code ec, size_t) {
                if (ec || !res->keep_alive()) { self->close(); return; }
                self->read();
            });
        });
    }
    void error(http::status st, const std::string& msg) { reply(st, json::serialize(json::object{{"error", msg}})); }
    void handle() {
        std::string target(req_.target());
        std::string path = target.substr(0, target.find('?'));
        std::string auth(req_[http::field::authorization]);
        std::string token = auth.rfind("Bearer ", 0) == 0 ? auth.substr(7) : std::string();
        bool isAdmin = !token.empty() && crypto::constantTimeEquals(token, adminToken_);
        bool isRead = isAdmin || (!token.empty() && crypto::constantTimeEquals(token, readToken_));
        if (!isRead) {
            log::warn("admin API: unauthorized {} {} from {}", std::string(req_.method_string()), path, remote_);
            error(http::status::unauthorized, "unauthorized");
            return;
        }
        auto self = shared_from_this();
        auto cb = [self](int status, std::string body) { self->reply(static_cast<http::status>(status), std::move(body)); };
        if (req_.method() == http::verb::get) {
            if (path == "/api/v1/health") {
                reply(http::status::ok, json::serialize(json::object{{"ok", true}, {"serverId", serverId_}, {"timestampMs", time::wallMs()}}));
            } else if (path == "/api/v1/telemetry") {
                game_.postTelemetry(cb);
            } else if (path == "/api/v1/sessions") {
                game_.postSessions(queryParam(target, "q"), cb);
            } else if (path == "/api/v1/photos") {
                int limit = 50;
                int64_t before = 0;
                try { if (auto l = queryParam(target, "limit"); !l.empty()) limit = std::stoi(l); } catch (...) {}
                try { if (auto bf = queryParam(target, "before"); !bf.empty()) before = std::stoll(bf); } catch (...) {}
                auto q = queryParam(target, "queue");
                game_.postPhotos(q.empty() ? "moderation" : q, limit, before, cb);
            } else if (path == "/api/v1/audit") {
                auto l = queryParam(target, "limit");
                int limit = 100;
                try { if (!l.empty()) limit = std::stoi(l); } catch (...) {}
                game_.postAudit(limit, cb);
            } else {
                error(http::status::not_found, "not found");
            }
            return;
        }
        if (req_.method() == http::verb::post && path.rfind("/api/v1/admin/", 0) == 0) {
            if (!isAdmin) { error(http::status::forbidden, "admin token required"); return; }
            std::string action = path.substr(14);
            boost::system::error_code ec;
            auto body = req_.body().empty() ? json::value(json::object{}) : json::parse(req_.body(), ec);
            if (ec || !body.is_object()) { error(http::status::bad_request, "JSON object body required"); return; }
            std::string actor(req_["X-Admin-User"]);
            game_.postAdmin(action, body.as_object(), actor.empty() ? "api@" + remote_ : actor + "@" + remote_, cb);
            return;
        }
        error(http::status::method_not_allowed, "method not allowed");
    }
    void close() {
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(2));
        stream_.async_shutdown([self = shared_from_this()](beast::error_code) {
            beast::error_code ec;
            beast::get_lowest_layer(self->stream_).socket().close(ec);
        });
    }

    beast::ssl_stream<beast::tcp_stream> stream_;
    beast::flat_buffer buffer_;
    std::optional<http::request_parser<http::string_body>> parser_;
    http::request<http::string_body> req_;
    std::string serverId_, readToken_, adminToken_, remote_;
    game::GameServer& game_;
};

} // namespace

AdminHttpServer::AdminHttpServer(asio::io_context& io, ssl::context& ctx, const std::string& bind, int port, std::string serverId,
                                 std::string readToken, std::string adminToken, game::GameServer& game)
    : io_(io), ctx_(ctx), acceptor_(io), serverId_(std::move(serverId)), readToken_(std::move(readToken)),
      adminToken_(std::move(adminToken)), game_(game) {
    tcp::endpoint ep(asio::ip::make_address(bind), static_cast<unsigned short>(port));
    acceptor_.open(ep.protocol());
    acceptor_.set_option(asio::socket_base::reuse_address(true));
    acceptor_.bind(ep);
    acceptor_.listen();
}

void AdminHttpServer::start() { accept(); }

void AdminHttpServer::stop() {
    asio::post(io_, [self = shared_from_this()] {
        self->stopped_ = true;
        boost::system::error_code ec;
        self->acceptor_.close(ec);
    });
}

void AdminHttpServer::accept() {
    acceptor_.async_accept(asio::make_strand(io_), [self = shared_from_this()](boost::system::error_code ec, tcp::socket s) {
        if (self->stopped_ || ec == asio::error::operation_aborted) return;
        if (!ec)
            std::make_shared<HttpSession>(std::move(s), self->ctx_, self.get(), self->serverId_, self->readToken_, self->adminToken_,
                                          self->game_)->start();
        self->accept();
    });
}

} // namespace vc::admin
