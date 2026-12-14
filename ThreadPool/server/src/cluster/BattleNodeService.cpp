#include "cluster/BattleNodeService.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <sstream>

namespace arena::cluster {

using namespace proto;
using mesh::MeshType;
using mesh::NodeRole;

BattleNodeService::BattleNodeService(mesh::MeshNode& mesh, game::BattleWorkerPool& workers, ThreadPool& pool, Scheduler& sched, const ServerSettings& settings)
    : mesh_(mesh), workers_(workers), sched_(sched), settings_(settings), strand_(Strand::create(pool)) {}

BattleNodeService::~BattleNodeService() { stop(); }

void BattleNodeService::start() {
    timers_.push_back(sched_.scheduleRepeat(2000, [this] { strand_->post([this] { sendStats(); refreshJson(); }); }));
    timers_.push_back(sched_.scheduleRepeat(1000, [this] { strand_->post([this] { checkLobbyGrace(); }); }));
}

void BattleNodeService::stop() {
    for (auto t : timers_) sched_.cancel(t);
    timers_.clear();
}

size_t BattleNodeService::roomCount() const { return rooms_.size(); }
std::string BattleNodeService::roomsJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return roomsJson_; }
std::string BattleNodeService::statsJson() const { std::lock_guard<std::mutex> lk(jsonMu_); return statsJson_; }
BattleNodeService::Snapshot BattleNodeService::snapshot() const { std::lock_guard<std::mutex> lk(jsonMu_); return snapshot_; }

// ---------------------------------------------------------------- mesh (I/O threads)

void BattleNodeService::onPeerUp(const std::string& nodeId, NodeRole role, const std::string&) {
    strand_->post([this, nodeId, role] { peerUp(nodeId, role); });
}

void BattleNodeService::onPeerDown(const std::string& nodeId, NodeRole role) {
    strand_->post([this, nodeId, role] { peerDown(nodeId, role); });
}

void BattleNodeService::onPeerMessage(const std::string& nodeId, NodeRole role, MeshType type, const uint8_t* body, size_t len) {
    ByteReader r(body, len);
    switch (type) {
        case MeshType::RoomCreate: { mesh::RoomCreateMsg m; if (decode(r, m)) strand_->post([this, m] { roomCreate(m); }); return; }
        case MeshType::RoomMemberSession: { mesh::RoomMemberSessionMsg m; if (decode(r, m)) strand_->post([this, m] { roomMemberSession(m); }); return; }
        case MeshType::RoomMemberLeft: { mesh::RoomMemberLeftMsg m; if (decode(r, m)) strand_->post([this, m] { roomMemberLeft(m); }); return; }
        case MeshType::RoomReady: { mesh::RoomReadyMsg m; if (decode(r, m)) strand_->post([this, m] { roomReady(m); }); return; }
        case MeshType::RoomTerminate: { mesh::RoomTerminateMsg m; if (decode(r, m)) strand_->post([this, m] { roomTerminate(m); }); return; }
        case MeshType::ClientFrame: {
            // Hot path: inputs. Decode here, route on the strand (map lookup only).
            mesh::ClientFrameMsg m;
            if (!decode(r, m)) return;
            strand_->post([this, nodeId, m = std::move(m)] { clientFrame(nodeId, m); });
            return;
        }
        case MeshType::ClientClose: { mesh::ClientCloseMsg m; if (decode(r, m)) strand_->post([this, nodeId, c = m.connId] { clientClose(nodeId, c); }); return; }
        default:
            (void)role;
            return;
    }
}

// ---------------------------------------------------------------- RoomHost (room strands)

void BattleNodeService::onRoomRunning(uint32_t roomId) {
    strand_->post([this, roomId] {
        if (lobbyId_.empty()) return;
        mesh::RoomRunningMsg m;
        m.roomId = roomId;
        mesh_.send(lobbyId_, mesh::meshPack(MeshType::RoomRunning, m));
    });
}

void BattleNodeService::onRoomFinished(uint32_t roomId, BattleEndMsg end, db::BattleRecord rec) {
    strand_->post([this, roomId, end = std::move(end), rec = std::move(rec)] { finished(roomId, end, rec); });
}

// ---------------------------------------------------------------- strand

void BattleNodeService::peerUp(const std::string& nodeId, NodeRole role) {
    if (role == NodeRole::Lobby || role == NodeRole::All) {
        lobbyId_ = nodeId;
        lobbyDownSinceMs_ = 0;
        LOG_INFO() << "battle node: lobby " << nodeId << " is up";
        announceRooms();
        sendStats();
    }
}

