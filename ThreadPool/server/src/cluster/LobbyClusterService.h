// LobbyClusterService.h - the lobby node's view of the cluster.
//   * gateway hub: a RemoteSession per client connection on each gateway; their
//     frames go through the same ClientDispatcher as direct clients
//   * battle node table: load reports, NodeList pushed to gateways
//   * RemoteBattleHost for the coordinator (room commands, RouteSet)
//   * LobbyClusterHooks: forwards inputs of this node's direct clients to battle nodes
// All state lives on the lobby strand; mesh callbacks post there.
#pragma once

#include "app/Session.h"
#include "cluster/RemoteSession.h"
#include "core/Config.h"
#include "core/Scheduler.h"
#include "game/BattleCoordinator.h"
#include "game/Lobby.h"
#include "mesh/MeshNode.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace arena::cluster {

class LobbyClusterService final : public mesh::MeshHandler, public game::RemoteBattleHost, public game::LobbyClusterHooks {
public:
    LobbyClusterService(mesh::MeshNode& mesh, game::Lobby& lobby, Scheduler& sched, const ServerSettings& settings);
    ~LobbyClusterService() override;

    void start();
    void stop();

    // ---- MeshHandler (I/O threads)
    void onPeerUp(const std::string& nodeId, mesh::NodeRole role, const std::string& addr) override;
    void onPeerDown(const std::string& nodeId, mesh::NodeRole role) override;
    void onPeerMessage(const std::string& nodeId, mesh::NodeRole role, mesh::MeshType type, const uint8_t* body, size_t len) override;

    // ---- RemoteBattleHost (lobby strand)
    std::string pickBattleNode() override;
    void roomCreate(const std::string& node, uint32_t roomId, uint8_t size, const std::vector<game::RemoteMember>& members) override;
    void roomMemberSession(const std::string& node, uint32_t roomId, uint64_t accountId, const std::string& ownerNode, uint64_t connId) override;
    void roomMemberLeft(const std::string& node, uint32_t roomId, uint64_t accountId) override;
    void roomReady(const std::string& node, uint32_t roomId, uint64_t accountId) override;
    void roomTerminate(const std::string& node, uint32_t roomId, proto::BattleEndReason reason) override;
    void routeSet(Session& s, const std::string& node, uint32_t roomId) override;

    // ---- LobbyClusterHooks (lobby strand)
    bool forwardBattleFrame(Session& s, const std::string& battleNode, proto::MsgId id, const uint8_t* body, size_t len) override;

    std::string nodesJson() const;
    size_t gatewayClients() const;

private:
    struct GatewayInfo {
        std::string addr;
        int64_t sinceMs = 0;
        std::unordered_map<uint64_t, std::shared_ptr<RemoteSession>> sessions;
    };
    struct BattleInfo {
        std::string addr;
        int64_t sinceMs = 0;
        int64_t lastStatsMs = 0;
        uint32_t rooms = 0, clients = 0, queued = 0;
        uint64_t executed = 0;
    };
    // lobby strand
    void peerUp(const std::string& nodeId, mesh::NodeRole role, const std::string& addr);
    void peerDown(const std::string& nodeId, mesh::NodeRole role);
    void gatewayMessage(const std::string& gw, mesh::MeshType type, std::vector<uint8_t> body);
    void battleMessage(const std::string& node, mesh::MeshType type, std::vector<uint8_t> body);
    void pushNodeList(const std::string& toGateway);
    std::shared_ptr<RemoteSession> sessionFor(const std::string& gw, uint64_t connId, const std::string& peer, bool create);
    void closeGatewaySession(GatewayInfo& g, uint64_t connId, const std::string& reason);
    void refreshJson();

    mesh::MeshNode& mesh_;
    game::Lobby& lobby_;
    Scheduler& sched_;
    const ServerSettings& settings_;
    std::unordered_map<std::string, GatewayInfo> gateways_;
    std::unordered_map<std::string, BattleInfo> battles_;
    std::unordered_map<uint64_t, std::weak_ptr<Session>> direct_;   // this node's own clients with a remote room
    std::vector<TimerId> timers_;
    uint64_t framesFromGateways_ = 0, framesToDirect_ = 0, roomsRemote_ = 0;

    mutable std::mutex jsonMu_;
    std::string nodesJson_ = "{}";
    size_t gatewayClients_ = 0;
};

} // namespace arena::cluster
