#pragma once
#include <array>
#include <vector>

#include "game/content.hpp"
#include "game/rng.hpp"

namespace wf {

// Copies of each unit available at the start of a match, by tier.
inline constexpr std::array<int, kTiers> kPoolCopies{24, 20, 16, 12, 9};

// The finite set of unit copies all players in a match draw from. A copy is in
// the pool, in someone's shop, or owned; it is never created or destroyed.
class Pool {
 public:
  Pool();

  // Draw one copy for a shop at the given player level, or -1 if exhausted.
  int draw(int level, Rng& rng);
  void giveBack(int defId, int copies);
  int remaining(int defId) const { return left_[static_cast<std::size_t>(defId)]; }

 private:
  int drawFromTier(int tier, Rng& rng);
  std::vector<int> left_;
};

// Percent chance of each tier in the shop at a player level.
const std::array<int, kTiers>& shopOdds(int level);

}  // namespace wf
