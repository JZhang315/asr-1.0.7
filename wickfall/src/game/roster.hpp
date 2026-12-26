#pragma once
#include <array>
#include <optional>
#include <vector>

#include "combat/combat_instance.hpp"

namespace wf {

inline constexpr int kBenchSlots = 8;

struct Unit {
  int uid;
  int def;
  int star;
};

struct Position {
  bool onBoard = false;
  int index = 0;  // bench slot, or row * kCols + col on the board
  bool valid() const { return index >= 0 && index < (onBoard ? kHalfCells : kBenchSlots); }
};

// Board management: the units one player owns, where they stand, and merging.
class Roster {
 public:
  // With a full bench a copy still fits if it completes a merge.
  bool hasRoomFor(int def) const;
  void add(int def);  // needs hasRoomFor; merges three of a kind, repeatedly

  std::optional<Position> find(int uid) const;
  const std::optional<Unit>& at(Position p) const;
  Unit remove(Position p);
  void swap(Position a, Position b);
  void deployFromBench(int limit);  // fill open board places so idle players still fight
  std::vector<Unit> removeAll();

  int boardCount() const;
  int copiesOwned(int def, int star) const;
  const auto& bench() const { return bench_; }
  const auto& board() const { return board_; }

 private:
  std::optional<Unit>& slot(Position p);
  void mergeCopies(int def, int star, int extra);

  int nextUid_ = 1;
  std::array<std::optional<Unit>, kBenchSlots> bench_{};
  std::array<std::optional<Unit>, kHalfCells> board_{};
};

}  // namespace wf
