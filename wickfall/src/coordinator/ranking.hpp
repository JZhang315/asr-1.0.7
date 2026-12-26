#pragma once
#include <string_view>
#include <vector>

namespace wf {

struct Standing {
  int rating;
  int place;  // 1 is best
};
// Elo generalised to a ranked field: every pair counts as one game.
std::vector<int> ratingDeltas(const std::vector<Standing>& standings);

std::string_view rankName(int rating);

}  // namespace wf
