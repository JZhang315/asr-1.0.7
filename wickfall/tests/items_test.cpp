#include <gtest/gtest.h>

#include <cctype>
#include <set>
#include <string>

#include "game/loot.hpp"
#include "game/match.hpp"

using namespace wf;

namespace {

std::set<int> numbersIn(std::string_view text) {
  std::set<int> out;
  for (std::size_t i = 0; i < text.size();) {
    int n = 0;
    const std::size_t start = i;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) n = n * 10 + (text[i++] - '0');
    if (i > start) out.insert(n);
    else ++i;
  }
  return out;
}

std::set<int> numbersOf(const ItemDef& item) {
  std::set<int> out;
  for (const Stats& s : {item.wearer, item.crew})
    for (int v : {s.hp, s.vigor, s.attack, s.haste, s.armor, s.resist, s.dodge, s.crit, s.twice, s.burn, s.hunt, s.leech, s.regrow,
                  s.power, s.mana, s.flow, s.reach, s.rage, s.calling, s.ward})
      if (v != 0) out.insert(v);
  for (int v : {item.perks.oil, item.perks.interest, item.perks.choices, item.perks.places})
    if (v != 0) out.insert(v);
  const Proc& p = item.proc;
  if (p.when == When::Never || p.effect == Effect::Leap) return out;
  const bool plain = p.effect == Effect::Inflict && (p.status == StatusKind::Stun || p.status == StatusKind::Silence);
  if (!plain) out.insert(p.power);
  if (p.chance < 100) out.insert(p.chance);
  if (p.when != When::EverySecond && p.seconds > 0) out.insert(p.seconds);
  for (int v : {p.radius, p.count, p.cooldown})
    if (v != 0) out.insert(v);
  return out;
}

Match nextLootSettlement(std::uint64_t seed) {
  Match m({{"Ann", false}, {"Ben", true}, {"Cat", true}}, seed);
  int slot = 0;
  while (m.act(0, {.type = ActionType::Buy, .slot = slot}) != Err::None) ++slot;
  while (m.phase() != Phase::Settlement) m.advance();
  return m;
}

}  // namespace

TEST(Items, TextsSayWhatTheNumbersDo) {
  for (const ItemDef& item : items()) EXPECT_EQ(numbersIn(item.text), numbersOf(item)) << item.name << ": " << item.text;
}

TEST(Items, ThereAreTenOfEveryTierAndEachIsGoodForSomething) {
  std::map<int, int> tiers;
  for (const ItemDef& item : items()) {
    ++tiers[item.tier];
    const Perks& k = item.perks;
    if (k.oil + k.interest + k.choices + k.places > 0) {
      EXPECT_EQ(item.kind, ItemKind::Crew) << item.name;
      continue;
    }
    // One hero with every kind of trouble around makes a difference between with and without.
    bool matters = false;
    for (std::uint64_t seed = 0; seed < 10 && !matters; ++seed) {
      std::vector<Deployed> with{{16, 2, 3, 0}, {28, 2, 4, 0}, {5, 2, 3, 2}}, enemies{{23, 2, 3, 0}, {28, 2, 4, 0}, {17, 2, 2, 0}, {29, 2, 4, 2}};
      const auto without = with;
      Stats extra;
      if (item.kind == ItemKind::Crew) extra = item.crew;
      else for (Deployed& d : with) d.item = item.id;
      matters = simulateCombat(with, enemies, seed, extra).events != simulateCombat(without, enemies, seed).events;
    }
    EXPECT_TRUE(matters) << item.name;
  }
  for (int tier = 1; tier <= kTiers; ++tier) EXPECT_EQ(tiers[tier], 10);
}

// Whoever hits the bearer of a Last Word gets stunned in the middle of its own turn.
TEST(Items, HittingBackCountsEvenDuringAnAttack) {
  const int lastWord = 45;
  ASSERT_EQ(itemDef(lastWord).proc.status, StatusKind::Stun);
  int seen = 0;
  for (std::uint64_t seed = 0; seed < 30; ++seed) {
    const auto r = simulateCombat(std::vector<Deployed>{{17, 2, 3, 0}}, std::vector<Deployed>{{28, 2, 4, 0, lastWord}}, seed);
    int until = -1;
    for (const auto& e : r.events) {
      if (e.type == EventType::Status && e.status == StatusKind::Stun && e.target == 0) {
        until = std::max(until, e.tick + e.amount - 1);
        ++seen;
      } else if (e.source == 0 && (e.type == EventType::Attack || e.type == EventType::Cast)) {
        EXPECT_GE(e.tick, until) << "seed " << seed;
      }
    }
  }
  EXPECT_GT(seen, 10);
}

TEST(Items, SpareLifeWorksOnce) {
  const int spare = 44;
  ASSERT_EQ(itemDef(spare).proc.effect, Effect::Revive);
  const auto r = simulateCombat(std::vector<Deployed>{{0, 1, 3, 0, spare}}, std::vector<Deployed>{{28, 3, 3, 0}}, 1);
  int revived = 0, died = 0;
  for (const auto& e : r.events) revived += e.type == EventType::Revive, died += e.type == EventType::Death;
  EXPECT_EQ(revived, 1);
  EXPECT_EQ(died, 1);
}

