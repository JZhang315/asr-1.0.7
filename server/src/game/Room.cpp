#include "game/Room.h"
#include "app/Session.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Random.h"
#include "core/Stats.h"

#include <algorithm>
#include <chrono>

namespace arena::game {

using namespace proto;

BattleConfig Room::makeConfig(uint8_t size, const ServerSettings& s) {
    BattleConfig c;
    c.roomSize = size;
    c.dt = (float)s.tickMs / 1000.f;
    c.maxDurationSec = s.battleMaxSec;
    c.seed = randomSeed();
    return c;
}

Room::Room(uint32_t id, uint8_t size, RoomHost& host, Executor& exec, Scheduler& sched,
           const ServerSettings& settings, int workerIndex)
    : id_(id), size_(size), host_(host), sched_(sched), settings_(settings), workerIndex_(workerIndex),
      strand_(Strand::create(exec)), battle_(makeConfig(size, settings)) {
    createdMs_ = platform::monotonicMs();
    createdWallMs_ = platform::wallClockMs();
    summary_.id = id;
    summary_.size = size;
    summary_.worker = workerIndex;
    summary_.createdMs = createdWallMs_;
}

Room::~Room() {
    if (tickTimer_) sched_.cancel(tickTimer_);
}

RoomSummary Room::summary() const {
    std::lock_guard<std::mutex> lk(summaryMu_);
    return summary_;
}

RoomMember* Room::member(uint64_t accountId) {
    for (auto& m : members_) if (m.accountId == accountId) return &m;
    return nullptr;
}

uint32_t Room::elapsedMs() const {
    if (runningSinceMs_ == 0) return 0;
    return (uint32_t)(platform::monotonicMs() - runningSinceMs_);
}

bool Room::anyHumanConnected() const {
    for (const auto& m : members_) if (!m.isBot && m.connected) return true;
    return false;
}

bool Room::allHumansLeft() const {
    for (const auto& m : members_) if (!m.isBot && !m.left) return false;
    return true;
}

bool Room::allHumansReady() const {
    for (const auto& m : members_) if (!m.isBot && !m.left && !m.ready) return false;
    return true;
}

int Room::readyCount() const {
    int n = 0;
    for (const auto& m : members_) if (m.isBot || m.ready) ++n;
    return n;
}

// ---------------------------------------------------------------- setup

void Room::addMember(uint8_t slot, uint64_t accountId, const std::string& name, bool isBot, std::shared_ptr<Session> session) {
    RoomMember m;
    m.slot = slot;
    m.team = slot % 2;
    m.accountId = accountId;
    m.name = name;
    m.isBot = isBot;
    m.ready = isBot;
    m.session = std::move(session);
    m.connected = isBot || (m.session && !m.session->isClosed());
    members_.push_back(std::move(m));
    battle_.addHero(slot, slot % 2);
}

void Room::start() {
    int64_t now = platform::monotonicMs();
    lastHumanSeenMs_ = now;
    lastTickMs_ = now;
    phase_.store(RoomPhase::Waiting);
    for (auto& m : members_) {
        if (m.isBot || !m.connected) continue;
        sendRoomEnter(m);
    }
    if (settings_.readyTimeoutSec <= 0 || allHumansReady()) {
        beginCountdown(now);
    } else {
        readyDeadlineMs_ = now + (int64_t)settings_.readyTimeoutSec * 1000;
    }
    std::weak_ptr<Room> weak = shared_from_this();
    tickTimer_ = sched_.scheduleRepeat(settings_.tickMs, [weak] {
        if (auto r = weak.lock()) {
            auto rs = r;
            r->strand_->post([rs] { rs->tick(); });
        }
    });
    updateSummary();
    LOG_INFO() << "room " << id_ << " created on battle-" << workerIndex_ << ": size=" << (int)size_
               << " ready_timeout=" << settings_.readyTimeoutSec << "s countdown=" << settings_.battleCountdownSec << "s";
}

void Room::beginCountdown(int64_t now) {
    if (startAtMs_ != 0) return;
    startAtMs_ = now + (int64_t)settings_.battleCountdownSec * 1000;
    for (auto& m : members_) {
        if (m.isBot || !m.connected) continue;
        sendBattleStart(m);
    }
}

// ---------------------------------------------------------------- messages out

void Room::broadcast(const std::vector<uint8_t>& frame, const RoomMember* except) {
    for (auto& m : members_) {
        if (m.isBot || !m.connected || !m.session || &m == except) continue;
        Stats::instance().messagesOut.fetch_add(1);
        m.session->send(frame);
    }
}

void Room::sendRoomEnter(RoomMember& m) {
    if (!m.session) return;
    RoomEnterMsg msg;
    msg.roomId = id_;
    msg.roomSize = size_;
    msg.yourSlot = m.slot;
    msg.yourTeam = m.team;
    msg.phase = phase_.load();
    for (const auto& o : members_) {
        RoomPlayerInfo p;
        p.slot = o.slot;
        p.team = o.team;
        p.accountId = o.accountId;
        p.name = o.name;
        p.isBot = o.isBot;
        p.connected = o.connected;
        p.ready = o.ready;
        msg.players.push_back(std::move(p));
    }
    m.session->sendMsg(msg);
}

void Room::sendBattleStart(RoomMember& m) {
    if (!m.session) return;
    BattleStartMsg msg;
    msg.roomId = id_;
    int64_t remain = startAtMs_ - platform::monotonicMs();
    msg.startInMs = phase_.load() == RoomPhase::Waiting && remain > 0 ? (uint32_t)remain : 0;
    msg.mapW = (uint16_t)battle_.config().mapW;
    msg.mapH = (uint16_t)battle_.config().mapH;
    msg.battleMaxSec = (uint32_t)settings_.battleMaxSec;
    msg.tickMs = (uint32_t)settings_.tickMs;
    msg.seed = battle_.config().seed;
    m.session->sendMsg(msg);
}

void Room::appendSnapshot(std::vector<uint8_t>& out) {
    BattleSnapshotMsg snap;
    battle_.fillSnapshot(snap, phase_.load(), elapsedMs());
    auto frame = pack(snap);
    out.insert(out.end(), frame.begin(), frame.end());
}

void Room::sendSnapshot(RoomMember& m) {
    if (!m.session) return;
    std::vector<uint8_t> out;
    appendSnapshot(out);
    Stats::instance().messagesOut.fetch_add(1);
    m.session->send(std::move(out));
}

void Room::broadcastReady(const RoomMember& m) {
    RoomReadyMsg msg;
    msg.roomId = id_;
    msg.slot = m.slot;
    msg.ready = m.ready;
    msg.readyCount = (uint8_t)readyCount();
    msg.needed = size_;
    broadcast(pack(msg));
}

// ---------------------------------------------------------------- tick

void Room::tick() {
    if (finished_) return;
    int64_t now = platform::monotonicMs();
    auto t0 = std::chrono::steady_clock::now();

    if (phase_.load() == RoomPhase::Waiting) {
        if (allHumansLeft()) {
            finish(BattleEndReason::Abandoned);
            return;
        }
        if (startAtMs_ == 0 && (allHumansReady() || now >= readyDeadlineMs_)) beginCountdown(now);
        if (startAtMs_ != 0 && now >= startAtMs_) {
            phase_.store(RoomPhase::Running);
            battle_.start();
            runningSinceMs_ = now;
            runningSinceWallMs_ = platform::wallClockMs();
            lastTickMs_ = now;
            accumulatorMs_ = 0;
            stepsSinceSnapshot_ = 0;
            Stats::instance().battlesStarted.fetch_add(1);
            host_.onRoomRunning(id_);
            std::vector<uint8_t> out;
            appendSnapshot(out);
            broadcast(out);
            LOG_INFO() << "room " << id_ << " battle running";
        }
        // A player who never connected/ready-ed during the whole wait should not block forever.
        if (!anyHumanConnected() && now - lastHumanSeenMs_ > (int64_t)settings_.roomIdleCloseSec * 1000) {
            finish(BattleEndReason::Abandoned);
            return;
        }
        if (anyHumanConnected()) lastHumanSeenMs_ = now;
        updateSummary();
        return;
    }

    // Running: fixed-step catch-up, capped so a stalled worker cannot explode.
    accumulatorMs_ += now - lastTickMs_;
    lastTickMs_ = now;
    const int64_t stepMs = settings_.tickMs;
    std::vector<uint8_t> out;
    int steps = 0;
    while (accumulatorMs_ >= stepMs && steps < 5 && !battle_.finished()) {
        accumulatorMs_ -= stepMs;
        ++steps;
        if (battle_.tick() % 5 == 0) {
            for (auto& m : members_) if (m.isBot) battle_.runBotAi(m.slot);
        }
        battle_.step();
        ++stepsSinceSnapshot_;
        for (const auto& ev : battle_.events()) {
            BattleEventMsg e;
            e.tick = battle_.tick();
            e.type = ev.type;
            e.unitA = ev.a;
            e.unitB = ev.b;
            e.value = ev.value;
            auto f = pack(e);
            out.insert(out.end(), f.begin(), f.end());
        }
        battle_.events().clear();
    }
    if (accumulatorMs_ > stepMs * 5) accumulatorMs_ = 0;   // hopelessly behind: drop time

    if (battle_.finished()) {
        if (!out.empty()) broadcast(out);
        finish(battle_.endReason());
        return;
    }

    if (steps > 0 && stepsSinceSnapshot_ >= settings_.snapshotEveryTicks) {
        stepsSinceSnapshot_ = 0;
        appendSnapshot(out);
    }
    if (!out.empty()) broadcast(out);

    if (anyHumanConnected()) lastHumanSeenMs_ = now;
    if (allHumansLeft() || now - lastHumanSeenMs_ > (int64_t)settings_.roomIdleCloseSec * 1000) {
        finish(BattleEndReason::Abandoned);
        return;
    }

    if (steps > 0) {
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
        Stats::instance().ticksTotal.fetch_add(steps);
        Stats::instance().tickTimeUsTotal.fetch_add(us);
        statMax(Stats::instance().tickTimeUsMax, us);
        if (battle_.tick() % 10 == 0) updateSummary();
    }
}

void Room::finish(BattleEndReason reason) {
    if (finished_) return;
    finished_ = true;
    phase_.store(RoomPhase::Finished);
    if (tickTimer_) {
        sched_.cancel(tickTimer_);
        tickTimer_ = 0;
    }
    if (!battle_.finished()) battle_.forceEnd(reason);

    BattleEndMsg end;
    end.roomId = id_;
    end.winnerTeam = battle_.winnerTeam();
    end.reason = reason;
    end.durationSec = elapsedMs() / 1000;

    db::BattleRecord rec;
    rec.roomId = id_;
    rec.roomSize = size_;
    rec.winnerTeam = end.winnerTeam;
    rec.reason = (uint8_t)reason;
    rec.durationSec = end.durationSec;
    rec.startedMs = runningSinceWallMs_ ? runningSinceWallMs_ : createdWallMs_;
    rec.endedMs = platform::wallClockMs();

    for (const auto& m : members_) {
        BattleEndPlayer p;
        p.slot = m.slot;
        p.team = m.team;
        p.accountId = m.accountId;
        if (const Unit* h = battle_.hero(m.slot)) {
            p.kills = h->kills;
            p.deaths = h->deaths;
            p.level = h->level;
        }
        p.won = end.winnerTeam != kNoTeam && m.team == end.winnerTeam;
        end.players.push_back(p);

        db::BattleRecord::Participant rp;
        rp.accountId = m.accountId;
        rp.slot = m.slot;
        rp.team = m.team;
        rp.kills = p.kills;
        rp.deaths = p.deaths;
        rp.level = p.level;
        rp.won = p.won;
        rp.isBot = m.isBot;
        rec.players.push_back(rp);
    }
    finalFrame_ = pack(end);
    broadcast(finalFrame_);
    updateSummary();
    LOG_INFO() << "room " << id_ << " finished: winner=" << (int)end.winnerTeam << " reason=" << (int)reason
               << " duration=" << end.durationSec << "s ticks=" << battle_.tick();
    host_.onRoomFinished(id_, end, rec);
}

void Room::terminate(BattleEndReason reason) { finish(reason); }

// ---------------------------------------------------------------- members

void Room::handleInput(uint64_t accountId, const BattleInputMsg& in) {
    RoomMember* m = member(accountId);
    if (!m || m->left || !m->connected || phase_.load() != RoomPhase::Running) return;
    int64_t now = platform::monotonicMs();
    if (now - m->inputWindowMs >= 1000) {
        m->inputWindowMs = now;
        m->inputCount = 0;
    }
    if (++m->inputCount > 20) return;   // flood protection
    battle_.applyInput(m->slot, in);
}

void Room::memberReady(uint64_t accountId) {
    RoomMember* m = member(accountId);
    if (!m || m->isBot || m->left || m->ready || finished_) return;
    m->ready = true;
    broadcastReady(*m);
    if (phase_.load() == RoomPhase::Waiting && startAtMs_ == 0 && allHumansReady()) beginCountdown(platform::monotonicMs());
    updateSummary();
}

void Room::memberDisconnected(uint64_t accountId) {
    RoomMember* m = member(accountId);
    if (!m || m->isBot) return;
    m->connected = false;
    m->session.reset();
    battle_.setDisconnected(m->slot, true);
    RoomPlayerStatusMsg st;
    st.roomId = id_;
    st.slot = m->slot;
    st.connected = false;
    broadcast(pack(st), m);
    updateSummary();
}

void Room::memberReconnected(uint64_t accountId, std::shared_ptr<Session> session) {
    RoomMember* m = member(accountId);
    if (!m || m->isBot || m->left) return;
    if (finished_) {
        // The battle ended while this client was away: tell it so it does not
        // sit on a battle screen waiting for snapshots that will never come.
        m->session = std::move(session);
        m->connected = true;
        sendRoomEnter(*m);
        if (!finalFrame_.empty()) { Stats::instance().messagesOut.fetch_add(1); m->session->send(finalFrame_); }
        return;
    }
    m->connected = true;
    m->session = std::move(session);
    battle_.setDisconnected(m->slot, false);
    lastHumanSeenMs_ = platform::monotonicMs();
    sendRoomEnter(*m);
    if (startAtMs_ != 0) sendBattleStart(*m);
    if (phase_.load() == RoomPhase::Running) sendSnapshot(*m);
    RoomPlayerStatusMsg st;
    st.roomId = id_;
    st.slot = m->slot;
    st.connected = true;
    broadcast(pack(st), m);
    updateSummary();
}

void Room::memberLeft(uint64_t accountId) {
    RoomMember* m = member(accountId);
    if (!m || m->isBot) return;
    m->left = true;
    m->connected = false;
    m->session.reset();
    battle_.setDisconnected(m->slot, true);
    RoomPlayerStatusMsg st;
    st.roomId = id_;
    st.slot = m->slot;
    st.connected = false;
    broadcast(pack(st), m);
    if (allHumansLeft()) {
        finish(BattleEndReason::Abandoned);
        return;
    }
    // The others should not wait for someone who is gone.
    if (phase_.load() == RoomPhase::Waiting && startAtMs_ == 0 && allHumansReady()) beginCountdown(platform::monotonicMs());
    updateSummary();
}

void Room::updateSummary() {
    RoomSummary s;
    s.id = id_;
    s.size = size_;
    s.worker = workerIndex_;
    s.phase = phase_.load();
    s.tick = battle_.tick();
    s.elapsedSec = elapsedMs() / 1000;
    s.createdMs = createdWallMs_;
    s.ready = readyCount();
    for (const auto& m : members_) {
        if (m.isBot) ++s.bots; else ++s.humans;
        if (m.connected) ++s.connected;
        s.names.push_back(m.name);
    }
    for (int t = 0; t < 2; ++t) {
        if (const Unit* b = battle_.base((uint8_t)t)) {
            s.baseHp[t] = (uint32_t)std::max(0.f, b->hp);
            s.baseMaxHp[t] = (uint32_t)b->maxHp;
        }
    }
    std::lock_guard<std::mutex> lk(summaryMu_);
    summary_ = std::move(s);
}

} // namespace arena::game
