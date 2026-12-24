// Messages.h - wire message structs with encode/decode. Every struct mirrors
// one row in docs/protocol.md.
#pragma once

#include "proto/ByteStream.h"
#include "proto/MsgId.h"

#include <functional>
#include <string>
#include <vector>

namespace arena::proto {

// ---------------------------------------------------------------- framing
// Builds a complete frame (header + body) ready to be written to the socket.
std::vector<uint8_t> makeFrame(MsgId id, const std::vector<uint8_t>& body);
std::vector<uint8_t> makeFrame(MsgId id, const ByteWriter& body);

// Incremental frame extractor. Feed bytes, pull out complete frames.
// Returns false (and sets err) on a malformed frame; the caller should close.
class FrameParser {
public:
    using FrameFn = std::function<void(MsgId id, const uint8_t* body, size_t len)>;
    // Consumes as many complete frames as possible from `buf`, erasing them.
    // Returns false on protocol error.
    bool consume(std::vector<uint8_t>& buf, const FrameFn& fn, std::string* err = nullptr);
};

// ---------------------------------------------------------------- heartbeat
// lastRttMs is optional on the wire (older clients send 4 bytes); 0 = unknown.
struct PingMsg          { uint32_t clientTimeMs = 0; uint16_t lastRttMs = 0; };
struct PongMsg          { uint32_t clientTimeMs = 0; uint64_t serverTimeMs = 0; };

// ---------------------------------------------------------------- session
struct LoginReq         { std::string username; std::string password; uint16_t clientVersion = 1; };
struct LoginRes {
    Result result = Result::Ok;
    uint64_t accountId = 0;
    std::string sessionToken;
    PlayerState state = PlayerState::Lobby;
    uint32_t roomId = 0;
    uint32_t wins = 0;
    uint32_t losses = 0;
};
struct ReconnectReq     { uint64_t accountId = 0; std::string sessionToken; };
struct ReconnectRes     { Result result = Result::Ok; PlayerState state = PlayerState::Lobby; uint32_t roomId = 0; };
struct KickMsg          { KickReason reason = KickReason::Admin; std::string message; };
// Sent by a gateway after the lobby restarted: the socket stays open, the client must
// re-authenticate on it (ReconnectReq with its token, or LoginReq) to continue.
struct SessionResetMsg  { std::string message; };

// ---------------------------------------------------------------- matchmaking
struct MatchReq         { uint8_t roomSize = 2; };
struct MatchRes         { Result result = Result::Ok; uint8_t roomSize = 0; PlayerState state = PlayerState::Lobby; };

// ---------------------------------------------------------------- room
struct RoomPlayerInfo {
    uint8_t slot = 0;
    uint8_t team = 0;
    uint64_t accountId = 0;
    std::string name;
    bool isBot = false;
    bool connected = true;
    bool ready = false;
};
struct RoomEnterMsg {
    uint32_t roomId = 0;
    uint8_t roomSize = 0;
    uint8_t yourSlot = 0;
    uint8_t yourTeam = 0;
    RoomPhase phase = RoomPhase::Waiting;
    std::vector<RoomPlayerInfo> players;
};
struct RoomPlayerStatusMsg { uint32_t roomId = 0; uint8_t slot = 0; bool connected = true; };
struct ReadyReq         {};
struct RoomReadyMsg     { uint32_t roomId = 0; uint8_t slot = 0; bool ready = true; uint8_t readyCount = 0; uint8_t needed = 0; };
struct BattleStartMsg {
    uint32_t roomId = 0;
    uint32_t startInMs = 0;      // countdown remaining when this message was sent
    uint16_t mapW = 0;
    uint16_t mapH = 0;
    uint32_t battleMaxSec = 0;
    uint32_t tickMs = 0;
    uint64_t seed = 0;
};

// ---------------------------------------------------------------- battle
struct BattleInputMsg {
    InputCmd cmd = InputCmd::None;
    float x = 0, y = 0;
    uint16_t targetUnitId = 0;
};
struct UnitSnapshot {
    uint16_t unitId = 0;
    UnitType type = UnitType::Hero;
    uint8_t team = 0;
    uint8_t ownerSlot = kNoSlot;
    float x = 0, y = 0;
    uint16_t hp = 0, maxHp = 0;
    uint8_t level = 1;
    uint8_t flags = 0;
    uint16_t targetId = 0;
    uint16_t respawnMs = 0;
};
struct BattleSnapshotMsg {
    uint32_t tick = 0;
    uint32_t elapsedMs = 0;
    RoomPhase phase = RoomPhase::Running;
    std::vector<UnitSnapshot> units;
};
struct BattleEventMsg {
    uint32_t tick = 0;
    BattleEventType type = BattleEventType::Kill;
    uint16_t unitA = 0, unitB = 0;
    int32_t value = 0;
};
struct BattleEndPlayer {
    uint8_t slot = 0;
    uint8_t team = 0;
    uint64_t accountId = 0;
    uint16_t kills = 0, deaths = 0;
    bool won = false;
    uint16_t level = 1;
};
struct BattleEndMsg {
    uint32_t roomId = 0;
    uint8_t winnerTeam = kNoTeam;
    BattleEndReason reason = BattleEndReason::BaseDestroyed;
    uint32_t durationSec = 0;
    std::vector<BattleEndPlayer> players;
};

// ---------------------------------------------------------------- player portal
// Base address: publicUrl when set, otherwise http(s)://<host the client connected to>:<port>.
// The token goes into "Authorization: Bearer <token>" and never grants administrator rights.
struct PortalInfoMsg    { uint16_t port = 0; bool tls = false; std::string publicUrl; std::string token; };
// kind: 1 random login, 2 birthday, 3 winner, 4 consecutive days (streakDays = days in a row).
struct RewardNoticeMsg  { uint8_t kind = 0; uint32_t streakDays = 0; uint64_t amount = 0; uint64_t balance = 0; std::string message; };

struct RoomLeftMsg      { uint32_t roomId = 0; Result result = Result::Ok; };
struct ErrorMsg         { uint16_t code = 0; std::string message; };

// ---------------------------------------------------------------- codec
void encode(ByteWriter& w, const PingMsg& m);            bool decode(ByteReader& r, PingMsg& m);
void encode(ByteWriter& w, const PongMsg& m);            bool decode(ByteReader& r, PongMsg& m);
void encode(ByteWriter& w, const LoginReq& m);           bool decode(ByteReader& r, LoginReq& m);
void encode(ByteWriter& w, const LoginRes& m);           bool decode(ByteReader& r, LoginRes& m);
void encode(ByteWriter& w, const ReconnectReq& m);       bool decode(ByteReader& r, ReconnectReq& m);
void encode(ByteWriter& w, const ReconnectRes& m);       bool decode(ByteReader& r, ReconnectRes& m);
void encode(ByteWriter& w, const KickMsg& m);            bool decode(ByteReader& r, KickMsg& m);
void encode(ByteWriter& w, const SessionResetMsg& m);    bool decode(ByteReader& r, SessionResetMsg& m);
void encode(ByteWriter& w, const MatchReq& m);           bool decode(ByteReader& r, MatchReq& m);
void encode(ByteWriter& w, const MatchRes& m);           bool decode(ByteReader& r, MatchRes& m);
void encode(ByteWriter& w, const RoomEnterMsg& m);       bool decode(ByteReader& r, RoomEnterMsg& m);
void encode(ByteWriter& w, const RoomPlayerStatusMsg& m);bool decode(ByteReader& r, RoomPlayerStatusMsg& m);
void encode(ByteWriter& w, const ReadyReq& m);           bool decode(ByteReader& r, ReadyReq& m);
void encode(ByteWriter& w, const RoomReadyMsg& m);       bool decode(ByteReader& r, RoomReadyMsg& m);
void encode(ByteWriter& w, const BattleStartMsg& m);     bool decode(ByteReader& r, BattleStartMsg& m);
void encode(ByteWriter& w, const BattleInputMsg& m);     bool decode(ByteReader& r, BattleInputMsg& m);
void encode(ByteWriter& w, const BattleSnapshotMsg& m);  bool decode(ByteReader& r, BattleSnapshotMsg& m);
void encode(ByteWriter& w, const BattleEventMsg& m);     bool decode(ByteReader& r, BattleEventMsg& m);
void encode(ByteWriter& w, const BattleEndMsg& m);       bool decode(ByteReader& r, BattleEndMsg& m);
void encode(ByteWriter& w, const PortalInfoMsg& m);      bool decode(ByteReader& r, PortalInfoMsg& m);
void encode(ByteWriter& w, const RewardNoticeMsg& m);    bool decode(ByteReader& r, RewardNoticeMsg& m);
void encode(ByteWriter& w, const RoomLeftMsg& m);        bool decode(ByteReader& r, RoomLeftMsg& m);
void encode(ByteWriter& w, const ErrorMsg& m);           bool decode(ByteReader& r, ErrorMsg& m);

// Convenience: build a full frame from a message struct.
template <typename M>
std::vector<uint8_t> pack(MsgId id, const M& m) {
    ByteWriter w;
    encode(w, m);
    return makeFrame(id, w);
}

// MsgId for each struct so callers can write pack(msg) without repeating the id.
inline MsgId idOf(const PingMsg&)            { return MsgId::C2S_Ping; }
inline MsgId idOf(const PongMsg&)            { return MsgId::S2C_Pong; }
inline MsgId idOf(const LoginReq&)           { return MsgId::C2S_LoginReq; }
inline MsgId idOf(const LoginRes&)           { return MsgId::S2C_LoginRes; }
inline MsgId idOf(const ReconnectReq&)       { return MsgId::C2S_ReconnectReq; }
inline MsgId idOf(const ReconnectRes&)       { return MsgId::S2C_ReconnectRes; }
inline MsgId idOf(const KickMsg&)            { return MsgId::S2C_Kick; }
inline MsgId idOf(const SessionResetMsg&)    { return MsgId::S2C_SessionReset; }
inline MsgId idOf(const MatchReq&)           { return MsgId::C2S_MatchReq; }
inline MsgId idOf(const MatchRes&)           { return MsgId::S2C_MatchRes; }
inline MsgId idOf(const RoomEnterMsg&)       { return MsgId::S2C_RoomEnter; }
inline MsgId idOf(const RoomPlayerStatusMsg&){ return MsgId::S2C_RoomPlayerStatus; }
inline MsgId idOf(const ReadyReq&)           { return MsgId::C2S_ReadyReq; }
inline MsgId idOf(const RoomReadyMsg&)       { return MsgId::S2C_RoomReady; }
inline MsgId idOf(const BattleStartMsg&)     { return MsgId::S2C_BattleStart; }
inline MsgId idOf(const BattleInputMsg&)     { return MsgId::C2S_BattleInput; }
inline MsgId idOf(const BattleSnapshotMsg&)  { return MsgId::S2C_BattleSnapshot; }
inline MsgId idOf(const BattleEventMsg&)     { return MsgId::S2C_BattleEvent; }
inline MsgId idOf(const BattleEndMsg&)       { return MsgId::S2C_BattleEnd; }
inline MsgId idOf(const PortalInfoMsg&)      { return MsgId::S2C_PortalInfo; }
inline MsgId idOf(const RewardNoticeMsg&)    { return MsgId::S2C_RewardNotice; }
inline MsgId idOf(const RoomLeftMsg&)        { return MsgId::S2C_RoomLeft; }
inline MsgId idOf(const ErrorMsg&)           { return MsgId::S2C_Error; }

template <typename M>
std::vector<uint8_t> pack(const M& m) { return pack(idOf(m), m); }

} // namespace arena::proto
