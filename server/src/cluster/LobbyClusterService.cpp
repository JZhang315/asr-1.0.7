#include "cluster/LobbyClusterService.h"
#include "app/ClientDispatcher.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <sstream>

namespace arena::cluster {

using namespace proto;
using mesh::MeshType;
using mesh::NodeRole;

LobbyClusterService::LobbyClusterService(mesh::MeshNode& mesh, game::Lobby& lobby, Scheduler& sched, const ServerSettings& settings)
    : mesh_(mesh), lobby_(lobby), sched_(sched), settings_(settings) {}

LobbyClusterService::~LobbyClusterService() { stop(); }

void LobbyClusterService::start() {
    timers_.push_back(sched_.scheduleRepeat(1000, [this] { lobby_.strand()->post([this] { refreshJson(); }); }));
}

void LobbyClusterService::stop() {
    for (auto t : timers_) sched_.cancel(t);
    timers_.clear();
}

std::string LobbyClusterService::nodesJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return nodesJson_; }
size_t LobbyClusterService::gatewayClients() const { std::lock_guard<std::mutex> lk(jsonMu_); return gatewayClients_; }

// ---------------------------------------------------------------- mesh -> strand

void LobbyClusterService::onPeerUp(const std::string& nodeId, NodeRole role, const std::string& addr) {
    lobby_.strand()->post([this, nodeId, role, addr] { peerUp(nodeId, role, addr); });
}

void LobbyClusterService::onPeerDown(const std::string& nodeId, NodeRole role) {
    lobby_.strand()->post([this, nodeId, role] { peerDown(nodeId, role); });
}

void LobbyClusterService::onPeerMessage(const std::string& nodeId, NodeRole role, MeshType type, const uint8_t* body, size_t len) {
    std::vector<uint8_t> copy(body, body + len);
    if (role == NodeRole::Gateway) {
        lobby_.strand()->post([this, nodeId, type, copy = std::move(copy)]() mutable { gatewayMessage(nodeId, type, std::move(copy)); });
    } else if (role == NodeRole::Battle) {
        lobby_.strand()->post([this, nodeId, type, copy = std::move(copy)]() mutable { battleMessage(nodeId, type, std::move(copy)); });
    }
}

// ---------------------------------------------------------------- peers

void LobbyClusterService::peerUp(const std::string& nodeId, NodeRole role, const std::string& addr) {
    int64_t now = platform::monotonicMs();
    if (role == NodeRole::Gateway) {
        auto& g = gateways_[nodeId];
        g.addr = addr;
        g.sinceMs = now;
        pushNodeList(nodeId);
        LOG_INFO() << "cluster: gateway " << nodeId << " joined";
    } else if (role == NodeRole::Battle) {
        auto& b = battles_[nodeId];
        b.addr = addr;
        b.sinceMs = now;
        pushNodeList("");
        LOG_INFO() << "cluster: battle node " << nodeId << " joined at " << addr;
    }
}

void LobbyClusterService::peerDown(const std::string& nodeId, NodeRole role) {
    if (lobby_.stopping()) {
        // Our own shutdown is closing the links: the sessions and rooms behind them are
        // being handed to the next incarnation, so do not mark them gone in the registry.
        gateways_.erase(nodeId);
        battles_.erase(nodeId);
        return;
    }
    if (role == NodeRole::Gateway) {
        auto it = gateways_.find(nodeId);
        if (it == gateways_.end()) return;
        size_t n = it->second.sessions.size();
        std::vector<uint64_t> ids;
        for (auto& kv : it->second.sessions) ids.push_back(kv.first);
        for (uint64_t id : ids) closeGatewaySession(it->second, id, "gateway " + nodeId + " down");
        gateways_.erase(it);
        LOG_WARN() << "cluster: gateway " << nodeId << " left, " << n << " sessions dropped";
    } else if (role == NodeRole::Battle) {
        battles_.erase(nodeId);
        lobby_.coordinator().onBattleNodeDown(nodeId);
        pushNodeList("");
    }
}

