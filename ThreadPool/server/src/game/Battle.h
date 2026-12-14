// Battle.h - deterministic DOTA-style battle simulation. Pure logic: no
// sockets, no threads, no clock. The Room drives it with step() once per tick
// and reads back events/snapshots. Being self-contained makes it unit-testable
// and lets the same code run as a bot brain (runBotAi).
#pragma once

#include "core/Random.h"
#include "proto/Messages.h"

#include <cstdint>
#include <vector>

namespace arena::game {

using proto::UnitType;
using proto::BattleEventType;
using proto::BattleEndReason;
using proto::RoomPhase;

struct BattleConfig {
    float    mapW = 120.f, mapH = 60.f;
    int      roomSize = 2;
    float    dt = 0.1f;                 // seconds per step
    int      maxDurationSec = 600;
    uint64_t seed = 1;

    // hero
    float heroHp = 600.f, heroDmg = 50.f, heroRange = 6.f, heroSpeed = 8.f, heroAttackCd = 1.0f;
    float heroHpPerLevel = 60.f, heroDmgPerLevel = 8.f;
    float respawnBaseSec = 5.f, respawnPerLevelSec = 2.f;
    float heroKillXp = 1.0f, creepKillXp = 0.34f;
    int   maxLevel = 20;
    // skill
    float skillDmg = 150.f, skillRange = 10.f, skillCd = 8.f, skillSplash = 3.f;
    // base
    float baseHpPer2Players = 3000.f, baseDmg = 40.f, baseRange = 8.f, baseAttackCd = 1.0f;
    // creeps
    float creepHp = 200.f, creepDmg = 20.f, creepRange = 2.f, creepSpeed = 5.f, creepAttackCd = 1.0f, creepAggroRange = 8.f;
    float creepWaveSec = 20.f, firstWaveSec = 10.f;
    int   maxCreepsPerTeam = 12;
};

struct Unit {
    uint16_t id = 0;
    UnitType type = UnitType::Hero;
    uint8_t  team = 0;
    uint8_t  ownerSlot = proto::kNoSlot;
    float x = 0, y = 0;
    float hp = 0, maxHp = 0;
    float dmg = 0, range = 0, speed = 0, attackCd = 1.f;
    float cdLeft = 0;
    float skillCdLeft = 0;
    uint8_t level = 1;
    float xp = 0;
    bool dead = false;
    float respawnLeft = 0;
    bool disconnected = false;   // hero: owner offline
    uint16_t kills = 0, deaths = 0;

    enum class Order : uint8_t { None, Move, Attack } order = Order::None;
    float tx = 0, ty = 0;
    uint16_t target = 0;
    bool pendingSkill = false;   // cast the skill on `target` as soon as it is in range
    bool moving = false, attacking = false;  // what happened this step (snapshot flags)
    bool removed = false;                     // dead creep awaiting pruning
};

struct BattleEvent {
    BattleEventType type;
    uint16_t a = 0, b = 0;
    int32_t value = 0;
};

class Battle {
public:
    explicit Battle(const BattleConfig& cfg);

    // Setup (before start)
    void addHero(uint8_t slot, uint8_t team);
    void start();

    // Per tick
    void step();
    void applyInput(uint8_t slot, const proto::BattleInputMsg& in);
    void setDisconnected(uint8_t slot, bool dc);
    void runBotAi(uint8_t slot);
    void forceEnd(BattleEndReason reason);   // winner = higher base hp (draw if equal)

    // Output
    std::vector<BattleEvent>& events() { return events_; }        // caller drains
    void fillSnapshot(proto::BattleSnapshotMsg& out, RoomPhase phase, uint32_t elapsedMs) const;

    // Queries
    bool finished() const { return finished_; }
    uint8_t winnerTeam() const { return winner_; }
    BattleEndReason endReason() const { return reason_; }
    uint32_t tick() const { return tick_; }
    float elapsedSec() const { return elapsed_; }
    const BattleConfig& config() const { return cfg_; }
    const std::vector<Unit>& units() const { return units_; }
    const Unit* hero(uint8_t slot) const;
    Unit* hero(uint8_t slot);
    const Unit* base(uint8_t team) const;
    const Unit* findUnit(uint16_t id) const;
    Unit* findUnit(uint16_t id);
    static float dist(const Unit& a, const Unit& b);

private:
    void spawnBase(uint8_t team);
    void spawnCreepWave();
    void respawnHero(Unit& h);
    void heroSpawnPoint(uint8_t slot, uint8_t team, float& x, float& y) const;
    void updateHero(Unit& u);
    void updateCreep(Unit& u);
    void updateBase(Unit& u);
    bool moveToward(Unit& u, float tx, float ty);
    bool tryAttack(Unit& u, Unit& target);
    void dealDamage(Unit& attacker, Unit& victim, float amount, bool skill);
    void onKill(Unit& killer, Unit& victim);
    Unit* nearestEnemy(const Unit& from, float maxRange, bool includeBase);
    void clampToMap(Unit& u) const;
    void castSkill(Unit& hero, Unit* target, float x, float y);

    BattleConfig cfg_;
    Rng rng_;
    std::vector<Unit> units_;
    std::vector<BattleEvent> events_;
    uint32_t tick_ = 0;
    float elapsed_ = 0;
    float creepTimer_ = 0;
    uint16_t nextCreepId_ = 100;
    bool started_ = false;
    bool finished_ = false;
    uint8_t winner_ = proto::kNoTeam;
    BattleEndReason reason_ = BattleEndReason::TimeLimit;
    int baseHpBucket_[2] = {10, 10};   // for BaseDamaged events every 10%
};

} // namespace arena::game
