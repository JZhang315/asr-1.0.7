#pragma once
#include <memory>
#include <optional>
#include <vector>

#include "game/match.hpp"
#include "matchserver/game_json.hpp"
#include "matchserver/player_link.hpp"
#include "matchserver/state_feed.hpp"

namespace wf {

// State replication: keeps every connected player's view of the match current.
// MatchState, PlayerState and ShopState together are the whole visible state, and
// enough to resume from; battles and round results are one-off events; the match
// result ends the stream. Messages to a seat are numbered, so that a returning
// player can say what they saw last and be given the results they missed.
class ReplicationManager {
 public:
  using LinkPtr = std::shared_ptr<PlayerLink>;
  explicit ReplicationManager(std::size_t people) : seats_(people) {}

  LinkPtr attach(int seat, LinkPtr link);  // returns the link it replaces, if any
  void detach(int seat, const LinkPtr& link);
  bool isCurrent(int seat, const LinkPtr& link) const { return seats_[static_cast<std::size_t>(seat)].link == link; }
  bool everyoneConnected() const;
  int connected() const;

  void reply(int seat, std::optional<std::int64_t> requestId, json::object body);
  void replyError(int seat, std::optional<std::int64_t> requestId, std::string_view code);

  void phase(const Match& match, int seat, milliseconds phaseLeft);       // a new one has begun
  void changes(const Match& match, int seat);                             // after a request of theirs
  void everything(const Match& match, int seat, milliseconds phaseLeft);  // on joining, or on request
  // The battle `of` a seat, the player's own or someone else's. No-op unless one is on.
  void battle(const Match& match, int seat, int of, const BattleWindow& window);
  void battleEvents(const Match& match, int seat, int of, const BattleWindow& window);  // its next piece
  void roundResult(const Match& match, int seat);  // no-op outside settlement; kept if they are away
  // Results from before they (re)joined: those after message `lastSeq`, or without
  // that, only the one still on display.
  void missedResults(const Match& match, int seat, std::optional<std::int64_t> lastSeq);
  void finish(const json::object& last);          // to everyone, then disconnect
  // Everything a seat was told about how its rounds went, by message number.
  using NumberedLines = std::vector<std::pair<std::int64_t, std::string>>;
  NumberedLines roundResults(int seat) const;
  void flush();                                   // send what has collected

  int people() const { return static_cast<int>(seats_.size()); }

 private:
  struct Seat {
    LinkPtr link;
    StateFeed feed;
    std::vector<std::pair<std::int64_t, Settlement>> results;  // with the number they were sent under
  };
  Seat& at(int seat) { return seats_[static_cast<std::size_t>(seat)]; }
  static void push(Seat& seat, std::string object);

  std::vector<Seat> seats_;
};

}  // namespace wf