void LobbyClusterService::pushNodeList(const std::string& toGateway) {
    mesh::NodeListMsg m;
    for (auto& kv : battles_) {
        mesh::NodeInfo n;
        n.nodeId = kv.first;
        n.role = NodeRole::Battle;
        n.addr = kv.second.addr;
        m.nodes.push_back(std::move(n));
    }
    auto frame = mesh::meshPack(MeshType::NodeList, m);
    if (!toGateway.empty()) { mesh_.send(toGateway, frame); return; }
    for (auto& kv : gateways_) mesh_.send(kv.first, frame);
}

// ---------------------------------------------------------------- gateway hub

std::shared_ptr<RemoteSession> LobbyClusterService::sessionFor(const std::string& gw, uint64_t connId, const std::string& peer, bool create) {
    auto git = gateways_.find(gw);
    if (git == gateways_.end()) return nullptr;
    auto& sessions = git->second.sessions;
    auto it = sessions.find(connId);
    if (it != sessions.end()) return it->second;
    if (!create) return nullptr;
    auto s = std::make_shared<RemoteSession>(mesh_, gw, connId, peer.empty() ? gw + "#" + std::to_string(connId) : peer);
    sessions[connId] = s;
    return s;
}

void LobbyClusterService::closeGatewaySession(GatewayInfo& g, uint64_t connId, const std::string& reason) {
    auto it = g.sessions.find(connId);
    if (it == g.sessions.end()) return;
    auto s = it->second;
    g.sessions.erase(it);
    s->markClosed();
    (void)reason;
    if (s->accountId() != 0) lobby_.onSessionClosed(s);
}

void LobbyClusterService::gatewayMessage(const std::string& gw, MeshType type, std::vector<uint8_t> body) {
    ByteReader r(body.data(), body.size());
    auto git = gateways_.find(gw);
    if (git == gateways_.end()) return;
    switch (type) {
        case MeshType::ClientOpen: {
            mesh::ClientOpenMsg m;
            if (decode(r, m)) sessionFor(gw, m.connId, m.peer, true);
            return;
        }
        case MeshType::ClientFrame: {
            mesh::ClientFrameMsg m;
            if (!decode(r, m)) return;
            auto s = sessionFor(gw, m.connId, "", true);
            if (!s) return;
            ++framesFromGateways_;
            Stats::instance().messagesIn.fetch_add(1);
            MsgId id = (MsgId)m.msgId;
            if (id == MsgId::C2S_Ping) return;   // gateways answer pings themselves
            std::string what;
            switch (dispatchClientFrame(lobby_, s, id, m.body.data(), m.body.size(), &what)) {
                case DispatchResult::Ok:
                case DispatchResult::Ignored:
                    break;
                case DispatchResult::NotLoggedIn: {
                    ErrorMsg e; e.code = (uint16_t)Result::NotLoggedIn; e.message = "login first"; s->sendMsg(e);
                    break;
                }
                case DispatchResult::ProtocolError: {
                    Stats::instance().protocolErrors.fetch_add(1);
                    ErrorMsg e; e.code = (uint16_t)Result::InvalidParameter; e.message = what; s->sendMsg(e);
                    break;
                }
            }
            return;
        }
        case MeshType::ClientClose: {
            mesh::ClientCloseMsg m;
            if (decode(r, m)) closeGatewaySession(git->second, m.connId, m.reason);
            return;
        }
        case MeshType::ClientRtt: {
            mesh::ClientRttMsg m;
            if (!decode(r, m)) return;
            if (auto s = sessionFor(gw, m.connId, "", false)) s->setRtt(m.rttMs);
            return;
        }
        default:
            return;
    }
}

// ---------------------------------------------------------------- battle nodes

