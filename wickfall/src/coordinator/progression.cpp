#include "coordinator/progression.hpp"

#include <algorithm>

namespace wf {
namespace {

constexpr int kXpByPlace[] = {100, 80, 70, 60, 45, 35, 25, 20};
constexpr int kWaxByPlace[] = {30, 20, 15, 10, 5, 5, 5, 5};
constexpr int kWaxPerLevel = 50;

constexpr int xpForLevelAfter(int level) { return 100 + 25 * (level - 1); }

}  // namespace

AccountLevel accountLevel(int totalXp) {
  int level = 1;
  while (totalXp >= xpForLevelAfter(level)) totalXp -= xpForLevelAfter(level++);
  return {level, totalXp, xpForLevelAfter(level)};
}

Reward rewardFor(int place, int people, int totalXpBefore) {
  const int i = std::clamp(place, 1, 8) - 1;
  const int share = people > 1 ? 1 : 2;
  Reward r{kXpByPlace[i] / share, kWaxByPlace[i] / share, 0};
  r.levelsGained = accountLevel(totalXpBefore + r.xp).level - accountLevel(totalXpBefore).level;
  r.wax += r.levelsGained * kWaxPerLevel;
  return r;
}

}  // namespace wf
