// GameSession.h - Session implementation for a client whose TCP/TLS socket is
// on this process. Also the ConnectionHandler that parses its frames.
#pragma once

#include "app/Session.h"
#include "net/Connection.h"

#include <atomic>
#include <memory>
#include <string>

namespace arena {

namespace game { class Lobby; }

class GameSession final : public Session, public net::ConnectionHandler {
public:
    explicit GameSession(game::Lobby& lobby);
    ~GameSession() override;

    // ConnectionHandler (I/O thread)
    void onConnected(net::Connection& c) override;
    void onData(net::Connection& c, std::vector<uint8_t>& in) override;
    void onClosed(net::Connection& c, const std::string& reason) override;

    // Session
    bool send(std::vector<uint8_t> frame) override;
    void close(const std::string& reason) override;
    bool isClosed() const override { return closed_.load(); }
    uint64_t connectionId() const override { return connId_.load(); }
    std::string peer() const override;
    uint16_t rttMs() const override { return rttMs_.load(); }
    const std::string& ownerNode() const override { return kLocal; }

    int64_t connectedAtMs() const { return connectedAtMs_; }

private:
    void protocolError(net::Connection& c, proto::Result code, const std::string& what);

    static const std::string kLocal;
    game::Lobby& lobby_;
    std::weak_ptr<net::Connection> conn_;
    std::atomic<uint64_t> connId_{0};
    std::atomic<bool> closed_{false};
    int64_t connectedAtMs_ = 0;
    std::atomic<uint16_t> rttMs_{0};
    std::string peer_;
    proto::FrameParser parser_;
    int protocolErrors_ = 0;
};

} // namespace arena
