#pragma once
#include <deque>
#include <optional>
#include <string>
#include <string_view>

#include "game/match.hpp"
#include "matchserver/command_validator.hpp"
#include "matchserver/match_timing.hpp"
#include "matchserver/replay_recorder.hpp"
#include "matchserver/state_feed.hpp"

namespace wf {

// One player against bots, without a server. Takes the same requests and gives the
// same messages as a match server, so a client can hardly tell the difference. Has
// no clock of its own: time passes only when advance() says so, which makes
// pausing and fast-forwarding trivial.
class OfflineMatch {
 public:
  OfflineMatch(std::string playerName, std::uint64_t seed, MatchTiming timing = {});

  void send(std::string_view request);  // one JSON object
  // Goes no further than into the next phase, however much time is given, so that
  // the player gets to act in every one even when fast-forwarding on a slow device.
  void advance(milliseconds elapsed);
  const std::string* receive();  // the next message, valid until the next call; null if none
  const std::string& replay() const { return replay_; }  // the file, once the match is over; empty before

 private:
  static constexpr int kPlayer = 0;  // the seat of the only human

  std::string_view execute(const Command& command, json::object& reply);  // returns an error code, or empty
  void enterPhase();
  void showWatched();
  void push(std::string object) { outbox_.push_back(feed_.numbered(std::move(object))); }
  void pushLines(std::string lines);  // any number of numbered ones
  void out(const json::object& message) { outbox_.push_back(json::serialize(message) + '\n'); }

  const MatchTiming timing_;
  Match match_;
  bool joined_ = false;
  std::optional<int> watching_;
  milliseconds phaseLength_{0};
  milliseconds left_{0};
  StateFeed feed_;
  ReplayRecorder recorder_;
  std::string replay_;
  std::deque<std::string> outbox_;
  std::string current_;
};

}  // namespace wf
