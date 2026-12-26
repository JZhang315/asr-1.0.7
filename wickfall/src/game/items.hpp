#pragma once
#include <span>
#include <string_view>

#include "game/stats.hpp"

namespace wf {

enum class ItemKind : std::uint8_t {
  Offense,
  Defense,
  Support,
  Crew,  // nobody wears it: it works by being owned
};

// What a crew item does outside of battle.
struct Perks {
  int oil = 0;       // more income each round
  int interest = 0;  // a higher limit
  int choices = 0;   // more items to choose from after loot rounds
  int places = 0;    // more heroes on the board
};

struct ItemDef {
  int id;
  std::string_view name;
  ItemKind kind;
  int tier;  // 1-5
  std::string_view text;  // what it does, for players
  Stats wearer{};
  Stats crew{};  // for everyone in the battle, the wearer included
  Proc proc{};
  Perks perks{};
};

inline constexpr int kNoItem = -1;
std::span<const ItemDef> items();
const ItemDef& itemDef(int id);
std::string_view itemKindName(ItemKind kind);

}  // namespace wf
