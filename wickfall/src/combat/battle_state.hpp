#pragma once
#include <array>
#include <cstdint>
#include <vector>

#include "combat/grid.hpp"
#include "game/items.hpp"
#include "game/rng.hpp"

namespace wf {

enum class EventType { Move, Leap, Attack, Cast, Damage, Heal, Ward, Status, Death, Summon, Revive, Item };
inline constexpr int kEventTypes = 12;

struct CombatEvent {
  int tick;
  EventType type;
  int source;  // fighter index, or -1 for the guttering dark
  int target;  // fighter index; destination cell for Move and Leap
  // Damage, healing, ward size, or ticks a status lasts. Attack 0 = dodged. Summon: the cell.
  // Revive: health. Item: which one has just worked.
  int amount;
  bool crit = false;
  StatusKind status{};  // for Status only
  int strength = 0;     // likewise
  bool operator==(const CombatEvent&) const = default;
};

// Time is counted in turns: every living fighter has exactly one per tick, whether
// or not it does anything with it. Durations are stored as the turn they end on,
// so nothing has to be counted down while nothing happens.
struct Status {
  int strength = 0;
  int until = 0;  // lasts while the bearer has had fewer turns than this
};

struct Venom {
  int perSecond = 0;
  int secondsLeft = 0;
  int source = -1;
};

struct Fighter {
  const UnitDef* def = nullptr;
  int side = 0;
  int star = 1;
  int cell = 0;
  int maxHp = 0;
  int hp = 0;
  int ward = 0;
  int attack = 0;
  int armor = 0;
  int resist = 0;
  int attackTicks = 0;
  int range = 1;
  int mana = 0;
  int nextAct = 1;        // the tick of its next action
  bool waiting = false;   // had nothing to do: acts as soon as something changes
  int abilityReady = 0;   // the tick its cooldown is over
  std::array<Status, kStatusKinds> statuses{};  // all but venom
  Venom venom;
  Stats mods;     // from traits and items; those that change the numbers above are in there already
  int fury = 0;   // harder attacks for allies that fell, percent
  int item = kNoItem;
  std::array<Proc, 3> procs{};  // at most two from traits, then the item's
  std::array<int, 3> procReady{};
  int creatures = 0;       // how many it can have at a time
  int firstCreature = -1;  // where they are; they sleep until they are called
  bool creature = false;   // is one of those
  bool wounded = false;    // has been below half of its health
  bool revived = false;
  bool alive = true;

  // Fighters fall at the end of a tick; until then one can be out of health but
  // still finishing its turn.
  bool standing() const { return alive && hp > 0; }

  // `turns` is how many turns the fighter has had: BattleState::turnsOf.
  int turnsLeft(StatusKind k, int turns) const { return statuses[static_cast<std::size_t>(k)].until - turns; }
  int strengthOf(StatusKind k, int turns) const {
    return turnsLeft(k, turns) > 0 ? statuses[static_cast<std::size_t>(k)].strength : 0;
  }
  // Stats with buffs and debuffs applied.
  int attackNow(int turns) const {
    return attack * (100 + fury + strengthOf(StatusKind::Might, turns) - strengthOf(StatusKind::Weaken, turns)) / 100;
  }
  int armorNow(int turns) const {
    const int now = armor + strengthOf(StatusKind::Guard, turns) - strengthOf(StatusKind::Sunder, turns);
    return now > 0 ? now : 0;
  }
  int resistNow(int turns) const {
    const int now = resist - strengthOf(StatusKind::Expose, turns);
    return now > 80 ? 80 : now;
  }
  int attackTicksNow(int turns) const {
    return attackTicks * 100 / (100 + strengthOf(StatusKind::Haste, turns) - strengthOf(StatusKind::Slow, turns));
  }
};

constexpr int percentOf(int value, int percent) { return value * percent / 100; }

// Everything one battle consists of. The combat systems (AI, abilities, statuses,
// damage) are functions over this; nothing is shared between battles.
struct BattleState {
  explicit BattleState(std::uint64_t seed) : rng(seed) {}

  int count() const { return static_cast<int>(fighters.size()); }
  Fighter& at(int i) { return fighters[static_cast<std::size_t>(i)]; }
  const Fighter& at(int i) const { return fighters[static_cast<std::size_t>(i)]; }
  void emit(EventType type, int source, int target, int amount, bool crit = false) {
    events.push_back({tick, type, source, target, amount, crit});
  }

  // Turns a fighter has had so far, counting this tick's only if it is over.
  int turnsOf(int i) const { return tick - 1 + (turnOrder(i) < acting ? 1 : 0); }
  int turnOrder(int i) const { return at(i).side == firstSide ? i : i + count(); }
  // Fighters of one side have consecutive indices.
  int firstOf(int side) const { return side == 0 ? 0 : sideSize[0]; }
  int endOf(int side) const { return side == 0 ? sideSize[0] : count(); }

  Rng rng;
  int tick = 0;
  int firstSide = 0;  // the side that acts first this tick
  int acting = 0;     // turn order of whoever is acting
  std::array<int, 2> sideSize{};
  std::array<int, 2> aliveCount{};
  bool someoneDown = false;  // out of health, to be removed at the end of the tick
  bool stirred = false;      // something has changed that is no event, like mana
  Grid grid;
  std::vector<Fighter> fighters;
  std::array<int, 2> supportPower{100, 100};  // healing and ward strength by side
  std::vector<CombatEvent> events;
};

}  // namespace wf
