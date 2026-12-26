#pragma once
#include <algorithm>
#include <vector>

#include "game/items.hpp"
#include "game/roster.hpp"

namespace wf {

struct OwnedItem {
  int id;          // unique for this player
  int def;
  int wearer = 0;  // uid of a hero, 0 if nobody
};

// The items of one player, and who wears what. One item per hero; items cannot be combined
// or sold, but change hands freely.
class Inventory {
 public:
  void add(int def) { items_.push_back({nextId_++, def}); }
  const std::vector<OwnedItem>& all() const { return items_; }
  const OwnedItem* find(int id) const {
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const OwnedItem& o) { return o.id == id; });
    return it == items_.end() ? nullptr : &*it;
  }
  bool owns(int def) const {
    return std::any_of(items_.begin(), items_.end(), [&](const OwnedItem& o) { return o.def == def; });
  }
  int wornBy(int uid) const {
    for (const OwnedItem& o : items_)
      if (o.wearer == uid) return o.def;
    return kNoItem;
  }

  // `uid` 0 takes it off. What the hero has worn before is put away.
  void wear(int id, int uid) {
    for (OwnedItem& o : items_) {
      if (uid != 0 && o.wearer == uid) o.wearer = 0;
      if (o.id == id) o.wearer = uid;
    }
  }
  // Heroes get sold, and merge: whatever they wore is there to be worn again.
  void putAwayAfter(const Roster& roster) {
    for (OwnedItem& o : items_)
      if (o.wearer != 0 && !roster.find(o.wearer)) o.wearer = 0;
  }
  void clear() { items_.clear(); }

  Stats forCrew() const {  // from crew items; those that are worn are counted in battle
    Stats total;
    for (const OwnedItem& o : items_)
      if (itemDef(o.def).kind == ItemKind::Crew) total += itemDef(o.def).crew;
    return total;
  }
  Perks perks() const {
    Perks total;
    for (const OwnedItem& o : items_) {
      const Perks& p = itemDef(o.def).perks;
      total.oil += p.oil, total.interest += p.interest, total.choices += p.choices, total.places += p.places;
    }
    return total;
  }

 private:
  int nextId_ = 1;
  std::vector<OwnedItem> items_;
};

}  // namespace wf
