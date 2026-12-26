#pragma once
#include <vector>

#include "combat/combat_instance.hpp"
#include "game/inventory.hpp"
#include "game/rng.hpp"

namespace wf {

// Loot rounds: everyone fights the same creatures instead of each other, and chooses an item
// afterwards. The first three rounds, the fifth, and every fifth from then on.
constexpr bool isLootRound(int round) { return round <= 3 || round % 5 == 0; }

std::vector<Deployed> lootCrew(int round);

// Different items to choose from, none that the player has already. Losing means worse ones: those
// of the loot round before.
std::vector<int> lootOffer(int round, bool won, const Inventory& owned, Rng& rng);

}  // namespace wf
