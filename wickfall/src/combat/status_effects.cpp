#include "combat/status_effects.hpp"

#include <algorithm>

namespace wf {
namespace {

bool takeVenom(Fighter& t, int source, int perSecond, int seconds) {
  if (perSecond * seconds < t.venom.perSecond * t.venom.secondsLeft) return false;  // by the damage still to come
  t.venom = {perSecond, seconds, source};
  return true;
}

bool takeStatus(Fighter& t, StatusKind kind, int strength, int ticks, int turns) {
  const int left = std::max(0, t.turnsLeft(kind, turns));
  if (left > 0) {
    const int current = t.strengthOf(kind, turns);
    if (strength < current || (strength == current && ticks <= left)) return false;
  }
  t.statuses[static_cast<std::size_t>(kind)] = {strength, turns + ticks};
  if (kind == StatusKind::Stun) {
    // Whatever it was going to do next is put off by the turns it now loses.
    if (t.waiting) t.nextAct = std::max(t.nextAct, turns + 1);
    t.nextAct += ticks - left;
  }
  return true;
}

}  // namespace

void applyStatus(BattleState& b, int source, int target, StatusKind kind, int strength, int ticks) {
  Fighter& t = b.at(target);
  const bool taken = kind == StatusKind::Venom ? takeVenom(t, source, strength, ticks / kTicksPerSecond)
                                               : takeStatus(t, kind, strength, ticks, b.turnsOf(target));
  if (taken) b.events.push_back({b.tick, EventType::Status, source, target, ticks, false, kind, strength});
}

}  // namespace wf
