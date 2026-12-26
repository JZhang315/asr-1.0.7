#include "matchserver/command_validator.hpp"

#include <limits>

#include "net/messages.hpp"

namespace wf {
namespace {

constexpr int kMaxInt = std::numeric_limits<int>::max();
constexpr std::string_view kBad = "bad_request";

std::optional<int> whatIsMeant(const json::object& m) { return m.contains("def") ? getInt(m, "def", 0, kMaxInt) : std::optional(-1); }

std::variant<Action, std::string_view> parseAction(std::string_view type, const json::object& m) {
  if (type == wire::RerollShop) return Action{.type = ActionType::Reroll};
  if (type == wire::UpgradeLevel) return Action{.type = ActionType::BuyXp};
  if (type == wire::LockShop) return Action{.type = ActionType::Lock, .on = getBool(m, "on", true)};
  if (type == wire::SetReady) return Action{.type = ActionType::Ready, .on = getBool(m, "on", true)};
  if (type == wire::BuyHero) {
    const auto slot = getInt(m, "slot", 0, kShopSlots - 1);
    const auto meant = whatIsMeant(m);
    if (!slot || !meant) return kBad;
    return Action{.type = ActionType::Buy, .slot = *slot, .meant = *meant};
  }
  if (type == wire::SellHero) {
    const auto uid = getInt(m, "uid", 1, kMaxInt);
    if (!uid) return kBad;
    return Action{.type = ActionType::Sell, .uid = *uid};
  }
  if (type == wire::ChooseItem) {
    const auto slot = getInt(m, "slot", 0, kMaxInt);
    const auto meant = whatIsMeant(m);
    if (!slot || !meant) return kBad;
    return Action{.type = ActionType::Choose, .slot = *slot, .meant = *meant};
  }
  if (type == wire::EquipItem) {
    const auto item = getInt(m, "item", 1, kMaxInt);
    const json::value* on = m.if_contains("uid");  // left out or null to take it off
    const auto uid = on == nullptr || on->is_null() ? std::optional(0) : getInt(m, "uid", 1, kMaxInt);
    if (!item || !uid) return kBad;
    return Action{.type = ActionType::Equip, .uid = *uid, .item = *item};
  }
  if (type == wire::MoveHero) {
    const auto uid = getInt(m, "uid", 1, kMaxInt);
    if (!uid) return kBad;
    if (const auto bench = getInt(m, "bench", 0, kBenchSlots - 1))
      return Action{.type = ActionType::Move, .uid = *uid, .to = {false, *bench}};
    const auto col = getInt(m, "col", 0, kCols - 1);
    const auto row = getInt(m, "row", 0, kHalfRows - 1);
    if (!col || !row) return kBad;
    return Action{.type = ActionType::Move, .uid = *uid, .to = {true, cellAt(*col, *row)}};
  }
  return std::string_view("unknown_message");
}

}  // namespace

std::variant<Command, std::string_view> parseCommand(std::string_view type, const json::object& m) {
  if (type == wire::StateRequest) return StateRequest{};
  if (type == wire::ScoutPlayer) {
    const auto seat = getInt(m, "seat", 0, kSeats - 1);
    if (!seat) return kBad;
    return ScoutRequest{*seat};
  }
  if (type == wire::StopWatching) return WatchRequest{};
  if (type == wire::WatchPlayer) {
    const auto seat = getInt(m, "seat", 0, kSeats - 1);
    if (!seat) return kBad;
    return WatchRequest{*seat};
  }
  const auto action = parseAction(type, m);
  if (const auto* error = std::get_if<std::string_view>(&action)) return *error;
  ActionRequest request{std::get<Action>(action)};
  if (m.contains("n")) {
    const auto number = getInt(m, "n");
    if (!number || *number < 1) return kBad;
    request.number = *number;
  }
  if (m.contains("round")) {
    const auto round = getInt(m, "round", 1, kMaxInt);
    if (!round) return kBad;
    request.round = *round;
  }
  return request;
}

}  // namespace wf
