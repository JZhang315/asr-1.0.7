// The numbers of the monitor for programs that collect them and raise the alarm, in the text
// format of Prometheus. Part of Coordinator, but only ever looks.
#include <cstdio>
#include <ctime>

#include "coordinator/coordinator.hpp"

namespace wf {
namespace {

using Labels = std::vector<std::pair<std::string_view, std::string>>;

class Text {
 public:
  void about(const std::string& name, const char* type, const char* help) {
    out_ += "# HELP wickfall_" + name + " " + help + "\n# TYPE wickfall_" + name + " " + type + "\n";
    name_ = name;
  }
  void value(double v, const Labels& labels = {}) {
    out_ += "wickfall_" + name_;
    for (std::size_t i = 0; i < labels.size(); ++i) {
      out_ += (i == 0 ? "{" : ",") + std::string(labels[i].first) + "=\"";
      for (char c : labels[i].second) {
        if (c == '\\' || c == '"') out_ += '\\';
        if (c == '\n') out_ += "\\n";
        else out_ += c;
      }
      out_ += '"';
    }
    char number[40];
    std::snprintf(number, sizeof number, "%.15g", v);
    out_ += (labels.empty() ? " " : "} ") + std::string(number) + "\n";
  }
  void one(const std::string& name, const char* type, const char* help, double v) {
    about(name, type, help);
    value(v);
  }
  std::string take() { return std::move(out_); }

 private:
  std::string out_, name_;
};

}  // namespace

std::string Coordinator::metrics() const {
  Text t;
  const auto [online, away] = sessions_.count();
  t.one("uptime_seconds", "gauge", "How long the coordinator has been running.", std::chrono::duration<double>(Clock::now() - started_).count());
  t.one("coordinator_cpu_share", "gauge", "Share of its one core in use.", cpu_);
  t.one("coordinator_memory_bytes", "gauge", "Memory of the coordinator.", memoryMb() * 1024 * 1024);
  t.one("coordinator_connections", "gauge", "Open player connections.", static_cast<double>(clients_));
  t.one("players_online", "gauge", "Players logged in.", static_cast<double>(online));
  t.one("players_away", "gauge", "Players who lost their connection a moment ago.", static_cast<double>(away));
  t.one("accounts", "gauge", "Accounts there are.", static_cast<double>(profiles_.size()));
  t.one("maintenance", "gauge", "1 while no new matches can start.", inMaintenance());
  t.one("backup_timestamp_seconds", "gauge", "When the last backup was made; 0: never.", static_cast<double>(backup_.state().last));
  if (tls_) t.one("certificate_expires_timestamp_seconds", "gauge", "When the certificate expires.", static_cast<double>(tls_->expiresAt()));
  t.one("logins_total", "counter", "Successful logins.", static_cast<double>(counts_.logins));
  t.one("failed_logins_total", "counter", "Refused logins.", static_cast<double>(counts_.failedLogins));
  t.one("matches_started_total", "counter", "Matches started.", static_cast<double>(counts_.matchesStarted));
  t.one("matches_finished_total", "counter", "Matches that ended with a result.", static_cast<double>(counts_.matchesFinished));
  t.about("matches_cancelled_total", "counter", "Matches that ended without one.");
  for (const auto& [reason, n] : counts_.voided) t.value(static_cast<double>(n), {{"reason", reason}});
  t.one("replays", "gauge", "Recorded matches kept.", static_cast<double>(replays_.count()));
  t.one("replays_bytes", "gauge", "Room they take.", static_cast<double>(replays_.bytes()));

  const auto queue = matchmaker_.waiting();
  t.about("queue_players", "gauge", "Players waiting for a match.");
  for (const auto& [region, free] : servers_.regions()) t.value(queue.contains(region) ? queue.at(region).players : 0, {{"region", region}});
  t.about("queue_longest_wait_seconds", "gauge", "How long the first of them has been waiting.");
  for (const auto& [region, free] : servers_.regions())
    t.value(queue.contains(region) && queue.at(region).players > 0 ? nowSeconds() - queue.at(region).since : 0, {{"region", region}});

  const auto perServer = [&](const char* name, const char* type, const char* help, auto of) {
    t.about(std::string("server_") + name, type, help);
    for (const auto& [id, n] : servers_.nodes()) t.value(static_cast<double>(of(n)), {{"server", id}, {"region", n.region}});
  };
  perServer("up", "gauge", "Whether the match server is connected.", [](const Node& n) { return n.connected; });
  perServer("draining", "gauge", "Whether it only finishes its matches.", [](const Node& n) { return n.draining; });
  perServer("matches", "gauge", "Matches it runs.", [](const Node& n) { return n.load; });
  perServer("capacity", "gauge", "How many it can run.", [](const Node& n) { return n.capacity; });
  perServer("players", "gauge", "Players connected to it.", [](const Node& n) { return n.report.players; });
  perServer("spectators", "gauge", "Spectators connected to it.", [](const Node& n) { return n.report.spectators; });
  perServer("network_share", "gauge", "Share of its network thread in use.", [](const Node& n) { return n.report.network; });
  perServer("workers_share", "gauge", "Share of its workers in use.", [](const Node& n) { return n.report.workers; });
  perServer("memory_bytes", "gauge", "Its memory.", [](const Node& n) { return n.report.memoryMb * 1024 * 1024; });
  perServer("wait_seconds", "gauge", "99% of requests waited less than this for a worker.", [](const Node& n) { return n.report.waitMs / 1000; });
  perServer("dropped_total", "counter", "Connections it closed for breaking a limit.", [](const Node& n) { return n.report.dropped; });
  return t.take();
}

}  // namespace wf
