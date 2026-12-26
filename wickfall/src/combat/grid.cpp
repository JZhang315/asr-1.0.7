#include "combat/grid.hpp"

#include <array>
#include <bit>

namespace wf {
namespace {

constexpr int kFarthest = 6;  // a Longshot with a Long Barrel reaches 5

// Neighbour in one of six directions, listed counter-clockwise from east, or -1.
constexpr int neighbour(int cell, int dir) {
  constexpr int kDelta[2][6][2] = {
      {{1, 0}, {0, -1}, {-1, -1}, {-1, 0}, {-1, 1}, {0, 1}},  // even rows
      {{1, 0}, {1, -1}, {0, -1}, {-1, 0}, {0, 1}, {1, 1}},    // odd rows
  };
  const int row = cell / kCols;
  const auto& d = kDelta[row & 1][dir];
  const int c = cell % kCols + d[0];
  const int r = row + d[1];
  if (c < 0 || c >= kCols || r < 0 || r >= kGridRows) return -1;
  return cellAt(c, r);
}

constexpr int distanceBetween(int cellA, int cellB) {
  const auto axialQ = [](int cell) {
    const int row = cell / kCols;
    return cell % kCols - (row - (row & 1)) / 2;
  };
  const auto size = [](int v) { return v < 0 ? -v : v; };
  const int dq = size(axialQ(cellA) - axialQ(cellB));
  const int dr = size(cellA / kCols - cellB / kCols);
  const int both = size(axialQ(cellA) - axialQ(cellB) + cellA / kCols - cellB / kCols);
  return dq > dr ? (dq > both ? dq : both) : (dr > both ? dr : both);
}

// The grid never changes, so everything about it is worked out at compile time.
struct Tables {
  std::array<std::array<std::int8_t, 6>, kGridCells> neighbours{};
  std::array<std::array<std::uint8_t, kGridCells>, kGridCells> distance{};
  std::array<std::array<CellSet, kFarthest + 1>, kGridCells> within{};
};
constexpr Tables buildTables() {
  Tables t;
  for (std::size_t a = 0; a < kGridCells; ++a) {
    for (std::size_t k = 0; k < 6; ++k)
      t.neighbours[a][k] = static_cast<std::int8_t>(neighbour(static_cast<int>(a), static_cast<int>(k)));
    for (std::size_t b = 0; b < kGridCells; ++b) {
      const int d = distanceBetween(static_cast<int>(a), static_cast<int>(b));
      t.distance[a][b] = static_cast<std::uint8_t>(d);
      for (int reach = d; reach <= kFarthest; ++reach)
        t.within[a][static_cast<std::size_t>(reach)] |= cellBit(static_cast<int>(b));
    }
  }
  return t;
}
constexpr Tables kTables = buildTables();

}  // namespace

int hexDistance(int cellA, int cellB) {
  return kTables.distance[static_cast<std::size_t>(cellA)][static_cast<std::size_t>(cellB)];
}

CellSet cellsWithin(int cell, int distance) {
  return kTables.within[static_cast<std::size_t>(cell)][static_cast<std::size_t>(distance)];
}

int Grid::freeNear(int cell, int side) const {
  for (int distance = 1; distance <= 2; ++distance)
    if (const CellSet free = cellsWithin(cell, distance) & ~taken_; free != 0)
      return side == 0 ? 63 - std::countl_zero(free) : std::countr_zero(free);
  return -1;
}

int Grid::firstStepTowards(int from, int side, CellSet goals) const {
  goals &= ~taken_;
  if (goals == 0) return -1;
  CellSet closed = taken_ | cellBit(from);
  struct Reached {
    std::int8_t cell;
    std::int8_t firstStep;
  };
  std::array<Reached, kGridCells> frontier;
  frontier[0] = {static_cast<std::int8_t>(from), -1};
  for (std::size_t head = 0, tail = 1; head < tail; ++head) {
    const Reached here = frontier[head];
    const auto& around = kTables.neighbours[static_cast<std::size_t>(here.cell)];
    for (std::size_t k = 0; k < 6; ++k) {
      const std::int8_t next = around[(k + 3 * static_cast<std::size_t>(side)) % 6];
      if (next < 0 || (closed & cellBit(next)) != 0) continue;
      closed |= cellBit(next);
      const std::int8_t step = here.firstStep < 0 ? next : here.firstStep;
      if ((goals & cellBit(next)) != 0) return step;
      frontier[tail++] = {next, step};
    }
  }
  return -1;
}

}  // namespace wf
