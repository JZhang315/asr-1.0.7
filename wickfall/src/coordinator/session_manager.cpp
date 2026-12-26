#include "coordinator/session_manager.hpp"

namespace wf {

bool SessionManager::isOutdated(AccountId account, const Origin& from) const {
  const auto it = sessions_.find(account);
  return it != sessions_.end() && from.isOlderThan(it->second.from);
}

void SessionManager::open(AccountId account, const ConnPtr& conn, Origin from) {
  Session& session = sessions_[account];
  if (session.conn && from.sameClient(session.from)) {
    session.conn->close();  // its own earlier link, which it has given up: nobody is left to tell
  } else if (session.conn) {
    session.conn->send(errorMessage("logged_in_elsewhere"));
    session.conn->closeAfterFlush();
  }
  session.conn = conn;
  session.from = std::move(from);
}

bool SessionManager::connectionLost(AccountId account, const ConnPtr& conn) {
  const auto it = sessions_.find(account);
  if (it == sessions_.end() || it->second.conn != conn) return false;
  it->second.conn.reset();
  it->second.lostAt = Clock::now();
  return true;
}

std::vector<AccountId> SessionManager::expire(Clock::time_point now, milliseconds grace) {
  const std::vector<AccountId> ended = offlineFor(now, grace);
  for (AccountId account : ended) sessions_.erase(account);
  return ended;
}

std::vector<AccountId> SessionManager::offlineFor(Clock::time_point now, milliseconds time) const {
  std::vector<AccountId> out;
  for (const auto& [account, session] : sessions_)
    if (!session.conn && now - session.lostAt >= time) out.push_back(account);
  return out;
}

bool SessionManager::isOnline(AccountId account) const {
  const auto it = sessions_.find(account);
  return it != sessions_.end() && it->second.conn;
}

std::pair<std::size_t, std::size_t> SessionManager::count() const {
  std::size_t online = 0;
  for (const auto& [account, session] : sessions_) online += session.conn != nullptr;
  return {online, sessions_.size() - online};
}

void SessionManager::send(AccountId account, const json::object& message) const {
  if (const auto it = sessions_.find(account); it != sessions_.end() && it->second.conn)
    it->second.conn->send(message);
}

void SessionManager::sendToAll(const json::object& message) const {
  const std::string line = LineConn::toLine(message);
  for (const auto& [account, session] : sessions_)
    if (session.conn) session.conn->sendLine(line);
}

void SessionManager::dismiss(AccountId account, const json::object& last) {
  const auto it = sessions_.find(account);
  if (it == sessions_.end() || !it->second.conn) return;
  it->second.conn->send(last);
  it->second.conn->closeAfterFlush();
  it->second.conn.reset();  // gone from now on, however long they take to hang up
  it->second.lostAt = Clock::now();
}

}  // namespace wf
