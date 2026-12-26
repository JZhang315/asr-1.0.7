#pragma once
#include "combat/battle_state.hpp"

namespace wf {

// Damage, armor, resistance, wards, healing and death: the only code that changes health.

void strike(BattleState& b, int attacker, int target);  // one weapon attack, against armor
void scorch(BattleState& b, int source, int target, int power);  // damage by an ability, against resistance
void hurt(BattleState& b, int source, int target, int amount, EventType type, bool crit = false);
void heal(BattleState& b, int source, int target, int amount);
void addWard(BattleState& b, int source, int target, int amount);

// Venom, regrowth and, late in a battle, the guttering dark. Once per second.
void applyOngoingEffects(BattleState& b);
void removeFallen(BattleState& b);

}  // namespace wf
