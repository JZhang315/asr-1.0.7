#include "coordinator/server_allocation.hpp"

#include <algorithm>

namespace wf {

ServerAllocation::ServerAllocation(asio::io_context& io, Config config, Hooks hooks)
    : config_(std::move(config)),
      hooks_(std::move(hooks)),
      listener_(io, config_.bind, config_.port, [this](tcp::socket s) { acceptNode(std::move(s)); }) {}

// ---------------------------------------------------------------- placement

const MatchRecord& ServerAllocation::create(const std::vector<AccountId>& accounts, const std::string& region) {
  MatchRecord match;
  match.id = randomToken(8);
  match.region = region;
  for (AccountId account : accounts) {
    match.seats.push_back({account, randomToken(16)});
    matchOf_[account] = match.id;
  }
  const std::string id = match.id;
  return matches_.emplace(id, std::move(match)).first->second;
}

void ServerAllocation::place(const std::string& matchId) { allocate(matches_.at(matchId)); }

const MatchRecord* ServerAllocation::matchOf(AccountId account) const {
  const auto it = matchOf_.find(account);
  return it == matchOf_.end() ? nullptr : &matches_.at(it->second);
}

void ServerAllocation::assign(MatchRecord& match, const std::string& node) {
  if (Node* old = registry_.find(match.node)) --old->load;
  match.node = node;
  if (Node* now = registry_.find(node)) {
    ++now->load;
    match.host = now->host;
    match.port = now->port;
    match.fingerprint = now->fingerprint;
  }
}

// Offer the match to the best server not tried yet. Ends in `allocated`,
// `refused` or a timeout; the last two come back here.
void ServerAllocation::allocate(MatchRecord& match) {
  const auto node = registry_.pick(match.region, match.tried);
  if (!node) return abandon(std::string(match.id), "no_servers");
  assign(match, *node);
  match.tried.insert(*node);
  match.deadline = Clock::now() + config_.allocationTimeout;
  json::array seats;
  for (const auto& s : match.seats)
    seats.push_back(json::object{
        {"account", s.account}, {"name", hooks_.nameOf(s.account).value_or("?")}, {"ticket", s.ticket}});
  sendTo(*node, {{"op", "allocate"}, {"match", match.id}, {"seats", std::move(seats)}});
}

std::optional<MatchRecord> ServerAllocation::take(const std::string& matchId) {
  const auto it = matches_.find(matchId);
  if (it == matches_.end()) return std::nullopt;
  if (Node* node = registry_.find(it->second.node)) --node->load;
  MatchRecord match = std::move(it->second);
  matches_.erase(it);
  for (const auto& seat : match.seats) matchOf_.erase(seat.account);
  return match;
}

void ServerAllocation::abandon(const std::string& matchId, std::string_view reason) {
  if (const auto match = take(matchId)) {
    logLine("match " + matchId + " void: " + std::string(reason), Level::Warning);
    hooks_.onVoid(*match, reason);
  }
}

// ---------------------------------------------------------------- operators

bool ServerAllocation::cancel(const std::string& matchId, std::string_view reason) {
  const auto it = matches_.find(matchId);
  if (it == matches_.end()) return false;
  sendTo(it->second.node, {{"op", "cancel"}, {"match", matchId}});
  abandon(matchId, reason);
  return true;
}

void ServerAllocation::expel(const MatchRecord& match, AccountId account) {
  sendTo(match.node, {{"op", "expel"}, {"match", match.id}, {"account", account}});
}

bool ServerAllocation::drain(const std::string& nodeId) {
  if (!conns_.contains(nodeId)) return false;
  registry_.upsert(nodeId).draining = true;  // right away, not when it says so itself
  sendTo(nodeId, {{"op", "drain"}});
  return true;
}

// ---------------------------------------------------------------- spectators

void ServerAllocation::admitSpectator(const MatchRecord& match, AccountId spectator, AccountId watched, Admitted done) {
  if (match.state != MatchRecord::State::Running || !conns_.contains(match.node)) return done("not_running", "");
  const std::string ticket = randomToken(16);
  admissions_[ticket] = {match.node, Clock::now() + config_.allocationTimeout, std::move(done)};
  sendTo(match.node, {{"op", "admit_spectator"},
                      {"match", match.id},
                      {"account", spectator},
                      {"watch", watched},
                      {"ticket", ticket}});
}

void ServerAllocation::settleAdmission(const std::string& ticket, std::string_view error) {
  const auto it = admissions_.find(ticket);
  if (it == admissions_.end()) return;
  const Admitted done = std::move(it->second.done);
  admissions_.erase(it);
  done(error, ticket);
}

// ---------------------------------------------------------------- match servers

void ServerAllocation::acceptNode(tcp::socket socket) {
  auto conn = std::make_shared<LineConn>(std::move(socket), LineConn::internalLimits(), config_.tls);
  auto nodeId = std::make_shared<std::string>();
  // The connection owns these callbacks, so they must not own it back.
  std::weak_ptr<LineConn> weak = conn;
  conn->start(
      [this, weak, nodeId](const json::object& m) {
        if (const auto c = weak.lock()) onMessage(c, *nodeId, m);
      },
      [this, weak, nodeId] {
        if (const auto c = weak.lock()) onClosed(c, *nodeId);
      });
}

void ServerAllocation::sendTo(const std::string& nodeId, const json::object& message) {
  if (const auto it = conns_.find(nodeId); it != conns_.end()) it->second->send(message);
}

void ServerAllocation::onMessage(const ConnPtr& conn, std::string& nodeId, const json::object& m) {
  const std::string op = getString(m, "op", 32).value_or("");
  const std::string matchId = getString(m, "match", 64).value_or("");
  if (nodeId.empty()) return op == "register" ? registerNode(conn, nodeId, m) : conn->close();
  if (const auto it = conns_.find(nodeId); it == conns_.end() || it->second != conn) return;

  if (op == "heartbeat") {
    conn->send({{"op", "heartbeat_ack"}});
    onHeartbeat(nodeId, m);
  } else if (op == "draining") {
    registry_.upsert(nodeId).draining = true;
    logLine("node " + nodeId + " is draining");
  } else if (op == "allocated" || op == "refused") {
    onAnswer(nodeId, op == "allocated", matchId);
  } else if (op == "result") {
    onResult(nodeId, matchId, m);
  } else if (op == "spectator") {
    const std::string ticket = getString(m, "ticket", 128).value_or("");
    const auto it = admissions_.find(ticket);
    if (it != admissions_.end() && it->second.node == nodeId)
      settleAdmission(ticket, getString(m, "error", 32).value_or(""));
  } else if (op == "failed") {
    sendTo(nodeId, {{"op", "result_ack"}, {"match", matchId}});
    const auto it = matches_.find(matchId);
    if (it != matches_.end() && it->second.node == nodeId) abandon(matchId, "server_error");
  }
}

void ServerAllocation::onHeartbeat(const std::string& nodeId, const json::object& m) {
  Node& node = registry_.upsert(nodeId);
  node.heard = Clock::now();
  const json::value* load = m.if_contains("load");
  if (load != nullptr && load->is_object()) {
    const json::object& o = load->get_object();
    const auto number = [&](std::string_view key) { return getNumber(o, key).value_or(0); };
    const double peak = std::max(node.report.peakWaitMs, number("wait_ms"));
    node.report = {.players = getInt(o, "players", 0, 1000000).value_or(0),
                   .spectators = getInt(o, "spectators", 0, 1000000).value_or(0),
                   .network = number("network"),
                   .workers = number("workers"),
                   .threads = getInt(o, "threads", 0, 10000).value_or(0),
                   .memoryMb = number("memory_mb"),
                   .requests = number("requests"),
                   .sentKb = number("sent_kb"),
                   .dropped = getInt(o, "dropped").value_or(0),
                   .waitMs = number("wait_ms"),
                   .peakWaitMs = peak,
                   .uptimeS = getInt(o, "uptime_s").value_or(0)};
  }
  const json::value* list = m.if_contains("matches");
  if (list == nullptr || !list->is_array()) return;
  for (const auto& entry : list->get_array()) {
    if (!entry.is_object()) continue;
    const json::object& o = entry.get_object();
    const auto match = matches_.find(getString(o, "match", 64).value_or(""));
    if (match == matches_.end() || match->second.node != nodeId) continue;
    match->second.glance = {getInt(o, "round", 0, 1000).value_or(0), getString(o, "phase", 32).value_or(""),
                            getInt(o, "connected", 0, 8).value_or(0), getInt(o, "alive", 0, 8).value_or(0),
                            getInt(o, "spectators", 0, 100000).value_or(0)};
  }
}

std::map<std::string, double> ServerAllocation::takePeakWaits() {
  std::map<std::string, double> out;
  for (const auto& [id, n] : registry_.all()) {
    out[id] = n.report.peakWaitMs;
    registry_.find(id)->report.peakWaitMs = 0;
  }
  return out;
}

void ServerAllocation::onAnswer(const std::string& nodeId, bool accepted, const std::string& matchId) {
  const auto it = matches_.find(matchId);
  if (it == matches_.end() || it->second.node != nodeId) {
    // It answered after we gave up on it: make sure it does not host a ghost.
    if (accepted) sendTo(nodeId, {{"op", "cancel"}, {"match", matchId}});
    return;
  }
  MatchRecord& match = it->second;
  if (match.state != MatchRecord::State::Allocating) return;
  if (!accepted) return allocate(match);
  match.state = MatchRecord::State::Running;
  logLine("match " + match.id + " running on " + nodeId);
  hooks_.onRunning(match);
}

void ServerAllocation::registerNode(const ConnPtr& conn, std::string& nodeId, const json::object& m) {
  const auto secret = getString(m, "secret", 256);
  const auto id = getString(m, "node", 64);
  const auto region = getString(m, "region", 32);
  const auto host = getString(m, "host", 255);
  const auto port = getInt(m, "port", 1, 65535);
  const auto capacity = getInt(m, "capacity", 1, 100000);
  if (!secret || !secretsEqual(*secret, config_.secret)) {
    logLine("rejected a match server: wrong secret", Level::Warning);
    return conn->close();
  }
  if (!id || id->empty() || !region || region->empty() || !host || !port || !capacity) {
    logLine("rejected a match server: incomplete registration", Level::Warning);
    return conn->close();
  }
  const std::string instance = getString(m, "instance", 64).value_or("");
  if (const auto old = conns_.find(*id); old != conns_.end()) {
    // The same process again, whose old link we have not given up yet, may take over. Another
    // one may not: it would cost the first one its matches. After a real restart the old link
    // is gone, at the latest after its idle limit, and the new process gets in with its next try.
    if (instance != registry_.upsert(*id).instance) {
      logLine("rejected a second match server named " + *id + " while the first one is connected", Level::Warning);
      conn->send({{"op", "rejected"}, {"reason", "name_taken"}});
      return conn->closeAfterFlush();
    }
    old->second->close();
  }
  nodeId = *id;
  conns_[nodeId] = conn;
  lostAt_.erase(nodeId);
  Node& node = registry_.upsert(nodeId);
  node.instance = instance;
  node.region = *region;
  node.host = *host;
  node.port = *port;
  node.fingerprint = getString(m, "fingerprint", 64).value_or("");
  node.capacity = *capacity;
  node.connected = true;
  node.heard = Clock::now();
  node.draining = getBool(m, "draining", false);
  conn->send({{"op", "registered"}, {"replays", config_.wantsReplays}, {"encrypted_only", config_.encryptedOnly}});

  // Reconcile. Either side may have restarted since we last spoke.
  std::set<std::string> hosted;
  if (const json::value* list = m.if_contains("matches"); list != nullptr && list->is_array()) {
    for (const auto& entry : list->get_array()) {
      if (!entry.is_object()) continue;
      const json::object& o = entry.get_object();
      const auto matchId = getString(o, "match", 64);
      if (!matchId) continue;
      if (const auto known = matches_.find(*matchId); known != matches_.end()) {
        if (known->second.node == nodeId) hosted.insert(*matchId);
        else conn->send({{"op", "cancel"}, {"match", *matchId}});
        continue;
      }
      if (hooks_.isClosed(*matchId)) {
        conn->send({{"op", "cancel"}, {"match", *matchId}});
        continue;
      }
      // We restarted while it kept running: adopt it.
      MatchRecord match;
      match.id = *matchId;
      match.region = *region;
      match.state = MatchRecord::State::Running;
      if (const json::value* seats = o.if_contains("seats"); seats != nullptr && seats->is_array())
        for (const auto& s : seats->get_array()) {
          if (!s.is_object()) continue;
          const auto account = getInt(s.get_object(), "account");
          const auto ticket = getString(s.get_object(), "ticket", 128);
          if (account && ticket && hooks_.nameOf(*account)) match.seats.push_back({*account, *ticket});
        }
      for (const auto& seat : match.seats) matchOf_[seat.account] = match.id;
      MatchRecord& adopted = matches_.emplace(*matchId, std::move(match)).first->second;
      assign(adopted, nodeId);
      hosted.insert(*matchId);
      logLine("adopted match " + *matchId + " from " + nodeId);
      hooks_.onRunning(adopted);
    }
  }
  std::vector<std::string> vanished;
  for (const auto& [matchId, match] : matches_)
    if (match.node == nodeId && !hosted.contains(matchId)) vanished.push_back(matchId);
  for (const auto& matchId : vanished) {
    MatchRecord& match = matches_.at(matchId);
    if (match.state == MatchRecord::State::Allocating)
      allocate(match);  // nobody was sent there yet: place it elsewhere
    else
      abandon(matchId, "server_lost");
  }
  logLine("node " + nodeId + " registered: region " + *region + ", capacity " + std::to_string(*capacity) + ", " +
          std::to_string(hosted.size()) + " matches");
}

void ServerAllocation::onClosed(const ConnPtr& conn, const std::string& nodeId) {
  const auto it = conns_.find(nodeId);
  if (it == conns_.end() || it->second != conn) return;
  conns_.erase(it);
  registry_.upsert(nodeId).connected = false;
  lostAt_[nodeId] = Clock::now();
  logLine("node " + nodeId + " disconnected", Level::Error);
  // Matches nobody has joined yet can simply go elsewhere. Running ones may well
  // still be running behind a broken link, so they get a grace period.
  std::vector<std::string> pending;
  for (const auto& [id, match] : matches_)
    if (match.node == nodeId && match.state == MatchRecord::State::Allocating) pending.push_back(id);
  for (const auto& id : pending) allocate(matches_.at(id));
}

void ServerAllocation::onResult(const std::string& nodeId, const std::string& matchId, const json::object& m) {
  // Always acknowledge, or the server would resend forever.
  sendTo(nodeId, {{"op", "result_ack"}, {"match", matchId}});
  const auto it = matches_.find(matchId);
  const json::value* list = m.if_contains("standings");
  if (it == matches_.end() || it->second.node != nodeId || list == nullptr || !list->is_array()) return;

  std::vector<Placement> placements;
  for (const auto& entry : list->get_array()) {
    if (!entry.is_object()) continue;
    const auto account = getInt(entry.get_object(), "account");  // bots have none
    const auto place = getInt(entry.get_object(), "place", 1, 8);
    if (account && place) placements.push_back({*account, *place});
  }
  const auto match = take(matchId);
  logLine("match " + matchId + " finished");
  const json::value* replay = m.if_contains("replay");
  const auto file = replay != nullptr && replay->is_string() ? fromBase64(replay->get_string()) : std::nullopt;
  hooks_.onResult(*match, placements, file ? std::string_view(*file) : std::string_view());
}

void ServerAllocation::tick() {
  const auto now = Clock::now();
  std::vector<std::string> late;
  for (const auto& [id, match] : matches_)
    if (match.state == MatchRecord::State::Allocating && now >= match.deadline) late.push_back(id);
  for (const auto& id : late) {
    MatchRecord& match = matches_.at(id);
    logLine("node " + match.node + " did not answer for match " + id, Level::Warning);
    sendTo(match.node, {{"op", "cancel"}, {"match", id}});
    allocate(match);
  }

  std::vector<std::string> unanswered;
  for (const auto& [ticket, admission] : admissions_)
    if (now >= admission.deadline) unanswered.push_back(ticket);
  for (const auto& ticket : unanswered) settleAdmission(ticket, "no_answer");

  std::vector<std::string> gone;
  for (const auto& [node, since] : lostAt_)
    if (now - since >= config_.nodeGrace) gone.push_back(node);
  for (const auto& node : gone) {
    std::vector<std::string> lost;
    for (const auto& [id, match] : matches_)
      if (match.node == node) lost.push_back(id);
    for (const auto& id : lost) abandon(id, "server_lost");
    registry_.erase(node);
    lostAt_.erase(node);
    logLine("node " + node + " removed", Level::Warning);
  }
}

}  // namespace wf
