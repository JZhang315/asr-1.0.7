#include "net/Listener.h"

#include <stdexcept>

#include "common/Log.h"
#include "net/NetMetrics.h"

namespace vc::net {

std::shared_ptr<ssl::context> makeServerTlsContext(const std::string& certFile, const std::string& keyFile, const std::string& minVersion) {
    auto ctx = std::make_shared<ssl::context>(ssl::context::tls_server);
    ctx->set_options(ssl::context::default_workarounds | ssl::context::no_sslv2 | ssl::context::no_sslv3 |
                     ssl::context::no_tlsv1 | ssl::context::no_tlsv1_1 | ssl::context::single_dh_use);
    SSL_CTX* raw = ctx->native_handle();
    int minV = (minVersion == "1.2") ? TLS1_2_VERSION : TLS1_3_VERSION;
    SSL_CTX_set_min_proto_version(raw, minV);
    SSL_CTX_set_max_proto_version(raw, TLS1_3_VERSION);
    if (minV == TLS1_2_VERSION)
        SSL_CTX_set_cipher_list(raw, "ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384:"
                                     "ECDHE-RSA-AES256-GCM-SHA384:ECDHE-ECDSA-CHACHA20-POLY1305:ECDHE-RSA-CHACHA20-POLY1305");
    SSL_CTX_set_session_cache_mode(raw, SSL_SESS_CACHE_SERVER); // faster TLS resumption on reconnect over 3G
    ctx->use_certificate_chain_file(certFile);
    ctx->use_private_key_file(keyFile, ssl::context::pem);
    if (SSL_CTX_check_private_key(raw) != 1) throw std::runtime_error("TLS private key does not match certificate");
    return ctx;
}

Listener::Listener(asio::io_context& io, ssl::context& ctx, const std::string& bind, int port, int maxConnections,
                   SessionHandler& handler, SessionOptions opt)
    : io_(io), ctx_(ctx), acceptor_(io), maxConnections_(maxConnections), handler_(handler), opt_(opt) {
    tcp::endpoint ep(asio::ip::make_address(bind), static_cast<unsigned short>(port));
    acceptor_.open(ep.protocol());
    acceptor_.set_option(asio::socket_base::reuse_address(true));
    acceptor_.bind(ep);
    acceptor_.listen(asio::socket_base::max_listen_connections);
}

void Listener::start() { accept(); }

void Listener::stop() {
    stopped_ = true;
    asio::post(io_, [self = shared_from_this()] {
        boost::system::error_code ec;
        self->acceptor_.close(ec);
    });
}

void Listener::accept() {
    acceptor_.async_accept(asio::make_strand(io_), [self = shared_from_this()](boost::system::error_code ec, tcp::socket sock) {
        if (self->stopped_) return;
        if (!ec) {
            if (NetMetrics::get().connections.load() >= self->maxConnections_) {
                log::warn("connection limit reached ({}), rejecting", self->maxConnections_);
                boost::system::error_code e2;
                sock.close(e2);
            } else {
                auto s = std::make_shared<Session>(self->io_, std::move(sock), self->ctx_, self->nextId_++, self->handler_, self->opt_);
                s->start();
            }
        } else if (ec == asio::error::operation_aborted) {
            return;
        } else {
            log::warn("accept error: {}", ec.message());
        }
        self->accept();
    });
}

} // namespace vc::net
