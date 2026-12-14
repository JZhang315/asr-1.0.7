// MeshProto.h - internal node-to-node protocol (gateway, lobby, battle nodes).
// Frame = u32 bodyLen | u16 type | body. Little-endian, same ByteWriter/Reader
// as the client protocol. Client frames are relayed verbatim inside
// ClientFrame so the gateway never has to understand game messages.
#pragma once

#include "proto/ByteStream.h"
#include "proto/Messages.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace arena::mesh {

constexpr uint16_t kMeshVersion = 1;
constexpr size_t kMeshHeaderSize = 6;
constexpr size_t kMeshMaxBody = 4 * 1024 * 1024;

enum class NodeRole : uint8_t { All = 0, Gateway = 1, Lobby = 2, Battle = 3 };
const char* toString(NodeRole r);
bool parseRole(const std::string& s, NodeRole& out);

enum class MeshType : uint16_t {
    Hello             = 1,
    HelloAck          = 2,
    Ping              = 3,
    Pong              = 4,
    // client relay between the node that owns the socket and a service node
    ClientOpen        = 10,   // owner -> lobby
    ClientFrame       = 11,   // owner -> service (client's frame) / service -> owner (deliver to client)
    ClientClose       = 12,   // owner -> services (client gone) / service -> owner (close the client)
    ClientRtt         = 13,   // owner -> lobby
    RouteSet          = 14,   // lobby -> owner: battle node for this client's inputs
    NodeList          = 15,   // lobby -> gateways: battle nodes to dial
    // room control between lobby and battle nodes
    RoomCreate        = 20,
    RoomMemberSession = 21,
    RoomMemberLeft    = 22,
    RoomReady         = 23,
    RoomTerminate     = 24,
    RoomRunning       = 30,
    RoomFinished      = 31,
    NodeStats         = 32,
    RoomAdopt         = 33,   // battle -> lobby after (re)connect: a room this node already hosts (lobby restart)
    RoomAdoptDone     = 34,   // battle -> lobby: the RoomAdopt list is complete
};
const char* toString(MeshType t);

struct HelloMsg        { uint16_t version = kMeshVersion; std::string nodeId; NodeRole role = NodeRole::All; std::string advertiseAddr; };
struct HelloAckMsg     { std::string nodeId; NodeRole role = NodeRole::All; bool ok = true; std::string message; };
struct PingMsg         { uint64_t timeMs = 0; };
struct PongMsg         { uint64_t timeMs = 0; };

struct ClientOpenMsg   { uint64_t connId = 0; std::string peer; };
struct ClientFrameMsg  { uint64_t connId = 0; uint16_t msgId = 0; std::vector<uint8_t> body; };
struct ClientCloseMsg  { uint64_t connId = 0; std::string reason; };
struct ClientRttMsg    { uint64_t connId = 0; uint16_t rttMs = 0; };
struct RouteSetMsg     { uint64_t connId = 0; std::string battleNode; uint32_t roomId = 0; };
struct NodeInfo        { std::string nodeId; NodeRole role = NodeRole::All; std::string addr; };
struct NodeListMsg     { std::vector<NodeInfo> nodes; };

struct RoomMemberInfo  { uint64_t accountId = 0; uint8_t slot = 0; std::string name; bool isBot = false; std::string ownerNode; uint64_t connId = 0; };
struct RoomCreateMsg   { uint32_t roomId = 0; uint8_t size = 0; std::vector<RoomMemberInfo> members; };
struct RoomMemberSessionMsg { uint32_t roomId = 0; uint64_t accountId = 0; std::string ownerNode; uint64_t connId = 0; };  // empty owner = disconnected
struct RoomMemberLeftMsg    { uint32_t roomId = 0; uint64_t accountId = 0; };
struct RoomReadyMsg         { uint32_t roomId = 0; uint64_t accountId = 0; };
struct RoomTerminateMsg     { uint32_t roomId = 0; uint8_t reason = 0; };
struct RoomRunningMsg       { uint32_t roomId = 0; };
struct RoomFinishedMsg {
    uint32_t roomId = 0;
    std::vector<uint8_t> battleEndBody;   // encoded proto::BattleEndMsg
    uint8_t roomSize = 0;
    int64_t startedMs = 0, endedMs = 0;
    struct P { uint64_t accountId = 0; uint8_t slot = 0, team = 0; uint16_t kills = 0, deaths = 0, level = 1; bool won = false, isBot = false; };
    std::vector<P> players;
};
struct NodeStatsMsg    { uint32_t rooms = 0; uint32_t clients = 0; uint32_t queued = 0; uint64_t executed = 0; };
// phase: proto::RoomPhase. members: current roster (owner/connId = who holds each member's socket now).
struct RoomAdoptMsg    { uint32_t roomId = 0; uint8_t size = 0; uint8_t phase = 0; int64_t createdWallMs = 0; std::vector<RoomMemberInfo> members; };
struct RoomAdoptDoneMsg { uint32_t rooms = 0; };

