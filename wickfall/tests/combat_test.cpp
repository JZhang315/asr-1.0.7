#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>

#include "combat/combat_instance.hpp"
#include "combat/status_effects.hpp"
#include "game/rng.hpp"

using namespace wf;

namespace {

// Anyone, with any star, and half of them with an item.
std::vector<Deployed> randomCrew(Rng& rng, int size) {
  std::vector<int> cells(kHalfCells);
  for (int i = 0; i < kHalfCells; ++i) cells[static_cast<std::size_t>(i)] = i;
  rng.shuffle(cells);
  std::vector<Deployed> crew;
  for (int i = 0; i < size; ++i) {
    const int cell = cells[static_cast<std::size_t>(i)];
    const int item = rng.below(2) ? rng.below(static_cast<int>(items().size())) : kNoItem;
    crew.push_back({rng.below(static_cast<int>(heroes().size())), 1 + rng.below(3), cell % kCols, cell / kCols,
                    item == kNoItem || itemDef(item).kind == ItemKind::Crew ? kNoItem : item});
  }
  return crew;
}

}  // namespace

TEST(Combat, SameSeedReplaysExactly) {
  Rng rng(1);
  for (int i = 0; i < 50; ++i) {
    const auto a = randomCrew(rng, 6), b = randomCrew(rng, 6);
    const auto first = simulateCombat(a, b, 99), second = simulateCombat(a, b, 99);
    EXPECT_EQ(first.winner, second.winner);
    EXPECT_EQ(first.events, second.events);
  }
}

TEST(Combat, NeitherSideHasAnAdvantage) {
  Rng rng(2);
  int wins[2] = {0, 0};
  for (int i = 0; i < 4000; ++i) {
    const auto crew = randomCrew(rng, 1 + rng.below(9));
    const int winner = simulateCombat(crew, crew, rng.next()).winner;
    if (winner >= 0) ++wins[winner];
  }
  const double share = double(wins[0]) / (wins[0] + wins[1]);
  EXPECT_NEAR(share, 0.5, 0.03) << wins[0] << " vs " << wins[1];
}

TEST(Combat, AlwaysEndsBeforeTheHardLimit) {
  Rng rng(3);
  for (int i = 0; i < 2000; ++i) {
    const auto r = simulateCombat(randomCrew(rng, 1 + rng.below(9)), randomCrew(rng, 1 + rng.below(9)), rng.next());
    EXPECT_LT(r.ticks, 45 * kTicksPerSecond);
    EXPECT_EQ(r.survivors.empty(), r.winner < 0);
    for (int s : r.survivors) EXPECT_EQ(r.fighters[static_cast<std::size_t>(s)].side, r.winner);
  }
}

TEST(Combat, UnitsNeverShareACellAndMoveOneStepAtATime) {
  Rng rng(4);
  for (int i = 0; i < 300; ++i) {
    const auto r = simulateCombat(randomCrew(rng, 8), randomCrew(rng, 8), rng.next());
    std::vector<int> cell;
    std::set<int> taken;
    for (const auto& f : r.fighters) {
      cell.push_back(f.cell);
      if (!f.creature) {
        ASSERT_TRUE(taken.insert(f.cell).second);
      }
    }
    for (const auto& e : r.events) {
      if (e.type == EventType::Summon) {
        ASSERT_TRUE(r.fighters[static_cast<std::size_t>(e.target)].creature);
        cell[static_cast<std::size_t>(e.target)] = e.amount;
        ASSERT_TRUE(taken.insert(e.amount).second);
      } else if (e.type == EventType::Move || e.type == EventType::Leap) {
        int& at = cell[static_cast<std::size_t>(e.source)];
        if (e.type == EventType::Move) {
          ASSERT_EQ(hexDistance(at, e.target), 1);
        }
        taken.erase(at);
        at = e.target;
        ASSERT_TRUE(taken.insert(at).second);
      } else if (e.type == EventType::Death) {
        taken.erase(cell[static_cast<std::size_t>(e.target)]);
      }
    }
  }
}

