#pragma once
#include <atomic>
#include <memory>
#include <string>

#include "net/Session.h"

namespace vc::net {

// Creates a server TLS context. minVersion: "1.3" (default) or "1.2". Obsolete SSL/TLS < 1.2 is never enabled.
std::shared_ptr<ssl::context> makeServerTlsContext(const std::string& certFile, const std::string& keyFile, const std::string& minVersion);

class Listener : public std::enable_shared_from_this<Listener> {
public:
    Listener(asio::io_context& io, ssl::context& ctx, const std::string& bind, int port, int maxConnections,
             SessionHandler& handler, SessionOptions opt);
    void start();
    void stop();
private:
    void accept();
    asio::io_context& io_;
    ssl::context& ctx_;
    tcp::acceptor acceptor_;
    int maxConnections_;
    SessionHandler& handler_;
    SessionOptions opt_;
    std::atomic<uint64_t> nextId_{1};
    std::atomic<bool> stopped_{false};
};

} // namespace vc::net
