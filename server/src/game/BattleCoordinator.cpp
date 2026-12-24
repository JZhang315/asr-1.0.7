#include "game/BattleCoordinator.h"
#include "game/Lobby.h"
#include "game/LoginManager.h"
#include "app/Session.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <algorithm>
#include <sstream>

namespace arena::game {

using namespace proto;

BattleCoordinator::BattleCoordinator(Lobby& lobby, BattleWorkerPool& workers, bool localBattlesAllowed)
    : lobby_(lobby), workers_(workers), localAllowed_(localBattlesAllowed) {
    // Room ids carry a 12-bit "incarnation" prefix taken from the start time so a
    // restarted lobby never reuses the id of a room still alive on a battle node.
    nextRoomId_ = (((uint32_t)(platform::wallClockMs() / 1000) & 0xFFFu) << 20) | 1u;
}

bool BattleCoordinator::canAllocate() const {
    if (remote_ && !remote_->pickBattleNode().empty()) return true;
    return localAllowed_;
}

RoomRef* BattleCoordinator::ref(uint32_t roomId) {
    auto it = rooms_.find(roomId);
    return it == rooms_.end() ? nullptr : &it->second;
}

size_t BattleCoordinator::remoteRoomCount() const {
    size_t n = 0;
    for (auto& kv : rooms_) if (!kv.second.node.empty()) ++n;
    return n;
}

uint32_t BattleCoordinator::createRoom(uint8_t size, const std::vector<std::shared_ptr<Player>>& players, int bots) {
    std::string node = remote_ ? remote_->pickBattleNode() : std::string();
    if (node.empty() && !localAllowed_) {
        LOG_WARN() << "no battle node available: cannot create a room for " << players.size() << " players";
        return 0;
    }
    uint32_t roomId = nextRoomId_++;
    RoomRef r;
    r.id = roomId;
    r.size = size;
    r.node = node;
    r.createdMs = platform::wallClockMs();
    auto& list = roomPlayers_[roomId];

    std::shared_ptr<Room> room;
    BattleWorker* worker = nullptr;
    if (node.empty()) {
        worker = &workers_.leastLoaded();
        worker->addRoom();
        room = std::make_shared<Room>(roomId, size, lobby_, *worker, lobby_.scheduler(), lobby_.settings(), worker->index());
        r.local = room;
        r.worker = worker->index();
    }

    std::vector<RemoteMember> members;
    uint8_t slot = 0;
    for (auto& p : players) {
        p->matchSize = 0;
        p->roomId = roomId;
        p->slot = slot;
        p->room = room;          // null for remote rooms
        p->battleNode = node;
        lobby_.logins().setState(*p, PlayerState::InRoom);
        list.push_back(p->accountId);
        r.names.push_back(p->name);
        if (room) {
            if (p->session) p->session->setRoom(room);
            auto session = p->session;
            uint64_t aid = p->accountId;
            std::string name = p->name;
            uint8_t sl = slot;
            room->strand()->post([room, sl, aid, name, session] { room->addMember(sl, aid, name, false, session); });
        } else {
            RemoteMember m;
            m.accountId = p->accountId;
            m.slot = slot;
            m.name = p->name;
            m.isBot = false;
            if (p->session) { m.ownerNode = p->session->ownerNode(); m.connId = p->session->connectionId(); }
            r.members.push_back(m);
            members.push_back(std::move(m));
        }
        lobby_.logins().syncRegistry(*p);
        ++slot;
    }
    for (int i = 0; i < bots; ++i) {
        uint64_t bid = nextBotId_++;
        std::string name = "Bot-" + std::to_string(bid & 0xFFFF);
        r.names.push_back(name);
        uint8_t sl = slot++;
        if (room) {
            room->strand()->post([room, sl, bid, name] { room->addMember(sl, bid, name, true, nullptr); });
        } else {
            RemoteMember m;
            m.accountId = bid; m.slot = sl; m.name = name; m.isBot = true;
            r.members.push_back(m);
            members.push_back(std::move(m));
        }
    }
    rooms_[roomId] = std::move(r);

    if (room) {
        room->strand()->post([room] { room->start(); });
        LOG_INFO() << "room " << roomId << " allocated to local battle-" << worker->index() << ": size=" << (int)size
                   << " humans=" << players.size() << " bots=" << bots;
    } else {
        remote_->roomCreate(node, roomId, size, members);
        for (auto& p : players) if (p->session) remote_->routeSet(*p->session, node, roomId);
        LOG_INFO() << "room " << roomId << " allocated to battle node " << node << ": size=" << (int)size
                   << " humans=" << players.size() << " bots=" << bots;
    }
    Stats::instance().roomsActive.fetch_add(1);
    return roomId;
}

void BattleCoordinator::attach(Player& p, const std::shared_ptr<Session>& s) {
    if (!p.roomId) return;
    uint64_t aid = p.accountId;
    if (p.room) {
        auto room = p.room;
        s->setRoom(room);
        room->strand()->post([room, aid, s] { room->memberReconnected(aid, s); });
    } else if (remote_ && !p.battleNode.empty()) {
        // After a lobby restart the battle node still holds the member's session when the
        // client resumed on the same gateway connection: only refresh the route then.
        bool sameConnection = p.restoredConnId != 0 && p.restoredConnId == s->connectionId() && p.restoredOwner == s->ownerNode();
        if (!sameConnection) remote_->roomMemberSession(p.battleNode, p.roomId, aid, s->ownerNode(), s->connectionId());
        remote_->routeSet(*s, p.battleNode, p.roomId);
    }
    p.restoredOwner.clear();
    p.restoredConnId = 0;
}

void BattleCoordinator::detach(Player& p) {
    if (!p.roomId) return;
    uint64_t aid = p.accountId;
    if (p.room) {
        auto room = p.room;
        room->strand()->post([room, aid] { room->memberDisconnected(aid); });
    } else if (remote_ && !p.battleNode.empty()) {
        remote_->roomMemberSession(p.battleNode, p.roomId, aid, "", 0);
    }
    lobby_.logins().markDisconnectedInBattle(p, true);
}

void BattleCoordinator::forgetMembership(Player& p) {
    auto rp = roomPlayers_.find(p.roomId);
    if (rp != roomPlayers_.end())
        rp->second.erase(std::remove(rp->second.begin(), rp->second.end(), p.accountId), rp->second.end());
    if (p.session) {
        p.session->setRoom(nullptr);
        if (remote_ && !p.battleNode.empty()) remote_->routeSet(*p.session, "", 0);
    }
    p.room.reset();
    p.roomId = 0;
    p.battleNode.clear();
    p.slot = kNoSlot;
    lobby_.logins().markDisconnectedInBattle(p, false);
}

void BattleCoordinator::leave(Player& p) {
    if (!p.roomId) return;
    uint32_t roomId = p.roomId;
    uint64_t aid = p.accountId;
    if (p.room) {
        auto room = p.room;
        room->strand()->post([room, aid] { room->memberLeft(aid); });
    } else if (remote_ && !p.battleNode.empty()) {
        remote_->roomMemberLeft(p.battleNode, roomId, aid);
    }
    forgetMembership(p);
    lobby_.logins().setState(p, PlayerState::Lobby);
    lobby_.logins().syncRegistry(p);
    LOG_INFO() << "player " << p.name << " left room " << roomId;
}

void BattleCoordinator::ready(Player& p) {
    if (!p.roomId) return;
    uint64_t aid = p.accountId;
    if (p.room) {
        auto room = p.room;
        room->strand()->post([room, aid] { room->memberReady(aid); });
    } else if (remote_ && !p.battleNode.empty()) {
        remote_->roomReady(p.battleNode, p.roomId, aid);
    }
}

void BattleCoordinator::onRoomRunning(uint32_t roomId) {
    if (RoomRef* r = ref(roomId)) {
        r->running = true;
        if (!r->node.empty()) Stats::instance().battlesStarted.fetch_add(1);   // local rooms count in Room::tick
    }
    auto it = roomPlayers_.find(roomId);
    if (it == roomPlayers_.end()) return;
    for (uint64_t aid : it->second) {
        auto p = lobby_.logins().find(aid);
        if (p && p->state == PlayerState::InRoom) { lobby_.logins().setState(*p, PlayerState::InBattle); lobby_.logins().syncRegistry(*p); }
    }
}

std::vector<PlayerBattleResult> battleResults(const db::BattleRecord& rec, const std::vector<db::BattleStatsDelta>& deltas) {
    std::vector<PlayerBattleResult> out;
    for (const auto& d : deltas) {
        const db::BattleRecord::Participant* me = nullptr;
        for (const auto& p : rec.players) if (!p.isBot && p.accountId == d.accountId) me = &p;
        PlayerBattleResult r;
        r.accountId = d.accountId;
        r.won = d.counted && d.won;
        r.kills = d.kills;
        r.deaths = d.deaths;
        for (const auto& p : rec.players) if (me && !p.isBot && p.team != me->team) r.humanOpponent = true;
        out.push_back(std::move(r));
    }
    return out;
}

void BattleCoordinator::reportToPortal(uint32_t roomId, const db::BattleRecord& rec, const std::vector<db::BattleStatsDelta>& deltas) {
    auto* ps = lobby_.playerServices();
    if (!ps || deltas.empty()) return;
    auto results = battleResults(rec, deltas);
    for (auto& r : results) if (auto p = lobby_.logins().find(r.accountId)) r.name = p->name;
    ps->onBattleFinished(roomId, rec.startedMs, std::move(results));
}

void BattleCoordinator::onRoomFinished(uint32_t roomId, const BattleEndMsg& end, const db::BattleRecord& rec, bool recordStats) {
    if (!rooms_.count(roomId)) {
        // A room of the previous lobby incarnation that ended on a battle node before this
        // lobby could adopt it (result queued while we were down). The record is complete, so
        // keep the statistics; players restored into that room go back to the lobby.
        size_t released = 0;
        std::vector<std::shared_ptr<Player>> inRoom;
        for (auto& kv : lobby_.logins().players()) if (kv.second->roomId == roomId) inRoom.push_back(kv.second);
        for (auto& p : inRoom) { releasePlayer(*p, &end); ++released; }
        if (recordStats) {
            std::vector<db::BattleStatsDelta> deltas;
            for (const auto& rp : rec.players) {
                if (rp.isBot || rp.accountId == 0) continue;
                db::BattleStatsDelta d;
                d.accountId = rp.accountId;
                d.counted = end.winnerTeam != kNoTeam;
                d.won = rp.won;
                d.kills = rp.kills;
                d.deaths = rp.deaths;
                deltas.push_back(d);
                if (d.counted) { if (auto p = lobby_.logins().find(rp.accountId)) { if (d.won) p->wins++; else p->losses++; } }
            }
            if (!deltas.empty()) lobby_.repo().applyBattleResult(deltas);
            lobby_.repo().recordBattle(rec);
            reportToPortal(roomId, rec, deltas);
        }
        LOG_INFO() << "room " << roomId << " (previous lobby incarnation) finished on its battle node: result recorded, "
                   << released << " players returned to the lobby";
        return;
    }
    std::vector<db::BattleStatsDelta> deltas;
    auto it = roomPlayers_.find(roomId);
    if (it != roomPlayers_.end()) {
        for (uint64_t aid : it->second) {
            auto p = lobby_.logins().find(aid);
            if (!p) continue;
            if (recordStats) {
                for (const auto& rp : end.players) {
                    if (rp.accountId != aid) continue;
                    db::BattleStatsDelta d;
                    d.accountId = aid;
                    d.counted = end.winnerTeam != kNoTeam;
                    d.won = rp.won;
                    d.kills = rp.kills;
                    d.deaths = rp.deaths;
                    deltas.push_back(d);
                    if (d.counted) { if (d.won) p->wins++; else p->losses++; }
                }
            }
            if (p->roomId == roomId) {
                if (p->session) {
                    p->session->setRoom(nullptr);
                    if (remote_ && !p->battleNode.empty()) remote_->routeSet(*p->session, "", 0);
                }
                p->room.reset();
                p->roomId = 0;
                p->battleNode.clear();
                p->slot = kNoSlot;
                lobby_.logins().markDisconnectedInBattle(*p, false);
                lobby_.logins().setState(*p, PlayerState::Lobby);
                if (!p->connected) p->disconnectedAtMs = platform::monotonicMs();   // grace starts now
                lobby_.logins().syncRegistry(*p);
            }
        }
        roomPlayers_.erase(it);
    }
    if (recordStats) {
        if (!deltas.empty()) lobby_.repo().applyBattleResult(deltas);
        lobby_.repo().recordBattle(rec);
        reportToPortal(roomId, rec, deltas);
    }
    auto rit = rooms_.find(roomId);
    if (rit != rooms_.end()) {
        if (rit->second.worker >= 0) workers_.at((size_t)rit->second.worker).removeRoom();
        rooms_.erase(rit);
        Stats::instance().roomsActive.fetch_sub(1);
        Stats::instance().battlesFinished.fetch_add(1);
    }
}

void BattleCoordinator::onBattleNodeDown(const std::string& node) {
    reportedNodes_.erase(node);
    std::vector<uint32_t> lost;
    for (auto& kv : rooms_) if (kv.second.node == node) lost.push_back(kv.first);
    size_t pending = releaseUnknownRoomsOn(node);   // restored players whose room we never adopted
    if (pending) { LOG_WARN() << "battle node " << node << " down: " << pending << " restored players returned to the lobby"; }
    if (lost.empty()) return;
    LOG_WARN() << "battle node " << node << " down: " << lost.size() << " rooms lost";
    for (uint32_t roomId : lost) {
        // Tell the connected members the battle is over so their clients leave the battle screen.
        BattleEndMsg end;
        end.roomId = roomId;
        end.winnerTeam = kNoTeam;
        end.reason = BattleEndReason::ServerStop;
        auto it = roomPlayers_.find(roomId);
        if (it != roomPlayers_.end()) {
            for (uint64_t aid : it->second) {
                auto p = lobby_.logins().find(aid);
                if (!p) continue;
                BattleEndPlayer bp;
                bp.slot = p->slot; bp.team = p->slot % 2; bp.accountId = aid;
                end.players.push_back(bp);
            }
            for (uint64_t aid : it->second) {
                auto p = lobby_.logins().find(aid);
                if (p && p->session) p->session->sendMsg(end);
            }
        }
        onRoomFinished(roomId, end, db::BattleRecord{}, false);
    }
}

void BattleCoordinator::terminateAll(BattleEndReason reason, bool localOnly) {
    for (auto& kv : rooms_) {
        if (kv.second.local) {
            auto room = kv.second.local;
            room->strand()->post([room, reason] { room->terminate(reason); });
        } else if (remote_ && !localOnly) {
            remote_->roomTerminate(kv.second.node, kv.first, reason);
        }
    }
}

// ---------------------------------------------------------------- lobby restart: adoption

void BattleCoordinator::adoptRoom(const std::string& node, const AdoptedRoom& ar) {
    if (rooms_.count(ar.id)) return;   // already known (mesh link blip re-announced it)
    RoomRef r;
    r.id = ar.id;
    r.size = ar.size;
    r.node = node;
    r.running = ar.running;
    r.createdMs = ar.createdMs ? ar.createdMs : platform::wallClockMs();
    r.members = ar.members;
    auto& list = roomPlayers_[ar.id];
    list.clear();
    size_t humans = 0, linked = 0;
    for (const auto& m : ar.members) {
        r.names.push_back(m.name);
        if (m.isBot) continue;
        ++humans;
        list.push_back(m.accountId);
        auto p = lobby_.logins().find(m.accountId);
        if (!p) continue;   // registry row not loaded (yet) or the player is gone: attachRestored links it later
        p->roomId = ar.id;
        p->battleNode = node;
        p->slot = m.slot;
        p->room.reset();
        p->roomRestoredAtMs = 0;
        lobby_.logins().setState(*p, ar.running ? PlayerState::InBattle : PlayerState::InRoom);
        if (p->session) attach(*p, p->session);   // resumed before the node reported: announce now
        lobby_.logins().syncRegistry(*p);
        ++linked;
    }
    rooms_[ar.id] = std::move(r);
    Stats::instance().roomsActive.fetch_add(1);
    LOG_INFO() << "adopted room " << ar.id << " from battle node " << node << ": size=" << (int)ar.size << " humans=" << humans
               << " linked=" << linked << (ar.running ? " (running)" : " (waiting)");
}

void BattleCoordinator::nodeReported(const std::string& node) {
    reportedNodes_.insert(node);
    size_t released = releaseUnknownRoomsOn(node);
    size_t rooms = 0;
    for (auto& kv : rooms_) if (kv.second.node == node) ++rooms;
    LOG_INFO() << "battle node " << node << " reported its rooms: " << rooms << " hosted here, " << released
               << " restored players referenced rooms that no longer exist";
}

void BattleCoordinator::attachRestored(Player& p) {
    if (!p.roomId || p.battleNode.empty()) return;
    if (RoomRef* r = ref(p.roomId)) {
        auto& list = roomPlayers_[p.roomId];
        if (std::find(list.begin(), list.end(), p.accountId) == list.end()) list.push_back(p.accountId);
        for (const auto& m : r->members) if (m.accountId == p.accountId) p.slot = m.slot;
        p.roomRestoredAtMs = 0;
        lobby_.logins().setState(p, r->running ? PlayerState::InBattle : PlayerState::InRoom);
        return;
    }
    if (reportedNodes_.count(p.battleNode)) {   // the node already listed its rooms and this one is gone
        releasePlayer(p, nullptr);
        return;
    }
    p.roomRestoredAtMs = platform::monotonicMs();   // wait for the node's RoomAdopt list
}

void BattleCoordinator::releaseStaleRestored(int64_t nowMs, int64_t maxWaitMs) {
    std::vector<std::shared_ptr<Player>> stale;
    for (auto& kv : lobby_.logins().players()) {
        auto& p = *kv.second;
        if (p.roomRestoredAtMs && p.roomId && !rooms_.count(p.roomId) && nowMs - p.roomRestoredAtMs > maxWaitMs) stale.push_back(kv.second);
    }
    for (auto& p : stale) {
        LOG_INFO() << "restored room " << p->roomId << " of " << p->name << " was never reported by " << p->battleNode << ": back to the lobby";
        BattleEndMsg end;
        end.roomId = p->roomId;
        end.winnerTeam = kNoTeam;
        end.reason = BattleEndReason::ServerStop;
        releasePlayer(*p, &end);
    }
}

size_t BattleCoordinator::releaseUnknownRoomsOn(const std::string& node) {
    std::vector<std::shared_ptr<Player>> gone;
    for (auto& kv : lobby_.logins().players()) {
        auto& p = *kv.second;
        if (p.roomId && p.battleNode == node && !rooms_.count(p.roomId)) gone.push_back(kv.second);
    }
    for (auto& p : gone) {
        BattleEndMsg end;
        end.roomId = p->roomId;
        end.winnerTeam = kNoTeam;
        end.reason = BattleEndReason::ServerStop;
        releasePlayer(*p, &end);
    }
    return gone.size();
}

void BattleCoordinator::releasePlayer(Player& p, const BattleEndMsg* end) {
    if (end && p.session) p.session->sendMsg(*end);   // leave the battle screen
    forgetMembership(p);
    p.roomRestoredAtMs = 0;
    lobby_.logins().setState(p, PlayerState::Lobby);
    if (!p.connected) p.disconnectedAtMs = platform::monotonicMs();   // grace starts now
    lobby_.logins().syncRegistry(p);
}

std::string BattleCoordinator::roomsJson() const {
    std::ostringstream o;
    o << "[";
    bool first = true;
    for (auto& kv : rooms_) {
        const RoomRef& r = kv.second;
        if (!first) o << ",";
        first = false;
        if (r.local) {
            RoomSummary s = r.local->summary();
            o << "{\"id\":" << s.id << ",\"size\":" << (int)s.size << ",\"node\":\"\",\"worker\":" << s.worker << ",\"phase\":" << (int)s.phase
              << ",\"tick\":" << s.tick << ",\"elapsedSec\":" << s.elapsedSec << ",\"humans\":" << s.humans << ",\"bots\":" << s.bots
              << ",\"connected\":" << s.connected << ",\"ready\":" << s.ready
              << ",\"baseHp\":[" << s.baseHp[0] << "," << s.baseHp[1] << "],\"baseMaxHp\":[" << s.baseMaxHp[0] << "," << s.baseMaxHp[1] << "]"
              << ",\"createdMs\":" << s.createdMs << ",\"names\":[";
            for (size_t i = 0; i < s.names.size(); ++i) o << (i ? "," : "") << "\"" << s.names[i] << "\"";
            o << "]}";
        } else {
            o << "{\"id\":" << r.id << ",\"size\":" << (int)r.size << ",\"node\":\"" << r.node << "\",\"worker\":-1,\"phase\":" << (r.running ? 1 : 0)
              << ",\"tick\":0,\"elapsedSec\":" << (platform::wallClockMs() - r.createdMs) / 1000 << ",\"humans\":" << r.names.size()
              << ",\"bots\":0,\"connected\":-1,\"ready\":-1,\"baseHp\":[0,0],\"baseMaxHp\":[0,0],\"createdMs\":" << r.createdMs << ",\"names\":[";
            for (size_t i = 0; i < r.names.size(); ++i) o << (i ? "," : "") << "\"" << r.names[i] << "\"";
            o << "]}";
        }
    }
    o << "]";
    return o.str();
}

} // namespace arena::game
