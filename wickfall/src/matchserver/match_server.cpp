#include "matchserver/match_server.hpp"

#include <algorithm>
#include <cmath>

#include "matchserver/game_json.hpp"

namespace wf {
namespace {

constexpr std::chrono::seconds kHeartbeat{2};
constexpr milliseconds kMinBackoff{500};
constexpr milliseconds kMaxBackoff{8000};
constexpr std::size_t kMostListed = 1000;
constexpr std::size_t kReportedAtOnce = 8;
constexpr std::size_t kLargestReplay = 640 * 1024;  // as text it has to fit into one message between servers

json::array seatsJson(const MatchRunner& match) {
  json::array seats;
  for (const auto& s : match.seats()) seats.push_back(json::object{{"account", s.account}, {"ticket", s.ticket}});
  return seats;
}

}  // namespace

MatchServer::MatchServer(asio::io_context& io, MatchServerConfig config, std::function<void()> stop)
    : io_(io),
      config_(std::move(config)),
      workers_(config_.workers),
      // Room for every seat, plus reconnects and strangers without a ticket.
      players_(io, static_cast<std::size_t>(config_.capacity) * (kSeats * 2 + config_.maxSpectators),
               config_.maxUnknown, [this] { checkDrained(); }),
      resolver_(io),
      retryTimer_(io),
      heartbeatTimer_(io),
      stop_(std::move(stop)),
      listener_(io, config_.bind, config_.port, [this](tcp::socket s) { players_.accept(std::move(s), tls_, encryptedOnly_); }) {
  if (config_.coordinatorTls) coordinatorTls_.emplace(config_.coordinatorCa);
  connectToCoordinator();
}

MatchServer::~MatchServer() {
  workers_.stop();
  workers_.join();
}

// ---------------------------------------------------------------- coordinator link

void MatchServer::connectToCoordinator() {
  resolver_.async_resolve(
      config_.coordinatorHost, config_.coordinatorPort,
      [this](boost::system::error_code ec, tcp::resolver::results_type endpoints) {
        if (ec == asio::error::operation_aborted) return;
        if (ec) return retryLater();
        auto socket = std::make_shared<tcp::socket>(io_);
        asio::async_connect(*socket, endpoints, [this, socket](boost::system::error_code connectError, const tcp::endpoint&) {
          if (connectError) return retryLater();
          coordinator_ = std::make_shared<LineConn>(std::move(*socket), LineConn::internalLimits());
          if (coordinatorTls_) coordinator_->encrypt(*coordinatorTls_, config_.coordinatorHost);
          coordinator_->start([this](const json::object& m) { onCoordinatorMessage(m); },
                              [this] {
                                if (registered_) logLine("lost the coordinator; matches continue");
                                registered_ = false;
                                coordinator_.reset();
                                heartbeatTimer_.cancel();
                                retryLater();
                              });
          registerWithCoordinator();
        });
      });
}

void MatchServer::retryLater() {
  retryTimer_.expires_after(backoff_);
  backoff_ = std::min(backoff_ * 2, kMaxBackoff);
  retryTimer_.async_wait([this](boost::system::error_code ec) {
    if (!ec) connectToCoordinator();
  });
}

void MatchServer::registerWithCoordinator() {
  json::array matches;
  for (const auto& [id, match] : matches_) matches.push_back(json::object{{"match", id}, {"seats", seatsJson(*match)}});
  for (const auto& [id, u] : unreported_) matches.push_back(json::object{{"match", id}, {"seats", u.seats}});
  coordinator_->send({{"op", "register"},
                      {"secret", config_.nodeSecret},
                      {"node", config_.nodeId},
                      {"instance", instance_},
                      {"region", config_.region},
                      {"host", config_.publicHost},
                      {"port", port()},
                      {"fingerprint", tls_.fingerprint()},
                      {"capacity", config_.capacity},
                      {"draining", draining_},
                      {"matches", std::move(matches)}});
}

void MatchServer::heartbeat() {
  if (!coordinator_) return;
  json::array matches;
  for (const auto& [id, match] : matches_) {
    if (matches.size() == kMostListed) break;  // enough to look at, and the message stays short
    const MatchRunner::Glance g = match->glance();
    matches.push_back(json::object{{"match", id},
                                   {"round", g.round},
                                   {"phase", g.round == 0 ? "waiting" : phaseName(g.phase)},
                                   {"connected", g.connected},
                                   {"alive", g.alive},
                                   {"spectators", g.spectators}});
  }
  coordinator_->send({{"op", "heartbeat"}, {"load", load()}, {"matches", std::move(matches)}});
  heartbeatTimer_.expires_after(kHeartbeat);
  heartbeatTimer_.async_wait([this](boost::system::error_code ec) {
    if (!ec) heartbeat();
  });
}

json::object MatchServer::load() {
  const auto rounded = [](double v, double steps) { return std::round(v * steps) / steps; };
  // The network thread, which is this one, fills up before the others do: worth telling apart.
  const double network = threadCpuSeconds();
  const double networkShare = networkCpu_.next(network);
  const double workerShare = workerCpu_.next(processCpuSeconds() - network) / static_cast<double>(config_.workers);
  int players = 0, spectators = 0;
  for (const auto& [id, match] : matches_) {
    const MatchRunner::Glance g = match->glance();
    players += g.connected;
    spectators += g.spectators;
  }
  const NetTotals& net = netTotals();
  return {{"players", players},
          {"spectators", spectators},
          {"network", rounded(networkShare, 1000)},
          {"workers", rounded(workerShare, 1000)},
          {"threads", config_.workers},
          {"memory_mb", rounded(memoryMb(), 10)},
          {"requests", rounded(requests_.next(static_cast<double>(net.received.load())), 10)},
          {"sent_kb", rounded(sent_.next(static_cast<double>(net.sentBytes.load())) / 1024, 10)},
          {"dropped", net.dropped.load()},
          {"wait_ms", rounded(waits_->takeMs(0.99), 1000)},
          {"uptime_s", std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - started_).count()}};
}