void BattleNodeService::peerDown(const std::string& nodeId, NodeRole role) {
    if (role == NodeRole::Lobby || role == NodeRole::All) {
        if (lobbyId_ == nodeId) {
            lobbyId_.clear();
            lobbyDownSinceMs_ = platform::monotonicMs();
        }
        return;
    }
    // A gateway (or the lobby's direct-client side) vanished: every member it owned is gone.
    std::vector<SessionKey> gone;
    for (auto& kv : members_) if (kv.first.owner == nodeId) gone.push_back(kv.first);
    for (auto& k : gone) dropMember(k, true);
    if (!gone.empty()) { LOG_WARN() << "battle node: owner " << nodeId << " down, " << gone.size() << " members disconnected"; }
}

void BattleNodeService::checkLobbyGrace() {
    if (!lobbyId_.empty() || lobbyDownSinceMs_ == 0 || rooms_.empty()) return;
    if (platform::monotonicMs() - lobbyDownSinceMs_ < (int64_t)settings_.battleLobbyGraceSec * 1000) return;
    LOG_WARN() << "battle node: lobby down for " << settings_.battleLobbyGraceSec << "s, terminating " << rooms_.size() << " rooms";
    for (auto& kv : rooms_) {
        auto room = kv.second.room;
        room->strand()->post([room] { room->terminate(BattleEndReason::ServerStop); });
    }
    lobbyDownSinceMs_ = 0;
}

void BattleNodeService::roomCreate(const mesh::RoomCreateMsg& m) {
    if (rooms_.count(m.roomId)) { LOG_WARN() << "battle node: duplicate RoomCreate " << m.roomId; return; }
    game::BattleWorker& worker = workers_.leastLoaded();
    worker.addRoom();
    auto room = std::make_shared<game::Room>(m.roomId, m.size, *this, worker, sched_, settings_, worker.index());
    Hosted h;
    h.room = room;
    h.worker = worker.index();
    h.size = m.size;
    h.createdWallMs = platform::wallClockMs();
    h.roster = m.members;
    for (const auto& mem : m.members) {
        std::shared_ptr<RemoteSession> session;
        if (!mem.isBot && !mem.ownerNode.empty()) {
            session = std::make_shared<RemoteSession>(mesh_, mem.ownerNode, mem.connId, "");
            SessionKey key{mem.ownerNode, mem.connId};
            members_[key] = MemberRef{m.roomId, mem.accountId, session};
            h.members.push_back(key);
        }
        uint8_t slot = mem.slot;
        uint64_t aid = mem.accountId;
        std::string name = mem.name;
        bool bot = mem.isBot;
        std::shared_ptr<Session> s = session;
        room->strand()->post([room, slot, aid, name, bot, s] { room->addMember(slot, aid, name, bot, s); });
    }
    room->strand()->post([room] { room->start(); });
    rooms_[m.roomId] = std::move(h);
    ++roomsHosted_;
    Stats::instance().roomsActive.fetch_add(1);
    LOG_INFO() << "battle node: hosting room " << m.roomId << " (size " << (int)m.size << ") on battle-" << worker.index();
}

void BattleNodeService::roomMemberSession(const mesh::RoomMemberSessionMsg& m) {
    auto it = rooms_.find(m.roomId);
    if (it == rooms_.end()) return;
    auto room = it->second.room;
    // forget any previous connection of this account in this room
    for (auto k = it->second.members.begin(); k != it->second.members.end();) {
        auto mit = members_.find(*k);
        if (mit != members_.end() && mit->second.accountId == m.accountId) {
            mit->second.session->markClosed();
            members_.erase(mit);
            k = it->second.members.erase(k);
        } else {
            ++k;
        }
    }
    uint64_t aid = m.accountId;
    for (auto& x : it->second.roster) if (x.accountId == aid) { x.ownerNode = m.ownerNode; x.connId = m.connId; }
    if (m.ownerNode.empty()) {
        room->strand()->post([room, aid] { room->memberDisconnected(aid); });
        return;
    }
    auto session = std::make_shared<RemoteSession>(mesh_, m.ownerNode, m.connId, "");
    SessionKey key{m.ownerNode, m.connId};
    members_[key] = MemberRef{m.roomId, aid, session};
    it->second.members.push_back(key);
    std::shared_ptr<Session> s = session;
    room->strand()->post([room, aid, s] { room->memberReconnected(aid, s); });
}

