#include <gtest/gtest.h>

#include <set>

#include "game/loot.hpp"
#include "game/match.hpp"

using namespace wf;

namespace {

std::vector<SeatConfig> seats(int humans, int bots) {
  std::vector<SeatConfig> out;
  for (int i = 0; i < humans; ++i) out.push_back({"human" + std::to_string(i), false});
  for (int i = 0; i < bots; ++i) out.push_back({"bot" + std::to_string(i), true});
  return out;
}

// Every copy is in the pool, a shop, or somebody's crew. Always.
void expectPoolConserved(const Match& m) {
  std::vector<int> count(heroes().size());
  const auto add = [&](int def, int n) { count[static_cast<std::size_t>(def)] += n; };
  for (const auto& p : m.players()) {
    for (int def : p.shop().offers())
      if (def >= 0) add(def, 1);
    for (const auto& u : p.roster().bench())
      if (u) add(u->def, starCopies(u->star));
    for (const auto& u : p.roster().board())
      if (u) add(u->def, starCopies(u->star));
  }
  for (const auto& u : heroes())
    ASSERT_EQ(m.pool().remaining(u.id) + count[static_cast<std::size_t>(u.id)],
              kPoolCopies[static_cast<std::size_t>(u.tier - 1)])
        << u.name;
}

void expectSane(const Match& m) {
  expectPoolConserved(m);
  for (const auto& p : m.players()) {
    ASSERT_GE(p.economy().oil(), 0);
    ASSERT_LE(p.roster().boardCount(), p.places());
    ASSERT_LE(p.economy().level(), kMaxLevel);
    std::set<int> uids;
    for (const auto& u : p.roster().board()) {
      if (u) {
        ASSERT_TRUE(uids.insert(u->uid).second);
      }
    }
    for (const auto& u : p.roster().bench()) {
      if (u) {
        ASSERT_TRUE(uids.insert(u->uid).second);
      }
    }
    // Items are on heroes this player has, one each, and crew items on nobody.
    std::set<int> wearers, ids;
    for (const auto& o : p.items().all()) {
      ASSERT_TRUE(ids.insert(o.id).second);
      if (o.wearer == 0) continue;
      ASSERT_TRUE(uids.contains(o.wearer));
      ASSERT_TRUE(wearers.insert(o.wearer).second);
      ASSERT_NE(itemDef(o.def).kind, ItemKind::Crew);
    }
    // Three equal copies must have merged.
    for (const auto& u : heroes())
      for (int star = 1; star < kMaxStar; ++star) ASSERT_LT(p.roster().copiesOwned(u.id, star), 3) << u.name;
  }
}

void expectFinalPlacesValid(const Match& m) {
  std::set<int> places;
  for (const auto& p : m.players()) places.insert(p.place);
  EXPECT_EQ(places.size(), m.players().size());
  EXPECT_EQ(*places.begin(), 1);
  EXPECT_EQ(*places.rbegin(), static_cast<int>(m.players().size()));
}

}  // namespace

TEST(Match, BotMatchesRunToCompletion) {
  for (std::uint64_t seed = 0; seed < 40; ++seed) {
    Match m(seats(0, 8), seed);
    int steps = 0;
    while (m.phase() != Phase::Finished) {
      ASSERT_NO_FATAL_FAILURE(expectSane(m));
      m.advance();
      ASSERT_LT(++steps, 800);
    }
    expectPoolConserved(m);
    expectFinalPlacesValid(m);
  }
}

TEST(Match, SameSeedPlaysTheSameMatch) {
  const auto play = [] {
    Match m(seats(0, 8), 1234);
    while (m.phase() != Phase::Finished) m.advance();
    std::vector<int> out{m.round()};
    for (const auto& p : m.players()) out.push_back(p.place);
    return out;
  };
  EXPECT_EQ(play(), play());
}

// Clients can send anything at any time; no sequence may break an invariant.
TEST(Match, RandomActionsNeverBreakInvariants) {
  Rng rng(77);
  for (std::uint64_t seed = 0; seed < 25; ++seed) {
    Match m(seats(5, 3), seed);
    for (int steps = 0; m.phase() != Phase::Finished && steps < 800; ++steps) {
      for (int i = 0; i < 120; ++i) {
        Action a{static_cast<ActionType>(rng.below(9))};
        a.slot = rng.below(9) - 2;
        a.item = rng.below(12);
        a.uid = rng.below(40);
        a.to = {rng.below(2) == 0, rng.below(30) - 2};
        a.on = rng.below(2) == 0;
        m.act(rng.below(5), a);
      }
      ASSERT_NO_FATAL_FAILURE(expectSane(m));
      m.advance();
    }
    ASSERT_EQ(m.phase(), Phase::Finished);
    expectFinalPlacesValid(m);
  }
}

