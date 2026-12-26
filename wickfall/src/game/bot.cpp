#include "game/bot.hpp"

#include <algorithm>
#include <array>
#include <vector>

#include "game/match.hpp"

namespace wf {
namespace {

struct Owned {
  Unit unit;
  int score;
};

std::vector<Unit> ownedUnits(const Player& p) {
  std::vector<Unit> out;
  for (const auto& u : p.roster().board())
    if (u) out.push_back(*u);
  for (const auto& u : p.roster().bench())
    if (u) out.push_back(*u);
  return out;
}

// Distinct units owned per trait: the bot leans into whatever it already has.
std::array<int, kTraits> traitCounts(const Player& p) {
  std::array<bool, 64> seen{};
  std::array<int, kTraits> counts{};
  for (const Unit& u : ownedUnits(p)) {
    if (std::exchange(seen[static_cast<std::size_t>(u.def)], true)) continue;
    for (Trait t : unitDef(u.def).traits)
      if (t != Trait::None) ++counts[static_cast<std::size_t>(t)];
  }
  return counts;
}

// How many heroes share a trait with this one, itself included.
int shared(const UnitDef& d, const std::array<int, kTraits>& traits) {
  int sum = 0;
  for (Trait t : d.traits)
    if (t != Trait::None) sum += traits[static_cast<std::size_t>(t)];
  return sum;
}

int fieldValue(const Unit& u, const std::array<int, kTraits>& traits) {
  const UnitDef& d = unitDef(u.def);
  return (d.tier + 3) * starPercent(u.star) / 20 + 4 * shared(d, traits);
}

std::vector<Owned> ranked(const Player& p) {
  const auto traits = traitCounts(p);
  std::vector<Owned> out;
  for (const Unit& u : ownedUnits(p)) out.push_back({u, fieldValue(u, traits)});
  std::stable_sort(out.begin(), out.end(),
                   [](const Owned& a, const Owned& b) { return a.score > b.score; });
  return out;
}

bool wants(const Player& p, int def) {
  if (p.roster().copiesOwned(def, 1) + p.roster().copiesOwned(def, 2) > 0) return true;
  if (static_cast<int>(ownedUnits(p).size()) < p.economy().level() + 1) return true;
  const auto traits = traitCounts(p);
  const UnitDef& d = unitDef(def);
  return d.tier >= 3 && shared(d, traits) >= 3;
}

void shop(Match& m, int seat) {
  const Player& p = m.player(seat);
  for (int slot = 0; slot < kShopSlots; ++slot) {
    const int def = p.shop().offer(slot);
    if (def < 0 || !wants(p, def)) continue;
    if (m.act(seat, {.type = ActionType::Buy, .slot = slot}) != Err::BenchFull) continue;
    // Make room by selling the least useful spare, then try once more.
    const auto all = ranked(p);
    if (static_cast<int>(all.size()) <= p.economy().level()) continue;
    m.act(seat, {.type = ActionType::Sell, .uid = all.back().unit.uid});
    m.act(seat, {.type = ActionType::Buy, .slot = slot});
  }
}

// Best items first, each to the most valuable hero it suits and who has none yet.
void equip(Match& m, int seat) {
  const Player& p = m.player(seat);
  if (!p.loot().empty()) {
    const auto better = [](int a, int b) { return itemDef(a).tier < itemDef(b).tier; };
    const auto best = std::max_element(p.loot().begin(), p.loot().end(), better);
    m.act(seat, {.type = ActionType::Choose, .slot = static_cast<int>(best - p.loot().begin())});
  }
  std::vector<OwnedItem> bag;
  for (const OwnedItem& o : p.items().all())
    if (itemDef(o.def).kind != ItemKind::Crew) bag.push_back(o);
  std::stable_sort(bag.begin(), bag.end(),
                   [](const OwnedItem& a, const OwnedItem& b) { return itemDef(a.def).tier > itemDef(b.def).tier; });
  for (const OwnedItem& o : bag) m.act(seat, {.type = ActionType::Equip, .uid = 0, .item = o.id});
  const auto suits = [](const ItemDef& item, const UnitDef& hero) {
    switch (item.kind) {
      case ItemKind::Offense: return hero.attackTicks <= 20;
      case ItemKind::Defense: return hero.range == 1;
      default: return hero.attackTicks > 20;
    }
  };
  const auto crew = ranked(p);
  for (const bool picky : {true, false})
    for (const OwnedItem& o : bag) {
      if (p.items().find(o.id)->wearer != 0) continue;
      for (const Owned& hero : crew)
        if (p.roster().find(hero.unit.uid)->onBoard && p.items().wornBy(hero.unit.uid) == kNoItem &&
            (!picky || suits(itemDef(o.def), unitDef(hero.unit.def)))) {
          m.act(seat, {.type = ActionType::Equip, .uid = hero.unit.uid, .item = o.id});
          break;
        }
    }
}

void arrange(Match& m, int seat) {
  const Player& p = m.player(seat);
  for (const auto& u : std::array(p.roster().board()))  // copy: moving mutates the board
    if (u)
      for (int slot = 0; slot < kBenchSlots; ++slot)
        if (!p.roster().bench()[static_cast<std::size_t>(slot)]) {
          m.act(seat, {.type = ActionType::Move, .uid = u->uid, .to = {false, slot}});
          break;
        }
  // With a full bench some units stay on the board; place the best around them.
  static constexpr std::array<int, kCols> kCentreOut{3, 4, 2, 5, 1, 6, 0, 7};
  const auto placeAt = [&](const Unit& u, int row) {
    for (int col : kCentreOut) {
      const int cell = row * kCols + col;
      if (p.roster().board()[static_cast<std::size_t>(cell)]) continue;
      return m.act(seat, {.type = ActionType::Move, .uid = u.uid, .to = {true, cell}});
    }
    return Err::BoardFull;
  };
  for (const Owned& o : ranked(p)) {
    if (p.roster().boardCount() >= p.places()) break;
    if (p.roster().find(o.unit.uid)->onBoard) continue;
    placeAt(o.unit, unitDef(o.unit.def).range == 1 ? 0 : kHalfRows - 1);
  }
}

}  // namespace

void botTurn(Match& m, int seat) {
  const Player& p = m.player(seat);
  shop(m, seat);
  if (p.economy().freeReroll()) {
    m.act(seat, {.type = ActionType::Reroll});
    shop(m, seat);
  }
  // Save toward full interest, spending freely when the lantern is low.
  const int reserve = p.health() < 30 ? 0 : std::min(32, m.round() * 3);
  while (p.economy().oil() >= reserve + kXpCost + 2 && p.economy().level() < std::min(kMaxLevel, 3 + m.round() / 3))
    m.act(seat, {.type = ActionType::BuyXp});
  for (int i = 0; i < 10 && p.economy().oil() >= reserve + kRerollCost + 3; ++i) {
    m.act(seat, {.type = ActionType::Reroll});
    shop(m, seat);
  }
  arrange(m, seat);
  equip(m, seat);
}

}  // namespace wf
