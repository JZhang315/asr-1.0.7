#include "combat/triggers.hpp"

#include "combat/damage_system.hpp"
#include "combat/movement.hpp"
#include "combat/status_effects.hpp"

namespace wf {
namespace {

constexpr int kArcRange = 3;

template <class F>
void everyoneNear(BattleState& b, int side, int centre, int radius, F&& apply) {
  for (int j = b.firstOf(side); j < b.endOf(side); ++j)
    if (b.at(j).standing() && hexDistance(centre, b.at(j).cell) <= radius) apply(j);
}

void work(BattleState& b, int bearer, const Proc& p, int other, int amount) {
  Fighter& f = b.at(bearer);
  const int foes = 1 - f.side;
  // Either at one other fighter, or at everyone around the bearer.
  const auto atOthers = [&](auto&& apply) {
    if (other < 0)
      everyoneNear(b, foes, f.cell, p.radius, apply);
    else if (b.at(other).standing())
      apply(other);
  };
  switch (p.effect) {
    case Effect::Inflict:
      atOthers([&](int j) { applyStatus(b, bearer, j, p.status, p.power, p.seconds * kTicksPerSecond); });
      break;
    case Effect::Gift:
      everyoneNear(b, f.side, f.cell, p.radius,
                   [&](int j) { applyStatus(b, bearer, j, p.status, p.power, p.seconds * kTicksPerSecond); });
      break;
    case Effect::Harm:
      atOthers([&](int j) { scorch(b, bearer, j, p.power); });
      break;
    case Effect::Arc: {
      int left = p.count;
      const int from = b.at(other).cell;
      for (int distance = 1; distance <= kArcRange && left > 0; ++distance)
        for (int j = b.firstOf(foes); j < b.endOf(foes) && left > 0; ++j)
          if (j != other && b.at(j).standing() && hexDistance(from, b.at(j).cell) == distance) {
            scorch(b, bearer, j, p.power);
            --left;
          }
      break;
    }
    case Effect::Splash:
      if (const int share = percentOf(amount, p.power); share > 0)
        everyoneNear(b, foes, b.at(other).cell, 1, [&](int j) {
          if (j != other) hurt(b, bearer, j, share, EventType::Damage);
        });
      break;
    case Effect::Mend:
      everyoneNear(b, f.side, f.cell, p.radius, [&](int j) { heal(b, bearer, j, p.power); });
      break;
    case Effect::Shield:
      everyoneNear(b, f.side, f.cell, p.radius, [&](int j) { addWard(b, bearer, j, p.power); });
      break;
    case Effect::Refill:
      f.mana += percentOf(f.def->manaMax, p.power);
      f.abilityReady = b.tick;
      break;
    case Effect::Leap:
      if (const int far = farthestEnemy(b, bearer); far >= 0) leapTo(b, bearer, far);
      break;
    case Effect::Revive:
      break;  // see removeFallen
  }
}

}  // namespace

void trigger(BattleState& b, int bearer, When when, int other, int amount) {
  for (std::size_t k = 0; k < b.at(bearer).procs.size(); ++k) {
    Fighter& f = b.at(bearer);
    const Proc& p = f.procs[k];
    if (p.when != when || b.tick < f.procReady[k] || (p.chance < 100 && !b.rng.percent(p.chance))) continue;
    f.procReady[k] = b.tick + p.cooldown * kTicksPerSecond;
    // Players should see why something happens. For what comes with every attack, the effect is enough.
    const bool rare = when == When::BattleStarts || when == When::Casts || when == When::Wounded;
    if (rare && f.item != kNoItem && k + 1 == f.procs.size()) b.emit(EventType::Item, bearer, bearer, f.item);
    work(b, bearer, p, other, amount);
  }
}

}  // namespace wf
