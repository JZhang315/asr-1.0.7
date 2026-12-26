#include "game/result_manager.hpp"

#include <algorithm>

namespace wf {

std::vector<std::pair<int, int>> ResultManager::placeFallen(std::vector<Fallen> fallen, int aliveBefore) {
  std::sort(fallen.begin(), fallen.end(), [](const Fallen& a, const Fallen& b) {
    if (a.health != b.health) return a.health < b.health;
    return a.healthBefore != b.healthBefore ? a.healthBefore < b.healthBefore : a.seat > b.seat;
  });
  std::vector<std::pair<int, int>> places;
  for (const Fallen& f : fallen) places.push_back({f.seat, aliveBefore--});
  return places;
}

void ResultManager::recordOutcome(int seat, int outcome) {
  PlayerResult& r = results_[static_cast<std::size_t>(seat)];
  ++(outcome > 0 ? r.won : outcome < 0 ? r.lost : r.drawn);
}

void ResultManager::recordExit(int seat, int round, int level, std::vector<Deployed> crew) {
  PlayerResult& r = results_[static_cast<std::size_t>(seat)];
  r.lastRound = round;
  r.level = level;
  r.crew = std::move(crew);
}

}  // namespace wf
