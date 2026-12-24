#include "proto/Messages.h"

namespace arena::proto {

// ---------------------------------------------------------------- framing
std::vector<uint8_t> makeFrame(MsgId id, const std::vector<uint8_t>& body) {
    std::vector<uint8_t> out;
    size_t n = body.size() > kMaxBodySize ? kMaxBodySize : body.size();
    out.reserve(kFrameHeaderSize + n);
    out.push_back((uint8_t)n);
    out.push_back((uint8_t)(n >> 8));
    out.push_back((uint8_t)(uint16_t)id);
    out.push_back((uint8_t)((uint16_t)id >> 8));
    out.insert(out.end(), body.begin(), body.begin() + (std::ptrdiff_t)n);
    return out;
}

std::vector<uint8_t> makeFrame(MsgId id, const ByteWriter& body) { return makeFrame(id, body.data()); }

bool FrameParser::consume(std::vector<uint8_t>& buf, const FrameFn& fn, std::string* err) {
    size_t pos = 0;
    while (buf.size() - pos >= kFrameHeaderSize) {
        uint16_t len = (uint16_t)(buf[pos] | (buf[pos + 1] << 8));
        uint16_t id  = (uint16_t)(buf[pos + 2] | (buf[pos + 3] << 8));
        if (id == 0) {
            if (err) *err = "frame with msgId 0";
            return false;
        }
        if (buf.size() - pos - kFrameHeaderSize < len) break; // wait for more
        fn((MsgId)id, buf.data() + pos + kFrameHeaderSize, len);
        pos += kFrameHeaderSize + len;
    }
    if (pos > 0) buf.erase(buf.begin(), buf.begin() + (std::ptrdiff_t)pos);
    return true;
}

// ---------------------------------------------------------------- codec
void encode(ByteWriter& w, const PingMsg& m) { w.u32(m.clientTimeMs); w.u16(m.lastRttMs); }
bool decode(ByteReader& r, PingMsg& m) {
    m.clientTimeMs = r.u32();
    m.lastRttMs = r.remaining() >= 2 ? r.u16() : 0;   // optional field
    return r.ok();
}

void encode(ByteWriter& w, const PongMsg& m) { w.u32(m.clientTimeMs); w.u64(m.serverTimeMs); }
bool decode(ByteReader& r, PongMsg& m) { m.clientTimeMs = r.u32(); m.serverTimeMs = r.u64(); return r.ok(); }

void encode(ByteWriter& w, const LoginReq& m) { w.str(m.username); w.str(m.password); w.u16(m.clientVersion); }
bool decode(ByteReader& r, LoginReq& m) {
    m.username = r.str(); m.password = r.str(); m.clientVersion = r.u16();
    return r.ok();
}

void encode(ByteWriter& w, const LoginRes& m) {
    w.u8((uint8_t)m.result); w.u64(m.accountId); w.str(m.sessionToken); w.u8((uint8_t)m.state);
    w.u32(m.roomId); w.u32(m.wins); w.u32(m.losses);
}
bool decode(ByteReader& r, LoginRes& m) {
    m.result = (Result)r.u8(); m.accountId = r.u64(); m.sessionToken = r.str(); m.state = (PlayerState)r.u8();
    m.roomId = r.u32(); m.wins = r.u32(); m.losses = r.u32();
    return r.ok();
}

void encode(ByteWriter& w, const ReconnectReq& m) { w.u64(m.accountId); w.str(m.sessionToken); }
bool decode(ByteReader& r, ReconnectReq& m) { m.accountId = r.u64(); m.sessionToken = r.str(); return r.ok(); }

void encode(ByteWriter& w, const ReconnectRes& m) { w.u8((uint8_t)m.result); w.u8((uint8_t)m.state); w.u32(m.roomId); }
bool decode(ByteReader& r, ReconnectRes& m) {
    m.result = (Result)r.u8(); m.state = (PlayerState)r.u8(); m.roomId = r.u32();
    return r.ok();
}

void encode(ByteWriter& w, const KickMsg& m) { w.u8((uint8_t)m.reason); w.str(m.message); }
bool decode(ByteReader& r, KickMsg& m) { m.reason = (KickReason)r.u8(); m.message = r.str(); return r.ok(); }
void encode(ByteWriter& w, const SessionResetMsg& m) { w.str(m.message); }
bool decode(ByteReader& r, SessionResetMsg& m) { m.message = r.str(); return r.ok(); }

void encode(ByteWriter& w, const MatchReq& m) { w.u8(m.roomSize); }
bool decode(ByteReader& r, MatchReq& m) { m.roomSize = r.u8(); return r.ok(); }

void encode(ByteWriter& w, const MatchRes& m) { w.u8((uint8_t)m.result); w.u8(m.roomSize); w.u8((uint8_t)m.state); }
bool decode(ByteReader& r, MatchRes& m) {
    m.result = (Result)r.u8(); m.roomSize = r.u8(); m.state = (PlayerState)r.u8();
    return r.ok();
}

void encode(ByteWriter& w, const RoomEnterMsg& m) {
    w.u32(m.roomId); w.u8(m.roomSize); w.u8(m.yourSlot); w.u8(m.yourTeam); w.u8((uint8_t)m.phase);
    w.u8((uint8_t)m.players.size());
    for (const auto& p : m.players) {
        w.u8(p.slot); w.u8(p.team); w.u64(p.accountId); w.str(p.name); w.u8(p.isBot ? 1 : 0); w.u8(p.connected ? 1 : 0); w.u8(p.ready ? 1 : 0);
    }
}
bool decode(ByteReader& r, RoomEnterMsg& m) {
    m.roomId = r.u32(); m.roomSize = r.u8(); m.yourSlot = r.u8(); m.yourTeam = r.u8(); m.phase = (RoomPhase)r.u8();
    uint8_t n = r.u8();
    m.players.clear();
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        RoomPlayerInfo p;
        p.slot = r.u8(); p.team = r.u8(); p.accountId = r.u64(); p.name = r.str();
        p.isBot = r.u8() != 0; p.connected = r.u8() != 0; p.ready = r.u8() != 0;
        m.players.push_back(std::move(p));
    }
    return r.ok();
}