void BattleNodeService::roomMemberLeft(const mesh::RoomMemberLeftMsg& m) {
    auto it = rooms_.find(m.roomId);
    if (it == rooms_.end()) return;
    auto room = it->second.room;
    uint64_t aid = m.accountId;
    for (auto k = it->second.members.begin(); k != it->second.members.end();) {
        auto mit = members_.find(*k);
        if (mit != members_.end() && mit->second.accountId == aid) { mit->second.session->markClosed(); members_.erase(mit); k = it->second.members.erase(k); }
        else ++k;
    }
    auto& roster = it->second.roster;
    for (auto x = roster.begin(); x != roster.end();) { if (x->accountId == aid) x = roster.erase(x); else ++x; }
    room->strand()->post([room, aid] { room->memberLeft(aid); });
}

void BattleNodeService::roomReady(const mesh::RoomReadyMsg& m) {
    auto it = rooms_.find(m.roomId);
    if (it == rooms_.end()) return;
    auto room = it->second.room;
    uint64_t aid = m.accountId;
    room->strand()->post([room, aid] { room->memberReady(aid); });
}

void BattleNodeService::roomTerminate(const mesh::RoomTerminateMsg& m) {
    auto it = rooms_.find(m.roomId);
    if (it == rooms_.end()) return;
    auto room = it->second.room;
    auto reason = (BattleEndReason)m.reason;
    room->strand()->post([room, reason] { room->terminate(reason); });
}

void BattleNodeService::clientFrame(const std::string& owner, const mesh::ClientFrameMsg& m) {
    auto it = members_.find(SessionKey{owner, m.connId});
    if (it == members_.end()) { ++inputsDropped_; return; }
    if ((MsgId)m.msgId != MsgId::C2S_BattleInput) return;   // only inputs are routed directly to battle nodes
    auto rit = rooms_.find(it->second.roomId);
    if (rit == rooms_.end()) { ++inputsDropped_; return; }
    ByteReader r(m.body.data(), m.body.size());
    BattleInputMsg in;
    if (!decode(r, in)) return;
    ++inputsRouted_;
    auto room = rit->second.room;
    uint64_t aid = it->second.accountId;
    room->strand()->post([room, aid, in] { room->handleInput(aid, in); });
}

void BattleNodeService::clientClose(const std::string& owner, uint64_t connId) {
    dropMember(SessionKey{owner, connId}, true);
}

void BattleNodeService::dropMember(const SessionKey& key, bool notifyRoom) {
    auto it = members_.find(key);
    if (it == members_.end()) return;
    it->second.session->markClosed();
    uint32_t roomId = it->second.roomId;
    uint64_t aid = it->second.accountId;
    members_.erase(it);
    auto rit = rooms_.find(roomId);
    if (rit == rooms_.end()) return;
    auto& list = rit->second.members;
    for (auto k = list.begin(); k != list.end(); ++k) if (*k == key) { list.erase(k); break; }
    if (notifyRoom) {
        auto room = rit->second.room;
        room->strand()->post([room, aid] { room->memberDisconnected(aid); });
    }
}

void BattleNodeService::finished(uint32_t roomId, const BattleEndMsg& end, const db::BattleRecord& rec) {
    auto it = rooms_.find(roomId);
    if (it != rooms_.end()) {
        for (const auto& k : it->second.members) {
            auto mit = members_.find(k);
            if (mit != members_.end()) { mit->second.session->markClosed(); members_.erase(mit); }
        }
        if (it->second.worker >= 0) workers_.at((size_t)it->second.worker).removeRoom();
        rooms_.erase(it);
        Stats::instance().roomsActive.fetch_sub(1);
        Stats::instance().battlesFinished.fetch_add(1);
        ++roomsFinished_;
    }
    mesh::RoomFinishedMsg m;
    m.roomId = roomId;
    { ByteWriter w; encode(w, end); m.battleEndBody = w.take(); }
    m.roomSize = rec.roomSize;
    m.startedMs = rec.startedMs;
    m.endedMs = rec.endedMs;
    for (const auto& p : rec.players) {
        mesh::RoomFinishedMsg::P x;
        x.accountId = p.accountId; x.slot = p.slot; x.team = p.team; x.kills = p.kills; x.deaths = p.deaths; x.level = p.level; x.won = p.won; x.isBot = p.isBot;
        m.players.push_back(x);
    }
    auto frame = mesh::meshPack(MeshType::RoomFinished, m);
    if (lobbyId_.empty()) {
        // Lobby down (restarting): hand the result to the next incarnation.
        if (pendingResults_.size() < 4096) { pendingResults_.push_back(std::move(frame)); ++resultsQueued_; }
        else { LOG_WARN() << "battle node: room " << roomId << " finished while the lobby is down; result queue full, result lost"; }
        return;
    }
    mesh_.send(lobbyId_, frame);
}

