// Room.h - one match: 2, 4 or 8 players in two teams plus a Battle. The
// BattleCoordinator pins a room to one BattleWorker; the room's strand runs on
// that worker, so all room state is touched by exactly one thread. The
// scheduler posts tick() every tick_ms.
//
// Phases: Waiting (ready-up, then countdown) -> Running -> Finished.
#pragma once

#include "core/Config.h"
#include "core/Executor.h"
#include "core/Scheduler.h"
#include "core/Strand.h"
#include "db/AccountRepository.h"
#include "game/Battle.h"
#include "proto/Messages.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace arena { class Session; }

namespace arena::game {

// Whoever owns the room's lifecycle: the Lobby in-process, or the battle node
// service that relays to the lobby over the mesh. Called on the room strand.
class RoomHost {
public:
    virtual ~RoomHost() = default;
    virtual void onRoomRunning(uint32_t roomId) = 0;
    virtual void onRoomFinished(uint32_t roomId, proto::BattleEndMsg end, db::BattleRecord rec) = 0;
};

struct RoomMember {
    uint8_t slot = 0;
    uint8_t team = 0;
    uint64_t accountId = 0;
    std::string name;
    bool isBot = false;
    bool connected = false;
    bool ready = false;
    bool left = false;
    std::shared_ptr<Session> session;
    int inputCount = 0;
    int64_t inputWindowMs = 0;
};

// Thread-safe copy for the dashboard.
struct RoomSummary {
    uint32_t id = 0;
    uint8_t size = 0;
    int worker = -1;
    proto::RoomPhase phase = proto::RoomPhase::Waiting;
    uint32_t tick = 0;
    uint32_t elapsedSec = 0;
    int humans = 0, bots = 0, connected = 0, ready = 0;
    uint32_t baseHp[2] = {0, 0};
    uint32_t baseMaxHp[2] = {0, 0};
    int64_t createdMs = 0;
    std::vector<std::string> names;
};

class Room : public std::enable_shared_from_this<Room> {
public:
    Room(uint32_t id, uint8_t size, RoomHost& host, Executor& exec, Scheduler& sched,
         const ServerSettings& settings, int workerIndex);
    ~Room();

    uint32_t id() const { return id_; }
    uint8_t size() const { return size_; }
    int workerIndex() const { return workerIndex_; }
    std::shared_ptr<Strand> strand() { return strand_; }
    proto::RoomPhase phase() const { return phase_.load(); }
    RoomSummary summary() const;

    // ---- strand only
    void addMember(uint8_t slot, uint64_t accountId, const std::string& name, bool isBot, std::shared_ptr<Session> session);
    void start();
    void tick();
    void handleInput(uint64_t accountId, const proto::BattleInputMsg& in);
    void memberReady(uint64_t accountId);
    void memberDisconnected(uint64_t accountId);
    void memberReconnected(uint64_t accountId, std::shared_ptr<Session> session);
    void memberLeft(uint64_t accountId);
    void terminate(proto::BattleEndReason reason);

private:
    static BattleConfig makeConfig(uint8_t size, const ServerSettings& s);
    RoomMember* member(uint64_t accountId);
    void beginCountdown(int64_t now);
    void finish(proto::BattleEndReason reason);
    void broadcast(const std::vector<uint8_t>& frame, const RoomMember* except = nullptr);
    void sendRoomEnter(RoomMember& m);
    void sendBattleStart(RoomMember& m);
    void sendSnapshot(RoomMember& m);
    void appendSnapshot(std::vector<uint8_t>& out);
    void broadcastReady(const RoomMember& m);
    uint32_t elapsedMs() const;
    bool anyHumanConnected() const;
    bool allHumansLeft() const;
    bool allHumansReady() const;
    int readyCount() const;
    void updateSummary();

    uint32_t id_;
    uint8_t size_;
    RoomHost& host_;
    Scheduler& sched_;
    const ServerSettings& settings_;
    int workerIndex_;
    std::shared_ptr<Strand> strand_;
    Battle battle_;
    std::vector<RoomMember> members_;
    std::atomic<proto::RoomPhase> phase_{proto::RoomPhase::Waiting};
    TimerId tickTimer_ = 0;
    int64_t createdMs_ = 0;          // monotonic
    int64_t createdWallMs_ = 0;
    int64_t readyDeadlineMs_ = 0;    // start the countdown even if not everybody is ready
    int64_t startAtMs_ = 0;          // 0 until the countdown begins
    int64_t runningSinceMs_ = 0;
    int64_t runningSinceWallMs_ = 0;
    int64_t lastTickMs_ = 0;
    int64_t accumulatorMs_ = 0;
    int64_t lastHumanSeenMs_ = 0;
    int stepsSinceSnapshot_ = 0;
    bool finished_ = false;
    std::vector<uint8_t> finalFrame_;   // encoded BattleEnd, replayed to late reconnects

    mutable std::mutex summaryMu_;
    RoomSummary summary_;
};

} // namespace arena::game