void MatchServer::onCoordinatorMessage(const json::object& m) {
  const std::string op = getString(m, "op", 32).value_or("");
  const std::string matchId = getString(m, "match", 64).value_or("");
  if (op == "registered") {
    logLine("registered with the coordinator");
    registered_ = true;
    backoff_ = kMinBackoff;
    record_ = getBool(m, "replays", false);
    encryptedOnly_ = getBool(m, "encrypted_only", false);
    heartbeat();
    underWay_.clear();
    reportResults();
  } else if (op == "rejected") {
    logLine("another match server named " + config_.nodeId + " is connected; give each its own --node. Trying again");
    backoff_ = kMaxBackoff;
  } else if (op == "allocate") {
    onAllocate(m);
  } else if (op == "expel") {
    const auto account = getInt(m, "account");
    if (const auto it = matches_.find(matchId); it != matches_.end() && account) players_.expel(it->second, *account);
  } else if (op == "drain") {
    if (!draining_) drain();
  } else if (op == "admit_spectator") {
    onAdmitSpectator(m);
  } else if (op == "cancel" || op == "result_ack") {
    if (op == "cancel") dropMatch(matchId);
    unreported_.erase(matchId);
    underWay_.erase(matchId);
    reportResults();
    checkDrained();
  }
}

void MatchServer::onAllocate(const json::object& m) {
  const std::string id = getString(m, "match", 64).value_or("");
  const auto refuse = [&](std::string_view reason) {
    coordinator_->send({{"op", "refused"}, {"match", id}, {"reason", reason}});
  };
  if (draining_) return refuse("draining");
  if (static_cast<int>(matches_.size()) >= config_.capacity) return refuse("full");
  if (id.empty() || matches_.contains(id)) return refuse("bad_request");

  std::vector<HostedSeat> seats;
  if (const json::value* list = m.if_contains("seats"); list != nullptr && list->is_array())
    for (const auto& entry : list->get_array()) {
      if (!entry.is_object()) return refuse("bad_request");
      const json::object& o = entry.get_object();
      const auto account = getInt(o, "account");
      const auto name = getString(o, "name", 64);
      const auto ticket = getString(o, "ticket", 128);
      if (!account || !name || !ticket || ticket->empty()) return refuse("bad_request");
      seats.push_back({*account, *name, *ticket});
    }
  if (seats.empty() || seats.size() > kSeats) return refuse("bad_request");

  auto match = std::make_shared<MatchRunner>(
      workers_, id, std::move(seats), config_.timing,
      [this](const std::string& matchId, std::optional<MatchRunner::Outcome> outcome) {  // on a worker
        asio::post(io_, [this, matchId, outcome = std::move(outcome)]() mutable {
          onMatchFinished(matchId, std::move(outcome));
        });
      },
      waits_, record_);
  matches_[id] = match;
  players_.addMatch(match);
  match->open();
  coordinator_->send({{"op", "allocated"}, {"match", id}});
}

