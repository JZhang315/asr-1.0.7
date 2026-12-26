#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>

#include "coordinator/profile_store.hpp"
#include "net/util.hpp"

namespace wf {

// The shared object cache: small versioned pieces of state (a profile, a party,
// a lobby, a place in the queue), each with an audience of accounts. The owner just
// states what an object looks like and who may see it; the cache works out who
// needs telling. Clients mirror their objects instead of tracking individual
// events, and get the full set again on login.
class SharedObjectCache {
 public:
  using Send = std::function<void(AccountId, const json::object&)>;
  explicit SharedObjectCache(Send send) : send_(std::move(send)) {}

  // Create or update. Newcomers to the audience get the object, those dropped
  // from it are told it is gone, the rest hear about it only if it changed.
  void share(const std::string& type, const std::string& id, json::object data, const std::set<AccountId>& audience);
  void destroy(const std::string& type, const std::string& id) { share(type, id, {}, {}); }

  json::object everythingFor(AccountId account) const;  // the login message
  std::size_t size() const { return objects_.size(); }

 private:
  using Key = std::pair<std::string, std::string>;  // type, id
  struct Entry {
    std::int64_t version = 0;
    json::object data;
    std::set<AccountId> audience;
  };
  static json::object describe(const Key& key, const Entry& entry);

  Send send_;
  std::map<Key, Entry> objects_;
  std::unordered_map<AccountId, std::set<Key>> visibleTo_;
};

}  // namespace wf
