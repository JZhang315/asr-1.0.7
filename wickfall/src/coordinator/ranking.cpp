#include "coordinator/ranking.hpp"

#include <algorithm>
#include <cmath>

namespace wf {

std::vector<int> ratingDeltas(const std::vector<Standing>& standings) {
  constexpr double kSwing = 40;
  std::vector<int> deltas;
  for (std::size_t i = 0; i < standings.size(); ++i) {
    double sum = 0;
    for (std::size_t j = 0; j < standings.size(); ++j) {
      if (i == j) continue;
      const double expected = 1 / (1 + std::pow(10, (standings[j].rating - standings[i].rating) / 400.0));
      const double score = standings[i].place < standings[j].place ? 1 : standings[i].place > standings[j].place ? 0 : 0.5;
      sum += score - expected;
    }
    const auto rivals = static_cast<double>(std::max<std::size_t>(1, standings.size() - 1));
    deltas.push_back(static_cast<int>(std::lround(kSwing * sum / rivals)));
  }
  return deltas;
}

std::string_view rankName(int rating) {
  if (rating < 950) return "Ember";
  if (rating < 1100) return "Candle";
  if (rating < 1250) return "Lantern";
  if (rating < 1400) return "Hearth";
  if (rating < 1600) return "Beacon";
  return "Lighthouse";
}

}  // namespace wf
