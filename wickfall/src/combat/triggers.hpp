#pragma once
#include "combat/battle_state.hpp"

namespace wf {

// Lets everything work that a fighter's traits and item do at this moment. `other` is whom it
// hits or by whom it is hit, `amount` the damage done. What they do triggers nothing further,
// except that someone may be wounded by it.
void trigger(BattleState& b, int bearer, When when, int other = -1, int amount = 0);

}  // namespace wf
