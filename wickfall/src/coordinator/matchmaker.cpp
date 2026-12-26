#include "coordinator/matchmaker.hpp"

#include <iterator>

namespace wf {
namespace {
// With many large parties around, someone could look at the whole queue without finding
// one that fits. The nearest few are enough; there is another try in a moment.
constexpr int kLookedAt = 200;
}  // namespace

void Matchmaker::add(QueueTicket ticket) {
  const Place place = next_++;
  placeOf_[ticket.id] = place;
  for (AccountId account : ticket.members) placeOfAccount_[account] = place;
  queue_.emplace(place, std::move(ticket));
}

const QueueTicket* Matchmaker::ticketOf(AccountId account) const {
  const auto it = placeOfAccount_.find(account);
  return it == placeOfAccount_.end() ? nullptr : &queue_.at(it->second);
}

void Matchmaker::remove(const std::string& ticketId) {
  const auto it = placeOf_.find(ticketId);
  if (it == placeOf_.end()) return;
  const auto ticket = queue_.find(it->second);
  for (AccountId account : ticket->second.members) placeOfAccount_.erase(account);
  queue_.erase(ticket);
  placeOf_.erase(it);
}

std::map<std::string, Matchmaker::Waiting> Matchmaker::waiting() const {
  std::map<std::string, Waiting> out;
  for (const auto& [place, ticket] : queue_) {  // oldest first
    Waiting& w = out[ticket.region];
    if (w.players == 0) w.since = ticket.joinedAt;
    w.players += static_cast<int>(ticket.members.size());
  }
  return out;
}

std::size_t Matchmaker::peopleIn(const std::vector<Place>& group) const {
  std::size_t people = 0;
  for (Place place : group) people += queue_.at(place).members.size();
  return people;
}

// The seed and those closest to it in rating, passing over parties too large for the seats
// still open. Among equals, whoever has waited longest comes first.
std::vector<Matchmaker::Place> Matchmaker::gather(Place seed, double spread, const ByRating& waiting) const {
  const int rating = queue_.at(seed).rating;
  std::vector<Place> group{seed};
  std::size_t filled = queue_.at(seed).members.size();
  auto above = waiting.lower_bound(rating);  // this and what follows is yet to be looked at,
  auto below = above;                        // and so is everything before this
  int lookedAt = 0;
  while (filled < config_.seats && lookedAt < kLookedAt) {
    const bool up = above != waiting.end() && above->first - rating <= spread;
    const bool down = below != waiting.begin() && rating - std::prev(below)->first <= spread;
    if (!up && !down) break;
    const bool upIsNearer = up && (!down || above->first - rating <= rating - std::prev(below)->first);
    const auto& [_, places] = upIsNearer ? *above++ : *--below;
    for (Place place : places) {
      if (place == seed) continue;
      if (filled == config_.seats || lookedAt++ == kLookedAt) break;
      const std::size_t size = queue_.at(place).members.size();
      if (filled + size > config_.seats) continue;
      group.push_back(place);
      filled += size;
    }
  }
  return group;
}

std::vector<std::vector<QueueTicket>> Matchmaker::poll(const std::string& region, double now, int maxGroups,
                                                       const Available& available) {
  std::vector<std::vector<QueueTicket>> groups;
  if (maxGroups <= 0) return groups;
  ByRating waiting;
  std::vector<Place> seeds;
  for (const auto& [place, ticket] : queue_)
    if (ticket.region == region && (!available || available(ticket))) {
      waiting[ticket.rating].insert(place);
      seeds.push_back(place);
    }
  // The longest-waiting ticket sets the window, so nobody is starved by a steady flow
  // of better-matched newcomers.
  for (Place seed : seeds) {
    if (static_cast<int>(groups.size()) == maxGroups) break;
    const auto it = queue_.find(seed);
    if (it == queue_.end()) continue;  // in one of the groups already
    const double waited = now - it->second.joinedAt;
    const std::vector<Place> group = gather(seed, config_.baseSpread + config_.spreadPerSecond * waited, waiting);
    if (peopleIn(group) < config_.seats && waited < config_.maxWait) continue;
    auto& tickets = groups.emplace_back();
    for (Place place : group) {
      tickets.push_back(queue_.at(place));
      const auto level = waiting.find(tickets.back().rating);
      level->second.erase(place);
      if (level->second.empty()) waiting.erase(level);
      remove(tickets.back().id);
    }
  }
  return groups;
}

}  // namespace wf
