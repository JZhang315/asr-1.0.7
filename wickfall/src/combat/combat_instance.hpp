#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "combat/battle_state.hpp"

namespace wf {

inline constexpr int kMoveTicks = 8;  // a step from cell to cell; clients animate it over this time

// A unit as placed on its owner's half. Row 0 is the front line.
struct Deployed {
  int def;
  int star;
  int col;
  int row;
  int item = kNoItem;
};

using TraitLevels = std::array<int, kTraits>;  // 0 inactive, up to 3
TraitLevels traitLevels(std::span<const Deployed> crew);

struct FighterInfo {
  int side;  // 0 or 1
  int def;
  int star;
  int cell;  // starting grid cell
  int maxHp;
  int ward;  // ward it enters battle with
  int item;
  bool creature;  // sleeps, and is not on the grid, until it is summoned
};

struct CombatResult {
  int winner = -1;  // side, or -1 for a draw
  int ticks = 0;
  std::vector<FighterInfo> fighters;
  std::vector<int> survivors;  // fighter indices on the winning side
  std::vector<CombatEvent> events;
};

// One independent battle between two crews. Owns all of its state and depends
// only on its inputs, so any number can run at once on any threads.
//
// Nobody steers a battle once it has begun, so there is no need to step through
// it: it jumps from one tick where something can happen to the next.
class CombatInstance {
 public:
  // `extra` is what a side's crew items give to everyone in it.
  CombatInstance(std::span<const Deployed> side0, std::span<const Deployed> side1, std::uint64_t seed,
                 const Stats& extra0 = {}, const Stats& extra1 = {});
  CombatResult run();  // call once

 private:
  void muster(std::span<const Deployed> crew, int side, const Stats& extra);
  void add(const Fighter& f);
  void intimidate(int side);  // traits that weaken everyone on the other side
  void open();
  void act(int fighter);
  int nextTick(bool somethingHappened) const;

  BattleState state_;
  int coin_;  // which side starts
  std::array<TraitLevels, 2> traits_{};
  std::vector<FighterInfo> roster_;
};

CombatResult simulateCombat(std::span<const Deployed> side0, std::span<const Deployed> side1,
                            std::uint64_t seed, const Stats& extra0 = {}, const Stats& extra1 = {});

}  // namespace wf
