#pragma once
#include <utility>
#include <vector>

#include "combat/combat_instance.hpp"

namespace wf {

struct Fallen {
  int seat;
  int health;        // after the round, zero or less
  int healthBefore;  // going into it
};

// How the match went for one player, for the final screen.
struct PlayerResult {
  int won = 0;
  int lost = 0;
  int drawn = 0;
  int lastRound = 0;
  int level = 0;
  std::vector<Deployed> crew;  // their last stand
};

// Placement and match results. Decides who placed where and keeps the record.
class ResultManager {
 public:
  explicit ResultManager(std::size_t seats) : results_(seats) {}

  // Places for everyone who fell in the same round, handed out from the bottom:
  // the lowest final health does worst, then the lowest health going in.
  static std::vector<std::pair<int, int>> placeFallen(std::vector<Fallen> fallen, int aliveBefore);  // (seat, place)

  void recordOutcome(int seat, int outcome);  // 1 win, 0 draw, -1 loss
  void recordExit(int seat, int round, int level, std::vector<Deployed> crew);
  const PlayerResult& of(int seat) const { return results_[static_cast<std::size_t>(seat)]; }

 private:
  std::vector<PlayerResult> results_;
};

}  // namespace wf
