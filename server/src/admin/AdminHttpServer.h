#pragma once
#include <memory>
#include <string>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>

namespace vc::game { class GameServer; }

namespace vc::admin {

// HTTPS endpoint used by the central Monitor (PROTOCOL.md §7). Bearer-token authentication:
// readToken -> GET endpoints, adminToken -> everything.
class AdminHttpServer : public std::enable_shared_from_this<AdminHttpServer> {
public:
    AdminHttpServer(boost::asio::io_context& io, boost::asio::ssl::context& ctx, const std::string& bind, int port,
                    std::string serverId, std::string readToken, std::string adminToken, game::GameServer& game);
    void start();
    void stop();
private:
    void accept();
    boost::asio::io_context& io_;
    boost::asio::ssl::context& ctx_;
    boost::asio::ip::tcp::acceptor acceptor_;
    std::string serverId_, readToken_, adminToken_;
    game::GameServer& game_;
    bool stopped_ = false;
};

} // namespace vc::admin