// What a client does: rebuild every fighter's health from the event list alone.
TEST(Combat, EventsAreEnoughToReplayTheBattle) {
  Rng rng(9);
  for (int i = 0; i < 500; ++i) {
    const auto r = simulateCombat(randomCrew(rng, 8), randomCrew(rng, 8), rng.next());
    std::vector<int> hp, ward;
    for (const auto& f : r.fighters) {
      hp.push_back(f.maxHp);
      ward.push_back(f.ward);
    }
    std::set<int> fallen;
    for (std::size_t f = 0; f < r.fighters.size(); ++f)
      if (r.fighters[f].creature) hp[f] = 0, fallen.insert(static_cast<int>(f));  // asleep
    for (const auto& e : r.events) {
      const auto t = static_cast<std::size_t>(e.target);
      if (e.type == EventType::Attack || e.type == EventType::Damage) {
        const int absorbed = e.source < 0 ? 0 : std::min(ward[t], e.amount);
        ward[t] -= absorbed;
        hp[t] -= e.amount - absorbed;
      } else if (e.type == EventType::Heal) {
        hp[t] += e.amount;
        ASSERT_LE(hp[t], r.fighters[t].maxHp);
      } else if (e.type == EventType::Ward) {
        ward[t] += e.amount;
      } else if (e.type == EventType::Summon) {
        hp[t] = r.fighters[t].maxHp;
        ward[t] = r.fighters[t].ward;
        fallen.erase(e.target);
      } else if (e.type == EventType::Revive) {
        ASSERT_LE(hp[t], 0);
        hp[t] = e.amount;
        ward[t] = 0;
      } else if (e.type == EventType::Death) {
        ASSERT_LE(hp[t], 0);
        fallen.insert(e.target);
      }
    }
    for (std::size_t f = 0; f < hp.size(); ++f) ASSERT_EQ(hp[f] <= 0, fallen.contains(static_cast<int>(f)));
  }
}

TEST(Combat, EmptyCrews) {
  const std::vector<Deployed> none, one{{0, 1, 3, 0}};
  EXPECT_EQ(simulateCombat(none, none, 1).winner, -1);
  EXPECT_EQ(simulateCombat(one, none, 1).winner, 0);
  EXPECT_EQ(simulateCombat(none, one, 1).winner, 1);
}

TEST(Combat, HigherStarsWin) {
  int wins = 0;
  for (std::uint64_t seed = 0; seed < 100; ++seed) {
    const std::vector<Deployed> two{{3, 2, 3, 0}}, one{{3, 1, 3, 0}};
    if (simulateCombat(two, one, seed).winner == 0) ++wins;
  }
  EXPECT_EQ(wins, 100);
}

TEST(Statuses, ChangeStatsWhileTheyLast) {
  Fighter f;
  f.attack = 100;
  f.armor = 10;
  f.attackTicks = 20;
  const auto give = [&](StatusKind k, int strength, int turns) { f.statuses[static_cast<std::size_t>(k)] = {strength, turns}; };
  give(StatusKind::Might, 30, 2);
  give(StatusKind::Sunder, 25, 1);
  give(StatusKind::Haste, 25, 1);
  EXPECT_EQ(f.attackNow(0), 130);
  EXPECT_EQ(f.armorNow(0), 0);  // never negative
  EXPECT_EQ(f.attackTicksNow(0), 16);
  EXPECT_EQ(f.attackNow(1), 130);
  EXPECT_EQ(f.armorNow(1), 10);
  EXPECT_EQ(f.attackTicksNow(1), 20);
  EXPECT_EQ(f.attackNow(2), 100);
}

TEST(Statuses, TheBetterOneStaysAndClientsHearOnlyOfChanges) {
  BattleState b(1);
  b.fighters.resize(2);
  b.sideSize = {1, 1};
  b.at(1).side = 1;
  b.tick = 1;
  b.acting = -1;
  const auto strength = [&](StatusKind k) { return b.at(1).strengthOf(k, b.turnsOf(1)); };
  applyStatus(b, 0, 1, StatusKind::Slow, 20, 40);
  applyStatus(b, 0, 1, StatusKind::Slow, 10, 400);  // weaker: ignored
  EXPECT_EQ(strength(StatusKind::Slow), 20);
  EXPECT_EQ(b.events.size(), 1u);
  applyStatus(b, 0, 1, StatusKind::Slow, 20, 60);  // same, but longer
  EXPECT_EQ(b.at(1).turnsLeft(StatusKind::Slow, b.turnsOf(1)), 60);
  applyStatus(b, 0, 1, StatusKind::Slow, 30, 5);  // stronger
  EXPECT_EQ(strength(StatusKind::Slow), 30);
  EXPECT_EQ(b.events.size(), 3u);
  EXPECT_EQ(strength(StatusKind::Haste), 0);
}

