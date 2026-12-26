#include "matchserver/spectator_manager.hpp"

#include "matchserver/game_json.hpp"

namespace wf {

void SpectatorManager::watch(int seat, std::optional<int> other) {
  if (other)
    players_[seat] = *other;
  else
    players_.erase(seat);
}

SpectatorManager::LinkPtr SpectatorManager::join(AccountId account, LinkPtr link, int seat) {
  Spectator& s = spectators_[account];
  s.seat = seat;
  return std::exchange(s.link, std::move(link));
}

void SpectatorManager::leave(AccountId account, const LinkPtr& link) {
  if (isCurrent(account, link)) spectators_.at(account).link.reset();
}

SpectatorManager::LinkPtr SpectatorManager::expel(AccountId account) {
  const auto it = spectators_.find(account);
  if (it == spectators_.end()) return nullptr;
  LinkPtr link = std::move(it->second.link);
  spectators_.erase(it);
  return link;
}

bool SpectatorManager::isCurrent(AccountId account, const LinkPtr& link) const {
  const auto it = spectators_.find(account);
  return it != spectators_.end() && it->second.link == link;
}

void SpectatorManager::turnTo(AccountId account, int seat) { spectators_.at(account).seat = seat; }

void SpectatorManager::showPlayer(const Match& match, int seat, const BattleWindow& window,
                                  ReplicationManager& players) const {
  if (const auto it = players_.find(seat); it != players_.end())
    players.battle(match, seat, it->second, window);
}

void SpectatorManager::showSpectator(const Match& match, AccountId account, milliseconds phaseLeft,
                                     const BattleWindow& window) {
  Spectator& s = spectators_.at(account);
  if (!s.link) return;
  s.link->sendLine(s.feed.numbered(spectatorStateJson(match, s.seat, phaseLeft)));
  if (inBattle(match, s.seat)) s.link->sendLine(s.feed.numbered(combatStartJson(match, s.seat, window)));
}

void SpectatorManager::update(const Match& match, milliseconds phaseLeft, const BattleWindow& window,
                              ReplicationManager& players) {
  if (match.phase() == Phase::Preparation) {  // not sooner, so the final blow is still seen
    for (auto& [seat, other] : players_) other = match.nextToWatch(other, seat);
    for (auto& [account, s] : spectators_) s.seat = match.nextToWatch(s.seat, -1);
  }
  for (const auto& [seat, other] : players_) showPlayer(match, seat, window, players);
  for (const auto& [account, s] : spectators_) showSpectator(match, account, phaseLeft, window);
}

void SpectatorManager::continueBattles(const Match& match, const BattleWindow& window, ReplicationManager& players) {
  for (const auto& [seat, other] : players_) players.battleEvents(match, seat, other, window);
  for (auto& [account, s] : spectators_)
    if (s.link && battleContinues(match, s.seat, window))
      s.link->sendLine(s.feed.numbered(combatEventJson(match, s.seat, window)));
}

void SpectatorManager::finish(const json::object& last) {
  for (auto& [account, s] : spectators_) {
    if (!s.link) continue;
    s.link->sendLine(s.feed.numbered(json::serialize(last)));
    s.link->closeAfterFlush();
  }
  spectators_.clear();
}

int SpectatorManager::connected() const {
  int n = 0;
  for (const auto& [account, s] : spectators_) n += s.link != nullptr;
  return n;
}

void SpectatorManager::flush() {
  for (auto& [account, s] : spectators_)
    if (s.link) s.link->flush();
}

}  // namespace wf