void BattleNodeService::announceRooms() {
    if (lobbyId_.empty()) return;
    for (auto& kv : rooms_) {
        mesh::RoomAdoptMsg m;
        m.roomId = kv.first;
        m.size = kv.second.size;
        m.phase = (uint8_t)kv.second.room->phase();
        m.createdWallMs = kv.second.createdWallMs;
        m.members = kv.second.roster;
        mesh_.send(lobbyId_, mesh::meshPack(MeshType::RoomAdopt, m));
    }
    mesh::RoomAdoptDoneMsg done;
    done.rooms = (uint32_t)rooms_.size();
    mesh_.send(lobbyId_, mesh::meshPack(MeshType::RoomAdoptDone, done));
    roomsAdopted_ += rooms_.size();
    size_t flushed = pendingResults_.size();
    for (auto& f : pendingResults_) mesh_.send(lobbyId_, f);
    pendingResults_.clear();
    LOG_INFO() << "battle node: reported " << rooms_.size() << " hosted rooms to lobby " << lobbyId_ << " and flushed " << flushed << " queued results";
}

void BattleNodeService::sendStats() {
    if (lobbyId_.empty()) return;
    mesh::NodeStatsMsg st;
    st.rooms = (uint32_t)rooms_.size();
    st.clients = (uint32_t)members_.size();
    uint32_t queued = 0; uint64_t executed = 0;
    for (size_t i = 0; i < workers_.size(); ++i) { queued += (uint32_t)workers_.at(i).queued(); executed += workers_.at(i).executed(); }
    st.queued = queued;
    st.executed = executed;
    mesh_.send(lobbyId_, mesh::meshPack(MeshType::NodeStats, st));
}

void BattleNodeService::refreshJson() {
    std::ostringstream rooms;
    rooms << "[";
    bool first = true;
    for (auto& kv : rooms_) {
        game::RoomSummary s = kv.second.room->summary();
        if (!first) rooms << ",";
        first = false;
        rooms << "{\"id\":" << s.id << ",\"size\":" << (int)s.size << ",\"worker\":" << s.worker << ",\"phase\":" << (int)s.phase
              << ",\"tick\":" << s.tick << ",\"elapsedSec\":" << s.elapsedSec << ",\"humans\":" << s.humans << ",\"bots\":" << s.bots
              << ",\"connected\":" << s.connected << ",\"ready\":" << s.ready
              << ",\"baseHp\":[" << s.baseHp[0] << "," << s.baseHp[1] << "],\"baseMaxHp\":[" << s.baseMaxHp[0] << "," << s.baseMaxHp[1] << "]"
              << ",\"createdMs\":" << s.createdMs << ",\"names\":[";
        for (size_t i = 0; i < s.names.size(); ++i) rooms << (i ? "," : "") << "\"" << s.names[i] << "\"";
        rooms << "]}";
    }
    rooms << "]";
    std::ostringstream st;
    st << "{\"role\":\"battle\",\"node\":\"" << mesh_.selfId() << "\",\"lobby\":\"" << lobbyId_ << "\",\"rooms\":" << rooms_.size()
       << ",\"members\":" << members_.size() << ",\"roomsHosted\":" << roomsHosted_ << ",\"roomsFinished\":" << roomsFinished_
       << ",\"inputsRouted\":" << inputsRouted_ << ",\"inputsDropped\":" << inputsDropped_
       << ",\"roomsReported\":" << roomsAdopted_ << ",\"resultsQueued\":" << resultsQueued_ << ",\"resultsPending\":" << pendingResults_.size()
       << ",\"battleWorkers\":[";
    for (size_t i = 0; i < workers_.size(); ++i) {
        auto& w = workers_.at(i);
        st << (i ? "," : "") << "{\"index\":" << w.index() << ",\"rooms\":" << w.rooms() << ",\"queued\":" << w.queued() << ",\"executed\":" << w.executed() << "}";
    }
    st << "],\"peers\":" << mesh_.peersJson() << "}";
    Snapshot snap;
    snap.rooms = (uint32_t)rooms_.size();
    snap.members = (uint32_t)members_.size();
    for (size_t i = 0; i < workers_.size(); ++i) snap.queued += (uint32_t)workers_.at(i).queued();
    snap.inputs = inputsRouted_;
    snap.inputsDropped = inputsDropped_;
    std::lock_guard<std::mutex> lk(jsonMu_);
    snapshot_ = snap;
    roomsJson_ = rooms.str();
    statsJson_ = st.str();
}

} // namespace arena::cluster