void LobbyClusterService::battleMessage(const std::string& node, MeshType type, std::vector<uint8_t> body) {
    ByteReader r(body.data(), body.size());
    switch (type) {
        case MeshType::RoomRunning: {
            mesh::RoomRunningMsg m;
            if (decode(r, m)) lobby_.coordinator().onRoomRunning(m.roomId);
            return;
        }
        case MeshType::RoomFinished: {
            mesh::RoomFinishedMsg m;
            if (!decode(r, m)) return;
            BattleEndMsg end;
            ByteReader er(m.battleEndBody.data(), m.battleEndBody.size());
            if (!decode(er, end)) return;
            db::BattleRecord rec;
            rec.roomId = m.roomId;
            rec.roomSize = m.roomSize;
            rec.winnerTeam = end.winnerTeam;
            rec.reason = (uint8_t)end.reason;
            rec.durationSec = end.durationSec;
            rec.startedMs = m.startedMs;
            rec.endedMs = m.endedMs;
            for (const auto& p : m.players) {
                db::BattleRecord::Participant x;
                x.accountId = p.accountId; x.slot = p.slot; x.team = p.team; x.kills = p.kills; x.deaths = p.deaths; x.level = p.level; x.won = p.won; x.isBot = p.isBot;
                rec.players.push_back(x);
            }
            lobby_.coordinator().onRoomFinished(m.roomId, end, rec, true);
            return;
        }
        case MeshType::RoomAdopt: {
            // The battle node kept this room across our restart: take it back.
            mesh::RoomAdoptMsg m;
            if (!decode(r, m)) return;
            game::AdoptedRoom ar;
            ar.id = m.roomId;
            ar.size = m.size;
            ar.running = m.phase == (uint8_t)RoomPhase::Running;
            ar.createdMs = m.createdWallMs;
            for (const auto& x : m.members) {
                game::RemoteMember rm;
                rm.accountId = x.accountId; rm.slot = x.slot; rm.name = x.name; rm.isBot = x.isBot; rm.ownerNode = x.ownerNode; rm.connId = x.connId;
                ar.members.push_back(std::move(rm));
            }
            bool isNew = !lobby_.coordinator().hasRoom(m.roomId);
            lobby_.coordinator().adoptRoom(node, ar);
            if (isNew) ++roomsRemote_;
            return;
        }
        case MeshType::RoomAdoptDone: {
            mesh::RoomAdoptDoneMsg m;
            if (!decode(r, m)) return;
            lobby_.coordinator().nodeReported(node);
            return;
        }
        case MeshType::NodeStats: {
            mesh::NodeStatsMsg m;
            if (!decode(r, m)) return;
            auto it = battles_.find(node);
            if (it == battles_.end()) return;
            it->second.rooms = m.rooms; it->second.clients = m.clients; it->second.queued = m.queued; it->second.executed = m.executed;
            it->second.lastStatsMs = platform::monotonicMs();
            return;
        }
        case MeshType::ClientFrame: {
            // A battle node talking to one of this node's direct clients.
            mesh::ClientFrameMsg m;
            if (!decode(r, m)) return;
            auto it = direct_.find(m.connId);
            if (it == direct_.end()) return;
            if (auto s = it->second.lock()) { ++framesToDirect_; Stats::instance().messagesOut.fetch_add(1); s->send(makeFrame((MsgId)m.msgId, m.body)); }
            else direct_.erase(it);
            return;
        }
        case MeshType::ClientClose: {
            mesh::ClientCloseMsg m;
            if (!decode(r, m)) return;
            auto it = direct_.find(m.connId);
            if (it == direct_.end()) return;
            if (auto s = it->second.lock()) s->close(m.reason);
            direct_.erase(it);
            return;
        }
        default:
            return;
    }
}

// ---------------------------------------------------------------- RemoteBattleHost

std::string LobbyClusterService::pickBattleNode() {
    std::string best;
    uint32_t bestRooms = 0;
    for (auto& kv : battles_) {
        if (!mesh_.isUp(kv.first)) continue;
        if (best.empty() || kv.second.rooms < bestRooms) { best = kv.first; bestRooms = kv.second.rooms; }
    }
    return best;
}

void LobbyClusterService::roomCreate(const std::string& node, uint32_t roomId, uint8_t size, const std::vector<game::RemoteMember>& members) {
    mesh::RoomCreateMsg m;
    m.roomId = roomId;
    m.size = size;
    for (const auto& x : members) {
        mesh::RoomMemberInfo mi;
        mi.accountId = x.accountId; mi.slot = x.slot; mi.name = x.name; mi.isBot = x.isBot;
        mi.ownerNode = x.ownerNode.empty() && !x.isBot ? mesh_.selfId() : x.ownerNode;   // direct client of this node
        mi.connId = x.connId;
        m.members.push_back(std::move(mi));
    }
    auto it = battles_.find(node);
    if (it != battles_.end()) it->second.rooms++;   // optimistic until the next NodeStats
    ++roomsRemote_;
    mesh_.send(node, mesh::meshPack(MeshType::RoomCreate, m));
}

