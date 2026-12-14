// ClientDispatcher.h - routes one decoded client frame to the lobby strand or
// the battle room. Shared by GameSession (direct sockets) and the gateway hub
// on the lobby node (frames relayed from gateways). Ping is handled by the
// caller because the answer depends on who owns the socket.
#pragma once

#include "proto/MsgId.h"

#include <cstdint>
#include <memory>
#include <string>

namespace arena {

class Session;
namespace game { class Lobby; }

enum class DispatchResult { Ok, Ignored, ProtocolError, NotLoggedIn };

// `err` receives a short description for ProtocolError.
DispatchResult dispatchClientFrame(game::Lobby& lobby, const std::shared_ptr<Session>& s,
                                   proto::MsgId id, const uint8_t* body, size_t len, std::string* err);

} // namespace arena
