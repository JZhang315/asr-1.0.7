// BattleCoordinator.h - "battle server allocation". Owns the room registry and
// decides where each room runs:
//   * on a battle node reachable over the mesh (RemoteBattleHost), least loaded first
//   * otherwise on this process's BattleWorkerPool (role all)
// Every call runs on the lobby strand.
#pragma once

#include "db/AccountRepository.h"
#include "game/BattleWorker.h"
#include "game/Player.h"
#include "game/Room.h"
#include "proto/Messages.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace arena { class Session; }

namespace arena::game {

class Lobby;

struct RemoteMember {
    uint64_t accountId = 0;
    uint8_t slot = 0;
    std::string name;
    bool isBot = false;
    std::string ownerNode;   // node holding the member's socket; empty for bots
    uint64_t connId = 0;
};

// A room a battle node still hosts when (re)connecting to this lobby (RoomAdopt).
struct AdoptedRoom {
    uint32_t id = 0;
    uint8_t size = 0;
    bool running = false;
    int64_t createdMs = 0;          // wall clock
    std::vector<RemoteMember> members;
};

// Implemented by the cluster layer (lobby node). Methods are called on the lobby strand.
class RemoteBattleHost {
public:
    virtual ~RemoteBattleHost() = default;
    virtual std::string pickBattleNode() = 0;   // "" when no battle node is connected
    virtual void roomCreate(const std::string& node, uint32_t roomId, uint8_t size, const std::vector<RemoteMember>& members) = 0;
    // ownerNode empty + connId 0 = member disconnected
    virtual void roomMemberSession(const std::string& node, uint32_t roomId, uint64_t accountId, const std::string& ownerNode, uint64_t connId) = 0;
    virtual void roomMemberLeft(const std::string& node, uint32_t roomId, uint64_t accountId) = 0;
    virtual void roomReady(const std::string& node, uint32_t roomId, uint64_t accountId) = 0;
    virtual void roomTerminate(const std::string& node, uint32_t roomId, proto::BattleEndReason reason) = 0;
    // Point the session's owner (gateway or this node) at the battle node for inputs; node "" clears.
    virtual void routeSet(Session& s, const std::string& node, uint32_t roomId) = 0;
};

struct RoomRef {
    uint32_t id = 0;
    uint8_t size = 0;
    std::string node;               // empty = local
    std::shared_ptr<Room> local;
    int worker = -1;
    bool running = false;
    int64_t createdMs = 0;          // wall clock
    std::vector<std::string> names;
    std::vector<RemoteMember> members;   // remote rooms only (seat/slot lookup for restored players)
};

class BattleCoordinator {
public:
    BattleCoordinator(Lobby& lobby, BattleWorkerPool& workers, bool localBattlesAllowed);

    void setRemoteHost(RemoteBattleHost* host) { remote_ = host; }
    bool canAllocate() const;

    // Seats the players (slot i, team i % 2), creates the room and starts ready-up. Returns 0 if nothing could host it.
    uint32_t createRoom(uint8_t size, const std::vector<std::shared_ptr<Player>>& players, int bots);

    void attach(Player& p, const std::shared_ptr<Session>& s);   // (re)connected session joins its room
    void detach(Player& p);                                       // connection lost, seat kept
    void leave(Player& p);                                        // surrender / logout: seat released
    void ready(Player& p);

    void onRoomRunning(uint32_t roomId);
    void onRoomFinished(uint32_t roomId, const proto::BattleEndMsg& end, const db::BattleRecord& rec, bool recordStats = true);
    void onBattleNodeDown(const std::string& node);   // rooms there are lost: members return to the lobby
    // localOnly: rooms on battle nodes keep running (lobby restart in a cluster).
    void terminateAll(proto::BattleEndReason reason, bool localOnly = false);

    // ---- lobby restart: battle nodes report the rooms they still host
    void adoptRoom(const std::string& node, const AdoptedRoom& room);   // idempotent (link blips re-announce)
    void nodeReported(const std::string& node);   // list complete: restored players in rooms it did not list return to the lobby
    bool hasRoom(uint32_t roomId) const { return rooms_.count(roomId) != 0; }
    void attachRestored(Player& p);               // a registry row put p into roomId/battleNode
    void releaseStaleRestored(int64_t nowMs, int64_t maxWaitMs);   // restored rooms never adopted

    size_t roomCount() const { return rooms_.size(); }
    size_t remoteRoomCount() const;
    const std::unordered_map<uint32_t, RoomRef>& rooms() const { return rooms_; }
    std::string roomsJson() const;
    BattleWorkerPool& workers() { return workers_; }

private:
    void reportToPortal(uint32_t roomId, const db::BattleRecord& rec, const std::vector<db::BattleStatsDelta>& deltas);
    void forgetMembership(Player& p);
    RoomRef* ref(uint32_t roomId);
    void releasePlayer(Player& p, const proto::BattleEndMsg* end);   // seat is gone: back to Lobby
    size_t releaseUnknownRoomsOn(const std::string& node);

    Lobby& lobby_;
    BattleWorkerPool& workers_;
    bool localAllowed_;
    RemoteBattleHost* remote_ = nullptr;
    std::unordered_map<uint32_t, RoomRef> rooms_;
    std::unordered_map<uint32_t, std::vector<uint64_t>> roomPlayers_;
    std::unordered_set<std::string> reportedNodes_;   // battle nodes whose RoomAdopt list completed since this lobby started
    uint32_t nextRoomId_ = 1;
    uint64_t nextBotId_ = 0xB000000000000001ull;
};

} // namespace arena::game
