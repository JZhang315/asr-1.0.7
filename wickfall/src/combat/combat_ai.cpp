#include "combat/combat_ai.hpp"

#include "combat/ability_system.hpp"

namespace wf {
namespace {

// Ties go to the weaker target, then to deployment order.
int nearestEnemyInRange(const BattleState& b, int i) {
  const Fighter& f = b.at(i);
  int best = -1;
  int bestDistance = f.range + 1;
  for (int j = b.firstOf(1 - f.side); j < b.endOf(1 - f.side); ++j) {
    const Fighter& e = b.at(j);
    if (!e.standing()) continue;
    const int d = hexDistance(f.cell, e.cell);
    if (d < bestDistance || (d == bestDistance && best >= 0 && e.hp < b.at(best).hp)) {
      best = j;
      bestDistance = d;
    }
  }
  return best;
}

}  // namespace

Decision decide(const BattleState& b, int i) {
  const Fighter& f = b.at(i);
  const int enemy = nearestEnemyInRange(b, i);
  if (canCast(b, i))
    if (const int target = abilityTarget(b, i, enemy); target >= 0) return {Decision::Kind::Cast, target};
  if (enemy >= 0 && f.turnsLeft(StatusKind::Disarm, b.turnsOf(i)) > 0) return {};
  if (enemy >= 0) return {Decision::Kind::Attack, enemy};

  CellSet inReach = 0;  // cells with some enemy in range
  for (int j = b.firstOf(1 - f.side); j < b.endOf(1 - f.side); ++j)
    if (b.at(j).alive) inReach |= cellsWithin(b.at(j).cell, f.range);
  const int step = b.grid.firstStepTowards(f.cell, f.side, inReach);
  return step >= 0 ? Decision{Decision::Kind::Move, step} : Decision{};
}

}  // namespace wf
