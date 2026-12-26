#include "game/economy.hpp"

#include <algorithm>
#include <cstdlib>

namespace wf {

bool Economy::payForReroll() {
  if (freeReroll_) {
    freeReroll_ = false;
    return true;
  }
  if (!canAfford(kRerollCost)) return false;
  spend(kRerollCost);
  return true;
}

void Economy::buyXp() {
  spend(kXpCost);
  addXp(kXpPerPurchase);
}

int Economy::xpToNext(int level) {
  static constexpr int kTable[] = {4, 8, 14, 22, 34, 50, 68};  // from level 2
  return level >= kMaxLevel ? 0 : kTable[level - kStartLevel];
}

void Economy::addXp(int amount) {
  xp_ += amount;
  while (level_ < kMaxLevel && xp_ >= xpToNext(level_)) {
    xp_ -= xpToNext(level_);
    ++level_;
  }
  if (level_ == kMaxLevel) xp_ = 0;
}

void Economy::recordResult(int outcome) {
  wonLast_ = outcome > 0;
  if (outcome > 0) {
    streak_ = std::max(streak_, 0) + 1;
  } else if (outcome < 0) {
    streak_ = std::min(streak_, 0) - 1;
    freeReroll_ = true;  // a lost night buys one free look at the shop
  } else {
    streak_ = 0;
  }
}

Income Economy::collectIncome(int nextRound, const Perks& perks) {
  const int run = std::abs(streak_);
  Income income;
  income.base = std::min(5, 2 + nextRound);
  income.interest = std::min(4 + perks.interest, oil_ / 8);
  income.streak = run >= 7 ? 3 : run >= 5 ? 2 : run >= 3 ? 1 : 0;
  income.victory = wonLast_ ? 1 : 0;
  income.items = perks.oil;
  earn(income.total());
  addXp(kXpPerRound);
  return income;
}

}  // namespace wf
