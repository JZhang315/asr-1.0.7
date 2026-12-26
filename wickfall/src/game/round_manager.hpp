#pragma once
#include <vector>

#include "combat/combat_instance.hpp"
#include "game/economy.hpp"
#include "game/rng.hpp"

namespace wf {

// Round management: who fights whom and what a loss costs.
// Pure functions; Match applies the outcome.

struct Pairing {
  int seat0;
  int seat1;  // -1 in a loot round: creatures
  bool echo;  // seat1 is only a copy of that player's crew: it takes no damage
  bool loot() const { return seat1 < 0; }
};

// Random opponents for the surviving seats. Avoids immediate rematches when a
// few attempts can; with two players left one is unavoidable. An odd player out
// fights an echo. `lastOpponent` is indexed by seat, -1 for none.
std::vector<int> drawOrder(std::vector<int> alive, const std::vector<int>& lastOpponent, Rng& rng);

int lossDamage(int round, const CombatResult& result);

// What the round did to one player.
struct Settlement {
  int round;
  int seat;
  int opponent;  // -1 in a loot round, which costs no health
  bool echo;
  int outcome;  // 1 win, 0 draw, -1 loss
  int damage;
  Income income;  // all zero if the match is over for this player
  int place;      // 0 while still in the match
};

}  // namespace wf
