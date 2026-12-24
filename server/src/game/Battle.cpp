#include "game/Battle.h"

#include <algorithm>
#include <cmath>

namespace arena::game {

namespace {
constexpr uint16_t kBaseId0 = 1;
constexpr uint16_t kBaseId1 = 2;
constexpr uint16_t kHeroIdBase = 10;
inline uint16_t heroId(uint8_t slot) { return (uint16_t)(kHeroIdBase + slot); }
inline float sq(float v) { return v * v; }
} // namespace

Battle::Battle(const BattleConfig& cfg) : cfg_(cfg), rng_(cfg.seed) {
    units_.reserve(64);
    creepTimer_ = cfg_.firstWaveSec;
}

float Battle::dist(const Unit& a, const Unit& b) { return std::sqrt(sq(a.x - b.x) + sq(a.y - b.y)); }

void Battle::heroSpawnPoint(uint8_t slot, uint8_t team, float& x, float& y) const {
    // Spread team members vertically next to their base.
    int indexInTeam = slot / 2;
    int perTeam = std::max(1, cfg_.roomSize / 2);
    float spread = ((float)indexInTeam - (float)(perTeam - 1) / 2.f) * 4.f;
    x = team == 0 ? 16.f : cfg_.mapW - 16.f;
    y = cfg_.mapH / 2.f + spread;
}

void Battle::addHero(uint8_t slot, uint8_t team) {
    Unit h;
    h.id = heroId(slot);
    h.type = UnitType::Hero;
    h.team = team;
    h.ownerSlot = slot;
    h.maxHp = h.hp = cfg_.heroHp;
    h.dmg = cfg_.heroDmg;
    h.range = cfg_.heroRange;
    h.speed = cfg_.heroSpeed;
    h.attackCd = cfg_.heroAttackCd;
    heroSpawnPoint(slot, team, h.x, h.y);
    units_.push_back(h);
}

void Battle::spawnBase(uint8_t team) {
    Unit b;
    b.id = team == 0 ? kBaseId0 : kBaseId1;
    b.type = UnitType::Base;
    b.team = team;
    b.maxHp = b.hp = cfg_.baseHpPer2Players * ((float)cfg_.roomSize / 2.f);
    b.dmg = cfg_.baseDmg;
    b.range = cfg_.baseRange;
    b.speed = 0;
    b.attackCd = cfg_.baseAttackCd;
    b.x = team == 0 ? 10.f : cfg_.mapW - 10.f;
    b.y = cfg_.mapH / 2.f;
    units_.push_back(b);
}

void Battle::start() {
    if (started_) return;
    started_ = true;
    spawnBase(0);
    spawnBase(1);
    // bases first in the vector is handy for clients; keep heroes after them
    std::stable_sort(units_.begin(), units_.end(), [](const Unit& a, const Unit& b) {
        return (int)a.type > (int)b.type;   // Base(3) < ... sorted descending: Base, Creep, Hero
    });
}

const Unit* Battle::hero(uint8_t slot) const { return findUnit(heroId(slot)); }
Unit* Battle::hero(uint8_t slot) { return findUnit(heroId(slot)); }
const Unit* Battle::base(uint8_t team) const { return findUnit(team == 0 ? kBaseId0 : kBaseId1); }

const Unit* Battle::findUnit(uint16_t id) const {
    for (const auto& u : units_) if (u.id == id && !u.removed) return &u;
    return nullptr;
}
Unit* Battle::findUnit(uint16_t id) {
    for (auto& u : units_) if (u.id == id && !u.removed) return &u;
    return nullptr;
}

void Battle::clampToMap(Unit& u) const {
    u.x = std::min(std::max(u.x, 0.f), cfg_.mapW);
    u.y = std::min(std::max(u.y, 0.f), cfg_.mapH);
}

// ---------------------------------------------------------------- inputs

void Battle::applyInput(uint8_t slot, const proto::BattleInputMsg& in) {
    Unit* h = hero(slot);
    if (!h || h->dead || finished_) return;
    switch (in.cmd) {
        case proto::InputCmd::Move:
            if (!std::isfinite(in.x) || !std::isfinite(in.y)) return;
            h->order = Unit::Order::Move;
            h->tx = std::min(std::max(in.x, 0.f), cfg_.mapW);
            h->ty = std::min(std::max(in.y, 0.f), cfg_.mapH);
            h->target = 0;
            h->pendingSkill = false;
            break;
        case proto::InputCmd::Attack: {
            Unit* t = findUnit(in.targetUnitId);
            if (!t || t->dead || t->team == h->team) return;
            h->order = Unit::Order::Attack;
            h->target = t->id;
            h->pendingSkill = false;
            break;
        }
        case proto::InputCmd::Skill: {
            if (h->skillCdLeft > 0) return;
            Unit* t = in.targetUnitId ? findUnit(in.targetUnitId) : nullptr;
            if (t && (t->dead || t->team == h->team)) return;
            if (!t && (!std::isfinite(in.x) || !std::isfinite(in.y))) return;
            if (t && dist(*h, *t) > cfg_.skillRange) {
                // With 100-150 ms RTT the target has often drifted out of range by the
                // time the command arrives: walk after it and cast when in range.
                h->order = Unit::Order::Attack;
                h->target = t->id;
                h->pendingSkill = true;
                return;
            }
            castSkill(*h, t, in.x, in.y);
            break;
        }
        case proto::InputCmd::Stop:
            h->order = Unit::Order::None;
            h->target = 0;
            h->pendingSkill = false;
            break;
        default:
            break;
    }
}

void Battle::setDisconnected(uint8_t slot, bool dc) {
    Unit* h = hero(slot);
    if (!h) return;
    h->disconnected = dc;
    if (dc) {
        h->order = Unit::Order::None;
        h->target = 0;
    }
}

void Battle::castSkill(Unit& h, Unit* target, float x, float y) {
    if (target) {
        if (dist(h, *target) > cfg_.skillRange) return;   // out of range: ignore (client should walk closer)
        h.skillCdLeft = cfg_.skillCd;
        events_.push_back({BattleEventType::SkillCast, h.id, target->id, (int32_t)cfg_.skillDmg});
        dealDamage(h, *target, cfg_.skillDmg, true);
        return;
    }
    // ground target: closest enemy within splash radius of (x, y), point must be in range
    float dx = x - h.x, dy = y - h.y;
    if (std::sqrt(sq(dx) + sq(dy)) > cfg_.skillRange) return;
    Unit* best = nullptr;
    float bestD = cfg_.skillSplash;
    for (auto& u : units_) {
        if (u.removed || u.dead || u.team == h.team) continue;
        float d = std::sqrt(sq(u.x - x) + sq(u.y - y));
        if (d <= bestD) { bestD = d; best = &u; }
    }
    h.skillCdLeft = cfg_.skillCd;
    if (best) {
        events_.push_back({BattleEventType::SkillCast, h.id, best->id, (int32_t)cfg_.skillDmg});
        dealDamage(h, *best, cfg_.skillDmg, true);
    } else {
        events_.push_back({BattleEventType::SkillCast, h.id, 0, 0});
    }
}

// ---------------------------------------------------------------- simulation

void Battle::step() {
    if (!started_ || finished_) return;
    ++tick_;
    elapsed_ += cfg_.dt;

    // creep waves
    creepTimer_ -= cfg_.dt;
    if (creepTimer_ <= 0) {
        creepTimer_ += cfg_.creepWaveSec;
        spawnCreepWave();
    }

    // cooldowns, respawns, flags
    for (auto& u : units_) {
        if (u.removed) continue;
        u.moving = u.attacking = false;
        if (u.cdLeft > 0) u.cdLeft -= cfg_.dt;
        if (u.skillCdLeft > 0) u.skillCdLeft -= cfg_.dt;
        if (u.dead && u.type == UnitType::Hero) {
            u.respawnLeft -= cfg_.dt;
            if (u.respawnLeft <= 0) respawnHero(u);
        }
    }

    // behaviour. Index loop: units_ may not grow during this loop (creeps spawn above).
    for (size_t i = 0; i < units_.size() && !finished_; ++i) {
        Unit& u = units_[i];
        if (u.removed || u.dead) continue;
        switch (u.type) {
            case UnitType::Hero:  updateHero(u);  break;
            case UnitType::Creep: updateCreep(u); break;
            case UnitType::Base:  updateBase(u);  break;
        }
    }

    // prune dead creeps
    units_.erase(std::remove_if(units_.begin(), units_.end(), [](const Unit& u) { return u.removed; }), units_.end());

    if (!finished_ && elapsed_ >= (float)cfg_.maxDurationSec) forceEnd(BattleEndReason::TimeLimit);
}

void Battle::spawnCreepWave() {
    int perTeam = cfg_.roomSize / 2 + 1;
    int spawned = 0;
    for (uint8_t team = 0; team < 2; ++team) {
        int alive = 0;
        for (auto& u : units_) if (!u.removed && u.type == UnitType::Creep && u.team == team) ++alive;
        for (int i = 0; i < perTeam && alive < cfg_.maxCreepsPerTeam; ++i, ++alive) {
            Unit c;
            c.id = nextCreepId_++;
            if (nextCreepId_ < 100) nextCreepId_ = 100;   // wrapped
            c.type = UnitType::Creep;
            c.team = team;
            c.maxHp = c.hp = cfg_.creepHp;
            c.dmg = cfg_.creepDmg;
            c.range = cfg_.creepRange;
            c.speed = cfg_.creepSpeed;
            c.attackCd = cfg_.creepAttackCd;
            c.x = team == 0 ? 14.f : cfg_.mapW - 14.f;
            c.y = cfg_.mapH / 2.f + ((float)i - (float)(perTeam - 1) / 2.f) * 2.f;
            units_.push_back(c);
            ++spawned;
        }
    }
    if (spawned) events_.push_back({BattleEventType::CreepWave, 0, 0, perTeam});
}

void Battle::respawnHero(Unit& h) {
    h.dead = false;
    h.hp = h.maxHp;
    h.cdLeft = 0;
    h.order = Unit::Order::None;
    h.target = 0;
    heroSpawnPoint(h.ownerSlot, h.team, h.x, h.y);
    events_.push_back({BattleEventType::Respawn, h.id, 0, h.level});
}

bool Battle::moveToward(Unit& u, float tx, float ty) {
    float dx = tx - u.x, dy = ty - u.y;
    float d = std::sqrt(sq(dx) + sq(dy));
    float stepLen = u.speed * cfg_.dt;
    if (d <= stepLen || d < 1e-4f) {
        u.x = tx; u.y = ty;
        clampToMap(u);
        return true;
    }
    u.x += dx / d * stepLen;
    u.y += dy / d * stepLen;
    u.moving = true;
    clampToMap(u);
    return false;
}

bool Battle::tryAttack(Unit& u, Unit& target) {
    if (dist(u, target) > u.range) return false;
    u.attacking = true;
    if (u.cdLeft <= 0) {
        u.cdLeft = u.attackCd;
        dealDamage(u, target, u.dmg, false);
    }
    return true;
}

Unit* Battle::nearestEnemy(const Unit& from, float maxRange, bool includeBase) {
    Unit* best = nullptr;
    float bestD = maxRange;
    for (auto& u : units_) {
        if (u.removed || u.dead || u.team == from.team || &u == &from) continue;
        if (!includeBase && u.type == UnitType::Base) continue;
        float d = dist(from, u);
        if (d <= bestD) { bestD = d; best = &u; }
    }
    return best;
}

void Battle::updateHero(Unit& h) {
    if (h.order == Unit::Order::Move) {
        if (moveToward(h, h.tx, h.ty)) h.order = Unit::Order::None;
        return;
    }
    if (h.order == Unit::Order::Attack) {
        Unit* t = findUnit(h.target);
        if (!t || t->dead) {
            h.order = Unit::Order::None;
            h.target = 0;
            h.pendingSkill = false;
        } else {
            if (h.pendingSkill && h.skillCdLeft <= 0 && dist(h, *t) <= cfg_.skillRange) {
                h.pendingSkill = false;
                castSkill(h, t, t->x, t->y);
                if (t->dead) { h.order = Unit::Order::None; h.target = 0; return; }
            }
            if (!tryAttack(h, *t)) moveToward(h, t->x, t->y);
            return;
        }
    }
    // idle (or owner disconnected): auto-attack whatever is in range, never chase
    Unit* t = nearestEnemy(h, h.range, true);
    if (t) tryAttack(h, *t);
}

void Battle::updateCreep(Unit& c) {
    Unit* t = nearestEnemy(c, cfg_.creepAggroRange, true);
    if (t) {
        if (!tryAttack(c, *t)) moveToward(c, t->x, t->y);
        return;
    }
    const Unit* enemyBase = base(c.team == 0 ? 1 : 0);
    if (enemyBase) moveToward(c, enemyBase->x, enemyBase->y);
}

void Battle::updateBase(Unit& b) {
    Unit* t = nearestEnemy(b, b.range, false);
    if (t) tryAttack(b, *t);
}

void Battle::dealDamage(Unit& attacker, Unit& victim, float amount, bool /*skill*/) {
    if (victim.dead || victim.removed || finished_) return;
    victim.hp -= amount;
    if (victim.type == UnitType::Base) {
        int bucket = (int)std::ceil(std::max(victim.hp, 0.f) / victim.maxHp * 10.f);
        if (bucket < baseHpBucket_[victim.team]) {
            baseHpBucket_[victim.team] = bucket;
            events_.push_back({BattleEventType::BaseDamaged, victim.id, attacker.id, (int32_t)std::max(victim.hp, 0.f)});
        }
    }
    if (victim.hp <= 0) {
        victim.hp = 0;
        onKill(attacker, victim);
    }
}

void Battle::onKill(Unit& killer, Unit& victim) {
    victim.dead = true;
    victim.attacking = victim.moving = false;
    victim.order = Unit::Order::None;
    victim.target = 0;
    victim.pendingSkill = false;

    if (killer.type == UnitType::Hero) {
        killer.kills++;
        float xp = victim.type == UnitType::Hero ? cfg_.heroKillXp : (victim.type == UnitType::Creep ? cfg_.creepKillXp : 0.f);
        killer.xp += xp;
        int newLevel = std::min(cfg_.maxLevel, 1 + (int)std::floor(killer.xp + 1e-4f));
        if (newLevel > killer.level) {
            int gained = newLevel - killer.level;
            killer.level = (uint8_t)newLevel;
            killer.maxHp += cfg_.heroHpPerLevel * gained;
            killer.hp = std::min(killer.maxHp, killer.hp + cfg_.heroHpPerLevel * gained);
            killer.dmg += cfg_.heroDmgPerLevel * gained;
            events_.push_back({BattleEventType::LevelUp, killer.id, 0, killer.level});
        }
    }
    events_.push_back({BattleEventType::Kill, killer.id, victim.id, (int32_t)killer.level});

    switch (victim.type) {
        case UnitType::Hero:
            victim.deaths++;
            victim.respawnLeft = cfg_.respawnBaseSec + cfg_.respawnPerLevelSec * (victim.level - 1);
            break;
        case UnitType::Creep:
            victim.removed = true;
            break;
        case UnitType::Base:
            finished_ = true;
            winner_ = victim.team == 0 ? 1 : 0;
            reason_ = BattleEndReason::BaseDestroyed;
            break;
    }
}

void Battle::forceEnd(BattleEndReason reason) {
    if (finished_) return;
    finished_ = true;
    reason_ = reason;
    const Unit* b0 = base(0);
    const Unit* b1 = base(1);
    float h0 = b0 ? b0->hp : 0, h1 = b1 ? b1->hp : 0;
    if (h0 > h1) winner_ = 0;
    else if (h1 > h0) winner_ = 1;
    else winner_ = proto::kNoTeam;
}

// ---------------------------------------------------------------- bot brain

void Battle::runBotAi(uint8_t slot) {
    Unit* h = hero(slot);
    if (!h || h->dead || finished_) return;
    const Unit* own = base(h->team);
    const Unit* enemyBase = base(h->team == 0 ? 1 : 0);

    // Retreat when badly hurt and an enemy is close.
    Unit* near = nearestEnemy(*h, 12.f, false);
    if (h->hp < h->maxHp * 0.25f && near && own) {
        h->order = Unit::Order::Move;
        h->tx = own->x; h->ty = own->y;
        h->target = 0;
        return;
    }
    if (near) {
        if (h->skillCdLeft <= 0 && dist(*h, *near) <= cfg_.skillRange) {
            proto::BattleInputMsg in;
            in.cmd = proto::InputCmd::Skill;
            in.targetUnitId = near->id;
            applyInput(slot, in);
        }
        h->order = Unit::Order::Attack;
        h->target = near->id;
        return;
    }
    if (enemyBase) {
        if (dist(*h, *enemyBase) <= h->range) {
            h->order = Unit::Order::Attack;
            h->target = enemyBase->id;
        } else {
            h->order = Unit::Order::Move;
            // wobble a little so bots do not stack perfectly
            h->tx = enemyBase->x + (h->team == 0 ? -4.f : 4.f);
            h->ty = enemyBase->y + rng_.range(-3.f, 3.f);
            h->target = 0;
        }
    }
}

// ---------------------------------------------------------------- snapshot

void Battle::fillSnapshot(proto::BattleSnapshotMsg& out, RoomPhase phase, uint32_t elapsedMs) const {
    out.tick = tick_;
    out.elapsedMs = elapsedMs;
    out.phase = phase;
    out.units.clear();
    out.units.reserve(units_.size());
    for (const auto& u : units_) {
        if (u.removed) continue;
        proto::UnitSnapshot s;
        s.unitId = u.id;
        s.type = u.type;
        s.team = u.team;
        s.ownerSlot = u.ownerSlot;
        s.x = u.x;
        s.y = u.y;
        s.hp = (uint16_t)std::min(65535.f, std::max(0.f, std::round(u.hp)));
        s.maxHp = (uint16_t)std::min(65535.f, std::max(0.f, std::round(u.maxHp)));
        s.level = u.level;
        s.flags = 0;
        if (u.dead) s.flags |= proto::kUnitDead;
        if (u.moving) s.flags |= proto::kUnitMoving;
        if (u.attacking) s.flags |= proto::kUnitAttacking;
        if (u.disconnected) s.flags |= proto::kUnitDisconnected;
        if (u.type == UnitType::Hero && u.skillCdLeft <= 0) s.flags |= proto::kUnitSkillReady;
        s.targetId = u.order == Unit::Order::Attack ? u.target : 0;
        s.respawnMs = u.dead ? (uint16_t)std::min(65535.f, std::max(0.f, u.respawnLeft * 1000.f)) : 0;
        out.units.push_back(s);
    }
}

} // namespace arena::game
