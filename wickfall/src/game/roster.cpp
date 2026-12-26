#include "game/roster.hpp"

#include <algorithm>
#include <cassert>

namespace wf {

bool Roster::hasRoomFor(int def) const {
  return std::any_of(bench_.begin(), bench_.end(), [](const auto& u) { return !u; }) ||
         copiesOwned(def, 1) >= starCopies(2) - 1;
}

void Roster::add(int def) {
  assert(hasRoomFor(def));
  const auto open = std::find_if(bench_.begin(), bench_.end(), [](const auto& u) { return !u; });
  int extra = 0;
  if (open != bench_.end())
    *open = Unit{nextUid_++, def, 1};
  else
    extra = 1;  // goes straight into the merge without needing a place
  mergeCopies(def, 1, extra);
  mergeCopies(def, 2, 0);
}

// Turn three equal units into one of the next star. The survivor keeps its place
// and id, preferring one on the board. `extra` copies are not in any slot.
void Roster::mergeCopies(int def, int star, int extra) {
  if (star >= kMaxStar || copiesOwned(def, star) + extra < starCopies(2)) return;
  std::optional<Unit>* keeper = nullptr;
  int needed = starCopies(2) - extra;
  const auto absorb = [&](auto& slots) {
    for (auto& u : slots) {
      if (needed == 0) return;
      if (!u || u->def != def || u->star != star) continue;
      if (keeper == nullptr)
        keeper = &u;
      else
        u.reset();
      --needed;
    }
  };
  absorb(board_);
  absorb(bench_);
  (*keeper)->star = star + 1;
}

std::optional<Position> Roster::find(int uid) const {
  for (int i = 0; i < kHalfCells; ++i)
    if (const auto& u = board_[static_cast<std::size_t>(i)]; u && u->uid == uid) return Position{true, i};
  for (int i = 0; i < kBenchSlots; ++i)
    if (const auto& u = bench_[static_cast<std::size_t>(i)]; u && u->uid == uid) return Position{false, i};
  return std::nullopt;
}

const std::optional<Unit>& Roster::at(Position p) const {
  const auto i = static_cast<std::size_t>(p.index);
  return p.onBoard ? board_[i] : bench_[i];
}

std::optional<Unit>& Roster::slot(Position p) {
  const auto i = static_cast<std::size_t>(p.index);
  return p.onBoard ? board_[i] : bench_[i];
}

Unit Roster::remove(Position p) {
  const Unit u = slot(p).value();
  slot(p).reset();
  return u;
}

void Roster::swap(Position a, Position b) { std::swap(slot(a), slot(b)); }

void Roster::deployFromBench(int limit) {
  int open = limit - boardCount();
  for (auto& u : bench_) {
    if (open <= 0) return;
    if (!u) continue;
    // Short-reach units go to the front row, the rest to the back.
    const bool melee = unitDef(u->def).range == 1;
    for (int k = 0; k < kHalfCells; ++k) {
      auto& cell = board_[static_cast<std::size_t>(melee ? k : kHalfCells - 1 - k)];
      if (cell) continue;
      std::swap(cell, u);
      break;
    }
    --open;
  }
}

std::vector<Unit> Roster::removeAll() {
  std::vector<Unit> out;
  const auto clear = [&](auto& slots) {
    for (auto& u : slots) {
      if (u) out.push_back(*u);
      u.reset();
    }
  };
  clear(bench_);
  clear(board_);
  return out;
}

int Roster::boardCount() const {
  return static_cast<int>(
      std::count_if(board_.begin(), board_.end(), [](const auto& u) { return u.has_value(); }));
}

int Roster::copiesOwned(int def, int star) const {
  const auto matches = [&](const auto& u) { return u && u->def == def && u->star == star; };
  return static_cast<int>(std::count_if(board_.begin(), board_.end(), matches) +
                          std::count_if(bench_.begin(), bench_.end(), matches));
}

}  // namespace wf
