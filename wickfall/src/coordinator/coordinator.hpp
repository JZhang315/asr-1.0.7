#pragma once
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "coordinator/authenticator.hpp"
#include "coordinator/backup.hpp"
#include "coordinator/group_manager.hpp"
#include "coordinator/matchmaker.hpp"
#include "coordinator/moderation.hpp"
#include "coordinator/monitor.hpp"
#include "coordinator/profile_store.hpp"
#include "coordinator/replay_store.hpp"
#include "coordinator/server_allocation.hpp"
#include "coordinator/session_manager.hpp"
#include "coordinator/shared_objects.hpp"
#include "net/address_guard.hpp"
#include "net/usage.hpp"

namespace wf {

struct CoordinatorConfig {
  std::string bind = "127.0.0.1";
  unsigned short port = 7000;
  std::string dataPath;
  std::string moderationPath;
  std::string backupFolder;
  std::chrono::seconds backupEvery{6 * 3600};
  std::size_t backupsKept = 28;
  std::string tlsCert;  // files in PEM format; without them nothing is encrypted
  std::string tlsKey;
  bool allowPlain = false;  // let players in who do not encrypt, although they could
  std::size_t maxClients = 10000;
  std::size_t maxUnknown = 100;  // connections per address that have not logged in yet
  milliseconds sessionGrace{90000};  // how long a party and lobby wait for someone to come back
  milliseconds queueGrace{15000};    // and a place in the queue, which is not served meanwhile
  std::optional<SteamAuthenticator::Config> steam;  // without it, logins are for development only
  Matchmaker::Config matchmaking;
  ServerAllocation::Config servers;
  ReplayStore::Config replays;
  std::optional<Monitor::Config> monitor;  // off without it
};

// Seconds from any origin, never going back.
double nowSeconds();

// The game coordinator: the long-lived service players log in to. This class
// takes player requests and connects the managers below, each of which looks
// after one concern and knows nothing of the others. It knows no game rules.
//
// Everything lasting that a player should know travels as a shared object, so the
// code here only ever says what is true now, never who needs to hear about it.
class Coordinator {
 public:
  Coordinator(asio::io_context& io, CoordinatorConfig config);
  unsigned short clientPort() const { return listener_.port(); }
  unsigned short nodePort() const { return servers_.port(); }
  unsigned short monitorPort() const { return monitor_ ? monitor_->port() : 0; }

 private:
  using ConnPtr = std::shared_ptr<LineConn>;
  struct Client {
    AccountId account = 0;  // once logged in
    bool authenticating = false;
    int failedLogins = 0;
    AddressGuard::Pass unknown;  // until logged in
  };
  using ClientPtr = std::shared_ptr<Client>;
  struct Reply {
    std::string_view error{};
    json::object body{};  // with an error: more about it
  };

  void acceptClient(tcp::socket socket);
  void onMessage(const ConnPtr& conn, const ClientPtr& client, const json::object& m);
  static void answer(const ConnPtr& conn, std::optional<std::int64_t> requestId, Reply reply);
  void login(const ConnPtr& conn, const ClientPtr& client, const json::object& m);
  Reply finishLogin(const ConnPtr& conn, Client& client, const AuthResult& who, Origin from);
  void spectate(const ConnPtr& conn, AccountId account, const json::object& m);
  Reply handle(AccountId account, std::string_view type, const json::object& m);
  Reply handleParty(AccountId account, std::string_view type, const json::object& m);
  Reply handleLobby(AccountId account, std::string_view type, const json::object& m);

  // Who acts when this player starts something: themselves, or their whole party
  // if they lead it. Fails if anyone involved is busy.
  std::string_view gather(AccountId account, std::vector<AccountId>& out) const;
  std::string_view busy(AccountId account) const;  // empty if free
  void leaveParty(AccountId account);
  void leaveLobby(AccountId account);
  void leaveQueue(AccountId account);  // takes the whole ticket out

  void startMatch(const std::string& lobbyCode);  // find the lobby a server
  void onRunning(const MatchRecord& match);
  void onVoid(const MatchRecord& match, std::string_view reason);
  void onResult(const MatchRecord& match, const std::vector<Placement>& placements, std::string_view replay);
  Reply replayPart(AccountId account, const json::object& m) const;
  Reply report(AccountId account, const json::object& m);
  bool playedTogether(AccountId a, AccountId b, const std::string& matchId) const;

  void shareProfile(AccountId account);
  void shareLastMatch(AccountId account, const std::string& matchId, json::object how);
  void forgetLastMatch(AccountId account, std::string_view matchId);
  void shareParty(const Group& party);
  void shareLobby(const Group& lobby);
  void dissolve(const MatchRecord& match);  // its lobby is over
  json::object describeMatch(const MatchRecord& match) const;
  json::object connectionInfo(const MatchRecord& match, AccountId account) const;
  json::object address(const MatchRecord& match) const;
  json::array describeMembers(const std::vector<AccountId>& members) const;
  json::object describeProfile(const Profile& p) const;

  void tick();
  bool inMaintenance() const;
  json::object serviceNotice() const;  // what all players should know now

  // For the monitor, see status.cpp and metrics.cpp.
  json::object status();
  json::array findProblems() const;
  Monitor::Sample sample();
  std::string metrics() const;

  // For operators, see operator.cpp.
  json::object desk() const;
  json::object act(const json::object& order);
  json::object describePlayer(const Profile& p) const;
  void shutOut(AccountId account);  // someone who has just been banned

  CoordinatorConfig config_;
  std::optional<TlsServer> tls_;
  ProfileStore profiles_;
  Moderation moderation_;
  Backup backup_;
  AddressGuard guard_;
  ReplayStore replays_;
  SessionManager sessions_;
  SharedObjectCache objects_;
  PartyManager parties_;
  LobbyManager lobbies_;
  Matchmaker matchmaker_;
  ServerAllocation servers_;
  std::unordered_map<std::string, std::string> lobbyOfMatch_;
  struct Ending {
    AccountId account;
    std::string match;
    Clock::time_point keptUntil;
  };
  std::deque<Ending> endings_;  // oldest first
  std::unordered_map<AccountId, std::string> lastMatch_;  // of those who have not confirmed how it ended
  std::unique_ptr<Authenticator> authenticator_;
  std::size_t clients_ = 0;
  Clock::time_point tidyAt_{};
  bool wasInMaintenance_ = false;
  asio::steady_timer timer_;
  Listener listener_;

  struct Counts {
    std::int64_t logins = 0;
    std::int64_t failedLogins = 0;
    std::int64_t matchesStarted = 0;
    std::int64_t matchesFinished = 0;
    std::map<std::string, std::int64_t> voided;  // by reason
  } counts_;
  std::deque<std::pair<std::int64_t, std::string>> voids_;  // when and why, recent ones only
  const Clock::time_point started_ = Clock::now();
  Rate cpuRate_{processCpuSeconds()};
  double cpu_ = 0;
  std::unique_ptr<Monitor> monitor_;
};

}  // namespace wf
