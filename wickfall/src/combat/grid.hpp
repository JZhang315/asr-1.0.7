#pragma once
#include <cstdint>

namespace wf {

// Each player deploys on an 8x3 half; two halves make the 8x6 battle grid.
// Hexes, odd rows shifted right by half a cell.
inline constexpr int kCols = 8;
inline constexpr int kHalfRows = 3;
inline constexpr int kGridRows = kHalfRows * 2;
inline constexpr int kHalfCells = kCols * kHalfRows;
inline constexpr int kGridCells = kCols * kGridRows;

constexpr int cellAt(int col, int row) { return row * kCols + col; }

// The whole grid fits in one machine word, so sets of cells are plain bit masks.
using CellSet = std::uint64_t;
static_assert(kGridCells <= 64);
constexpr CellSet cellBit(int cell) { return CellSet{1} << cell; }

int hexDistance(int cellA, int cellB);
CellSet cellsWithin(int cell, int distance);  // up to 6

// Which cells are taken. One fighter per cell.
class Grid {
 public:
  void place(int cell) { taken_ |= cellBit(cell); }
  void clear(int cell) { taken_ &= ~cellBit(cell); }

  // First step of a shortest free path to any of the goals, or -1. `side` rotates
  // the search order by half a turn, so equally short paths are chosen
  // symmetrically for both sides.
  int firstStepTowards(int from, int side, CellSet goals) const;
  // A free cell next to this one, or failing that two away, or -1. As far as possible from
  // where `side` started.
  int freeNear(int cell, int side) const;

 private:
  CellSet taken_ = 0;
};

}  // namespace wf