TEST(Inventory, OneItemPerHeroAndNoneIsLost) {
  Roster roster;
  roster.add(0), roster.add(3);
  Inventory bag;
  bag.add(0), bag.add(3), bag.add(9);
  bag.wear(1, 1);
  EXPECT_EQ(bag.wornBy(1), 0);
  bag.wear(2, 1);  // replaces the first
  EXPECT_EQ(bag.wornBy(1), 3);
  EXPECT_EQ(bag.find(1)->wearer, 0);
  bag.wear(2, 2);  // changes hands
  EXPECT_EQ(bag.wornBy(1), kNoItem);
  EXPECT_EQ(bag.wornBy(2), 3);
  roster.remove(*roster.find(2));
  bag.putAwayAfter(roster);
  EXPECT_EQ(bag.wornBy(2), kNoItem);
  EXPECT_EQ(bag.all().size(), 3u);
  EXPECT_EQ(bag.perks().oil, 1);
}

TEST(Loot, EveryoneFightsCreaturesAndChoosesAnItem) {
  Match m = nextLootSettlement(5);
  ASSERT_EQ(m.round(), 1);
  EXPECT_EQ(m.battles().size(), 3u);
  EXPECT_EQ(m.settlements().size(), 3u);
  for (const auto& b : m.battles()) EXPECT_TRUE(b.pairing.loot());
  for (const auto& s : m.settlements()) EXPECT_EQ(s.opponent, -1);
  EXPECT_EQ(m.player(0).health(), kStartHealth);
  EXPECT_EQ(m.player(0).economy().streak(), 0);
  const auto offer = m.player(0).loot();
  ASSERT_EQ(std::set<int>(offer.begin(), offer.end()).size(), 3u);

  m.advance();
  EXPECT_EQ(m.act(0, {.type = ActionType::Choose, .slot = 3}), Err::NoSuchItem);
  EXPECT_EQ(m.act(0, {.type = ActionType::Choose, .slot = 1}), Err::None);
  EXPECT_EQ(m.act(0, {.type = ActionType::Choose, .slot = 1}), Err::NothingToChoose);
  ASSERT_EQ(m.player(0).items().all().size(), 1u);
  EXPECT_EQ(m.player(0).items().all()[0].def, offer[1]);
}

TEST(Loot, WhoeverDoesNotChooseGetsOneAnyway) {
  Match m = nextLootSettlement(6);
  const auto offer = m.player(0).loot();
  while (m.phase() != Phase::CombatInit) m.advance();
  EXPECT_TRUE(m.player(0).loot().empty());
  ASSERT_EQ(m.player(0).items().all().size(), 1u);
  EXPECT_EQ(m.player(0).items().all()[0].def, offer[0]);
}

TEST(Loot, EquippingFollowsTheRules) {
  for (std::uint64_t seed = 0;; ++seed) {
    ASSERT_LT(seed, 50u);
    Match m = nextLootSettlement(seed);
    m.advance();
    m.act(0, {.type = ActionType::Choose, .slot = 0});
    const OwnedItem mine = m.player(0).items().all()[0];
    int uid = 0;
    for (const auto& u : m.player(0).roster().board())
      if (u) uid = u->uid;
    ASSERT_GT(uid, 0);
    if (itemDef(mine.def).kind == ItemKind::Crew) {
      EXPECT_EQ(m.act(0, {.type = ActionType::Equip, .uid = uid, .item = mine.id}), Err::NotWearable);
      continue;
    }
    EXPECT_EQ(m.act(0, {.type = ActionType::Equip, .uid = uid, .item = 99}), Err::NoSuchItem);
    EXPECT_EQ(m.act(0, {.type = ActionType::Equip, .uid = 99, .item = mine.id}), Err::NoSuchUnit);
    EXPECT_EQ(m.act(0, {.type = ActionType::Equip, .uid = uid, .item = mine.id}), Err::None);
    EXPECT_EQ(m.player(0).crew().at(0).item, mine.def);
    m.advance();  // the board is frozen now, and with it what is worn there
    EXPECT_EQ(m.act(0, {.type = ActionType::Equip, .uid = 0, .item = mine.id}), Err::WrongPhase);
    while (m.phase() != Phase::Preparation) m.advance();
    EXPECT_EQ(m.act(0, {.type = ActionType::Sell, .uid = uid}), Err::None);
    EXPECT_EQ(m.player(0).items().find(mine.id)->wearer, 0);  // it stays
    return;
  }
}

TEST(Loot, OffersNothingTwiceAndWorseAfterALoss) {
  Rng rng(3);
  Inventory bag;
  for (int def = 0; def < 45; ++def) bag.add(def);  // nearly everything
  for (int i = 0; i < 200; ++i)
    for (int def : lootOffer(1, true, bag, rng)) EXPECT_FALSE(bag.owns(def));
  double won = 0, lost = 0;
  const Inventory empty;
  for (int i = 0; i < 2000; ++i) {
    for (int def : lootOffer(15, true, empty, rng)) won += itemDef(def).tier;
    for (int def : lootOffer(15, false, empty, rng)) lost += itemDef(def).tier;
  }
  EXPECT_GT(won, lost * 1.1);
  EXPECT_EQ(lootOffer(1, false, empty, rng).size(), 2u);
  Inventory shelf;
  shelf.add(19);
  EXPECT_EQ(itemDef(19).perks.choices, 1);
  EXPECT_EQ(lootOffer(1, true, shelf, rng).size(), 4u);
}
