#pragma once
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "coordinator/profile_store.hpp"

namespace wf {

// Players gathered under a join code. The first member leads; if they go, the
// next one takes over, and an empty group disappears.
struct Group {
  std::string code;
  std::vector<AccountId> members;  // in joining order
  // Lobbies only:
  enum class State { Open, Starting, Playing };  // waiting for its host, for a server, or under way
  std::string region;
  State state = State::Open;
  bool matchmade = false;  // put together by the matchmaker
  AccountId leader() const { return members.front(); }
};

// Bookkeeping shared by the party manager and the lobby manager. An account is
// in at most one group per manager. No networking.
class GroupManager {
 public:
  explicit GroupManager(std::size_t capacity) : capacity_(capacity) {}

  const Group& create(const std::vector<AccountId>& members, const std::string& region = {});
  const Group* find(const std::string& code) const;
  const Group* of(AccountId account) const;
  bool fits(const Group& group, std::size_t more) const { return group.members.size() + more <= capacity_; }
  void add(const std::string& code, const std::vector<AccountId>& members);  // needs fits()
  Group remove(AccountId account);  // the group as it is afterwards; may have no members
  void disband(const std::string& code);
  std::size_t capacity() const { return capacity_; }
  std::size_t size() const { return groups_.size(); }

 protected:
  Group& edit(const std::string& code) { return groups_.at(code); }

 private:
  std::size_t capacity_;
  std::map<std::string, Group> groups_;
  std::unordered_map<AccountId, std::string> codeOf_;
};

// A party queues and enters lobbies as one unit, and stays together afterwards.
class PartyManager : public GroupManager {
 public:
  PartyManager() : GroupManager(4) {}
};

// A lobby is the set of players of one match, from before it has a server until it
// is over. Friends open one with a code; the matchmaker makes one for every group.
class LobbyManager : public GroupManager {
 public:
  LobbyManager() : GroupManager(8) {}
  const Group& createMatchmade(const std::vector<AccountId>& members, const std::string& region) {
    const std::string code = create(members, region).code;
    edit(code).matchmade = true;
    return *find(code);
  }
  const Group& setState(const std::string& code, Group::State state) {
    edit(code).state = state;
    return *find(code);
  }
};

}  // namespace wf
