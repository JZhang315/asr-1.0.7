#include "game/loot.hpp"

namespace wf {
namespace {

constexpr int kChoices = 3;

struct Wave {
  std::array<int, kTiers> odds;  // percent chance of each tier
  std::vector<Deployed> crew;
};

constexpr int kRat = 65, kMoth = 66, kCrab = 67, kGolem = 68, kDrake = 69, kFogBeast = 70, kTram = 71;

const std::vector<Wave>& waves() {
  static const std::vector<Wave> all{
      {{100, 0, 0, 0, 0}, {{kRat, 1, 2, 0}, {kRat, 1, 5, 0}}},
      {{65, 35, 0, 0, 0}, {{kRat, 1, 2, 0}, {kRat, 1, 5, 0}, {kMoth, 1, 4, 2}}},
      {{30, 60, 10, 0, 0}, {{kRat, 1, 2, 0}, {kCrab, 1, 4, 0}, {kMoth, 1, 3, 2}, {kMoth, 1, 5, 2}}},
      {{10, 50, 40, 0, 0}, {{kCrab, 2, 2, 0}, {kCrab, 1, 5, 0}, {kMoth, 2, 1, 2}, {kMoth, 2, 4, 2}}},
      {{0, 25, 55, 20, 0}, {{kGolem, 1, 2, 0}, {kGolem, 1, 5, 0}, {kCrab, 2, 4, 0}, {kMoth, 2, 2, 2}, {kMoth, 2, 4, 2}, {kMoth, 2, 6, 2}}},
      {{0, 0, 45, 45, 10}, {{kGolem, 2, 4, 0}, {kGolem, 1, 2, 0}, {kDrake, 1, 4, 2}, {kDrake, 1, 2, 2}, {kCrab, 2, 6, 0}}},
      {{0, 0, 15, 55, 30}, {{kGolem, 2, 2, 0}, {kGolem, 2, 5, 0}, {kDrake, 2, 4, 2}, {kFogBeast, 1, 4, 0}}},
      {{0, 0, 0, 45, 55}, {{kTram, 1, 4, 0}, {kFogBeast, 1, 2, 0}, {kFogBeast, 1, 6, 0}, {kDrake, 1, 3, 2}, {kDrake, 1, 5, 2}}},
      {{0, 0, 0, 20, 80}, {{kTram, 1, 4, 0}, {kFogBeast, 1, 2, 0}, {kFogBeast, 1, 6, 0}, {kGolem, 2, 0, 0}, {kDrake, 2, 3, 2}, {kDrake, 2, 5, 2}}},
  };
  return all;
}

std::size_t waveOf(int round) {
  const int n = round <= 3 ? round - 1 : 2 + round / 5;
  return std::min(static_cast<std::size_t>(n), waves().size() - 1);
}

int drawTier(const std::array<int, kTiers>& odds, Rng& rng) {
  int roll = rng.below(100);
  for (int tier = 1; tier <= kTiers; ++tier) {
    if (roll < odds[static_cast<std::size_t>(tier - 1)]) return tier;
    roll -= odds[static_cast<std::size_t>(tier - 1)];
  }
  return kTiers;
}

}  // namespace

std::vector<Deployed> lootCrew(int round) { return waves()[waveOf(round)].crew; }

std::vector<int> lootOffer(int round, bool won, const Inventory& owned, Rng& rng) {
  const std::size_t wave = waveOf(round);
  const Wave& w = waves()[won || wave == 0 ? wave : wave - 1];
  int choices = kChoices + owned.perks().choices;
  if (!won && wave == 0) --choices;  // there is nothing worse to offer
  std::vector<int> offer;
  while (static_cast<int>(offer.size()) < choices) {
    std::vector<int> candidates;
    for (int tier = drawTier(w.odds, rng); candidates.empty(); tier = tier % kTiers + 1)  // there are always some left
      for (const ItemDef& item : items())
        if (item.tier == tier && !owned.owns(item.id) && std::find(offer.begin(), offer.end(), item.id) == offer.end())
          candidates.push_back(item.id);
    offer.push_back(candidates[static_cast<std::size_t>(rng.below(static_cast<int>(candidates.size())))]);
  }
  return offer;
}

}  // namespace wf