void encode(ByteWriter& w, const RoomPlayerStatusMsg& m) { w.u32(m.roomId); w.u8(m.slot); w.u8(m.connected ? 1 : 0); }
bool decode(ByteReader& r, RoomPlayerStatusMsg& m) {
    m.roomId = r.u32(); m.slot = r.u8(); m.connected = r.u8() != 0;
    return r.ok();
}

void encode(ByteWriter&, const ReadyReq&) {}
bool decode(ByteReader& r, ReadyReq&) { return r.ok(); }

void encode(ByteWriter& w, const RoomReadyMsg& m) { w.u32(m.roomId); w.u8(m.slot); w.u8(m.ready ? 1 : 0); w.u8(m.readyCount); w.u8(m.needed); }
bool decode(ByteReader& r, RoomReadyMsg& m) {
    m.roomId = r.u32(); m.slot = r.u8(); m.ready = r.u8() != 0; m.readyCount = r.u8(); m.needed = r.u8();
    return r.ok();
}

void encode(ByteWriter& w, const BattleStartMsg& m) {
    w.u32(m.roomId); w.u32(m.startInMs); w.u16(m.mapW); w.u16(m.mapH); w.u32(m.battleMaxSec); w.u32(m.tickMs); w.u64(m.seed);
}
bool decode(ByteReader& r, BattleStartMsg& m) {
    m.roomId = r.u32(); m.startInMs = r.u32(); m.mapW = r.u16(); m.mapH = r.u16();
    m.battleMaxSec = r.u32(); m.tickMs = r.u32(); m.seed = r.u64();
    return r.ok();
}

