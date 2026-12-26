#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "coordinator/profile_store.hpp"

namespace wf {

// A player, or a party that must stay together, waiting for a match.
struct QueueTicket {
  std::string id;
  std::vector<AccountId> members;
  int rating;  // average of the members
  std::string region;
  double joinedAt;  // seconds, any monotonic origin
};

// Groups queued tickets by region and rating. Pure logic: time is passed in.
class Matchmaker {
 public:
  struct Config {
    std::size_t seats = 8;
    double maxWait = 20;          // then start with whoever fits; bots fill the rest
    double baseSpread = 100;      // rating distance accepted immediately
    double spreadPerSecond = 25;  // and how fast it widens while waiting
  };
  explicit Matchmaker(Config config) : config_(config) {}

  void add(QueueTicket ticket);
  const QueueTicket* ticketOf(AccountId account) const;
  void remove(const std::string& ticketId);
  std::size_t size() const { return queue_.size(); }
  std::vector<AccountId> everyone() const {  // who waits, in no particular order
    std::vector<AccountId> out;
    for (const auto& [account, place] : placeOfAccount_) out.push_back(account);
    return out;
  }
  struct Waiting {
    int players = 0;
    double since = 0;  // when the first of them came, like QueueTicket::joinedAt
  };
  std::map<std::string, Waiting> waiting() const;  // by region

  // Remove and return up to maxGroups groups ready to play in a region. Tickets that are
  // not `available`, if that is given, keep their place but are passed over.
  using Available = std::function<bool(const QueueTicket&)>;
  std::vector<std::vector<QueueTicket>> poll(const std::string& region, double now, int maxGroups,
                                             const Available& available = {});

 private:
  using Place = std::uint64_t;  // lower ones have waited longer
  using ByRating = std::map<int, std::set<Place>>;
  std::vector<Place> gather(Place seed, double spread, const ByRating& waiting) const;
  std::size_t peopleIn(const std::vector<Place>& group) const;

  Config config_;
  std::map<Place, QueueTicket> queue_;
  std::unordered_map<std::string, Place> placeOf_;         // by ticket id
  std::unordered_map<AccountId, Place> placeOfAccount_;
  Place next_ = 0;
};

}  // namespace wf