TEST(Match, BoardIsFrozenDuringCombatButShopIsNot) {
  Match m(seats(2, 0), 5);
  int slot = 0;
  while (m.act(0, {.type = ActionType::Buy, .slot = slot}) != Err::None) ASSERT_LT(++slot, kShopSlots);
  m.advance();
  ASSERT_EQ(m.phase(), Phase::CombatInit);
  ASSERT_EQ(m.player(0).roster().boardCount(), 1);  // deployed automatically
  int uid = 0;
  for (const auto& u : m.player(0).roster().board())
    if (u) uid = u->uid;
  EXPECT_EQ(m.act(0, {.type = ActionType::Move, .uid = uid, .to = {false, 0}}), Err::WrongPhase);
  EXPECT_EQ(m.act(0, {.type = ActionType::Sell, .uid = uid}), Err::WrongPhase);
  EXPECT_EQ(m.act(0, {.type = ActionType::Lock, .on = true}), Err::None);
}

TEST(Match, LockedShopSurvivesTheRound) {
  Match m(seats(2, 0), 6);
  const auto before = m.player(0).shop().offers();
  m.act(0, {.type = ActionType::Lock, .on = true});
  while (m.round() == 1) m.advance();
  EXPECT_EQ(m.player(0).shop().offers(), before);
  EXPECT_FALSE(m.player(0).shop().locked);
}

TEST(Match, OddPlayerFightsAnEchoThatTakesNoDamage) {
  Match m(seats(0, 3), 8);
  while (isLootRound(m.round()) || m.phase() != Phase::Settlement) m.advance();
  ASSERT_EQ(m.battles().size(), 2u);
  EXPECT_FALSE(m.battles()[0].pairing.echo);
  EXPECT_TRUE(m.battles()[1].pairing.echo);
  EXPECT_EQ(m.settlements().size(), 3u);  // one per player, none for the echo
}

TEST(Match, PhasesFollowTheRoundLoop) {
  Match m(seats(0, 8), 3);
  while (m.phase() != Phase::Finished) {
    const int round = m.round();
    for (Phase expected : {Phase::Preparation, Phase::CombatInit, Phase::Combat, Phase::Settlement}) {
      ASSERT_EQ(m.phase(), expected);
      ASSERT_EQ(m.round(), round);
      m.advance();
    }
  }
}

TEST(Match, CombatResultsMayComeFromElsewhere) {
  // Running the battles outside the match, in any order, changes nothing.
  Match inside(seats(0, 8), 11), outside(seats(0, 8), 11);
  while (inside.phase() != Phase::Finished) {
    if (outside.phase() == Phase::CombatInit) {
      std::vector<CombatResult> results(outside.combatSetups().size());
      for (std::size_t i = results.size(); i-- > 0;) results[i] = outside.combatSetups()[i].run();
      outside.completeCombat(std::move(results));
    } else {
      outside.advance();
    }
    inside.advance();
  }
  ASSERT_EQ(outside.phase(), Phase::Finished);
  for (int s = 0; s < kSeats; ++s) EXPECT_EQ(inside.player(s).place, outside.player(s).place);
  EXPECT_THROW(outside.completeCombat({}), std::logic_error);
}

TEST(Match, SettlementPaysWhatItSays) {
  Match m(seats(2, 6), 4);
  while (isLootRound(m.round()) || m.phase() != Phase::Combat) m.advance();
  const int before = m.player(0).economy().oil();
  m.advance();
  for (const auto& s : m.settlements())
    if (s.seat == 0) {
      EXPECT_EQ(m.player(0).economy().oil(), before + s.income.total());
      EXPECT_EQ(m.player(0).health(), kStartHealth - s.damage);
      EXPECT_EQ(s.damage == 0, s.outcome > 0);
    }
}

TEST(Match, ResultsAddUp) {
  for (std::uint64_t seed = 0; seed < 20; ++seed) {
    Match m(seats(0, 8), seed);
    while (m.phase() != Phase::Finished) m.advance();
    for (int s = 0; s < kSeats; ++s) {
      const PlayerResult& r = m.result(s);
      EXPECT_EQ(r.won + r.lost + r.drawn, r.lastRound);  // one battle a round until the end
      for (int other = 0; other < kSeats; ++other)  // whoever placed better lasted at least as long
        if (m.player(other).place < m.player(s).place) {
          EXPECT_GE(m.result(other).lastRound, r.lastRound);
        }
      EXPECT_FALSE(r.crew.empty());
      EXPECT_LE(static_cast<int>(r.crew.size()), r.level + 1);  // with a City Charter
    }
  }
}

TEST(ResultManager, PlacesTheFallenFromTheBottom) {
  // Seat 4 fell furthest; 2 and 6 ended level, but 6 went in with more health.
  const auto places = ResultManager::placeFallen({{2, -3, 5}, {4, -9, 20}, {6, -3, 8}}, 7);
  EXPECT_EQ(places, (std::vector<std::pair<int, int>>{{4, 7}, {2, 6}, {6, 5}}));
}

TEST(Match, RejectsBadSeatCounts) {
  EXPECT_THROW(Match(seats(1, 0), 1), std::invalid_argument);
  EXPECT_THROW(Match(seats(9, 0), 1), std::invalid_argument);
}
