#pragma once
#include <optional>
#include <string_view>
#include <variant>

#include "game/match.hpp"
#include "net/json_fields.hpp"

namespace wf {

struct StateRequest {};
struct ScoutRequest {
  int seat;
};
struct WatchRequest {
  std::optional<int> seat;  // none to stop
};
struct ActionRequest {
  Action action;
  std::int64_t number = 0;  // see ActionLog; 0 if the client does not number its actions
  int round = 0;            // the one it was meant for; 0 if the client does not say
};
// A well-formed request from a player. Whether the rules allow it right now is
// for the match to decide.
using Command = std::variant<ActionRequest, StateRequest, ScoutRequest, WatchRequest>;

// The command, or an error code for malformed input.
std::variant<Command, std::string_view> parseCommand(std::string_view type, const json::object& m);

}  // namespace wf
