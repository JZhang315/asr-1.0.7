#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>

#include "net/util.hpp"

namespace wf {

// What a match server says about itself with every heartbeat. Only for monitoring.
struct NodeReport {
  int players = 0;
  int spectators = 0;
  double network = 0;  // share of its one thread in use
  double workers = 0;  // share of all of them
  int threads = 0;
  double memoryMb = 0;
  double requests = 0;  // per second
  double sentKb = 0;    // likewise
  std::int64_t dropped = 0;  // connections closed for breaking a limit, since it started
  double waitMs = 0;    // 99% of requests waited less than this for a worker
  double peakWaitMs = 0;  // the worst of those since it was last taken
  std::int64_t uptimeS = 0;
};

// A match server process as the coordinator sees it.
struct Node {
  std::string id;
  std::string instance;  // which process: a new one each time it is started
  std::string region;
  std::string host;  // address clients are told to connect to
  int port = 0;
  std::string fingerprint;  // of its certificate, for clients to check
  int capacity = 0;
  int load = 0;  // matches the coordinator has placed there
  bool connected = false;
  bool draining = false;  // finishing its matches, accepts no new ones
  Clock::time_point heard{};  // from it, last
  NodeReport report;

  int freeSlots() const { return connected && !draining && load < capacity ? capacity - load : 0; }
};

// Placement policy. Pure bookkeeping, no networking.
class NodeRegistry {
 public:
  Node& upsert(const std::string& id) {
    Node& n = nodes_[id];
    n.id = id;
    return n;
  }
  Node* find(const std::string& id) {
    const auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
  }
  void erase(const std::string& id) { nodes_.erase(id); }
  const std::map<std::string, Node>& all() const { return nodes_; }

  // Least loaded server in the region, by share of capacity used.
  std::optional<std::string> pick(const std::string& region, const std::set<std::string>& exclude) const {
    const Node* best = nullptr;
    for (const auto& [id, n] : nodes_) {
      if (n.region != region || n.freeSlots() == 0 || exclude.contains(id)) continue;
      // a.load / a.capacity < b.load / b.capacity, without division
      if (best == nullptr || static_cast<long>(n.load) * best->capacity < static_cast<long>(best->load) * n.capacity)
        best = &n;
    }
    return best == nullptr ? std::nullopt : std::optional(best->id);
  }

  // Regions with at least one known server, and how many matches still fit.
  std::map<std::string, int> regions() const {
    std::map<std::string, int> out;
    for (const auto& [id, n] : nodes_) out[n.region] += n.freeSlots();
    return out;
  }

 private:
  std::map<std::string, Node> nodes_;
};

}  // namespace wf
