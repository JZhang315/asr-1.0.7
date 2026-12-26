#include "combat/ability_system.hpp"

#include "combat/damage_system.hpp"
#include "combat/movement.hpp"
#include "combat/status_effects.hpp"
#include "combat/triggers.hpp"

namespace wf {

namespace {

constexpr int kJumpRange = 3;      // of a Chain, from one enemy to the next
constexpr int kJumpPercent = 85;   // of the strength of the one before

// Whoever has the smallest share of health left, comparing hp / maxHp without division.
int mostWounded(const BattleState& b, int side, bool evenUnhurt) {
  int found = -1;
  for (int j = b.firstOf(side); j < b.endOf(side); ++j) {
    const Fighter& f = b.at(j);
    if (!f.standing() || (!evenUnhurt && f.hp == f.maxHp)) continue;
    if (found < 0 || f.hp * b.at(found).maxHp < b.at(found).hp * f.maxHp) found = j;
  }
  return found;
}

int sleepingCreature(const BattleState& b, const Fighter& caller) {
  for (int k = 0; k < caller.creatures; ++k)
    if (!b.at(caller.firstCreature + k).alive) return caller.firstCreature + k;
  return -1;
}

void summon(BattleState& b, int caster, int cell) {
  const int which = sleepingCreature(b, b.at(caster));
  if (which < 0 || cell < 0) return;
  Fighter& f = b.at(which);
  f.alive = true;
  f.hp = f.maxHp;
  f.ward = percentOf(f.maxHp, f.mods.ward);
  f.statuses = {};
  f.venom = {};
  f.fury = 0;
  f.waiting = false;
  f.nextAct = b.tick + kTicksPerSecond / 2;
  f.cell = cell;
  b.grid.place(cell);
  ++b.aliveCount[static_cast<std::size_t>(f.side)];
  b.emit(EventType::Summon, caster, which, cell);
}

}  // namespace

int abilityTarget(const BattleState& b, int caster, int enemyInRange) {
  const Fighter& f = b.at(caster);
  switch (f.def->ability.kind) {
    case AbilityKind::None:
      return -1;
    case AbilityKind::Mend:
      return mostWounded(b, f.side, false);
    case AbilityKind::Leap:
      return mostWounded(b, 1 - f.side, true);
    case AbilityKind::Hook:
      return farthestEnemy(b, caster);
    case AbilityKind::Summon:
      return sleepingCreature(b, f) >= 0 && b.grid.freeNear(f.cell, f.side) >= 0 ? caster : -1;
    case AbilityKind::Quake:
      for (int j = b.firstOf(1 - f.side); j < b.endOf(1 - f.side); ++j)
        if (b.at(j).standing() && hexDistance(f.cell, b.at(j).cell) <= f.def->ability.shape.radius) return caster;
      return -1;
    case AbilityKind::Ward:
    case AbilityKind::Rally:
      return enemyInRange >= 0 ? caster : -1;  // hold it until the fight reaches us
    case AbilityKind::Strike:
    case AbilityKind::Burst:
    case AbilityKind::Chain:
    case AbilityKind::Barrage:
    case AbilityKind::Drain:
    case AbilityKind::Execute:
    case AbilityKind::Daze:
    case AbilityKind::Venom:
      return enemyInRange;
  }
  return -1;
}

bool canCast(const BattleState& b, int caster) {
  const Fighter& f = b.at(caster);
  return f.mana >= f.def->manaMax && b.tick >= f.abilityReady && f.turnsLeft(StatusKind::Silence, b.turnsOf(caster)) <= 0;
}

void castAbility(BattleState& b, int caster, int target) {
  Fighter& f = b.at(caster);
  const Ability& a = f.def->ability;
  const Shape& shape = a.shape;
  const int foes = 1 - f.side;
  f.mana = 0;
  f.abilityReady = b.tick + shape.cooldown * kTicksPerSecond;
  const int power = percentOf(a.power[static_cast<std::size_t>(f.star - 1)], 100 + f.mods.power);
  b.emit(EventType::Cast, caster, target, 0);

  const auto inRadius = [&](int side, int centre, auto&& apply) {
    for (int j = b.firstOf(side); j < b.endOf(side); ++j)
      if (b.at(j).standing() && hexDistance(centre, b.at(j).cell) <= shape.radius) apply(j);
  };
  const auto sideEffect = [&](int j) {
    if (a.side && b.at(j).standing())
      applyStatus(b, caster, j, a.side->kind, a.side->strength, a.side->seconds * kTicksPerSecond);
  };
  const auto harm = [&](int j) {
    scorch(b, caster, j, power);
    sideEffect(j);
  };
  switch (a.kind) {
    case AbilityKind::None:
      break;
    case AbilityKind::Strike:
      harm(target);
      break;
    case AbilityKind::Burst:
      inRadius(foes, b.at(target).cell, harm);
      break;
    case AbilityKind::Quake:
      inRadius(foes, f.cell, harm);
      break;
    case AbilityKind::Chain: {
      std::uint64_t hit = 0;
      int strength = power;
      for (int jumps = 0, at = target; at >= 0; ++jumps) {
        hit |= std::uint64_t{1} << at;
        scorch(b, caster, at, strength);
        sideEffect(at);
        strength = percentOf(strength, kJumpPercent);
        int next = -1, nearest = kJumpRange + 1;
        if (jumps < shape.count)
          for (int j = b.firstOf(foes); j < b.endOf(foes); ++j)
            if (b.at(j).standing() && (hit >> j & 1) == 0)
              if (const int d = hexDistance(b.at(at).cell, b.at(j).cell); d < nearest) next = j, nearest = d;
        at = next;
      }
      break;
    }
    case AbilityKind::Barrage: {
      std::array<int, 32> standing;
      int n = 0;
      for (int j = b.firstOf(foes); j < b.endOf(foes); ++j)
        if (b.at(j).standing()) standing[static_cast<std::size_t>(n++)] = j;
      for (int shots = shape.count; shots > 0 && n > 0; --shots) {
        const auto pick = static_cast<std::size_t>(b.rng.below(n));
        harm(standing[pick]);
        standing[pick] = standing[static_cast<std::size_t>(--n)];
      }
      break;
    }
    case AbilityKind::Leap:
      leapTo(b, caster, target);
      harm(target);
      break;
    case AbilityKind::Hook:
      pull(b, caster, target);
      applyStatus(b, caster, target, StatusKind::Stun, 1, shape.seconds * kTicksPerSecond);
      harm(target);
      break;
    case AbilityKind::Drain: {
      const int before = b.at(target).hp + b.at(target).ward;
      harm(target);
      heal(b, caster, caster, before - b.at(target).hp - b.at(target).ward);
      break;
    }
    case AbilityKind::Execute:
      harm(target);
      if (const Fighter& t = b.at(target); t.standing() && t.hp * 100 < t.maxHp * shape.count)
        hurt(b, caster, target, t.hp + t.ward, EventType::Damage);
      break;
    case AbilityKind::Mend:
      heal(b, caster, target, power);
      sideEffect(target);
      break;
    case AbilityKind::Ward:
      inRadius(f.side, f.cell, [&](int j) {
        addWard(b, caster, j, power);
        sideEffect(j);
      });
      break;
    case AbilityKind::Daze:
      applyStatus(b, caster, target, StatusKind::Stun, 1, shape.seconds * kTicksPerSecond);
      harm(target);
      break;
    case AbilityKind::Venom: {
      const int bite = percentOf(power, 100 - b.at(target).resistNow(b.turnsOf(target))) / shape.seconds;
      applyStatus(b, caster, target, StatusKind::Venom, bite, shape.seconds * kTicksPerSecond);
      sideEffect(target);
      break;
    }
    case AbilityKind::Rally:
      inRadius(f.side, f.cell, sideEffect);
      break;
    case AbilityKind::Summon:
      summon(b, caster, b.grid.freeNear(f.cell, f.side));
      break;
  }
  if (f.standing()) trigger(b, caster, When::Casts);
}

}  // namespace wf