void encode(ByteWriter& w, const BattleInputMsg& m) { w.u8((uint8_t)m.cmd); w.f32(m.x); w.f32(m.y); w.u16(m.targetUnitId); }
bool decode(ByteReader& r, BattleInputMsg& m) {
    m.cmd = (InputCmd)r.u8(); m.x = r.f32(); m.y = r.f32(); m.targetUnitId = r.u16();
    return r.ok();
}

void encode(ByteWriter& w, const BattleSnapshotMsg& m) {
    w.u32(m.tick); w.u32(m.elapsedMs); w.u8((uint8_t)m.phase);
    w.u16((uint16_t)m.units.size());
    for (const auto& u : m.units) {
        w.u16(u.unitId); w.u8((uint8_t)u.type); w.u8(u.team); w.u8(u.ownerSlot);
        w.f32(u.x); w.f32(u.y); w.u16(u.hp); w.u16(u.maxHp); w.u8(u.level); w.u8(u.flags);
        w.u16(u.targetId); w.u16(u.respawnMs);
    }
}
bool decode(ByteReader& r, BattleSnapshotMsg& m) {
    m.tick = r.u32(); m.elapsedMs = r.u32(); m.phase = (RoomPhase)r.u8();
    uint16_t n = r.u16();
    m.units.clear();
    for (uint16_t i = 0; i < n && r.ok(); ++i) {
        UnitSnapshot u;
        u.unitId = r.u16(); u.type = (UnitType)r.u8(); u.team = r.u8(); u.ownerSlot = r.u8();
        u.x = r.f32(); u.y = r.f32(); u.hp = r.u16(); u.maxHp = r.u16(); u.level = r.u8(); u.flags = r.u8();
        u.targetId = r.u16(); u.respawnMs = r.u16();
        m.units.push_back(u);
    }
    return r.ok();
}

void encode(ByteWriter& w, const BattleEventMsg& m) {
    w.u32(m.tick); w.u8((uint8_t)m.type); w.u16(m.unitA); w.u16(m.unitB); w.i32(m.value);
}
bool decode(ByteReader& r, BattleEventMsg& m) {
    m.tick = r.u32(); m.type = (BattleEventType)r.u8(); m.unitA = r.u16(); m.unitB = r.u16(); m.value = r.i32();
    return r.ok();
}

void encode(ByteWriter& w, const BattleEndMsg& m) {
    w.u32(m.roomId); w.u8(m.winnerTeam); w.u8((uint8_t)m.reason); w.u32(m.durationSec);
    w.u8((uint8_t)m.players.size());
    for (const auto& p : m.players) {
        w.u8(p.slot); w.u8(p.team); w.u64(p.accountId); w.u16(p.kills); w.u16(p.deaths); w.u8(p.won ? 1 : 0); w.u16(p.level);
    }
}
bool decode(ByteReader& r, BattleEndMsg& m) {
    m.roomId = r.u32(); m.winnerTeam = r.u8(); m.reason = (BattleEndReason)r.u8(); m.durationSec = r.u32();
    uint8_t n = r.u8();
    m.players.clear();
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        BattleEndPlayer p;
        p.slot = r.u8(); p.team = r.u8(); p.accountId = r.u64(); p.kills = r.u16(); p.deaths = r.u16();
        p.won = r.u8() != 0; p.level = r.u16();
        m.players.push_back(p);
    }
    return r.ok();
}

void encode(ByteWriter& w, const PortalInfoMsg& m) { w.u16(m.port); w.u8(m.tls ? 1 : 0); w.str(m.publicUrl); w.str(m.token); }
bool decode(ByteReader& r, PortalInfoMsg& m) { m.port = r.u16(); m.tls = r.u8() != 0; m.publicUrl = r.str(); m.token = r.str(); return r.ok(); }

void encode(ByteWriter& w, const RewardNoticeMsg& m) { w.u8(m.kind); w.u32(m.streakDays); w.u64(m.amount); w.u64(m.balance); w.str(m.message); }
bool decode(ByteReader& r, RewardNoticeMsg& m) { m.kind = r.u8(); m.streakDays = r.u32(); m.amount = r.u64(); m.balance = r.u64(); m.message = r.str(); return r.ok(); }

