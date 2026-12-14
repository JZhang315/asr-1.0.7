// BattleNodeService.h - the battle server node. Hosts rooms on this process's
// BattleWorkerPool on behalf of the lobby node:
//   lobby  -> RoomCreate / RoomMemberSession / RoomMemberLeft / RoomReady / RoomTerminate
//   owners -> ClientFrame (BattleInput) / ClientClose for member connections
//   node   -> RoomRunning / RoomFinished / NodeStats to the lobby, frames to owners
// Service state (room and member maps) lives on one strand; room work runs on
// each room's own worker.
#pragma once

#include "cluster/RemoteSession.h"
#include "core/Config.h"
#include "core/Scheduler.h"
#include "core/Strand.h"
#include "core/ThreadPool.h"
#include "game/BattleWorker.h"
#include "game/Room.h"
#include "mesh/MeshNode.h"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace arena::cluster {

class BattleNodeService final : public mesh::MeshHandler, public game::RoomHost {
public:
    BattleNodeService(mesh::MeshNode& mesh, game::BattleWorkerPool& workers, ThreadPool& pool, Scheduler& sched, const ServerSettings& settings);
    ~BattleNodeService() override;

    void start();
    void stop();

    // MeshHandler (I/O threads -> posted to the service strand)
    void onPeerUp(const std::string& nodeId, mesh::NodeRole role, const std::string& addr) override;
    void onPeerDown(const std::string& nodeId, mesh::NodeRole role) override;
    void onPeerMessage(const std::string& nodeId, mesh::NodeRole role, mesh::MeshType type, const uint8_t* body, size_t len) override;

    // RoomHost (room strands -> posted to the service strand)
    void onRoomRunning(uint32_t roomId) override;
    void onRoomFinished(uint32_t roomId, proto::BattleEndMsg end, db::BattleRecord rec) override;

    size_t roomCount() const;
    std::string roomsJson() const;
    std::string statsJson() const;
    struct Snapshot { uint32_t rooms = 0, members = 0, queued = 0; uint64_t inputs = 0, inputsDropped = 0; };
    Snapshot snapshot() const;   // for /api/metrics (any thread; refreshed every 2 s)

private:
    struct Hosted {
        std::shared_ptr<game::Room> room;
        int worker = -1;
        std::vector<SessionKey> members;
        uint8_t size = 0;
        int64_t createdWallMs = 0;
        std::vector<mesh::RoomMemberInfo> roster;   // for RoomAdopt after a lobby restart
    };
    struct MemberRef {
        uint32_t roomId = 0;
        uint64_t accountId = 0;
        std::shared_ptr<RemoteSession> session;
    };
    // strand-only
    void roomCreate(const mesh::RoomCreateMsg& m);
    void roomMemberSession(const mesh::RoomMemberSessionMsg& m);
    void roomMemberLeft(const mesh::RoomMemberLeftMsg& m);
    void roomReady(const mesh::RoomReadyMsg& m);
    void roomTerminate(const mesh::RoomTerminateMsg& m);
    void clientFrame(const std::string& owner, const mesh::ClientFrameMsg& m);
    void clientClose(const std::string& owner, uint64_t connId);
    void peerDown(const std::string& nodeId, mesh::NodeRole role);
    void peerUp(const std::string& nodeId, mesh::NodeRole role);
    void finished(uint32_t roomId, const proto::BattleEndMsg& end, const db::BattleRecord& rec);
    void dropMember(const SessionKey& key, bool notifyRoom);
    void sendStats();
    void checkLobbyGrace();
    void announceRooms();   // lobby (re)connected: RoomAdopt for every hosted room, then queued results
    void refreshJson();

    mesh::MeshNode& mesh_;
    game::BattleWorkerPool& workers_;
    Scheduler& sched_;
    const ServerSettings& settings_;
    std::shared_ptr<Strand> strand_;

    std::unordered_map<uint32_t, Hosted> rooms_;
    std::unordered_map<SessionKey, MemberRef, SessionKeyHash> members_;
    std::string lobbyId_;
    int64_t lobbyDownSinceMs_ = 0;
    std::vector<TimerId> timers_;
    uint64_t roomsHosted_ = 0, roomsFinished_ = 0, inputsRouted_ = 0, inputsDropped_ = 0, roomsAdopted_ = 0, resultsQueued_ = 0;
    std::vector<std::vector<uint8_t>> pendingResults_;   // RoomFinished frames while the lobby is down (bounded)

    mutable std::mutex jsonMu_;
    std::string roomsJson_ = "[]";
    std::string statsJson_ = "{}";
    Snapshot snapshot_;
};

} // namespace arena::cluster
