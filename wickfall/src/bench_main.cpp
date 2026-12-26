// Where does a match's CPU time go? Measures each part on battles taken from real
// bot matches, single-threaded. Run it on an otherwise idle machine.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "game/match.hpp"
#include "matchserver/game_json.hpp"

using namespace wf;

namespace {

std::vector<SeatConfig> bots() {
  std::vector<SeatConfig> seats;
  for (int s = 0; s < kSeats; ++s) seats.push_back({"Bot " + std::to_string(s), true});
  return seats;
}

// Median of several passes, in microseconds per item.
template <class F>
double measure(std::size_t items, F&& pass) {
  std::vector<double> times;
  for (int i = 0; i < 7; ++i) {
    const auto start = std::chrono::steady_clock::now();
    pass();
    times.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
  }
  std::sort(times.begin(), times.end());
  return times[times.size() / 2] / static_cast<double>(items);
}

}  // namespace

int main() {
  constexpr int kMatches = 40;
  std::vector<CombatSetup> setups;
  std::vector<Match> fighting;  // matches paused mid-combat
  long rounds = 0;
  for (std::uint64_t seed = 0; seed < kMatches; ++seed) {
    Match m(bots(), seed);
    while (m.phase() != Phase::Finished) {
      if (m.phase() == Phase::CombatInit) setups.insert(setups.end(), m.combatSetups().begin(), m.combatSetups().end());
      if (m.phase() == Phase::Combat && m.round() % 4 == 0) fighting.push_back(m);
      m.advance();
    }
    rounds += m.round();
  }
  std::size_t events = 0, battleBytes = 0, snapshotBytes = 0, sink = 0;
  for (const auto& s : setups) events += s.run().events.size();

  const double combat = measure(setups.size(), [&] { for (const auto& s : setups) sink += s.run().events.size(); });
  const std::size_t views = fighting.size() * kSeats;
  std::size_t shown = 0;
  const double battle = measure(1, [&] {
    battleBytes = shown = 0;
    for (const auto& m : fighting)
      for (int seat = 0; seat < kSeats; ++seat)
        if (inBattle(m, seat)) {
          battleBytes += combatStartJson(m, seat, {}).size();
          ++shown;
        }
  }) / static_cast<double>(shown);
  const double snapshot = measure(views, [&] {
    snapshotBytes = 0;
    for (const auto& m : fighting)
      for (int seat = 0; seat < kSeats; ++seat) snapshotBytes += (playerStateJson(m, seat) + shopStateJson(m, seat)).size();
  });
  const double whole = measure(kMatches, [&] {
    for (std::uint64_t seed = 0; seed < kMatches; ++seed) {
      Match m(bots(), seed);
      while (m.phase() != Phase::Finished) m.advance();
      sink += static_cast<std::size_t>(m.round());
    }
  });

  std::printf("%zu battles, %.0f events each, %.1f rounds a match\n", setups.size(),
              double(events) / double(setups.size()), double(rounds) / kMatches);
  std::printf("simulate a battle      %8.1f us\n", combat);
  std::printf("send a battle          %8.1f us  %8.1f KB\n", battle, double(battleBytes) / double(shown) / 1024);
  std::printf("send a state change     %8.1f us  %8.1f KB\n", snapshot, double(snapshotBytes) / double(views) / 1024);
  std::printf("a whole bot match      %8.1f us\n", whole);
  return sink == 0;
}
