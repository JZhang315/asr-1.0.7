#include "coordinator/group_manager.hpp"

#include "net/util.hpp"

namespace wf {

const Group& GroupManager::create(const std::vector<AccountId>& members, const std::string& region) {
  std::string code;
  do code = randomToken(4); while (groups_.contains(code));
  Group& group = groups_[code];
  group.code = code;
  group.region = region;
  add(code, members);
  return groups_.at(code);
}

const Group* GroupManager::find(const std::string& code) const {
  const auto it = groups_.find(code);
  return it == groups_.end() ? nullptr : &it->second;
}

const Group* GroupManager::of(AccountId account) const {
  const auto it = codeOf_.find(account);
  return it == codeOf_.end() ? nullptr : find(it->second);
}

void GroupManager::add(const std::string& code, const std::vector<AccountId>& members) {
  Group& group = groups_.at(code);
  for (AccountId account : members) {
    group.members.push_back(account);
    codeOf_[account] = code;
  }
}

Group GroupManager::remove(AccountId account) {
  const auto it = codeOf_.find(account);
  if (it == codeOf_.end()) return {};
  Group& group = groups_.at(it->second);
  std::erase(group.members, account);
  codeOf_.erase(it);
  Group after = group;
  if (after.members.empty()) groups_.erase(after.code);
  return after;
}

void GroupManager::disband(const std::string& code) {
  const auto it = groups_.find(code);
  if (it == groups_.end()) return;
  for (AccountId account : it->second.members) codeOf_.erase(account);
  groups_.erase(it);
}

}  // namespace wf
