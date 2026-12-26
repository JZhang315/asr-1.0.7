// Headless balance tool.
//   wickfall_sim [matches] [seed]        plays matches between bots
//   wickfall_sim heroes [battles] [seed] how often each hero wins in fair random battles
//   wickfall_sim items [battles] [seed]  likewise each item, against others of its tier
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include "game/loot.hpp"
#include "game/match.hpp"

using namespace wf;

namespace {

struct Tally {
  long fought = 0;
  double won = 0;  // a draw counts half
  void add(int outcome) { ++fought, won += outcome > 0 ? 1 : outcome == 0 ? 0.5 : 0; }
  double percent() const { return fought == 0 ? 0 : 100.0 * won / static_cast<double>(fought); }
};

int randomHero(int tier, Rng& rng) {
  int id;
  do id = rng.below(static_cast<int>(heroes().size())); while (unitDef(id).tier != tier);
  return id;
}

// Short range in front, the rest behind, from the middle outwards.
void place(std::vector<Deployed>& crew) {
  static constexpr std::array<int, kCols> kCentreOut{3, 4, 2, 5, 1, 6, 0, 7};
  std::size_t front = 0, back = 0;
  for (Deployed& d : crew) {
    const bool melee = unitDef(d.def).range == 1;
    d.col = kCentreOut[melee ? front++ % kCols : back++ % kCols];
    d.row = melee ? 0 : kHalfRows - 1;
    if ((melee ? front : back) > kCols) d.row = 1;
  }
}

// Two crews that cost the same: as many heroes, with the same tiers and stars.
std::array<std::vector<Deployed>, 2> fairCrews(Rng& rng) {
  std::array<std::vector<Deployed>, 2> crews;
  const int strongest = 1 + rng.below(kTiers);
  for (int n = 4 + rng.below(5); n > 0; --n) {
    const int tier = std::max(1, strongest - rng.below(3)), star = rng.percent(35) ? 2 : 1;
    for (auto& crew : crews) crew.push_back({randomHero(tier, rng), star, 0, 0});
  }
  for (auto& crew : crews) place(crew);
  return crews;
}

int measureHeroes(int battles, std::uint64_t seed) {
  Rng rng(seed);
  std::vector<Tally> tally(heroes().size());
  for (int i = 0; i < battles; ++i) {
    const auto crews = fairCrews(rng);
    const int winner = simulateCombat(crews[0], crews[1], rng.next()).winner;
    for (int side = 0; side < 2; ++side)
      for (const Deployed& d : crews[static_cast<std::size_t>(side)])
        tally[static_cast<std::size_t>(d.def)].add(winner < 0 ? 0 : winner == side ? 1 : -1);
  }
  std::printf("%-20s %4s %6s   (50 is fair)\n", "hero", "tier", "win%");
  for (const UnitDef& u : heroes())
    std::printf("%-20s %4d %6.1f\n", std::string(u.name).c_str(), u.tier, tally[static_cast<std::size_t>(u.id)].percent());
  return 0;
}

int measureItems(int battles, std::uint64_t seed) {
  Rng rng(seed);
  std::vector<Tally> tally(items().size());
  const auto suited = [&](const ItemDef& item, const std::vector<Deployed>& crew) {
    std::size_t best = 0;
    int score = -1;
    for (std::size_t k = 0; k < crew.size(); ++k) {
      const UnitDef& u = unitDef(crew[k].def);
      const bool fits = item.kind == ItemKind::Offense ? u.attackTicks <= 20 : item.kind == ItemKind::Defense ? u.range == 1 : u.attackTicks > 20;
      if (const int s = (fits ? 100 : 0) + u.tier * crew[k].star; s > score) best = k, score = s;
    }
    return best;
  };
  for (int i = 0; i < battles; ++i) {
    // The same crew on both sides, with a different item of one tier.
    std::array<std::vector<Deployed>, 2> crews;
    crews[0] = crews[1] = fairCrews(rng)[0];
    const int tier = 1 + rng.below(kTiers);
    std::array<int, 2> chosen{};
    std::array<Stats, 2> extra{};
    for (std::size_t side = 0; side < 2; ++side) {
      int id;
      do id = rng.below(static_cast<int>(items().size())); while (itemDef(id).tier != tier || itemDef(id).perks.oil + itemDef(id).perks.interest + itemDef(id).perks.choices + itemDef(id).perks.places > 0);
      chosen[side] = id;
      if (itemDef(id).kind == ItemKind::Crew) extra[side] = itemDef(id).crew;
      else crews[side][suited(itemDef(id), crews[side])].item = id;
    }
    const int winner = simulateCombat(crews[0], crews[1], rng.next(), extra[0], extra[1]).winner;
    for (int side = 0; side < 2; ++side)
      tally[static_cast<std::size_t>(chosen[static_cast<std::size_t>(side)])].add(winner < 0 ? 0 : winner == side ? 1 : -1);
  }
  std::printf("%-22s %4s %-8s %6s   (50 is fair)\n", "item", "tier", "kind", "win%");
  for (const ItemDef& item : items())
    if (const Tally& t = tally[static_cast<std::size_t>(item.id)]; t.fought > 0)
      std::printf("%-22s %4d %-8s %6.1f\n", std::string(item.name).c_str(), item.tier, std::string(itemKindName(item.kind)).c_str(), t.percent());
  return 0;
}

int playMatches(int matches, std::uint64_t seed) {
  long rounds = 0, battles = 0, ticks = 0, draws = 0, events = 0, twoStars = 0, threeStars = 0, fielded = 0;
  int shortest = 1 << 30, longest = 0;
  std::array<std::array<Tally, 3>, kTraits> traits{};  // by level
  std::array<Tally, 40> loot{};
  const auto start = std::chrono::steady_clock::now();
  for (int n = 0; n < matches; ++n) {
    std::vector<SeatConfig> seats;
    for (int s = 0; s < kSeats; ++s) seats.push_back({"bot" + std::to_string(s), true});
    Match m(std::move(seats), seed + static_cast<std::uint64_t>(n));
    while (m.phase() != Phase::Finished) {
      m.advance();
      if (m.phase() != Phase::Combat) continue;
      for (const auto& b : m.battles()) {
        ++battles;
        ticks += b.result.ticks;
        events += static_cast<long>(b.result.events.size());
        const auto outcome = [&](int side) { return b.result.winner < 0 ? 0 : b.result.winner == side ? 1 : -1; };
        if (b.pairing.loot()) {
          loot[static_cast<std::size_t>(std::min(m.round(), 39))].add(outcome(0));
          continue;
        }
        if (b.result.winner < 0) ++draws;
        for (int side = 0; side < 2; ++side) {
          const auto crew = m.player(side == 0 ? b.pairing.seat0 : b.pairing.seat1).crew();
          for (const Deployed& d : crew) ++fielded, twoStars += d.star == 2, threeStars += d.star == 3;
          const auto levels = traitLevels(crew);
          for (std::size_t t = 0; t < levels.size(); ++t)
            if (levels[t] > 0) traits[t][static_cast<std::size_t>(levels[t] - 1)].add(outcome(side));
        }
      }
    }
    rounds += m.round();
    shortest = std::min(shortest, m.round());
    longest = std::max(longest, m.round());
  }
  const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

  std::printf("%d matches in %.2fs (%.2f ms each)\n", matches, seconds, seconds * 1000 / matches);
  std::printf("rounds: avg %.1f, min %d, max %d\n", double(rounds) / matches, shortest, longest);
  std::printf("battles: %ld, avg %.1fs and %ld events, draws %.2f%%\n", battles, double(ticks) / double(battles) / kTicksPerSecond,
              events / battles, 100.0 * double(draws) / double(battles));
  std::printf("heroes on the board: %.0f%% with two stars, %.1f%% with three\n", 100.0 * double(twoStars) / double(fielded),
              100.0 * double(threeStars) / double(fielded));
  std::printf("loot rounds won:");
  for (std::size_t r = 0; r < loot.size(); ++r)
    if (loot[r].fought > 0) std::printf("  %zu: %.0f%%", r, loot[r].percent());
  std::printf("\n\n%-12s %18s %18s %18s\n", "trait", "level 1 win%", "level 2 win%", "level 3 win%");
  for (int t = 0; t < kTraits; ++t) {
    std::printf("%-12s", std::string(traitDef(t).name).c_str());
    for (const Tally& cell : traits[static_cast<std::size_t>(t)])
      if (cell.fought > 0) std::printf("  %5.1f (n=%6ld)", cell.percent(), cell.fought);
      else std::printf("  %5s %10s", "-", "");
    std::printf("\n");
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string_view mode = argc > 1 ? argv[1] : "";
  const int first = mode == "heroes" || mode == "items" ? 2 : 1;
  const int count = argc > first ? std::atoi(argv[first]) : first == 2 ? 200000 : 200;
  const std::uint64_t seed = argc > first + 1 ? std::strtoull(argv[first + 1], nullptr, 10) : 1;
  if (count <= 0) {
    std::fprintf(stderr, "usage: %s [heroes|items] [count] [seed]\n", argv[0]);
    return 2;
  }
  return mode == "heroes" ? measureHeroes(count, seed) : mode == "items" ? measureItems(count, seed) : playMatches(count, seed);
}