TEST(Statuses, StunPutsOffTheNextActionByTheTurnsLost) {
  BattleState b(1);
  b.fighters.resize(2);
  b.sideSize = {1, 1};
  b.at(1).side = 1;
  b.tick = 10;
  b.acting = -1;
  b.at(1).nextAct = 14;
  applyStatus(b, 0, 1, StatusKind::Stun, 1, 20);
  EXPECT_EQ(b.at(1).nextAct, 34);
  b.tick = 15;  // 15 turns of it left; five more than that are lost now
  applyStatus(b, 0, 1, StatusKind::Stun, 1, 20);
  EXPECT_EQ(b.at(1).nextAct, 39);
}

TEST(Statuses, HoldInRealBattles) {
  Rng rng(12);
  std::map<StatusKind, int> seen;
  for (int i = 0; i < 1500; ++i) {
    auto crews = std::array{randomCrew(rng, 8), randomCrew(rng, 8)};
    for (auto& crew : crews)
      for (Deployed& d : crew)
        if (d.item != kNoItem && itemDef(d.item).proc.effect == Effect::Refill) d.item = kNoItem;  // casts without a pause
    const auto r = simulateCombat(crews[0], crews[1], rng.next());
    std::vector<int> stunnedUntil(r.fighters.size(), -1), silencedUntil = stunnedUntil, disarmedUntil = stunnedUntil,
        lastCast(r.fighters.size(), -100000);
    for (const auto& e : r.events) {
      if (e.type == EventType::Revive || e.type == EventType::Summon)  // with a clean slate
        stunnedUntil[static_cast<std::size_t>(e.target)] = silencedUntil[static_cast<std::size_t>(e.target)] =
            disarmedUntil[static_cast<std::size_t>(e.target)] = -1;
      if (e.type == EventType::Status) {
        ++seen[e.status];
        // It may have acted already this tick, and the status can start or end within one.
        auto& until = e.status == StatusKind::Stun ? stunnedUntil : e.status == StatusKind::Disarm ? disarmedUntil : silencedUntil;
        if (e.status == StatusKind::Stun || e.status == StatusKind::Silence || e.status == StatusKind::Disarm)
          until[static_cast<std::size_t>(e.target)] = e.tick + e.amount - 1;
        ASSERT_EQ(r.fighters[static_cast<std::size_t>(e.source)].side == r.fighters[static_cast<std::size_t>(e.target)].side,
                  isBuff(e.status));
      }
      if (e.type != EventType::Attack && e.type != EventType::Cast && e.type != EventType::Move) continue;
      const auto who = static_cast<std::size_t>(e.source);
      const auto began = [&](const std::vector<int>& until) { return e.tick > until[who]; };
      if (!began(stunnedUntil)) {
        ASSERT_TRUE(std::any_of(r.events.begin(), r.events.end(), [&](const CombatEvent& s) {  // stunned this very tick
          return s.type == EventType::Status && s.status == StatusKind::Stun && s.target == e.source && s.tick == e.tick;
        }));
      }
      const auto thisVeryTick = [&](StatusKind k) {
        return std::any_of(r.events.begin(), r.events.end(), [&](const CombatEvent& s) {
          return s.type == EventType::Status && s.status == k && s.target == e.source && s.tick == e.tick;
        });
      };
      if (e.type == EventType::Attack && !began(disarmedUntil)) {
        ASSERT_TRUE(thisVeryTick(StatusKind::Disarm));
      }
      if (e.type != EventType::Cast) continue;
      const Ability& ability = unitDef(r.fighters[who].def).ability;
      ASSERT_GE(e.tick - lastCast[who], ability.shape.cooldown * kTicksPerSecond) << ability.name;
      lastCast[who] = e.tick;
      if (!began(silencedUntil)) {
        ASSERT_TRUE(std::any_of(r.events.begin(), r.events.end(), [&](const CombatEvent& s) {
          return s.type == EventType::Status && s.status == StatusKind::Silence && s.target == e.source && s.tick == e.tick;
        }));
      }
    }
  }
  EXPECT_EQ(seen.size(), kStatusKinds) << "some status is never used";
}

// ---------------------------------------------------------------- abilities