void MatchServer::onAdmitSpectator(const json::object& m) {
  const auto ticket = getString(m, "ticket", 128);
  const auto account = getInt(m, "account");  // who wants to watch
  const auto target = getInt(m, "watch");     // and whom
  if (!ticket || ticket->empty() || !account || !target) return;
  std::string_view error = "no_such_match";
  if (const auto it = matches_.find(getString(m, "match", 64).value_or("")); it != matches_.end()) {
    const auto& seats = it->second->seats();
    for (int s = 0; s < static_cast<int>(seats.size()); ++s)
      if (seats[static_cast<std::size_t>(s)].account == *target)
        error = players_.addSpectator(it->second, *account, s, *ticket, config_.maxSpectators);
  }
  json::object answer{{"op", "spectator"}, {"ticket", *ticket}};
  if (!error.empty()) answer["error"] = error;
  coordinator_->send(answer);
}

void MatchServer::onMatchFinished(const std::string& id, std::optional<MatchRunner::Outcome> outcome) {
  const auto it = matches_.find(id);
  if (it == matches_.end()) return;  // cancelled just as it finished
  if (outcome) players_.keepResult(*it->second, *outcome);
  if (outcome && !outcome->replay.empty()) {
    if (outcome->replay.size() <= kLargestReplay) outcome->report["replay"] = toBase64(outcome->replay);
    else logLine("match " + id + ": the replay is too long to keep", Level::Warning);
  }
  unreported_[id] = {outcome ? std::move(outcome->report) : json::object{{"op", "failed"}, {"match", id}},
                     seatsJson(*it->second)};
  dropMatch(id);
  reportResults();
}

// Kept until acknowledged, and sent again after every reconnect. Only a few at a time: with their
// replays they are large, and after a long time without a coordinator there can be many.
void MatchServer::reportResults() {
  if (!registered_) return;
  for (const auto& [id, u] : unreported_) {
    if (underWay_.size() >= kReportedAtOnce) return;
    if (underWay_.insert(id).second) coordinator_->send(u.result);
  }
}

void MatchServer::dropMatch(const std::string& matchId) {
  const auto it = matches_.find(matchId);
  if (it == matches_.end()) return;
  players_.removeMatch(*it->second);
  it->second->cancel();  // no-op if it is already over
  matches_.erase(it);
}

void MatchServer::drain() {
  draining_ = true;
  logLine("draining: " + std::to_string(matches_.size()) + " matches left");
  if (registered_) coordinator_->send({{"op", "draining"}});
  checkDrained();
}

void MatchServer::checkDrained() {
  if (!draining_ || !matches_.empty() || !unreported_.empty()) return;
  listener_.stop();  // kept open until now so players could still reconnect
  // Closing connections finish or time out within seconds, so players get to
  // read their final standings before the process goes away.
  if (players_.clients() == 0) stop_();
}

}  // namespace wf
