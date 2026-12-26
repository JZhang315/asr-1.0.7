#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "combat/combat_instance.hpp"
#include "game/player.hpp"
#include "game/pool.hpp"
#include "game/result_manager.hpp"
#include "game/rng.hpp"
#include "game/round_manager.hpp"

namespace wf {

inline constexpr int kSeats = 8;

// Preparation -> CombatInit -> Combat -> Settlement -> Preparation ... Finished
enum class Phase { Preparation, CombatInit, Combat, Settlement, Finished };

struct SeatConfig {
  std::string name;
  bool bot = false;
};

enum class ActionType { Buy, Sell, Reroll, BuyXp, Move, Lock, Ready, Choose, Equip };

struct Action {
  ActionType type;
  int slot = 0;     // Buy, Choose
  int uid = 0;      // Sell, Move, Equip (0 to take it off)
  Position to{};    // Move
  bool on = false;  // Lock, Ready
  int item = 0;     // Equip
  int meant = -1;   // Buy, Choose: what the player believes to get, if they say
};

// Everything a combat instance needs, copied out of the match so the battle can
// be simulated on another thread.
struct CombatSetup {
  Pairing pairing;
  std::vector<Deployed> crew0;
  std::vector<Deployed> crew1;
  std::uint64_t seed;
  Stats extra0{};  // from crew items
  Stats extra1{};

  CombatResult run() const { return simulateCombat(crew0, crew1, seed, extra0, extra1); }
};

struct Battle {
  Pairing pairing;
  CombatResult result;
};

// The authoritative state of one match, as a state machine. Has no clock and no
// threads: the caller decides when a phase is over and where combat runs.
class Match {
 public:
  Match(std::vector<SeatConfig> seats, std::uint64_t seed);

  Err act(int seat, const Action& action);

  // Move to the next phase. Leaving CombatInit needs the battles: either hand
  // them over with completeCombat(), or advance() runs them on the spot.
  void advance();
  const std::vector<CombatSetup>& combatSetups() const { return setups_; }  // CombatInit
  void completeCombat(std::vector<CombatResult> results);                   // same order

  Phase phase() const { return phase_; }
  int round() const { return round_; }
  const std::vector<Player>& players() const { return players_; }
  const Player& player(int seat) const { return players_[static_cast<std::size_t>(seat)]; }
  const std::vector<Battle>& battles() const { return battles_; }              // Combat, Settlement
  const std::vector<Settlement>& settlements() const { return settlements_; }  // Settlement
  const PlayerResult& result(int seat) const { return results_.of(seat); }
  const Pool& pool() const { return pool_; }

  bool humansReady() const;  // every surviving human has readied up
  bool humansAlive() const;
  int longestBattleTicks() const;
  // For someone watching `seat`: that seat while it is in the match, then whoever
  // has the most health, other than the watcher (a seat, or -1).
  int nextToWatch(int seat, int watcher) const;

 private:
  Player& at(int seat) { return players_[static_cast<std::size_t>(seat)]; }
  std::vector<int> aliveSeats() const;
  void beginPreparation();
  void beginCombatInit();
  void settleRound();

  Rng rng_;
  Pool pool_;
  std::vector<Player> players_;
  std::vector<int> lastOpponent_;
  std::vector<CombatSetup> setups_;
  std::vector<Battle> battles_;
  std::vector<Settlement> settlements_;
  ResultManager results_;
  Phase phase_ = Phase::Preparation;
  int round_ = 0;
};

}  // namespace wf
