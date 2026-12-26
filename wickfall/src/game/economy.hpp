#pragma once
#include "game/items.hpp"

namespace wf {

inline constexpr int kStartOil = 4;
inline constexpr int kStartLevel = 2;
inline constexpr int kMaxLevel = 9;
inline constexpr int kRerollCost = 2;
inline constexpr int kXpCost = 4;
inline constexpr int kXpPerPurchase = 4;
inline constexpr int kXpPerRound = 2;

struct Income {
  int base = 0;
  int interest = 0;
  int streak = 0;
  int victory = 0;
  int items = 0;
  int total() const { return base + interest + streak + victory + items; }
};

// One player's oil, level and streak.
class Economy {
 public:
  int oil() const { return oil_; }
  int level() const { return level_; }
  int xp() const { return xp_; }
  int streak() const { return streak_; }  // positive for wins, negative for losses
  bool freeReroll() const { return freeReroll_; }

  bool canAfford(int cost) const { return oil_ >= cost; }
  void spend(int cost) { oil_ -= cost; }
  void earn(int amount) { oil_ += amount; }
  bool payForReroll();  // uses the free one first; false if out of oil
  void buyXp();         // the caller has checked price and level

  void recordResult(int outcome);  // 1 win, 0 draw, -1 loss
  void recordLootRound() { wonLast_ = false; }  // neither helps nor hurts a streak
  Income collectIncome(int nextRound, const Perks& perks = {});

  static int xpToNext(int level);  // 0 at max level

 private:
  void addXp(int amount);

  int oil_ = kStartOil;
  int level_ = kStartLevel;
  int xp_ = 0;
  int streak_ = 0;
  bool wonLast_ = false;
  bool freeReroll_ = false;
};

}  // namespace wf
