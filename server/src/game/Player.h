// Player.h - runtime "client status" record. One per logged-in account, owned
// by the Lobby and only touched on the lobby strand. Survives disconnects so a
// 3G client can come back with its session token.
#pragma once

#include "proto/MsgId.h"

#include <cstdint>
#include <memory>
#include <string>

namespace arena {
class Session;
namespace game { class Room; }
}

namespace arena::game {

struct Player {
    uint64_t accountId = 0;
    std::string name;
    proto::PlayerState state = proto::PlayerState::Offline;

    std::shared_ptr<Session> session;    // null while disconnected
    std::string token;                       // reconnect credential
    int64_t tokenIssuedMs = 0;
    bool connected = false;
    int64_t loginAtMs = 0;
    int64_t disconnectedAtMs = 0;

    uint32_t roomId = 0;
    std::shared_ptr<Room> room;              // set when the room runs in this process
    std::string battleNode;                  // set when the room runs on a battle node
    uint8_t slot = proto::kNoSlot;

    uint8_t matchSize = 0;
    int64_t matchQueuedAtMs = 0;

    uint32_t wins = 0, losses = 0;           // cached from Account for LoginRes
    int reconnects = 0;
    bool countedDcInBattle = false;          // contributes to Stats::playersDisconnectedInBattle

    // Set by LoginManager::restore after a lobby restart: the connection the registry last
    // saw. A resume on that very connection does not need to re-announce the member to its
    // battle node (the node still holds that session), so the client sees no RoomEnter replay.
    std::string restoredOwner;
    uint64_t restoredConnId = 0;
    int64_t roomRestoredAtMs = 0;            // != 0 while the restored room has not been adopted yet
};

} // namespace arena::game
