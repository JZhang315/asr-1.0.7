#include "mesh/MeshProto.h"

#include <algorithm>
#include <cctype>

namespace arena::mesh {

const char* toString(NodeRole r) {
    switch (r) {
        case NodeRole::All: return "all";
        case NodeRole::Gateway: return "gateway";
        case NodeRole::Lobby: return "lobby";
        case NodeRole::Battle: return "battle";
    }
    return "?";
}

bool parseRole(const std::string& in, NodeRole& out) {
    std::string s = in;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (s == "all") { out = NodeRole::All; return true; }
    if (s == "gateway") { out = NodeRole::Gateway; return true; }
    if (s == "lobby") { out = NodeRole::Lobby; return true; }
    if (s == "battle") { out = NodeRole::Battle; return true; }
    return false;
}

const char* toString(MeshType t) {
    switch (t) {
        case MeshType::Hello: return "Hello";
        case MeshType::HelloAck: return "HelloAck";
        case MeshType::Ping: return "Ping";
        case MeshType::Pong: return "Pong";
        case MeshType::ClientOpen: return "ClientOpen";
        case MeshType::ClientFrame: return "ClientFrame";
        case MeshType::ClientClose: return "ClientClose";
        case MeshType::ClientRtt: return "ClientRtt";
        case MeshType::RouteSet: return "RouteSet";
        case MeshType::NodeList: return "NodeList";
        case MeshType::RoomCreate: return "RoomCreate";
        case MeshType::RoomMemberSession: return "RoomMemberSession";
        case MeshType::RoomMemberLeft: return "RoomMemberLeft";
        case MeshType::RoomReady: return "RoomReady";
        case MeshType::RoomTerminate: return "RoomTerminate";
        case MeshType::RoomRunning: return "RoomRunning";
        case MeshType::RoomFinished: return "RoomFinished";
        case MeshType::RoomAdopt: return "RoomAdopt";
        case MeshType::RoomAdoptDone: return "RoomAdoptDone";
        case MeshType::NodeStats: return "NodeStats";
    }
    return "?";
}

// ---------------------------------------------------------------- framing

std::vector<uint8_t> meshFrame(MeshType type, const ByteWriter& body) {
    const auto& b = body.data();
    std::vector<uint8_t> out;
    out.reserve(kMeshHeaderSize + b.size());
    uint32_t n = (uint32_t)b.size();
    for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(n >> (8 * i)));
    out.push_back((uint8_t)(uint16_t)type);
    out.push_back((uint8_t)((uint16_t)type >> 8));
    out.insert(out.end(), b.begin(), b.end());
    return out;
}

bool MeshParser::consume(std::vector<uint8_t>& buf, const Fn& fn, std::string* err) {
    size_t pos = 0;
    while (buf.size() - pos >= kMeshHeaderSize) {
        uint32_t len = (uint32_t)buf[pos] | ((uint32_t)buf[pos + 1] << 8) | ((uint32_t)buf[pos + 2] << 16) | ((uint32_t)buf[pos + 3] << 24);
        uint16_t type = (uint16_t)(buf[pos + 4] | (buf[pos + 5] << 8));
        if (len > kMeshMaxBody) { if (err) *err = "mesh frame too large"; return false; }
        if (type == 0) { if (err) *err = "mesh frame type 0"; return false; }
        if (buf.size() - pos - kMeshHeaderSize < len) break;
        fn((MeshType)type, buf.data() + pos + kMeshHeaderSize, len);
        pos += kMeshHeaderSize + len;
    }
    if (pos > 0) buf.erase(buf.begin(), buf.begin() + (std::ptrdiff_t)pos);
    return true;
}

std::vector<uint8_t> wrapClientFrame(uint64_t connId, proto::MsgId id, const uint8_t* body, size_t len) {
    ByteWriter w(16 + len);
    w.u64(connId);
    w.u16((uint16_t)id);
    w.u16((uint16_t)len);
    w.bytes(body, len);
    return meshFrame(MeshType::ClientFrame, w);
}

std::vector<uint8_t> wrapClientFrame(uint64_t connId, const std::vector<uint8_t>& clientFrame) {
    if (clientFrame.size() < proto::kFrameHeaderSize) return {};
    uint16_t len = (uint16_t)(clientFrame[0] | (clientFrame[1] << 8));
    uint16_t id  = (uint16_t)(clientFrame[2] | (clientFrame[3] << 8));
    return wrapClientFrame(connId, (proto::MsgId)id, clientFrame.data() + proto::kFrameHeaderSize, len);
}

// ---------------------------------------------------------------- codec

