#pragma once
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "matchserver/session_manager.hpp"
#include "matchserver/match_runner.hpp"
#include "net/line_conn.hpp"
#include "net/usage.hpp"

namespace wf {

struct MatchServerConfig {
  std::string nodeId;
  std::string region = "local";
  std::string bind = "127.0.0.1";
  unsigned short port = 0;
  std::string publicHost = "127.0.0.1";  // what clients are told to connect to
  int capacity = 200;
  std::size_t workers = 4;
  std::size_t maxSpectators = 32;  // per match
  std::string coordinatorHost = "127.0.0.1";
  std::string coordinatorPort = "7001";
  std::string nodeSecret;
  bool coordinatorTls = false;  // encrypt the link to it, and check its certificate
  std::string coordinatorCa;    // who has signed that, if not someone the system knows
  std::size_t maxUnknown = 100;  // connections per address that have not shown a ticket yet
  MatchTiming timing;
};

// One match server process. Dials the coordinator, hosts the matches it is
// given, and lets in players holding a ticket for one of them. If the
// coordinator goes away, matches carry on and results are kept until it is back.
//
// Threads: one runs all networking and this class; a pool of workers shared by
// every match runs the matches and their combat.
class MatchServer {
 public:
  // `stop`: called when it was told to drain, and nothing is left to do.
  MatchServer(asio::io_context& io, MatchServerConfig config, std::function<void()> stop);
  ~MatchServer();
  unsigned short port() const { return listener_.port(); }

  // Take no new matches, and stop once the last one is finished and reported.
  void drain();

 private:
  void connectToCoordinator();
  void retryLater();
  void registerWithCoordinator();
  void onCoordinatorMessage(const json::object& m);
  void onAllocate(const json::object& m);
  void onAdmitSpectator(const json::object& m);
  void onMatchFinished(const std::string& matchId, std::optional<MatchRunner::Outcome> outcome);
  void dropMatch(const std::string& matchId);
  void heartbeat();
  json::object load();  // since the last time
  void checkDrained();
  void reportResults();

  asio::io_context& io_;
  MatchServerConfig config_;
  const std::string instance_ = randomToken(8);
  const TlsServer tls_ = TlsServer::selfSigned();  // players learn its fingerprint from the coordinator
  std::optional<TlsClient> coordinatorTls_;
  bool encryptedOnly_ = false;  // the coordinator says so
  asio::thread_pool workers_;  // outlives the matches below, which hold timers on it
  std::map<std::string, std::shared_ptr<MatchRunner>> matches_;
  MatchSessionManager players_;
  struct Unreported {
    json::object result;
    json::array seats;
  };
  std::map<std::string, Unreported> unreported_;
  std::set<std::string> underWay_;  // of these, sent and not acknowledged yet
  bool record_ = false;  // the coordinator wants replays
  std::shared_ptr<LineConn> coordinator_;
  tcp::resolver resolver_;
  asio::steady_timer retryTimer_;
  asio::steady_timer heartbeatTimer_;
  std::chrono::milliseconds backoff_{500};
  const Clock::time_point started_ = Clock::now();
  std::shared_ptr<Stopwatches> waits_ = std::make_shared<Stopwatches>();
  Rate networkCpu_{threadCpuSeconds()}, workerCpu_{processCpuSeconds() - threadCpuSeconds()}, requests_, sent_;
  bool registered_ = false;
  std::function<void()> stop_;
  bool draining_ = false;
  Listener listener_;
};

}  // namespace wf
