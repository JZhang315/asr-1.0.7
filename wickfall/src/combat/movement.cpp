#include "combat/movement.hpp"

namespace wf {
namespace {

bool land(BattleState& b, int who, int cell) {
  if (cell < 0) return false;
  Fighter& f = b.at(who);
  b.grid.clear(f.cell);
  b.grid.place(cell);
  f.cell = cell;
  b.emit(EventType::Leap, who, cell, 0);
  return true;
}

}  // namespace

int farthestEnemy(const BattleState& b, int from) {
  const Fighter& f = b.at(from);
  int best = -1, distance = 0;
  for (int j = b.firstOf(1 - f.side); j < b.endOf(1 - f.side); ++j)
    if (b.at(j).standing())
      if (const int d = hexDistance(f.cell, b.at(j).cell); d > distance) best = j, distance = d;
  return best;
}

bool leapTo(BattleState& b, int who, int target) {
  const Fighter& f = b.at(who);
  if (hexDistance(f.cell, b.at(target).cell) <= 1) return true;
  return land(b, who, b.grid.freeNear(b.at(target).cell, f.side));
}

bool pull(BattleState& b, int by, int target) {
  const Fighter& f = b.at(by);
  if (hexDistance(f.cell, b.at(target).cell) <= 1) return true;
  return land(b, target, b.grid.freeNear(f.cell, f.side));
}

}  // namespace wf