void LobbyClusterService::roomMemberSession(const std::string& node, uint32_t roomId, uint64_t accountId, const std::string& ownerNode, uint64_t connId) {
    mesh::RoomMemberSessionMsg m;
    m.roomId = roomId;
    m.accountId = accountId;
    m.ownerNode = (ownerNode.empty() && connId != 0) ? mesh_.selfId() : ownerNode;
    m.connId = connId;
    mesh_.send(node, mesh::meshPack(MeshType::RoomMemberSession, m));
}

void LobbyClusterService::roomMemberLeft(const std::string& node, uint32_t roomId, uint64_t accountId) {
    mesh::RoomMemberLeftMsg m;
    m.roomId = roomId;
    m.accountId = accountId;
    mesh_.send(node, mesh::meshPack(MeshType::RoomMemberLeft, m));
}

void LobbyClusterService::roomReady(const std::string& node, uint32_t roomId, uint64_t accountId) {
    mesh::RoomReadyMsg m;
    m.roomId = roomId;
    m.accountId = accountId;
    mesh_.send(node, mesh::meshPack(MeshType::RoomReady, m));
}

void LobbyClusterService::roomTerminate(const std::string& node, uint32_t roomId, BattleEndReason reason) {
    mesh::RoomTerminateMsg m;
    m.roomId = roomId;
    m.reason = (uint8_t)reason;
    mesh_.send(node, mesh::meshPack(MeshType::RoomTerminate, m));
}

void LobbyClusterService::routeSet(Session& s, const std::string& node, uint32_t roomId) {
    if (s.ownerNode().empty()) {
        // direct client of this node: inputs are forwarded by forwardBattleFrame
        s.setRemoteRoute(node, roomId);
        if (node.empty()) direct_.erase(s.connectionId());
        else direct_[s.connectionId()] = s.shared_from_this();
        return;
    }
    mesh::RouteSetMsg m;
    m.connId = s.connectionId();
    m.battleNode = node;
    m.roomId = roomId;
    mesh_.send(s.ownerNode(), mesh::meshPack(MeshType::RouteSet, m));
}

bool LobbyClusterService::forwardBattleFrame(Session& s, const std::string& battleNode, MsgId id, const uint8_t* body, size_t len) {
    return mesh_.send(battleNode, mesh::wrapClientFrame(s.connectionId(), id, body, len));
}

// ---------------------------------------------------------------- dashboard

void LobbyClusterService::refreshJson() {
    std::ostringstream o;
    size_t clients = 0;
    o << "{\"node\":\"" << mesh_.selfId() << "\",\"gateways\":[";
    bool first = true;
    for (auto& kv : gateways_) {
        clients += kv.second.sessions.size();
        o << (first ? "" : ",") << "{\"nodeId\":\"" << kv.first << "\",\"addr\":\"" << kv.second.addr << "\",\"sessions\":" << kv.second.sessions.size()
          << ",\"upSec\":" << (platform::monotonicMs() - kv.second.sinceMs) / 1000 << "}";
        first = false;
    }
    o << "],\"battleNodes\":[";
    first = true;
    for (auto& kv : battles_) {
        o << (first ? "" : ",") << "{\"nodeId\":\"" << kv.first << "\",\"addr\":\"" << kv.second.addr << "\",\"rooms\":" << kv.second.rooms
          << ",\"clients\":" << kv.second.clients << ",\"queued\":" << kv.second.queued << ",\"executed\":" << kv.second.executed
          << ",\"up\":" << (mesh_.isUp(kv.first) ? "true" : "false") << ",\"upSec\":" << (platform::monotonicMs() - kv.second.sinceMs) / 1000 << "}";
        first = false;
    }
    o << "],\"directRouted\":" << direct_.size() << ",\"framesFromGateways\":" << framesFromGateways_
      << ",\"framesToDirect\":" << framesToDirect_ << ",\"roomsRemote\":" << roomsRemote_ << ",\"peers\":" << mesh_.peersJson() << "}";
    std::lock_guard<std::mutex> lk(jsonMu_);
    nodesJson_ = o.str();
    gatewayClients_ = clients;
}

} // namespace arena::cluster