// ---- framing
std::vector<uint8_t> meshFrame(MeshType type, const proto::ByteWriter& body);
template <typename M>
std::vector<uint8_t> meshPack(MeshType type, const M& m) { proto::ByteWriter w; encode(w, m); return meshFrame(type, w); }

class MeshParser {
public:
    using Fn = std::function<void(MeshType type, const uint8_t* body, size_t len)>;
    bool consume(std::vector<uint8_t>& buf, const Fn& fn, std::string* err = nullptr);
};

// ---- codec
using proto::ByteWriter; using proto::ByteReader;
void encode(ByteWriter& w, const HelloMsg& m);          bool decode(ByteReader& r, HelloMsg& m);
void encode(ByteWriter& w, const HelloAckMsg& m);       bool decode(ByteReader& r, HelloAckMsg& m);
void encode(ByteWriter& w, const PingMsg& m);           bool decode(ByteReader& r, PingMsg& m);
void encode(ByteWriter& w, const PongMsg& m);           bool decode(ByteReader& r, PongMsg& m);
void encode(ByteWriter& w, const ClientOpenMsg& m);     bool decode(ByteReader& r, ClientOpenMsg& m);
void encode(ByteWriter& w, const ClientFrameMsg& m);    bool decode(ByteReader& r, ClientFrameMsg& m);
void encode(ByteWriter& w, const ClientCloseMsg& m);    bool decode(ByteReader& r, ClientCloseMsg& m);
void encode(ByteWriter& w, const ClientRttMsg& m);      bool decode(ByteReader& r, ClientRttMsg& m);
void encode(ByteWriter& w, const RouteSetMsg& m);       bool decode(ByteReader& r, RouteSetMsg& m);
void encode(ByteWriter& w, const NodeListMsg& m);       bool decode(ByteReader& r, NodeListMsg& m);
void encode(ByteWriter& w, const RoomCreateMsg& m);     bool decode(ByteReader& r, RoomCreateMsg& m);
void encode(ByteWriter& w, const RoomMemberSessionMsg& m); bool decode(ByteReader& r, RoomMemberSessionMsg& m);
void encode(ByteWriter& w, const RoomMemberLeftMsg& m); bool decode(ByteReader& r, RoomMemberLeftMsg& m);
void encode(ByteWriter& w, const RoomReadyMsg& m);      bool decode(ByteReader& r, RoomReadyMsg& m);
void encode(ByteWriter& w, const RoomTerminateMsg& m);  bool decode(ByteReader& r, RoomTerminateMsg& m);
void encode(ByteWriter& w, const RoomRunningMsg& m);    bool decode(ByteReader& r, RoomRunningMsg& m);
void encode(ByteWriter& w, const RoomFinishedMsg& m);   bool decode(ByteReader& r, RoomFinishedMsg& m);
void encode(ByteWriter& w, const NodeStatsMsg& m);      bool decode(ByteReader& r, NodeStatsMsg& m);
void encode(ByteWriter& w, const RoomAdoptMsg& m);      bool decode(ByteReader& r, RoomAdoptMsg& m);
void encode(ByteWriter& w, const RoomAdoptDoneMsg& m);  bool decode(ByteReader& r, RoomAdoptDoneMsg& m);

// Builds a ClientFrame envelope around a complete client frame (4-byte client
// header + body) without re-encoding the body.
std::vector<uint8_t> wrapClientFrame(uint64_t connId, const std::vector<uint8_t>& clientFrame);
std::vector<uint8_t> wrapClientFrame(uint64_t connId, proto::MsgId id, const uint8_t* body, size_t len);

} // namespace arena::mesh
