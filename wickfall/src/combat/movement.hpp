#pragma once
#include "combat/battle_state.hpp"

namespace wf {

// Getting somewhere other than step by step.

int farthestEnemy(const BattleState& b, int from);  // -1 if there is none
bool leapTo(BattleState& b, int who, int target);   // lands next to it; false if there is no room
bool pull(BattleState& b, int by, int target);      // the other way round

}  // namespace wf
