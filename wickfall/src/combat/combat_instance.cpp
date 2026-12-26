#include "combat/combat_instance.hpp"

#include <algorithm>

#include "combat/ability_system.hpp"
#include "combat/combat_ai.hpp"
#include "combat/damage_system.hpp"
#include "combat/movement.hpp"
#include "combat/status_effects.hpp"
#include "combat/triggers.hpp"

namespace wf {
namespace {

constexpr int kCastTicks = 10;
constexpr int kMaxTicks = 45 * kTicksPerSecond;  // never reached: see applyOngoingEffects

}  // namespace

TraitLevels traitLevels(std::span<const Deployed> crew) {
  std::uint64_t seen = 0;
  TraitLevels counts{};
  for (const auto& d : crew) {
    if (!isHero(unitDef(d.def)) || (seen & (std::uint64_t{1} << d.def)) != 0) continue;  // copies count once
    seen |= std::uint64_t{1} << d.def;
    for (Trait t : unitDef(d.def).traits)
      if (t != Trait::None) ++counts[static_cast<std::size_t>(t)];
  }
  TraitLevels levels{};
  for (std::size_t t = 0; t < levels.size(); ++t)
    for (int needed : traitDef(static_cast<int>(t)).needs)
      if (needed > 0 && counts[t] >= needed) ++levels[t];
  return levels;
}

namespace {

int bonus(const TraitLevels& levels, Trait t) {
  const int level = levels[static_cast<std::size_t>(t)];
  return level == 0 ? 0 : traitDef(traitIndex(t)).value[static_cast<std::size_t>(level - 1)];
}

// What a trait gives to those who have it.
Stats ownBonus(Trait t, int value) {
  switch (t) {
    case Trait::Cinder: return {.burn = value};
    case Trait::Moss: return {.regrow = value};
    case Trait::Tide: return {.mana = value};
    case Trait::Brass: return {.armor = value};
    case Trait::Dusk: return {.dodge = value};
    case Trait::Gale: return {.haste = value};
    case Trait::Shieldhand: return {.ward = value};
    case Trait::Cutter: return {.crit = value};
    case Trait::Longshot: return {.twice = value};
    case Trait::Kindler: return {.power = value};
    case Trait::Prowler: return {.hunt = value};
    case Trait::Bruiser: return {.vigor = value};
    case Trait::Leech: return {.leech = value};
    case Trait::Avenger: return {.rage = value};
    default: return {};  // the others work for the whole crew, against the enemy, or through a Proc
  }
}

Proc ownProc(Trait t, int value) {
  switch (t) {
    case Trait::Glimmer:
      return {.when = When::Hits, .effect = Effect::Inflict, .power = value, .status = StatusKind::Weaken, .seconds = 3};
    case Trait::Storm:
      return {.when = When::Hits, .effect = Effect::Arc, .chance = value, .power = 80, .count = 2};
    case Trait::Hexer:
      return {.when = When::Hits, .effect = Effect::Inflict, .chance = value, .power = 1, .status = StatusKind::Silence, .seconds = 2};
    default:
      return {};
  }
}

// `strength` in percent, on top of what the star gives.
Fighter makeFighter(const UnitDef& def, int star, int side, const Stats& mods, int strength) {
  constexpr int kMostDodged = 60;
  Fighter f;
  f.def = &def;
  f.side = side;
  f.star = star;
  f.mods = mods;
  f.mods.dodge = std::min(mods.dodge, kMostDodged);
  f.maxHp = f.hp = percentOf(percentOf(percentOf(def.hp, starPercent(star)), strength) + mods.hp, 100 + mods.vigor);
  f.attack = percentOf(percentOf(percentOf(def.attack, starPercent(star)), strength), 100 + mods.attack);
  f.armor = def.armor + mods.armor;
  f.resist = def.resist + mods.resist;
  f.attackTicks = def.attackTicks * 100 / (100 + mods.haste);
  f.range = def.range + (def.range > 1 ? mods.reach : 0);
  f.mana = std::min(def.manaMax, percentOf(def.manaMax, mods.mana));
  f.ward = percentOf(f.maxHp, mods.ward);
  return f;
}

}  // namespace

CombatInstance::CombatInstance(std::span<const Deployed> side0, std::span<const Deployed> side1, std::uint64_t seed,
                               const Stats& extra0, const Stats& extra1)
    : state_(seed), coin_(state_.rng.below(2)) {
  state_.fighters.reserve(side0.size() + side1.size() + 8);
  state_.events.reserve(384);
  muster(side0, 0, extra0);
  muster(side1, 1, extra1);
  intimidate(0);
  intimidate(1);
  for (const Fighter& f : state_.fighters)
    roster_.push_back({f.side, f.def->id, f.star, f.cell, f.maxHp, f.ward, f.item, f.creature});
}

void CombatInstance::add(const Fighter& f) {
  ++state_.sideSize[static_cast<std::size_t>(f.side)];
  state_.fighters.push_back(f);
}

void CombatInstance::muster(std::span<const Deployed> crew, int side, const Stats& extra) {
  const TraitLevels& levels = traits_[static_cast<std::size_t>(side)] = traitLevels(crew);
  state_.supportPower[static_cast<std::size_t>(side)] = 100 + bonus(levels, Trait::Mender);
  Stats everyone = extra;
  everyone.resist += bonus(levels, Trait::Stone);
  for (const Deployed& d : crew)
    if (d.item != kNoItem) everyone += itemDef(d.item).crew;

  for (const Deployed& d : crew) {
    const UnitDef& def = unitDef(d.def);
    Stats mods = everyone;
    std::array<Proc, 3> procs{};
    std::size_t next = 0;
    for (Trait t : def.traits) {
      const int value = t == Trait::None ? 0 : bonus(levels, t);
      if (value == 0) continue;
      mods += ownBonus(t, value);
      if (const Proc p = ownProc(t, value); p.when != When::Never && next + 1 < procs.size()) procs[next++] = p;
    }
    if (d.item != kNoItem) {
      mods += itemDef(d.item).wearer;
      procs.back() = itemDef(d.item).proc;
    }
    Fighter f = makeFighter(def, d.star, side, mods, 100);
    f.item = d.item;
    f.procs = procs;
    // Side 1 is side 0 rotated by half a turn.
    f.cell = side == 0 ? cellAt(d.col, kHalfRows - 1 - d.row) : cellAt(kCols - 1 - d.col, kHalfRows + d.row);
    state_.grid.place(f.cell);
    ++state_.aliveCount[static_cast<std::size_t>(side)];
    add(f);
  }
  // Behind them the creatures they can call, so that a side's fighters stay together.
  const int first = state_.firstOf(side);
  for (int i = first; i < first + static_cast<int>(crew.size()); ++i) {
    const Ability& a = state_.at(i).def->ability;
    if (a.kind != AbilityKind::Summon) continue;
    state_.at(i).creatures = a.shape.count;
    state_.at(i).firstCreature = state_.count();
    const int strength = percentOf(a.power[static_cast<std::size_t>(state_.at(i).star - 1)],
                                   100 + bonus(levels, Trait::Caller) + state_.at(i).mods.power / 2);
    for (int k = 0; k < a.shape.count; ++k) {
      Fighter c = makeFighter(unitDef(a.shape.creature), state_.at(i).star, side, everyone, strength);
      c.creature = true;
      c.alive = false;
      add(c);
    }
  }
}

void CombatInstance::intimidate(int side) {
  const TraitLevels& levels = traits_[static_cast<std::size_t>(side)];
  for (int i = state_.firstOf(1 - side); i < state_.endOf(1 - side); ++i) {
    state_.at(i).armor = std::max(0, state_.at(i).armor - bonus(levels, Trait::Bone));
    state_.at(i).resist -= bonus(levels, Trait::Breaker);
  }
}

// What happens before anyone acts.
void CombatInstance::open() {
  for (int side : {state_.firstSide, 1 - state_.firstSide})
    for (int i = state_.firstOf(side); i < state_.endOf(side); ++i) {
      if (!state_.at(i).alive) continue;
      const int from = state_.at(i).cell;
      if (hasTrait(*state_.at(i).def, Trait::Prowler))
        if (const int far = farthestEnemy(state_, i); far >= 0) leapTo(state_, i, far);
      trigger(state_, i, When::BattleStarts);
      if (state_.at(i).cell != from) state_.at(i).nextAct = state_.tick + kMoveTicks;
    }
}

void CombatInstance::act(int i) {
  Fighter& f = state_.at(i);
  const Decision next = decide(state_, i);
  f.waiting = next.kind == Decision::Kind::Wait;
  int busy = 1;
  f.nextAct = state_.tick;  // what it hits may hit back and stun it, which puts this off
  switch (next.kind) {
    case Decision::Kind::Wait:
      break;
    case Decision::Kind::Cast:
      castAbility(state_, i, next.target);
      busy = kCastTicks;
      break;
    case Decision::Kind::Attack:
      strike(state_, i, next.target);
      if (f.mods.twice > 0 && state_.at(next.target).standing() && state_.rng.percent(f.mods.twice)) strike(state_, i, next.target);
      busy = std::max(1, f.attackTicksNow(state_.turnsOf(i)));
      break;
    case Decision::Kind::Move:
      state_.grid.clear(f.cell);
      state_.grid.place(next.target);
      f.cell = next.target;
      state_.emit(EventType::Move, i, next.target, 0);
      busy = kMoveTicks;
      break;
  }
  f.nextAct += busy;
}

// The next tick on which anything can change.
int CombatInstance::nextTick(bool somethingHappened) const {
  const int tick = state_.tick;
  int next = (tick / kTicksPerSecond + 1) * kTicksPerSecond;  // ongoing effects
  for (const Fighter& f : state_.fighters) {
    if (!f.alive) continue;
    if (!f.waiting || f.nextAct > tick + 1) {
      next = std::min(next, f.nextAct);
    } else if (somethingHappened) {
      return tick + 1;  // look again: a path may have opened, or someone may need healing
    } else {
      // Only its own clocks can give a waiting fighter something to do.
      if (f.abilityReady > tick) next = std::min(next, f.abilityReady);
      for (StatusKind k : {StatusKind::Silence, StatusKind::Disarm})
        if (const int over = f.statuses[static_cast<std::size_t>(k)].until + 1; over > tick) next = std::min(next, over);
    }
  }
  return std::max(next, tick + 1);
}

CombatResult CombatInstance::run() {
  BattleState& b = state_;
  bool somethingHappened = true;
  while (b.aliveCount[0] > 0 && b.aliveCount[1] > 0) {
    b.tick = nextTick(somethingHappened);
    if (b.tick > kMaxTicks) {
      b.tick = kMaxTicks;
      break;
    }
    const std::size_t eventsBefore = b.events.size();
    // Sides alternate who acts first, and the fallen are removed at the end of
    // the tick, so neither side of the board has an advantage.
    b.firstSide = (b.tick + coin_) % 2;
    b.acting = -1;
    b.stirred = false;
    if (eventsBefore == 0 && b.tick == 1) open();
    if (b.tick % kTicksPerSecond == 0) applyOngoingEffects(b);
    for (int side : {b.firstSide, 1 - b.firstSide})
      for (int i = b.firstOf(side); i < b.endOf(side); ++i)
        if (const Fighter& f = b.at(i); f.alive && f.nextAct <= b.tick) {
          b.acting = b.turnOrder(i);
          act(i);
        }
    removeFallen(b);
    somethingHappened = b.events.size() != eventsBefore || b.stirred;
  }

  CombatResult result;
  bool alive[2] = {false, false};
  for (int i = 0; i < state_.count(); ++i)
    if (state_.at(i).alive) {
      alive[state_.at(i).side] = true;
      result.survivors.push_back(i);
    }
  if (alive[0] != alive[1])
    result.winner = alive[0] ? 0 : 1;
  else
    result.survivors.clear();
  result.ticks = state_.tick;
  result.fighters = std::move(roster_);
  result.events = std::move(state_.events);
  return result;
}

CombatResult simulateCombat(std::span<const Deployed> side0, std::span<const Deployed> side1,
                            std::uint64_t seed, const Stats& extra0, const Stats& extra1) {
  return CombatInstance(side0, side1, seed, extra0, extra1).run();
}

}  // namespace wf