static void putBytes(ByteWriter& w, const std::vector<uint8_t>& b) { w.u16((uint16_t)b.size()); w.bytes(b.data(), b.size()); }
static bool getBytes(ByteReader& r, std::vector<uint8_t>& b) {
    uint16_t n = r.u16();
    if (!r.ok() || r.remaining() < n) return false;
    b.resize(n);
    for (uint16_t i = 0; i < n; ++i) b[i] = r.u8();
    return r.ok();
}

void encode(ByteWriter& w, const HelloMsg& m) { w.u16(m.version); w.str(m.nodeId); w.u8((uint8_t)m.role); w.str(m.advertiseAddr); }
bool decode(ByteReader& r, HelloMsg& m) { m.version = r.u16(); m.nodeId = r.str(); m.role = (NodeRole)r.u8(); m.advertiseAddr = r.str(); return r.ok(); }

void encode(ByteWriter& w, const HelloAckMsg& m) { w.str(m.nodeId); w.u8((uint8_t)m.role); w.u8(m.ok ? 1 : 0); w.str(m.message); }
bool decode(ByteReader& r, HelloAckMsg& m) { m.nodeId = r.str(); m.role = (NodeRole)r.u8(); m.ok = r.u8() != 0; m.message = r.str(); return r.ok(); }

void encode(ByteWriter& w, const PingMsg& m) { w.u64(m.timeMs); }
bool decode(ByteReader& r, PingMsg& m) { m.timeMs = r.u64(); return r.ok(); }
void encode(ByteWriter& w, const PongMsg& m) { w.u64(m.timeMs); }
bool decode(ByteReader& r, PongMsg& m) { m.timeMs = r.u64(); return r.ok(); }

void encode(ByteWriter& w, const ClientOpenMsg& m) { w.u64(m.connId); w.str(m.peer); }
bool decode(ByteReader& r, ClientOpenMsg& m) { m.connId = r.u64(); m.peer = r.str(); return r.ok(); }

void encode(ByteWriter& w, const ClientFrameMsg& m) { w.u64(m.connId); w.u16(m.msgId); putBytes(w, m.body); }
bool decode(ByteReader& r, ClientFrameMsg& m) { m.connId = r.u64(); m.msgId = r.u16(); return getBytes(r, m.body); }

void encode(ByteWriter& w, const ClientCloseMsg& m) { w.u64(m.connId); w.str(m.reason); }
bool decode(ByteReader& r, ClientCloseMsg& m) { m.connId = r.u64(); m.reason = r.str(); return r.ok(); }

void encode(ByteWriter& w, const ClientRttMsg& m) { w.u64(m.connId); w.u16(m.rttMs); }
bool decode(ByteReader& r, ClientRttMsg& m) { m.connId = r.u64(); m.rttMs = r.u16(); return r.ok(); }

void encode(ByteWriter& w, const RouteSetMsg& m) { w.u64(m.connId); w.str(m.battleNode); w.u32(m.roomId); }
bool decode(ByteReader& r, RouteSetMsg& m) { m.connId = r.u64(); m.battleNode = r.str(); m.roomId = r.u32(); return r.ok(); }

void encode(ByteWriter& w, const NodeListMsg& m) {
    w.u16((uint16_t)m.nodes.size());
    for (const auto& n : m.nodes) { w.str(n.nodeId); w.u8((uint8_t)n.role); w.str(n.addr); }
}
bool decode(ByteReader& r, NodeListMsg& m) {
    uint16_t n = r.u16();
    m.nodes.clear();
    for (uint16_t i = 0; i < n && r.ok(); ++i) { NodeInfo ni; ni.nodeId = r.str(); ni.role = (NodeRole)r.u8(); ni.addr = r.str(); m.nodes.push_back(std::move(ni)); }
    return r.ok();
}

void encode(ByteWriter& w, const RoomCreateMsg& m) {
    w.u32(m.roomId); w.u8(m.size); w.u8((uint8_t)m.members.size());
    for (const auto& x : m.members) { w.u64(x.accountId); w.u8(x.slot); w.str(x.name); w.u8(x.isBot ? 1 : 0); w.str(x.ownerNode); w.u64(x.connId); }
}
bool decode(ByteReader& r, RoomCreateMsg& m) {
    m.roomId = r.u32(); m.size = r.u8();
    uint8_t n = r.u8();
    m.members.clear();
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        RoomMemberInfo x; x.accountId = r.u64(); x.slot = r.u8(); x.name = r.str(); x.isBot = r.u8() != 0; x.ownerNode = r.str(); x.connId = r.u64();
        m.members.push_back(std::move(x));
    }
    return r.ok();
}

