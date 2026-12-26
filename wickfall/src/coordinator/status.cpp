// What the monitor shows. Part of Coordinator, but only ever looks.
#include <algorithm>
#include <cmath>
#include <ctime>

#include "coordinator/coordinator.hpp"

namespace wf {
namespace {

constexpr std::size_t kMostMatches = 500;
constexpr std::int64_t kRecentlyMs = 10 * 60 * 1000;

std::int64_t secondsSince(Clock::time_point then) {
  return std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - then).count();
}
std::string percent(double share) { return std::to_string(static_cast<int>(std::lround(share * 100))) + "%"; }
std::string count(std::int64_t n, const std::string& one, const std::string& many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

// In the order in which someone should look at them.
json::array Coordinator::findProblems() const {
  json::array critical, warnings;
  const auto add = [&](bool isCritical, std::string text, json::object where) {
    where["level"] = isCritical ? "critical" : "warning";
    where["text"] = std::move(text);
    (isCritical ? critical : warnings).push_back(std::move(where));
  };
  for (const auto& [id, n] : servers_.nodes()) {
    const json::object where{{"server", id}, {"region", n.region}};
    if (!n.connected) {
      add(true, id + " is not connected" + (n.load > 0 ? "; " + count(n.load, "match", "matches") + " will be void if it stays away" : ""), where);
      continue;
    }
    const NodeReport& r = n.report;
    if (r.network > 0.7) add(r.network > 0.9, id + ": the network thread is " + percent(r.network) + " busy. Start another server", where);
    if (r.workers > 0.8) add(r.workers > 0.95, id + ": the workers are " + percent(r.workers) + " busy. Start another server", where);
    if (r.waitMs > 50) add(r.waitMs > 250, id + ": requests wait up to " + std::to_string(std::lround(r.waitMs)) + " ms", where);
  }
  const auto queue = matchmaker_.waiting();
  for (const auto& [region, free] : servers_.regions()) {
    const auto waiting = queue.find(region);
    const int people = waiting == queue.end() ? 0 : waiting->second.players;
    if (free == 0)
      add(people > 0, "Region " + region + " has no room for more matches" + (people > 0 ? "; " + count(people, "player is", "players are") + " waiting" : ""),
          {{"region", region}});
  }
  if (tls_) {
    const std::int64_t days = (tls_->expiresAt() - std::time(nullptr)) / 86400;
    if (days < 14) add(days < 3, days < 0 ? "The certificate has expired: nobody can log in" : "The certificate expires in " + count(days, "day", "days"), {});
  }
  if (const auto backup = backup_.state(); !backup.trouble.empty()) add(true, "Saving is in trouble: " + backup.trouble, {});
  if (inMaintenance()) add(false, "Maintenance: no new matches can start", {});
  if (servers_.nodes().empty()) add(true, "No match server is connected: nobody can play", {});
  int voided = 0;
  for (const auto& [at, reason] : voids_) voided += unixMs() - at < kRecentlyMs;
  if (voided > 0) add(false, count(voided, "match", "matches") + " cancelled in the last 10 minutes", {});
  for (auto& w : warnings) critical.push_back(std::move(w));
  return critical;
}

json::object Coordinator::status() {
  const auto& matches = servers_.matches();
  json::array servers;
  for (const auto& [id, n] : servers_.nodes()) {
    const NodeReport& r = n.report;
    servers.push_back(json::object{{"server", id},
                                   {"region", n.region},
                                   {"address", n.host + ":" + std::to_string(n.port)},
                                   {"state", !n.connected ? "lost" : n.draining ? "draining" : "up"},
                                   {"heard_s", secondsSince(n.heard)},
                                   {"uptime_s", r.uptimeS},
                                   {"matches", n.load},
                                   {"capacity", n.capacity},
                                   {"players", r.players},
                                   {"spectators", r.spectators},
                                   {"network", r.network},
                                   {"workers", r.workers},
                                   {"threads", r.threads},
                                   {"memory_mb", r.memoryMb},
                                   {"requests", r.requests},
                                   {"sent_kb", r.sentKb},
                                   {"dropped", r.dropped},
                                   {"wait_ms", r.waitMs}});
  }

  json::array regions;
  const auto queue = matchmaker_.waiting();
  for (const auto& [region, free] : servers_.regions()) {
    const auto it = queue.find(region);
    const Matchmaker::Waiting waiting = it == queue.end() ? Matchmaker::Waiting{} : it->second;
    regions.push_back(json::object{{"region", region},
                                   {"free", free},
                                   {"queued", waiting.players},
                                   {"longest_wait_s", waiting.players == 0 ? 0 : std::lround(nowSeconds() - waiting.since)}});
  }

  json::array list;
  for (const auto& [id, m] : matches) {
    if (list.size() == kMostMatches) break;
    const bool running = m.state == MatchRecord::State::Running;
    list.push_back(json::object{{"match", id},
                                {"server", m.node},
                                {"region", m.region},
                                {"phase", !running ? "placing" : m.glance.phase.empty() ? "waiting" : m.glance.phase},
                                {"round", m.glance.round},
                                {"people", m.seats.size()},
                                {"connected", m.glance.connected},
                                {"alive", m.glance.alive},
                                {"spectators", m.glance.spectators},
                                {"age_s", secondsSince(m.since)}});
  }

  json::object voids;
  for (const auto& [reason, n] : counts_.voided) voids[reason] = n;
  const auto [online, away] = sessions_.count();
  return {{"now", unixMs()},
          {"problems", findProblems()},
          {"coordinator", json::object{{"uptime_s", secondsSince(started_)},
                                       {"login", config_.steam ? "steam" : "dev"},
                                       {"cpu", std::round(cpu_ * 1000) / 1000},
                                       {"memory_mb", std::round(memoryMb() * 10) / 10},
                                       {"connections", clients_},
                                       {"online", online},
                                       {"away", away},
                                       {"accounts", profiles_.size()},
                                       {"parties", parties_.size()},
                                       {"encryption", !tls_ ? "off" : config_.allowPlain ? "optional" : "required"},
                                       {"certificate_until", tls_ ? json::value(tls_->expiresAt()) : json::value(nullptr)},
                                       {"backup_at", backup_.state().last},
                                       {"replays", replays_.count()},
                                       {"replays_mb", std::round(static_cast<double>(replays_.bytes()) / 104857.6) / 10},
                                       {"lobbies", lobbies_.size()}}},
          // Since the coordinator was started.
          {"totals", json::object{{"logins", counts_.logins},
                                  {"failed_logins", counts_.failedLogins},
                                  {"matches_started", counts_.matchesStarted},
                                  {"matches_finished", counts_.matchesFinished},
                                  {"matches_cancelled", std::move(voids)}}},
          {"regions", std::move(regions)},
          {"servers", std::move(servers)},
          {"matches", std::move(list)},
          {"matches_running", matches.size()}};
}

Monitor::Sample Coordinator::sample() {
  cpu_ = cpuRate_.next(processCpuSeconds());
  while (!voids_.empty() && unixMs() - voids_.front().first >= kRecentlyMs) voids_.pop_front();
  Monitor::Sample s;
  s.at = unixMs();
  s.online = static_cast<int>(sessions_.count().first);
  for (const auto& [region, waiting] : matchmaker_.waiting()) s.queued[region] = waiting.players;
  for (const auto& [id, peak] : servers_.takePeakWaits())
    if (const Node& n = servers_.nodes().at(id); n.connected)
      s.servers.push_back({id, n.region, n.load, n.capacity, n.report.players, n.report.network, n.report.workers, n.report.memoryMb,
                           n.report.requests, peak});
  return s;
}

}  // namespace wf
