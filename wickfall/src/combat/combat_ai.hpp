#pragma once
#include "combat/battle_state.hpp"

namespace wf {

// What a fighter does next. Deciding never changes the battle.
struct Decision {
  enum class Kind { Wait, Cast, Attack, Move } kind = Kind::Wait;
  int target = -1;  // fighter to cast on or attack, or the cell to move to
};

Decision decide(const BattleState& b, int fighter);

}  // namespace wf