void encode(ByteWriter& w, const RoomMemberSessionMsg& m) { w.u32(m.roomId); w.u64(m.accountId); w.str(m.ownerNode); w.u64(m.connId); }
bool decode(ByteReader& r, RoomMemberSessionMsg& m) { m.roomId = r.u32(); m.accountId = r.u64(); m.ownerNode = r.str(); m.connId = r.u64(); return r.ok(); }

void encode(ByteWriter& w, const RoomMemberLeftMsg& m) { w.u32(m.roomId); w.u64(m.accountId); }
bool decode(ByteReader& r, RoomMemberLeftMsg& m) { m.roomId = r.u32(); m.accountId = r.u64(); return r.ok(); }

void encode(ByteWriter& w, const RoomReadyMsg& m) { w.u32(m.roomId); w.u64(m.accountId); }
bool decode(ByteReader& r, RoomReadyMsg& m) { m.roomId = r.u32(); m.accountId = r.u64(); return r.ok(); }

void encode(ByteWriter& w, const RoomTerminateMsg& m) { w.u32(m.roomId); w.u8(m.reason); }
bool decode(ByteReader& r, RoomTerminateMsg& m) { m.roomId = r.u32(); m.reason = r.u8(); return r.ok(); }

void encode(ByteWriter& w, const RoomRunningMsg& m) { w.u32(m.roomId); }
bool decode(ByteReader& r, RoomRunningMsg& m) { m.roomId = r.u32(); return r.ok(); }

void encode(ByteWriter& w, const RoomFinishedMsg& m) {
    w.u32(m.roomId); putBytes(w, m.battleEndBody); w.u8(m.roomSize); w.u64((uint64_t)m.startedMs); w.u64((uint64_t)m.endedMs);
    w.u8((uint8_t)m.players.size());
    for (const auto& p : m.players) { w.u64(p.accountId); w.u8(p.slot); w.u8(p.team); w.u16(p.kills); w.u16(p.deaths); w.u16(p.level); w.u8(p.won ? 1 : 0); w.u8(p.isBot ? 1 : 0); }
}
bool decode(ByteReader& r, RoomFinishedMsg& m) {
    m.roomId = r.u32();
    if (!getBytes(r, m.battleEndBody)) return false;
    m.roomSize = r.u8(); m.startedMs = (int64_t)r.u64(); m.endedMs = (int64_t)r.u64();
    uint8_t n = r.u8();
    m.players.clear();
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        RoomFinishedMsg::P p; p.accountId = r.u64(); p.slot = r.u8(); p.team = r.u8(); p.kills = r.u16(); p.deaths = r.u16(); p.level = r.u16(); p.won = r.u8() != 0; p.isBot = r.u8() != 0;
        m.players.push_back(p);
    }
    return r.ok();
}

void encode(ByteWriter& w, const NodeStatsMsg& m) { w.u32(m.rooms); w.u32(m.clients); w.u32(m.queued); w.u64(m.executed); }
bool decode(ByteReader& r, NodeStatsMsg& m) { m.rooms = r.u32(); m.clients = r.u32(); m.queued = r.u32(); m.executed = r.u64(); return r.ok(); }

void encode(ByteWriter& w, const RoomAdoptMsg& m) {
    w.u32(m.roomId); w.u8(m.size); w.u8(m.phase); w.u64((uint64_t)m.createdWallMs); w.u8((uint8_t)m.members.size());
    for (const auto& x : m.members) { w.u64(x.accountId); w.u8(x.slot); w.str(x.name); w.u8(x.isBot ? 1 : 0); w.str(x.ownerNode); w.u64(x.connId); }
}
bool decode(ByteReader& r, RoomAdoptMsg& m) {
    m.roomId = r.u32(); m.size = r.u8(); m.phase = r.u8(); m.createdWallMs = (int64_t)r.u64();
    uint8_t n = r.u8();
    m.members.clear();
    for (uint8_t i = 0; i < n && r.ok(); ++i) {
        RoomMemberInfo x; x.accountId = r.u64(); x.slot = r.u8(); x.name = r.str(); x.isBot = r.u8() != 0; x.ownerNode = r.str(); x.connId = r.u64();
        m.members.push_back(std::move(x));
    }
    return r.ok();
}
void encode(ByteWriter& w, const RoomAdoptDoneMsg& m) { w.u32(m.rooms); }
bool decode(ByteReader& r, RoomAdoptDoneMsg& m) { m.rooms = r.u32(); return r.ok(); }

} // namespace arena::mesh
