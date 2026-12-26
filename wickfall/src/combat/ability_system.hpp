#pragma once
#include "combat/battle_state.hpp"

namespace wf {

// Who a ready ability would be cast on (possibly the caster itself), or -1 to hold it. `enemyInRange` is the
// caster's current attack target, or -1.
int abilityTarget(const BattleState& b, int caster, int enemyInRange);

bool canCast(const BattleState& b, int caster);  // mana, cooldown and silence allow it
void castAbility(BattleState& b, int caster, int target);

}  // namespace wf