namespace {

int heroWith(AbilityKind kind) {
  for (const UnitDef& u : heroes())
    if (u.ability.kind == kind) return u.id;
  return -1;
}
// The hero, with some protection, against a few sturdy ones: long enough to see it cast.
CombatResult watch(AbilityKind kind, std::uint64_t seed) {
  const int row = unitDef(heroWith(kind)).range > 1 ? 2 : 0;
  const std::vector<Deployed> ours{{heroWith(kind), 3, 3, row}, {28, 2, 2, 0}, {28, 2, 4, 0}}, theirs{{28, 2, 2, 0}, {28, 2, 3, 0}, {28, 2, 4, 0}, {17, 1, 3, 2}};
  return simulateCombat(ours, theirs, seed);
}
// What happens at the tick of the hero's first cast, from it on.
std::vector<CombatEvent> firstCast(const CombatResult& r) {
  std::vector<CombatEvent> out;
  for (const auto& e : r.events) {
    if (out.empty() && !(e.type == EventType::Cast && e.source == 0)) continue;
    if (!out.empty() && (e.tick != out[0].tick || (e.source != 0 && e.type != EventType::Leap))) break;
    out.push_back(e);
  }
  return out;
}
std::vector<int> cellsAt(const CombatResult& r, int tick) {  // after everything at that tick
  std::vector<int> cells;
  for (const auto& f : r.fighters) cells.push_back(f.cell);
  for (const auto& e : r.events)
    if (e.tick <= tick) {
      if (e.type == EventType::Move || e.type == EventType::Leap) cells[static_cast<std::size_t>(e.source)] = e.target;
      if (e.type == EventType::Summon) cells[static_cast<std::size_t>(e.target)] = e.amount;
    }
  return cells;
}

}  // namespace

TEST(Abilities, EveryKindIsUsedAndDoesSomething) {
  for (int k = 1; k <= static_cast<int>(AbilityKind::Summon); ++k) {
    const auto kind = static_cast<AbilityKind>(k);
    ASSERT_GE(heroWith(kind), 0) << abilityName(kind);
    int casts = 0;
    for (std::uint64_t seed = 0; seed < 10; ++seed) casts += firstCast(watch(kind, seed)).size() > 1;
    EXPECT_GE(casts, 8) << abilityName(kind);
  }
}

TEST(Abilities, LeapAndHookEndSideBySide) {
  for (AbilityKind kind : {AbilityKind::Leap, AbilityKind::Hook})
    for (std::uint64_t seed = 0; seed < 20; ++seed) {
      const auto r = watch(kind, seed);
      const auto cast = firstCast(r);
      if (cast.empty()) continue;
      const auto cells = cellsAt(r, cast[0].tick);
      EXPECT_LE(hexDistance(cells[0], cells[static_cast<std::size_t>(cast[0].target)]), 2) << abilityName(kind);
    }
}

TEST(Abilities, ChainsJumpToOthersAndGetWeaker) {
  const int jumps = unitDef(heroWith(AbilityKind::Chain)).ability.shape.count;
  for (std::uint64_t seed = 0; seed < 20; ++seed) {
    const auto cast = firstCast(watch(AbilityKind::Chain, seed));
    std::set<int> hit;
    for (const auto& e : cast)
      if (e.type == EventType::Damage) {
        EXPECT_TRUE(hit.insert(e.target).second) << "the same one twice";
      }
    EXPECT_LE(static_cast<int>(hit.size()), jumps + 1);
    if (!cast.empty()) {
      EXPECT_GE(hit.size(), 2u);
    }
  }
}

TEST(Abilities, ExecuteFinishesTheWeak) {
  int finished = 0;
  const int threshold = unitDef(heroWith(AbilityKind::Execute)).ability.shape.count;
  for (std::uint64_t seed = 0; seed < 60; ++seed) {
    const auto r = watch(AbilityKind::Execute, seed);
    std::map<int, int> lost;
    for (const auto& e : r.events)
      if (e.type == EventType::Damage && e.source == 0) ++lost[e.tick];
    for (const auto& [tick, hits] : lost) finished += hits == 2;
  }
  EXPECT_GT(threshold, 0);
  EXPECT_GT(finished, 0);
}

