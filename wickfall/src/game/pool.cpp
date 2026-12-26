#include "game/pool.hpp"

#include <algorithm>
#include <cassert>

namespace wf {
namespace {

constexpr int kMinOddsLevel = 2;
constexpr std::array<int, kTiers> kOdds[] = {
    {80, 20, 0, 0, 0},     // 2
    {68, 27, 5, 0, 0},     // 3
    {52, 34, 13, 1, 0},    // 4
    {38, 36, 21, 5, 0},    // 5
    {26, 33, 28, 12, 1},   // 6
    {18, 26, 32, 20, 4},   // 7
    {13, 20, 30, 27, 10},  // 8
    {9, 14, 26, 32, 19},   // 9
};

constexpr bool oddsSumTo100() {
  for (const auto& row : kOdds) {
    int sum = 0;
    for (int p : row) sum += p;
    if (sum != 100) return false;
  }
  return true;
}
static_assert(oddsSumTo100());

}  // namespace

const std::array<int, kTiers>& shopOdds(int level) {
  const int row = std::clamp(level - kMinOddsLevel, 0, static_cast<int>(std::size(kOdds)) - 1);
  return kOdds[row];
}

Pool::Pool() {
  for (const auto& u : heroes()) left_.push_back(kPoolCopies[static_cast<std::size_t>(u.tier - 1)]);
}

int Pool::draw(int level, Rng& rng) {
  int roll = rng.below(100);
  int tier = 1;
  for (int p : shopOdds(level)) {
    if (roll < p) break;
    roll -= p;
    ++tier;
  }
  // If the rolled tier is exhausted, prefer the next cheaper one, then dearer.
  for (int t = tier; t >= 1; --t)
    if (int id = drawFromTier(t, rng); id >= 0) return id;
  for (int t = tier + 1; t <= kTiers; ++t)
    if (int id = drawFromTier(t, rng); id >= 0) return id;
  return -1;
}

int Pool::drawFromTier(int tier, Rng& rng) {
  int total = 0;
  for (const auto& u : heroes())
    if (u.tier == tier) total += remaining(u.id);
  if (total == 0) return -1;
  int pick = rng.below(total);
  for (const auto& u : heroes()) {
    if (u.tier != tier) continue;
    if (pick < remaining(u.id)) {
      --left_[static_cast<std::size_t>(u.id)];
      return u.id;
    }
    pick -= remaining(u.id);
  }
  assert(false);
  return -1;
}

void Pool::giveBack(int defId, int copies) {
  left_[static_cast<std::size_t>(defId)] += copies;
  assert(remaining(defId) <= kPoolCopies[static_cast<std::size_t>(unitDef(defId).tier - 1)]);
}

}  // namespace wf
