#include "game/player.hpp"

namespace wf {

std::string_view errCode(Err e) {
  switch (e) {
    case Err::None: return "ok";
    case Err::WrongPhase: return "wrong_phase";
    case Err::Eliminated: return "eliminated";
    case Err::NotEnoughOil: return "not_enough_oil";
    case Err::BenchFull: return "bench_full";
    case Err::EmptySlot: return "empty_slot";
    case Err::NoSuchUnit: return "no_such_unit";
    case Err::BoardFull: return "board_full";
    case Err::BadPosition: return "bad_position";
    case Err::MaxLevel: return "max_level";
    case Err::NoSuchItem: return "no_such_item";
    case Err::NotWearable: return "not_wearable";
    case Err::NothingToChoose: return "nothing_to_choose";
    case Err::OfferChanged: return "offer_changed";
  }
  return "unknown";
}

Err Player::buy(int slot, int meant) {
  const int def = shop_.offer(slot);
  if (def < 0) return Err::EmptySlot;
  if (meant >= 0 && meant != def) return Err::OfferChanged;
  if (!economy_.canAfford(unitDef(def).tier)) return Err::NotEnoughOil;
  if (!roster_.hasRoomFor(def)) return Err::BenchFull;
  economy_.spend(unitDef(def).tier);
  shop_.take(slot);
  roster_.add(def);
  items_.putAwayAfter(roster_);
  return Err::None;
}

int Player::sellValue(const Unit& u) {
  const int paid = unitDef(u.def).tier * starCopies(u.star);
  return u.star == 1 ? paid : paid - 1;
}

Err Player::sell(int uid, Pool& pool) {
  const auto pos = roster_.find(uid);
  if (!pos) return Err::NoSuchUnit;
  const Unit sold = roster_.remove(*pos);
  economy_.earn(sellValue(sold));
  pool.giveBack(sold.def, starCopies(sold.star));
  items_.putAwayAfter(roster_);
  return Err::None;
}

Err Player::reroll(Pool& pool, Rng& rng) {
  if (!economy_.payForReroll()) return Err::NotEnoughOil;
  shop_.locked = false;
  shop_.refill(economy_.level(), pool, rng);
  return Err::None;
}

Err Player::buyXp() {
  if (economy_.level() >= kMaxLevel) return Err::MaxLevel;
  if (!economy_.canAfford(kXpCost)) return Err::NotEnoughOil;
  economy_.buyXp();
  return Err::None;
}

Err Player::move(int uid, Position to) {
  if (!to.valid()) return Err::BadPosition;
  const auto from = roster_.find(uid);
  if (!from) return Err::NoSuchUnit;
  // Swaps keep the head count; only an empty cell takes up a new place.
  if (to.onBoard && !from->onBoard && !roster_.at(to) && roster_.boardCount() >= places())
    return Err::BoardFull;
  roster_.swap(*from, to);
  return Err::None;
}

Err Player::choose(int slot, int meant) {
  if (loot_.empty()) return Err::NothingToChoose;
  if (slot < 0 || slot >= static_cast<int>(loot_.size())) return Err::NoSuchItem;
  if (meant >= 0 && meant != loot_[static_cast<std::size_t>(slot)]) return Err::OfferChanged;
  items_.add(loot_[static_cast<std::size_t>(slot)]);
  loot_.clear();
  return Err::None;
}

Err Player::equip(int item, int uid) {
  const OwnedItem* owned = items_.find(item);
  if (owned == nullptr) return Err::NoSuchItem;
  if (itemDef(owned->def).kind == ItemKind::Crew) return Err::NotWearable;
  if (uid != 0 && !roster_.find(uid)) return Err::NoSuchUnit;
  items_.wear(item, uid);
  return Err::None;
}

std::vector<Deployed> Player::crew() const {
  std::vector<Deployed> out;
  for (int i = 0; i < kHalfCells; ++i)
    if (const auto& u = roster_.board()[static_cast<std::size_t>(i)])
      out.push_back({u->def, u->star, i % kCols, i / kCols, items_.wornBy(u->uid)});
  return out;
}

void Player::openShop(Pool& pool, Rng& rng) {
  if (!shop_.locked) shop_.refill(economy_.level(), pool, rng);
  shop_.locked = false;
}

void Player::recordResult(int outcome, int damage) {
  health_ -= damage;
  economy_.recordResult(outcome);
}

void Player::returnEverything(Pool& pool) {
  shop_.empty(pool);
  for (const Unit& u : roster_.removeAll()) pool.giveBack(u.def, starCopies(u.star));
  items_.clear();
  loot_.clear();
}

}  // namespace wf
