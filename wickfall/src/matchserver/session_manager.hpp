#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>

#include "matchserver/match_runner.hpp"
#include "net/address_guard.hpp"
#include "net/line_conn.hpp"

namespace wf {

// Player connections and reconnection, on the network thread. A ticket stands for
// one place in one match, as a player or a spectator, for as long as the match
// lasts: whoever presents it takes that place, replacing an older connection.
// Requests are validated here, before they cost a worker anything, and queued on
// the right match.
class MatchSessionManager {
 public:
  MatchSessionManager(asio::io_context& network, std::size_t maxClients, std::size_t maxUnknown, std::function<void()> onNoClients);

  void accept(tcp::socket socket, const TlsServer& tls, bool encryptedOnly);
  void addMatch(const std::shared_ptr<MatchRunner>& match);
  void removeMatch(const MatchRunner& match);
  // For players who were away when it ended: their tickets still get them this.
  void keepResult(const MatchRunner& match, const MatchRunner::Outcome& outcome);
  // Make `ticket` admit a spectator, replacing an earlier one of the same account.
  // Returns an error code, or empty.
  std::string_view addSpectator(const std::shared_ptr<MatchRunner>& match, std::int64_t account, int seat,
                                const std::string& ticket, std::size_t limit);
  // Out of the match for good, whether they play or watch: their tickets are worth nothing any more.
  void expel(const std::shared_ptr<MatchRunner>& match, std::int64_t account);
  std::size_t clients() const { return clients_; }

 private:
  struct Place {
    std::weak_ptr<MatchRunner> match;
    Participant who;
  };
  struct Session {
    Place place;
    std::shared_ptr<PlayerLink> link;  // set once the ticket checks out
    AddressGuard::Pass unknown;        // until then
  };
  void enter(const std::shared_ptr<LineConn>& conn, Session& session, const json::object& m);
  void onMessage(const std::shared_ptr<LineConn>& conn, Session& session, const json::object& m);

  asio::io_context& network_;
  std::size_t maxClients_;
  AddressGuard guard_;
  std::function<void()> onNoClients_;
  std::unordered_map<std::string, Place> tickets_;
  std::map<std::string, std::map<std::int64_t, std::string>> spectatorTickets_;  // by match, then account
  struct Farewell {
    std::string match;
    std::string lastMessage;
    ReplicationManager::NumberedLines roundResults;
    Clock::time_point until;
  };
  std::unordered_map<std::string, Farewell> farewells_;  // by ticket
  std::size_t clients_ = 0;
  const json::object catalog_;
};

}  // namespace wf
