#include "game/match.hpp"

#include <algorithm>
#include <stdexcept>

#include "game/bot.hpp"
#include "game/loot.hpp"

namespace wf {

Match::Match(std::vector<SeatConfig> seats, std::uint64_t seed) : rng_(seed), results_(seats.size()) {
  if (seats.size() < 2 || seats.size() > kSeats) throw std::invalid_argument("bad seat count");
  for (auto& s : seats) players_.emplace_back(std::move(s.name), s.bot);
  lastOpponent_.assign(players_.size(), -1);
  beginPreparation();
}

std::vector<int> Match::aliveSeats() const {
  std::vector<int> out;
  for (int s = 0; s < static_cast<int>(players_.size()); ++s)
    if (player(s).place == 0) out.push_back(s);
  return out;
}

Err Match::act(int seat, const Action& a) {
  if (phase_ == Phase::Finished) return Err::WrongPhase;
  Player& p = at(seat);
  if (p.place != 0) return Err::Eliminated;

  // Outside preparation the shop and bench stay open but the board is frozen.
  const bool frozen = phase_ != Phase::Preparation;
  const auto touchesBoard = [&](int uid) {
    const auto pos = p.roster().find(uid);
    return pos && pos->onBoard;
  };

  switch (a.type) {
    case ActionType::Buy:
      return p.buy(a.slot, a.meant);
    case ActionType::Sell:
      if (frozen && touchesBoard(a.uid)) return Err::WrongPhase;
      return p.sell(a.uid, pool_);
    case ActionType::Reroll:
      return p.reroll(pool_, rng_);
    case ActionType::BuyXp:
      return p.buyXp();
    case ActionType::Move:
      if (frozen && (a.to.onBoard || touchesBoard(a.uid))) return Err::WrongPhase;
      return p.move(a.uid, a.to);
    case ActionType::Lock:
      p.setShopLocked(a.on);
      return Err::None;
    case ActionType::Ready:
      if (frozen) return Err::WrongPhase;
      p.ready = a.on;
      return Err::None;
    case ActionType::Choose:
      return p.choose(a.slot, a.meant);
    case ActionType::Equip: {
      const OwnedItem* item = p.items().find(a.item);
      if (frozen && (touchesBoard(a.uid) || (item != nullptr && touchesBoard(item->wearer)))) return Err::WrongPhase;
      return p.equip(a.item, a.uid);
    }
  }
  return Err::WrongPhase;
}

void Match::advance() {
  switch (phase_) {
    case Phase::Preparation:
      beginCombatInit();
      break;
    case Phase::CombatInit: {
      std::vector<CombatResult> results;
      for (const auto& setup : setups_) results.push_back(setup.run());
      completeCombat(std::move(results));
      break;
    }
    case Phase::Combat:
      settleRound();
      break;
    case Phase::Settlement:
      settlements_.clear();
      battles_.clear();
      if (aliveSeats().size() > 1)
        beginPreparation();
      else
        phase_ = Phase::Finished;
      break;
    case Phase::Finished:
      break;
  }
}

void Match::beginPreparation() {
  ++round_;
  phase_ = Phase::Preparation;
  const auto alive = aliveSeats();
  for (int seat : alive) {
    at(seat).ready = false;
    at(seat).openShop(pool_, rng_);
  }
  // Bots go after every shop is dealt so seat order does not favour them.
  for (int seat : alive)
    if (player(seat).isBot()) botTurn(*this, seat);
}

void Match::beginCombatInit() {
  phase_ = Phase::CombatInit;
  setups_.clear();
  const auto alive = aliveSeats();
  for (int seat : alive) {
    at(seat).choose(0);  // for someone who has not, or could not: better this than nothing
    at(seat).deployFromBench();
  }
  if (isLootRound(round_)) {
    for (int seat : alive)
      setups_.push_back({{seat, -1, false}, player(seat).crew(), lootCrew(round_), rng_.next(), player(seat).items().forCrew(), {}});
    return;
  }

  const auto prepare = [&](int a, int b, bool echo) {
    setups_.push_back({{a, b, echo}, player(a).crew(), player(b).crew(), rng_.next(), player(a).items().forCrew(),
                       player(b).items().forCrew()});
    lastOpponent_[static_cast<std::size_t>(a)] = b;
    if (!echo) lastOpponent_[static_cast<std::size_t>(b)] = a;
  };
  const auto order = drawOrder(alive, lastOpponent_, rng_);
  for (std::size_t i = 0; i + 1 < order.size(); i += 2) prepare(order[i], order[i + 1], false);
  if (order.size() % 2 == 1) {
    const int other = rng_.below(static_cast<int>(order.size()) - 1);
    prepare(order.back(), order[static_cast<std::size_t>(other)], true);
  }
}

void Match::completeCombat(std::vector<CombatResult> results) {
  if (phase_ != Phase::CombatInit || results.size() != setups_.size())
    throw std::logic_error("combat results do not belong to this round");
  phase_ = Phase::Combat;
  for (std::size_t i = 0; i < results.size(); ++i)
    battles_.push_back({setups_[i].pairing, std::move(results[i])});
  setups_.clear();
}

void Match::settleRound() {
  phase_ = Phase::Settlement;
  const auto alive = aliveSeats();
  std::vector<Fallen> fallen;

  const auto settle = [&](const Battle& b, int side) {
    const int seat = side == 0 ? b.pairing.seat0 : b.pairing.seat1;
    const int opponent = side == 0 ? b.pairing.seat1 : b.pairing.seat0;
    const int outcome = b.result.winner < 0 ? 0 : b.result.winner == side ? 1 : -1;
    results_.recordOutcome(seat, outcome);
    if (b.pairing.loot()) {
      at(seat).recordLootRound();
      at(seat).offer(lootOffer(round_, outcome > 0, player(seat).items(), rng_));
      settlements_.push_back({round_, seat, -1, false, outcome, 0, {}, 0});
      return;
    }
    const int damage = outcome > 0 ? 0 : lossDamage(round_, b.result);
    const int before = player(seat).health();
    at(seat).recordResult(outcome, damage);
    if (player(seat).health() <= 0) fallen.push_back({seat, player(seat).health(), before});
    settlements_.push_back({round_, seat, opponent, b.pairing.echo, outcome, damage, {}, 0});
  };
  for (const auto& b : battles_) {
    settle(b, 0);
    if (!b.pairing.echo && !b.pairing.loot()) settle(b, 1);
  }

  const auto leaves = [&](int seat, int place) {
    at(seat).place = place;
    results_.recordExit(seat, round_, player(seat).economy().level(), player(seat).crew());
  };
  for (const auto& [seat, place] : ResultManager::placeFallen(std::move(fallen), static_cast<int>(alive.size()))) {
    leaves(seat, place);
    at(seat).returnEverything(pool_);
  }
  const auto left = aliveSeats();
  if (left.size() == 1) leaves(left.front(), 1);

  for (auto& s : settlements_) {
    s.place = player(s.seat).place;
    if (s.place == 0) s.income = at(s.seat).collectIncome(round_ + 1);
  }
}

bool Match::humansAlive() const {
  return std::any_of(players_.begin(), players_.end(),
                     [](const Player& p) { return !p.isBot() && p.place == 0; });
}

bool Match::humansReady() const {
  return std::all_of(players_.begin(), players_.end(),
                     [](const Player& p) { return p.isBot() || p.place != 0 || p.ready; });
}

int Match::longestBattleTicks() const {
  int longest = 0;
  for (const auto& b : battles_) longest = std::max(longest, b.result.ticks);
  return longest;
}

int Match::nextToWatch(int seat, int watcher) const {
  if (player(seat).place == 0) return seat;
  int leader = -1;
  for (int s : aliveSeats())
    if (s != watcher && (leader < 0 || player(s).health() > player(leader).health())) leader = s;
  return leader < 0 ? seat : leader;
}

}  // namespace wf
