#include "game/round_manager.hpp"

#include <algorithm>
#include <climits>

namespace wf {

std::vector<int> drawOrder(std::vector<int> alive, const std::vector<int>& lastOpponent, Rng& rng) {
  std::vector<int> best;
  int fewest = INT_MAX;
  for (int attempt = 0; attempt < 12 && fewest > 0; ++attempt) {
    rng.shuffle(alive);
    int rematches = 0;
    for (std::size_t i = 0; i + 1 < alive.size(); i += 2)
      if (lastOpponent[static_cast<std::size_t>(alive[i])] == alive[i + 1]) ++rematches;
    if (rematches < fewest) {
      fewest = rematches;
      best = alive;
    }
  }
  return best;
}

int lossDamage(int round, const CombatResult& result) {
  int damage = 3 + round / 3;
  for (int i : result.survivors)
    if (const FighterInfo& f = result.fighters[static_cast<std::size_t>(i)]; !f.creature) damage += f.star;
  return damage;  // a draw leaves no survivors to add
}

}  // namespace wf
