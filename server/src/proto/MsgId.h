// MsgId.h - wire protocol identifiers. Keep in sync with docs/protocol.md and
// client/ArenaClient/Protocol/MsgId.cs.
#pragma once

#include <cstddef>
#include <cstdint>

namespace arena::proto {

// Frame = u16 bodyLen | u16 msgId | body[bodyLen]  (little-endian)
constexpr size_t kFrameHeaderSize = 4;
constexpr size_t kMaxBodySize = 65535;

enum class MsgId : uint16_t {
    // heartbeat
    C2S_Ping            = 1,
    S2C_Pong            = 2,
    // account / session
    C2S_LoginReq        = 10,
    S2C_LoginRes        = 11,
    C2S_ReconnectReq    = 12,
    S2C_ReconnectRes    = 13,
    C2S_LogoutReq       = 14,
    S2C_Kick            = 15,
    S2C_SessionReset    = 16,   // gateway -> client: the lobby lost your binding; send ReconnectReq on this connection
    // matchmaking
    C2S_MatchReq        = 20,
    S2C_MatchRes        = 21,
    C2S_MatchCancel     = 22,
    // room
    S2C_RoomEnter       = 30,
    S2C_RoomPlayerStatus= 31,
    S2C_BattleStart     = 32,
    C2S_ReadyReq        = 33,
    S2C_RoomReady       = 34,
    // battle
    C2S_BattleInput     = 40,
    S2C_BattleSnapshot  = 41,
    S2C_BattleEvent     = 42,
    S2C_BattleEnd       = 43,
    C2S_LeaveRoom       = 44,
    S2C_RoomLeft        = 45,
    // player portal
    S2C_PortalInfo      = 50,   // after LoginRes/ReconnectRes: where the portal is and a token for it
    S2C_RewardNotice    = 51,   // coins were credited
    // misc
    S2C_Error           = 90,
};

enum class Result : uint8_t {
    Ok                 = 0,
    InvalidCredentials = 1,
    AccountNotFound    = 2,
    AlreadyLoggedIn    = 3,
    InvalidToken       = 4,
    TokenExpired       = 5,
    InvalidState       = 6,
    InvalidParameter   = 7,
    ServerFull         = 8,
    VersionMismatch    = 9,
    NotLoggedIn        = 10,
    InternalError      = 11,
    AccountBanned      = 12,
};

enum class PlayerState : uint8_t {
    Offline  = 0,
    Lobby    = 1,
    Matching = 2,
    InRoom   = 3,   // matched, countdown running
    InBattle = 4,
};

enum class KickReason : uint8_t {
    DuplicateLogin = 1,
    ServerShutdown = 2,
    ProtocolError  = 3,
    Timeout        = 4,
    Admin          = 5,
};

enum class RoomPhase : uint8_t {
    Waiting  = 0,   // waiting for ready-up, then countdown
    Running  = 1,
    Finished = 2,
};

enum class InputCmd : uint8_t {
    None   = 0,
    Move   = 1,   // x,y
    Attack = 2,   // targetUnitId
    Skill  = 3,   // targetUnitId (or x,y if 0)
    Stop   = 4,
};

enum class UnitType : uint8_t {
    Hero  = 1,
    Creep = 2,
    Base  = 3,
};

// Snapshot unit flags
constexpr uint8_t kUnitDead         = 1 << 0;
constexpr uint8_t kUnitMoving       = 1 << 1;
constexpr uint8_t kUnitAttacking    = 1 << 2;
constexpr uint8_t kUnitDisconnected = 1 << 3;
constexpr uint8_t kUnitSkillReady   = 1 << 4;

enum class BattleEventType : uint8_t {
    Kill        = 1,   // unitA killed unitB, value = killer level after
    Respawn     = 2,   // unitA respawned
    SkillCast   = 3,   // unitA cast on unitB, value = damage
    BaseDamaged = 4,   // unitA (base) hp now = value
    LevelUp     = 5,   // unitA reached value
    CreepWave   = 6,   // value = creeps spawned per team
};

enum class BattleEndReason : uint8_t {
    BaseDestroyed = 1,
    TimeLimit     = 2,
    Abandoned     = 3,  // nobody connected for room_idle_close_sec
    ServerStop    = 4,
};

constexpr uint8_t kNoTeam = 255;
constexpr uint8_t kNoSlot = 255;
constexpr uint16_t kNoUnit = 0;

const char* toString(MsgId id);
const char* toString(PlayerState s);
const char* toString(Result r);

} // namespace arena::proto
