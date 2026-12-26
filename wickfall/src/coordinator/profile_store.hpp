#pragma once
#include <cstdint>
#include <deque>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "coordinator/journal.hpp"

namespace wf {

using AccountId = std::int64_t;

struct RecentMatch {
  std::string match;
  int place;
  int delta;
  std::int64_t endedAt;  // unix seconds
};

struct Profile {
  AccountId id = 0;
  std::string name;
  std::string identity;  // how they prove who they are, see Authenticator
  int rating = 1000;
  int peak = 1000;
  int games = 0;
  int wins = 0;
  int topFours = 0;
  int xp = 0;   // lifetime total; the level follows from it
  int wax = 0;  // currency
  std::deque<RecentMatch> recent;  // newest first
};

// Player profiles, kept in memory and in a Journal. This is the seam where a real
// database goes.
class ProfileStore {
 public:
  explicit ProfileStore(std::string path);  // empty path: memory only

  const Profile& create(std::string name, std::string identity);
  const Profile* find(AccountId id) const;
  const Profile* findByIdentity(const std::string& identity) const;
  std::vector<const Profile*> leaders(std::size_t count) const;  // best first; must have played
  std::size_t size() const { return profiles_.size(); }
  void rename(AccountId id, std::string name);
  // For operators: an account number, a Steam id, or part of a name. Looks through everyone.
  std::vector<const Profile*> search(std::string_view text, std::size_t most) const;

  struct Change {
    AccountId account;
    int delta;
    int place;
    int xp;
    int wax;
  };
  // Record that a match is over and apply its outcome as one write. Returns
  // false, changing nothing, if that match was already closed, so a result
  // delivered twice counts once.
  bool closeMatch(const std::string& matchId, const std::vector<Change>& changes, std::int64_t endedAt);
  bool isClosed(const std::string& matchId) const { return closed_.contains(matchId); }

 private:
  void load(const json::object& line);
  void put(Profile profile);
  void apply(const std::string& matchId, const Change& change, std::int64_t endedAt);
  void rememberClosed(const std::string& matchId);

  Journal journal_;
  std::unordered_map<AccountId, Profile> profiles_;
  std::unordered_map<std::string, AccountId> byIdentity_;
  std::set<std::pair<int, AccountId>> ladder_;  // (-rating, id) of everyone who has played
  std::unordered_set<std::string> closed_;
  std::deque<std::string> closedOrder_;
  AccountId nextId_ = 1;
};

}  // namespace wf
