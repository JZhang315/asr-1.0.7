#pragma once
#include <map>
#include <memory>
#include <optional>

#include "game/match.hpp"
#include "matchserver/player_link.hpp"
#include "matchserver/replication_manager.hpp"
#include "net/util.hpp"

namespace wf {

// People watching battles that are not their own. Two kinds: players of this
// match, who look at another seat now and then; and spectators from outside, who
// hold no seat. Neither learns more than an opponent could find out by scouting:
// boards, health and battles, but never oil, shops or benches.
//
// Whoever watches keeps watching the same seat from round to round. When that
// player is out, the view moves to the one in the lead.
class SpectatorManager {
 public:
  using LinkPtr = std::shared_ptr<PlayerLink>;
  using AccountId = std::int64_t;

  // Players of this match.
  void watch(int seat, std::optional<int> other);  // none to stop

  // Outside spectators.
  LinkPtr join(AccountId account, LinkPtr link, int seat);  // returns the link it replaces, if any
  void leave(AccountId account, const LinkPtr& link);
  LinkPtr expel(AccountId account);  // returns their link, if they are here
  bool isCurrent(AccountId account, const LinkPtr& link) const;
  void turnTo(AccountId account, int seat);

  // On every new phase: show everyone what they are watching.
  void update(const Match& match, milliseconds phaseLeft, const BattleWindow& window, ReplicationManager& players);
  // The next piece of the battles they are watching.
  void continueBattles(const Match& match, const BattleWindow& window, ReplicationManager& players);
  // Right now, to one of them.
  void showPlayer(const Match& match, int seat, const BattleWindow& window, ReplicationManager& players) const;
  void showSpectator(const Match& match, AccountId account, milliseconds phaseLeft, const BattleWindow& window);
  void finish(const json::object& last);  // to all outside spectators, then disconnect
  void flush();                           // send what has collected
  int connected() const;                  // outside spectators

 private:
  struct Spectator {
    LinkPtr link;  // null while disconnected; the numbering carries on when they return
    int seat = 0;
    StateFeed feed;
  };

  std::map<int, int> players_;  // seat -> the seat it watches
  std::map<AccountId, Spectator> spectators_;
};

}  // namespace wf