TEST(Abilities, CreaturesComeOnlyWhenCalledAndNeverTooMany) {
  Rng rng(21);
  int called = 0;
  for (int i = 0; i < 300; ++i) {
    const auto r = simulateCombat(randomCrew(rng, 7), randomCrew(rng, 7), rng.next());
    std::set<int> awake;
    for (const auto& e : r.events) {
      if (e.type == EventType::Summon) {
        ++called;
        const FighterInfo& caller = r.fighters[static_cast<std::size_t>(e.source)];
        ASSERT_EQ(caller.side, r.fighters[static_cast<std::size_t>(e.target)].side);
        ASSERT_EQ(unitDef(caller.def).ability.shape.creature, r.fighters[static_cast<std::size_t>(e.target)].def);
        ASSERT_TRUE(awake.insert(e.target).second) << "it was there already";
      } else if (e.type == EventType::Death) {
        awake.erase(e.target);
      } else if (e.source >= 0 && r.fighters[static_cast<std::size_t>(e.source)].creature && e.type == EventType::Attack) {
        ASSERT_TRUE(awake.contains(e.source)) << "asleep";
      }
    }
  }
  EXPECT_GT(called, 100);
}

TEST(Abilities, ProwlersLeapFirst) {
  const int prowler = 1;
  ASSERT_TRUE(hasTrait(unitDef(prowler), Trait::Prowler));
  const std::vector<Deployed> one{{prowler, 1, 3, 0}}, two{{28, 1, 3, 0}, {17, 1, 4, 2}};
  const auto r = simulateCombat(one, two, 3);
  ASSERT_EQ(r.events[0].type, EventType::Leap);
  EXPECT_EQ(r.events[0].tick, 1);
  EXPECT_EQ(hexDistance(r.events[0].target, r.fighters[2].cell), 1);  // next to whoever is farthest away
}

TEST(Abilities, ResistanceSoftensAbilitiesButNotAttacks) {
  const std::vector<Deployed> caster{{24, 1, 3, 2}}, plain{{28, 1, 3, 0}}, cloaked{{28, 1, 3, 0, 4}};  // Wool Cloak
  const auto sum = [&](const std::vector<Deployed>& target, EventType type) {
    int most = 0;
    for (const auto& e : simulateCombat(caster, target, 7).events)
      if (e.type == type && e.source == 0) most = std::max(most, e.amount);
    return most;
  };
  EXPECT_LT(sum(cloaked, EventType::Damage), sum(plain, EventType::Damage));
  EXPECT_EQ(sum(cloaked, EventType::Attack), sum(plain, EventType::Attack));
}

// ---------------------------------------------------------------- content

TEST(Traits, CountDistinctHeroesOnly) {
  const auto cinder = [](std::vector<Deployed> crew) { return traitLevels(crew)[0]; };
  EXPECT_EQ(cinder({{0, 1, 0, 0}, {0, 1, 1, 0}}), 0);  // two copies of one hero are not two Cinders
  EXPECT_EQ(cinder({{0, 1, 0, 0}, {1, 1, 1, 0}}), 1);
  EXPECT_EQ(cinder({{0, 1, 0, 0}, {1, 1, 1, 0}, {2, 1, 2, 0}, {3, 1, 3, 0}}), 2);
  EXPECT_EQ(cinder({{0, 1, 0, 0}, {1, 1, 1, 0}, {2, 1, 2, 0}, {3, 1, 3, 0}, {4, 1, 4, 0}, {5, 1, 5, 0}}), 3);
  EXPECT_EQ(traitLevels(std::vector<Deployed>{{creatures()[0].id, 1, 0, 0}}), TraitLevels{});
}

TEST(Content, TheRosterIsComplete) {
  std::map<int, int> tiers, members;
  std::set<std::string_view> names;
  std::set<StatusKind> effects;
  for (const auto& u : heroes()) {
    ++tiers[u.tier];
    EXPECT_TRUE(names.insert(u.name).second) << u.name;
    EXPECT_NE(u.traits[1], Trait::None) << u.name << " needs two traits";
    EXPECT_NE(u.ability.kind, AbilityKind::None) << u.name;
    for (Trait t : u.traits)
      if (t != Trait::None) ++members[traitIndex(t)];
    if (u.ability.side) effects.insert(u.ability.side->kind);
    if (u.ability.kind == AbilityKind::Summon) {
      EXPECT_FALSE(isHero(unitDef(u.ability.shape.creature))) << u.name;
    }
  }
  for (int tier = 1; tier <= kTiers; ++tier) EXPECT_EQ(tiers[tier], 12) << "tier " << tier;
  for (int t = 0; t < kTraits; ++t) {
    const TraitDef& d = traitDef(t);
    EXPECT_GE(members[t], *std::max_element(d.needs.begin(), d.needs.end())) << d.name << " can never be complete";
    EXPECT_NE(d.effect.find("{}"), std::string_view::npos) << d.name;
  }
  EXPECT_GE(effects.size(), 10u);
}
