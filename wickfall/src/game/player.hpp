#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "game/economy.hpp"
#include "game/inventory.hpp"
#include "game/roster.hpp"
#include "game/shop.hpp"

namespace wf {

inline constexpr int kStartHealth = 80;

enum class Err {
  None,
  WrongPhase,
  Eliminated,
  NotEnoughOil,
  BenchFull,
  EmptySlot,
  NoSuchUnit,
  BoardFull,
  BadPosition,
  MaxLevel,
  NoSuchItem,
  NotWearable,
  NothingToChoose,
  OfferChanged,
};
std::string_view errCode(Err e);

// One warden: economy, shop, roster and items working together. Knows the rules for its
// own state; Match decides when each operation is allowed.
class Player {
 public:
  Player(std::string name, bool bot) : name_(std::move(name)), bot_(bot) {}

  // `meant` is what the player believes to be there, or -1 if they do not say.
  Err buy(int slot, int meant = -1);
  Err sell(int uid, Pool& pool);
  Err reroll(Pool& pool, Rng& rng);
  Err buyXp();
  Err move(int uid, Position to);
  Err choose(int slot, int meant = -1);  // one of the items on offer
  Err equip(int item, int uid);  // uid 0 to take it off
  void setShopLocked(bool locked) { shop_.locked = locked; }

  void openShop(Pool& pool, Rng& rng);  // new offers, unless locked
  void deployFromBench() { roster_.deployFromBench(places()); }
  void offer(std::vector<int> items) { loot_ = std::move(items); }
  void recordLootRound() { economy_.recordLootRound(); }
  void recordResult(int outcome, int damage);
  Income collectIncome(int nextRound) { return economy_.collectIncome(nextRound, items_.perks()); }
  void returnEverything(Pool& pool);

  static int sellValue(const Unit& u);

  const std::string& name() const { return name_; }
  bool isBot() const { return bot_; }
  int health() const { return health_; }
  const Economy& economy() const { return economy_; }
  const Shop& shop() const { return shop_; }
  const Roster& roster() const { return roster_; }
  const Inventory& items() const { return items_; }
  const std::vector<int>& loot() const { return loot_; }  // to choose one from, or empty
  int places() const { return economy_.level() + items_.perks().places; }  // on the board
  std::vector<Deployed> crew() const;  // what fights, and what it wears

  bool ready = false;
  int place = 0;  // final placement; 0 while still in the match

 private:
  std::string name_;
  bool bot_;
  int health_ = kStartHealth;
  Economy economy_;
  Shop shop_;
  Roster roster_;
  Inventory items_;
  std::vector<int> loot_;
};

}  // namespace wf
