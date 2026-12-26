#pragma once
#include <memory>
#include <unordered_map>
#include <vector>

#include "coordinator/profile_store.hpp"
#include "net/line_conn.hpp"

namespace wf {

// Which accounts are connected, and how. A session outlives its connection for a
// while, so a dropped link does not cost a player their party or lobby.
class SessionManager {
 public:
  using ConnPtr = std::shared_ptr<LineConn>;

  // Whether the same client has logged in again since it sent this, see Origin.
  bool isOutdated(AccountId account, const Origin& from) const;
  // Attach a connection, replacing any older one of the same account.
  void open(AccountId account, const ConnPtr& conn, Origin from);
  // Returns true if this was the account's current connection.
  bool connectionLost(AccountId account, const ConnPtr& conn);
  // Sessions without a connection for longer than `grace`; these are ended.
  std::vector<AccountId> expire(Clock::time_point now, milliseconds grace);
  std::vector<AccountId> offlineFor(Clock::time_point now, milliseconds time) const;  // at least that long

  bool exists(AccountId account) const { return sessions_.contains(account); }
  bool isOnline(AccountId account) const;
  std::pair<std::size_t, std::size_t> count() const;  // online, and expected back
  void send(AccountId account, const json::object& message) const;  // dropped if offline
  void sendToAll(const json::object& message) const;
  void dismiss(AccountId account, const json::object& last);  // tell them why, and hang up

 private:
  struct Session {
    ConnPtr conn;  // null while disconnected
    Clock::time_point lostAt;
    Origin from;  // of the latest connection
  };
  std::unordered_map<AccountId, Session> sessions_;
};

}  // namespace wf
