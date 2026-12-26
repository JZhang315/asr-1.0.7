#pragma once
#include <array>

#include "game/pool.hpp"

namespace wf {

inline constexpr int kShopSlots = 5;

// The offers one player sees. Offered copies are out of the shared pool until
// they are bought, rerolled or the player is eliminated.
class Shop {
 public:
  Shop() { offers_.fill(-1); }

  const std::array<int, kShopSlots>& offers() const { return offers_; }  // def id, -1 empty
  int offer(int slot) const { return slot < 0 || slot >= kShopSlots ? -1 : offers_[static_cast<std::size_t>(slot)]; }
  void take(int slot) { offers_[static_cast<std::size_t>(slot)] = -1; }

  void refill(int level, Pool& pool, Rng& rng) {
    empty(pool);
    for (int& def : offers_) def = pool.draw(level, rng);
  }
  void empty(Pool& pool) {
    for (int& def : offers_) {
      if (def >= 0) pool.giveBack(def, 1);
      def = -1;
    }
  }

  bool locked = false;  // keep these offers for one more round

 private:
  std::array<int, kShopSlots> offers_{};
};

}  // namespace wf
