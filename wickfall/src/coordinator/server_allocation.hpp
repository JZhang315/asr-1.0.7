#pragma once
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "coordinator/node_registry.hpp"
#include "coordinator/profile_store.hpp"
#include "net/line_conn.hpp"

namespace wf {

struct MatchSeat {
  AccountId account;
  std::string ticket;
};

// A match as the coordinator sees it: who is in it and which server runs it.
struct MatchRecord {
  enum class State { Allocating, Running };
  std::string id;
  std::string region;
  std::string node;  // empty while no server is assigned
  std::string host;  // where players connect, once running
  int port = 0;
  std::string fingerprint;  // of the server's certificate
  State state = State::Allocating;
  std::vector<MatchSeat> seats;  // people only; the match server adds bots
  std::set<std::string> tried;
  Clock::time_point deadline;
  Clock::time_point since = Clock::now();
  struct Glance {  // as its server last described it
    int round = 0;
    std::string phase;
    int connected = 0;
    int alive = 0;
    int spectators = 0;
  } glance;
};

struct Placement {
  AccountId account;
  int place;
};

// Talks to the match servers: tracks which are up, places each match on one,
// retries elsewhere when that fails, and recovers when either side restarts.
class ServerAllocation {
 public:
  struct Config {
    std::string bind = "127.0.0.1";
    unsigned short port = 7001;
    std::string secret;
    bool wantsReplays = false;
    const TlsServer* tls = nullptr;  // for servers that want to encrypt the link
    bool encryptedOnly = false;      // match servers must turn away players who do not encrypt
    milliseconds allocationTimeout{5000};
    milliseconds nodeGrace{30000};  // how long a match may outlive its server's link
  };
  // What the rest of the coordinator provides and hears back.
  struct Hooks {
    std::function<std::optional<std::string>(AccountId)> nameOf;
    std::function<bool(const std::string& matchId)> isClosed;
    std::function<void(const MatchRecord&)> onRunning;
    std::function<void(const MatchRecord&, std::string_view reason)> onVoid;
    std::function<void(const MatchRecord&, const std::vector<Placement>&, std::string_view replay)> onResult;
  };
  ServerAllocation(asio::io_context& io, Config config, Hooks hooks);

  unsigned short port() const { return listener_.port(); }
  const MatchRecord& create(const std::vector<AccountId>& accounts, const std::string& region);
  void place(const std::string& matchId);  // ends in onRunning or onVoid
  const MatchRecord* matchOf(AccountId account) const;
  // Ask the server running a player's match to let someone watch. `done` gets an
  // error code, or empty and the ticket to connect with. May be called later.
  using Admitted = std::function<void(std::string_view error, const std::string& ticket)>;
  void admitSpectator(const MatchRecord& match, AccountId spectator, AccountId watched, Admitted done);
  std::map<std::string, int> regions() const { return registry_.regions(); }

  // For operators.
  bool cancel(const std::string& matchId, std::string_view reason);  // false if there is no such match
  void expel(const MatchRecord& match, AccountId account);           // out of the match, and not back in
  bool drain(const std::string& nodeId);  // the server finishes its matches and then exits; false if not connected
  void tick();

  // For monitoring.
  const std::map<std::string, Node>& nodes() const { return registry_.all(); }
  const std::map<std::string, MatchRecord>& matches() const { return matches_; }
  std::map<std::string, double> takePeakWaits();  // by server, since the last time

 private:
  using ConnPtr = std::shared_ptr<LineConn>;
  void acceptNode(tcp::socket socket);
  void onMessage(const ConnPtr& conn, std::string& nodeId, const json::object& m);
  void registerNode(const ConnPtr& conn, std::string& nodeId, const json::object& m);
  void onClosed(const ConnPtr& conn, const std::string& nodeId);
  void onHeartbeat(const std::string& nodeId, const json::object& m);
  void onAnswer(const std::string& nodeId, bool accepted, const std::string& matchId);
  void onResult(const std::string& nodeId, const std::string& matchId, const json::object& m);
  void allocate(MatchRecord& match);
  void assign(MatchRecord& match, const std::string& node);  // keeps load counts right
  std::optional<MatchRecord> take(const std::string& matchId);
  void abandon(const std::string& matchId, std::string_view reason);
  void sendTo(const std::string& nodeId, const json::object& message);
  void settleAdmission(const std::string& ticket, std::string_view error);

  Config config_;
  Hooks hooks_;
  NodeRegistry registry_;
  std::map<std::string, ConnPtr> conns_;
  std::map<std::string, Clock::time_point> lostAt_;
  std::map<std::string, MatchRecord> matches_;
  std::unordered_map<AccountId, std::string> matchOf_;
  struct Admission {
    std::string node;
    Clock::time_point deadline;
    Admitted done;
  };
  std::map<std::string, Admission> admissions_;  // by ticket, waiting for the server's answer
  Listener listener_;
};

}  // namespace wf
