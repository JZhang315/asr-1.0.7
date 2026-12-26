#pragma once
#include <string>
#include <utility>

#include "matchserver/game_json.hpp"

namespace wf {

// What one player has been told. Numbers the messages, and leaves out PlayerState and
// ShopState when they would say nothing new: moving a unit does not repeat the shop.
class StateFeed {
 public:
  // The round and everyone's public state, and what changed with it: when a phase begins.
  // It says how many parts belong together, so that nobody acts on half of them.
  std::string phase(const Match& match, int seat, milliseconds phaseLeft) {
    std::string player = playerStateJson(match, seat), shop = shopStateJson(match, seat);
    const int follows = (player != player_) + (shop != shop_);
    std::string lines = numbered(matchStateJson(match, seat, phaseLeft, follows));
    lines += ifNew(player_, std::move(player));
    lines += ifNew(shop_, std::move(shop));
    return lines;
  }
  // The player's own state, as far as it has changed. May be empty.
  std::string changes(const Match& match, int seat) {
    // One after the other, as they are numbered; within an expression the order would be open.
    std::string lines = ifNew(player_, playerStateJson(match, seat));
    lines += ifNew(shop_, shopStateJson(match, seat));
    return lines;
  }
  // For someone who knows nothing, or is no longer sure.
  std::string everything(const Match& match, int seat, milliseconds phaseLeft) {
    player_.clear();
    shop_.clear();
    return phase(match, seat, phaseLeft);
  }

  // Any JSON object as the next message of the stream.
  std::string numbered(std::string object) {
    object.pop_back();
    object += ",\"seq\":" + std::to_string(++seq_) + "}\n";
    return object;
  }
  std::int64_t seq() const { return seq_; }

 private:
  std::string ifNew(std::string& known, std::string now) {
    if (now == known) return {};
    known = std::move(now);
    return numbered(known);
  }

  std::int64_t seq_ = 0;
  std::string player_;
  std::string shop_;
};

}  // namespace wf
