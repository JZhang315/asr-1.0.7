#include "app/GameSession.h"
#include "app/ClientDispatcher.h"
#include "game/Lobby.h"
#include "core/Logger.h"
#include "core/Platform.h"

namespace arena {

using namespace proto;

const std::string GameSession::kLocal;

GameSession::GameSession(game::Lobby& lobby) : lobby_(lobby) {}
GameSession::~GameSession() = default;

// ---------------------------------------------------------------- I/O thread

void GameSession::onConnected(net::Connection& c) {
    conn_ = c.shared_from_this();
    connId_.store(c.id());
    connectedAtMs_ = platform::monotonicMs();
    std::lock_guard<std::mutex> lk(mu_);
    peer_ = c.peer();
}

void GameSession::onData(net::Connection& c, std::vector<uint8_t>& in) {
    std::string err;
    bool ok = parser_.consume(in, [&](MsgId id, const uint8_t* body, size_t len) {
        if (closed_.load() || c.isClosed()) return;
        Stats::instance().messagesIn.fetch_add(1);
        if (id == MsgId::C2S_Ping) {
            ByteReader r(body, len);
            PingMsg ping;
            if (!decode(r, ping)) return protocolError(c, Result::InvalidParameter, "bad Ping");
            if (ping.lastRttMs) rttMs_.store(ping.lastRttMs);
            PongMsg pong;
            pong.clientTimeMs = ping.clientTimeMs;
            pong.serverTimeMs = (uint64_t)platform::wallClockMs();
            Stats::instance().messagesOut.fetch_add(1);
            c.send(pack(pong));
            return;
        }
        std::string what;
        switch (dispatchClientFrame(lobby_, shared_from_this(), id, body, len, &what)) {
            case DispatchResult::Ok:
            case DispatchResult::Ignored:
                break;
            case DispatchResult::NotLoggedIn:
                protocolError(c, Result::NotLoggedIn, "login first");
                break;
            case DispatchResult::ProtocolError:
                protocolError(c, Result::InvalidParameter, what);
                break;
        }
    }, &err);
    if (!ok) {
        Stats::instance().protocolErrors.fetch_add(1);
        c.abort("protocol error: " + err);
    }
}

void GameSession::onClosed(net::Connection& c, const std::string& reason) {
    (void)c;
    closed_.store(true);
    LOG_DEBUG() << "session conn=" << connId_.load() << " account=" << accountId_.load() << " closed: " << reason;
    if (accountId_.load() != 0) lobby_.onSessionClosed(shared_from_this());
}

void GameSession::protocolError(net::Connection& c, Result code, const std::string& what) {
    Stats::instance().protocolErrors.fetch_add(1);
    ErrorMsg e;
    e.code = (uint16_t)code;
    e.message = what;
    c.send(pack(e));
    if (++protocolErrors_ > 10) {
        KickMsg k;
        k.reason = KickReason::ProtocolError;
        k.message = "too many protocol errors";
        c.send(pack(k));
        c.close("too many protocol errors");
    }
}

// ---------------------------------------------------------------- any thread

bool GameSession::send(std::vector<uint8_t> frame) {
    if (closed_.load()) return false;
    auto c = conn_.lock();
    if (!c) return false;
    return c->send(std::move(frame));
}

void GameSession::close(const std::string& reason) {
    auto c = conn_.lock();
    if (c) c->close(reason);
}

std::string GameSession::peer() const {
    std::lock_guard<std::mutex> lk(mu_);
    return peer_;
}

} // namespace arena
