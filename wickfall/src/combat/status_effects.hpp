#pragma once
#include "combat/battle_state.hpp"

namespace wf {

// Buffs and debuffs. Equal kinds do not add up: the one worth more stays. Clients
// are told only when a status takes hold, so each one they see replaces the last.
void applyStatus(BattleState& b, int source, int target, StatusKind kind, int strength, int ticks);

}  // namespace wf
