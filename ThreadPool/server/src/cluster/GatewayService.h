// GatewayService.h - the gateway connection router. Terminates client TLS
// connections and relays frames:
//   Ping                      answered here (RTT reported to the lobby)
//   BattleInput               -> battle node that owns the client's room (RouteSet from the lobby)
//   everything else           -> lobby node
//   ClientFrame from a node   -> the client socket
// A gateway holds no game state, so N gateways scale connection count linearly.
#pragma once

#include "core/Config.h"
#include "core/Scheduler.h"
#include "mesh/MeshNode.h"
#include "net/Connection.h"
#include "proto/Messages.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace arena::cluster {

class GatewayService final : public mesh::MeshHandler {
public:
    GatewayService(mesh::MeshNode& mesh, const ServerSettings& settings, Scheduler& sched);
    ~GatewayService() override;

    void start();
    void stop();

    // Factory for the client listener.
    std::shared_ptr<net::ConnectionHandler> makeClientHandler();

    // ---- MeshHandler (I/O threads)
    void onPeerUp(const std::string& nodeId, mesh::NodeRole role, const std::string& addr) override;
    void onPeerDown(const std::string& nodeId, mesh::NodeRole role) override;
    void onPeerMessage(const std::string& nodeId, mesh::NodeRole role, mesh::MeshType type, const uint8_t* body, size_t len) override;

    // ---- client events (I/O threads)
    void clientOpened(uint64_t connId, const std::shared_ptr<net::Connection>& c);
    void clientFrame(uint64_t connId, proto::MsgId id, const uint8_t* body, size_t len);
    void clientClosed(uint64_t connId, const std::string& reason);
    void clientRtt(uint64_t connId, uint16_t rttMs);

    size_t clientCount() const;
    std::string statsJson() const;
    std::string lobbyId() const;
    struct Metrics { size_t clients = 0; int64_t toLobby = 0, toBattle = 0, toClients = 0, dropped = 0; };
    Metrics metrics() const;   // for /api/metrics (any thread)

private:
    struct Client {
        std::weak_ptr<net::Connection> conn;
        std::string peer;
        std::string routeNode;     // battle node for inputs
        uint32_t roomId = 0;
        bool openSent = false;
        uint16_t rtt = 0;
        int64_t rttSentMs = 0;
    };
    void sendToLobby(uint64_t connId, proto::MsgId id, const uint8_t* body, size_t len);
    void closeAllClients(const std::string& reason, proto::KickReason kick);
    void checkLobbyGrace();
    void resetAllClients(const std::string& reason);   // lobby restarted: clients re-authenticate on their open sockets
    void ensureOpen(Client& c, uint64_t connId);

    mesh::MeshNode& mesh_;
    const ServerSettings& settings_;
    Scheduler& sched_;

    mutable std::mutex mu_;
    std::unordered_map<uint64_t, Client> clients_;
    std::string lobbyId_;
    bool hadLobby_ = false;
    int64_t lobbyDownSinceMs_ = 0;
    std::unordered_set<std::string> battleAddrs_;
    TimerId graceTimer_ = 0;

    std::atomic<int64_t> toLobby_{0}, toBattle_{0}, toClients_{0}, droppedNoLobby_{0}, droppedNoRoute_{0}, routesSet_{0}, closesFromNodes_{0};
};

// Per client connection: frame parser that hands everything to the service.
class GatewayClientHandler final : public net::ConnectionHandler {
public:
    explicit GatewayClientHandler(GatewayService& svc) : svc_(svc) {}
    void onConnected(net::Connection& c) override;
    void onData(net::Connection& c, std::vector<uint8_t>& in) override;
    void onClosed(net::Connection& c, const std::string& reason) override;

private:
    GatewayService& svc_;
    proto::FrameParser parser_;
    uint64_t connId_ = 0;
};

} // namespace arena::cluster
