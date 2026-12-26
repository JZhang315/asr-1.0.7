#pragma once
#include <optional>

#include "game/match.hpp"
#include "net/json_fields.hpp"

namespace wf {

// Game state as messages. Knows what each player is allowed to see.

// The ones sent constantly are written straight to text. All are complete JSON objects;
// StateFeed numbers them and makes them lines.
// The round, and public facts. `follows` is how many of the next two are sent right after it.
std::string matchStateJson(const Match& match, int seat, milliseconds phaseLeft, int follows);
std::string playerStateJson(const Match& match, int seat);  // private to that seat
std::string shopStateJson(const Match& match, int seat);    // likewise
std::string spectatorStateJson(const Match& match, int seat, milliseconds phaseLeft);  // public facts only

// How much of the round's battles has been told. Everyone is told the same.
struct BattleWindow {
  milliseconds elapsed{0};  // into the battle, right now
  int from = 0;             // everything up to this tick was sent before
  int until = kWholeBattle;
  static constexpr int kWholeBattle = 1 << 30;
};
// The battle a seat is in right now, from its side of the board, up to `until`: for
// someone who has seen nothing of it. None outside combat. How it ends is included
// only if that is within the window.
bool inBattle(const Match& match, int seat);
std::string combatStartJson(const Match& match, int seat, const BattleWindow& window);  // needs inBattle
// What happens between `from` and `until`, for those who have seen the rest.
bool battleContinues(const Match& match, int seat, const BattleWindow& window);
std::string combatEventJson(const Match& match, int seat, const BattleWindow& window);

json::object roundResultJson(const Settlement& settlement);
json::object crewJson(const Match& match, int seat);
std::string_view phaseName(Phase phase);
class JsonWriter;
void writePlayers(JsonWriter& w, const Match& match);  // public facts about everyone
void writeFighters(JsonWriter& w, const CombatResult& result);
std::string_view eventName(EventType type);
// Everything there is to know about heroes, creatures, traits and items. It is long, so clients
// say which version they have already.
json::object catalogJson();
json::object catalogIfNew(const json::object& catalog, const json::object& request);
// Final standings. `details` adds everyone's record and last crew.
json::array standingsJson(const Match& match, bool details);

}  // namespace wf
