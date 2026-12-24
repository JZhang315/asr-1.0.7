// Lobby.h - the game management layer facade. Owns the lobby strand and the
// three managers that run on it:
//   LoginManager      accounts, sessions, tokens, client status
//   Matchmaker        queues, team allocation, bot fill
//   BattleCoordinator room registry and battle worker allocation
// I/O threads and room strands never touch these directly; they post here.
#pragma once

#include "core/Config.h"
#include "core/Scheduler.h"
#include "core/Strand.h"
#include "core/ThreadPool.h"
#include "db/AccountRepository.h"
#include "game/BattleCoordinator.h"
#include "game/BattleWorker.h"
#include "game/LoginManager.h"
#include "game/Matchmaker.h"
#include "game/PlayerServices.h"
#include "game/SessionRegistry.h"
#include "proto/Messages.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace arena { class Session; }

namespace arena::game {

// Implemented by the cluster layer when this lobby talks to gateways and
// battle nodes. All calls happen on the lobby strand.
class LobbyClusterHooks {
public:
    virtual ~LobbyClusterHooks() = default;
    // A direct client of this node has inputs for a remote room.
    virtual bool forwardBattleFrame(Session& s, const std::string& battleNode, proto::MsgId id, const uint8_t* body, size_t len) = 0;
};

class Lobby : public RoomHost {
public:
    Lobby(ThreadPool& pool, BattleWorkerPool& workers, Scheduler& sched, db::AccountRepository& repo, const ServerSettings& settings,
          std::string nodeId, bool localBattles);
    ~Lobby() override;

    bool start(std::string* err);
    void stop();

    std::shared_ptr<Strand> strand() { return strand_; }
    ThreadPool& pool() { return pool_; }
    Scheduler& scheduler() { return sched_; }
    db::AccountRepository& repo() { return repo_; }
    const ServerSettings& settings() const { return settings_; }
    LoginManager& logins() { return logins_; }
    Matchmaker& matchmaker() { return matchmaker_; }
    BattleCoordinator& coordinator() { return coordinator_; }
    SessionRegistry& registry() { return registry_; }
    const std::string& nodeId() const { return nodeId_; }
    bool stopping() const { return stopping_; }

    // ---- from sessions (I/O threads or gateway hub). Each posts onto the lobby strand.
    void handleLogin(std::shared_ptr<Session> s, proto::LoginReq req);
    void handleReconnect(std::shared_ptr<Session> s, proto::ReconnectReq req);
    void handleLogout(std::shared_ptr<Session> s);
    void handleMatch(std::shared_ptr<Session> s, proto::MatchReq req);
    void handleMatchCancel(std::shared_ptr<Session> s);
    void handleLeaveRoom(std::shared_ptr<Session> s);
    void handleReady(std::shared_ptr<Session> s);
    void onSessionClosed(std::shared_ptr<Session> s);

    // ---- from Room strands. Each posts onto the lobby strand.
    void onRoomRunning(uint32_t roomId) override;
    void onRoomFinished(uint32_t roomId, proto::BattleEndMsg end, db::BattleRecord rec) override;

    // ---- cross-manager hooks (lobby strand), called by LoginManager
    void onPlayerBound(Player& p, const std::shared_ptr<Session>& s);
    void onPlayerDisconnected(Player& p);
    void onPlayerLogout(Player& p);

    // Kick everyone and end every room. Returns after the strand processed it.
    // preserveRemote (lobby role in a cluster): rooms on battle nodes keep running and
    // gateway sessions stay open; the registry rows let the next incarnation adopt both.
    void shutdownAll(bool preserveRemote = false);

    // ---- player portal (optional; set before clients are accepted)
    void setPlayerServices(PlayerServices* services) { playerServices_ = services; }
    PlayerServices* playerServices() { return playerServices_; }

    // ---- cluster integration
    void setClusterHooks(LobbyClusterHooks* hooks) { cluster_ = hooks; }
    LobbyClusterHooks* clusterHooks() { return cluster_; }
    // Called from I/O threads for direct clients whose room is on a battle node.
    void forwardBattleFrame(const std::shared_ptr<Session>& s, const std::string& battleNode, proto::MsgId id, const uint8_t* body, size_t len);

    // ---- dashboard (any thread): JSON snapshots refreshed once a second.
    std::string lobbyJson() const;
    std::string roomsJson() const;
    std::string playersJson() const;
    std::string workersJson() const;
    std::string registryJson() const;

private:
    void restoreSessions(std::vector<SessionLocation> rows);
    void doMatch(const std::shared_ptr<Session>& s, const proto::MatchReq& req);
    void doMatchCancel(const std::shared_ptr<Session>& s);
    void doLeaveRoom(const std::shared_ptr<Session>& s);
    void doReady(const std::shared_ptr<Session>& s);
    void runMatchmaking();
    void refreshDashboard();

    ThreadPool& pool_;
    BattleWorkerPool& workers_;
    Scheduler& sched_;
    db::AccountRepository& repo_;
    ServerSettings settings_;
    std::string nodeId_;
    std::shared_ptr<Strand> strand_;
    SessionRegistry registry_;
    LoginManager logins_;
    Matchmaker matchmaker_;
    BattleCoordinator coordinator_;
    std::vector<TimerId> timers_;
    bool stopping_ = false;
    LobbyClusterHooks* cluster_ = nullptr;
    PlayerServices* playerServices_ = nullptr;

    mutable std::mutex jsonMu_;
    std::string lobbyJson_ = "{}";
    std::string roomsJson_ = "[]";
    std::string playersJson_ = "[]";
    std::string workersJson_ = "[]";
    std::string registryJson_ = "[]";
};

} // namespace arena::game