void encode(ByteWriter& w, const RoomLeftMsg& m) { w.u32(m.roomId); w.u8((uint8_t)m.result); }
bool decode(ByteReader& r, RoomLeftMsg& m) { m.roomId = r.u32(); m.result = (Result)r.u8(); return r.ok(); }

void encode(ByteWriter& w, const ErrorMsg& m) { w.u16(m.code); w.str(m.message); }
bool decode(ByteReader& r, ErrorMsg& m) { m.code = r.u16(); m.message = r.str(); return r.ok(); }

// ---------------------------------------------------------------- names
const char* toString(MsgId id) {
    switch (id) {
        case MsgId::C2S_Ping: return "C2S_Ping";
        case MsgId::S2C_Pong: return "S2C_Pong";
        case MsgId::C2S_LoginReq: return "C2S_LoginReq";
        case MsgId::S2C_LoginRes: return "S2C_LoginRes";
        case MsgId::C2S_ReconnectReq: return "C2S_ReconnectReq";
        case MsgId::S2C_ReconnectRes: return "S2C_ReconnectRes";
        case MsgId::C2S_LogoutReq: return "C2S_LogoutReq";
        case MsgId::S2C_Kick: return "S2C_Kick";
        case MsgId::C2S_MatchReq: return "C2S_MatchReq";
        case MsgId::S2C_MatchRes: return "S2C_MatchRes";
        case MsgId::C2S_MatchCancel: return "C2S_MatchCancel";
        case MsgId::S2C_RoomEnter: return "S2C_RoomEnter";
        case MsgId::S2C_RoomPlayerStatus: return "S2C_RoomPlayerStatus";
        case MsgId::S2C_BattleStart: return "S2C_BattleStart";
        case MsgId::C2S_ReadyReq: return "C2S_ReadyReq";
        case MsgId::S2C_RoomReady: return "S2C_RoomReady";
        case MsgId::C2S_BattleInput: return "C2S_BattleInput";
        case MsgId::S2C_BattleSnapshot: return "S2C_BattleSnapshot";
        case MsgId::S2C_BattleEvent: return "S2C_BattleEvent";
        case MsgId::S2C_BattleEnd: return "S2C_BattleEnd";
        case MsgId::C2S_LeaveRoom: return "C2S_LeaveRoom";
        case MsgId::S2C_RoomLeft: return "S2C_RoomLeft";
        case MsgId::S2C_SessionReset: return "S2C_SessionReset";
        case MsgId::S2C_PortalInfo: return "S2C_PortalInfo";
        case MsgId::S2C_RewardNotice: return "S2C_RewardNotice";
        case MsgId::S2C_Error: return "S2C_Error";
    }
    return "Unknown";
}

const char* toString(PlayerState s) {
    switch (s) {
        case PlayerState::Offline: return "Offline";
        case PlayerState::Lobby: return "Lobby";
        case PlayerState::Matching: return "Matching";
        case PlayerState::InRoom: return "InRoom";
        case PlayerState::InBattle: return "InBattle";
    }
    return "?";
}

const char* toString(Result r) {
    switch (r) {
        case Result::Ok: return "Ok";
        case Result::InvalidCredentials: return "InvalidCredentials";
        case Result::AccountNotFound: return "AccountNotFound";
        case Result::AlreadyLoggedIn: return "AlreadyLoggedIn";
        case Result::InvalidToken: return "InvalidToken";
        case Result::TokenExpired: return "TokenExpired";
        case Result::InvalidState: return "InvalidState";
        case Result::InvalidParameter: return "InvalidParameter";
        case Result::ServerFull: return "ServerFull";
        case Result::VersionMismatch: return "VersionMismatch";
        case Result::NotLoggedIn: return "NotLoggedIn";
        case Result::InternalError: return "InternalError";
        case Result::AccountBanned: return "AccountBanned";
    }
    return "?";
}

} // namespace arena::proto
