#include "coordinator/shared_objects.hpp"

#include "net/messages.hpp"

namespace wf {

json::object SharedObjectCache::describe(const Key& key, const Entry& entry) {
  return {{"type", key.first}, {"id", key.second}, {"version", entry.version}, {"data", entry.data}};
}

void SharedObjectCache::share(const std::string& type, const std::string& id, json::object data,
                              const std::set<AccountId>& audience) {
  const Key key{type, id};
  const auto existing = objects_.find(key);
  if (existing == objects_.end() && audience.empty()) return;
  Entry& entry = objects_[key];

  const std::set<AccountId> before = std::exchange(entry.audience, audience);
  for (AccountId account : before) {
    if (audience.contains(account)) continue;
    auto& visible = visibleTo_[account];
    visible.erase(key);
    if (visible.empty()) visibleTo_.erase(account);
    send_(account, {{"msg", wire::SharedObjectRemoved}, {"type", type}, {"id", id}});
  }
  if (audience.empty()) {
    objects_.erase(key);
    return;
  }

  const bool changed = entry.version == 0 || entry.data != data;
  if (changed) {
    entry.data = std::move(data);
    ++entry.version;
  }
  json::object message = describe(key, entry);
  message["msg"] = wire::SharedObjectChanged;
  for (AccountId account : audience) {
    const bool isNew = visibleTo_[account].insert(key).second;
    if (isNew || changed) send_(account, message);
  }
}

json::object SharedObjectCache::everythingFor(AccountId account) const {
  json::array objects;
  if (const auto it = visibleTo_.find(account); it != visibleTo_.end())
    for (const Key& key : it->second) objects.push_back(describe(key, objects_.at(key)));
  return {{"msg", wire::SharedObjects}, {"objects", std::move(objects)}};
}

}  // namespace wf
