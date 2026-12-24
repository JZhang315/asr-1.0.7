// GameServer.h - composition root. Builds the process for its node_role:
//   all      network + game management + battles + storage in one process
//            (gateways may still attach on mesh_listen_port)
//   gateway  client TLS termination + connection router (GatewayService)
//   lobby    game management layer + session registry + coordinator
//   battle   room hosting (BattleNodeService)
#pragma once

#include "cluster/BattleNodeService.h"
#include "cluster/GatewayService.h"
#include "cluster/LobbyClusterService.h"
#include "core/Config.h"
#include "core/Scheduler.h"
#include "core/ThreadPool.h"
#include "db/AccountRepository.h"
#include "game/BattleWorker.h"
#include "game/Lobby.h"
#include "mesh/MeshNode.h"
#include "monitor/MetricsHistory.h"
#include "net/Acceptor.h"
#include "net/IoLoop.h"
#include "net/TlsContext.h"
#include "portal/LobbyLink.h"
#include "portal/PortalApi.h"
#include "portal/PortalService.h"
#include "portal/PortalStore.h"
#include "web/Dashboard.h"

#include <memory>
#include <string>
#include <vector>

namespace arena {

class GameServer {
public:
    explicit GameServer(ServerSettings settings);
    ~GameServer();

    bool start(std::string* err);
    void stop();
    bool running() const { return running_; }
    const ServerSettings& settings() const { return settings_; }
    mesh::NodeRole role() const { return role_; }
    const std::string& nodeId() const { return nodeId_; }

private:
    void teardown();
    bool addClientListener(const std::function<std::shared_ptr<net::ConnectionHandler>()>& factory, std::string* err);
    bool startPortal(std::string* err);
    bool addDashboardListener(const web::HttpRouter& router, std::string* err);

    ServerSettings settings_;
    mesh::NodeRole role_ = mesh::NodeRole::All;
    std::string nodeId_;
    bool running_ = false;

    net::TlsContext tls_;
    ThreadPool pool_;
    game::BattleWorkerPool battleWorkers_;
    Scheduler sched_;
    std::unique_ptr<db::AccountRepository> repo_;
    std::vector<std::unique_ptr<net::IoLoop>> loops_;
    std::vector<net::IoLoop*> loopPtrs_;
    std::unique_ptr<net::Acceptor> acceptor_;
    std::unique_ptr<mesh::MeshNode> mesh_;
    std::unique_ptr<game::Lobby> lobby_;
    std::unique_ptr<web::Dashboard> dashboard_;
    // Player portal: its own I/O loop and worker threads, so uploads, downloads and slow
    // storage never compete with game traffic.
    std::unique_ptr<net::IoLoop> portalLoop_;
    std::unique_ptr<net::Acceptor> portalAcceptor_;
    std::unique_ptr<ThreadPool> portalPool_;
    std::unique_ptr<portal::PortalStore> portalStore_;
    std::unique_ptr<portal::LobbyLink> portalLink_;
    std::unique_ptr<portal::PortalService> portal_;
    std::unique_ptr<portal::PortalApi> portalApi_;
    std::unique_ptr<monitor::MetricsHistory> metrics_;
    std::unique_ptr<cluster::LobbyClusterService> lobbyCluster_;
    std::unique_ptr<cluster::GatewayService> gateway_;
    std::unique_ptr<cluster::BattleNodeService> battleNode_;
};

} // namespace arena
