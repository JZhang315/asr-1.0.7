// Dashboard.h - routes for the admin web page and its JSON API.
//   GET /             monitoring page (embedded, or <web_root>/monitor.html when web_root is set)
//   GET /<asset>      files next to monitor.html in web_root (css/js/images)
//   GET /api/metrics  host + game time series (see docs/monitoring-api.md)
//   GET /api/stats    counters: connections, threads, players, rooms, tick times
//   GET /api/rooms    active rooms
//   GET /api/players  online players (first 200)
//   GET /healthz      "ok"
#pragma once

#include "core/Config.h"
#include "core/ThreadPool.h"
#include "net/IoLoop.h"
#include "web/HttpHandler.h"

#include <functional>
#include <string>
#include <vector>

namespace arena::game { class Lobby; }

namespace arena::web {

class Dashboard {
public:
    Dashboard(const ServerSettings& settings, game::Lobby& lobby, ThreadPool& pool, std::vector<net::IoLoop*> loops);

    HttpResponse route(const std::string& method, const std::string& path, const std::string& query);
    std::string statsJson() const;

    // Lobby node in a cluster: JSON with gateways/battle nodes, and the session registry.
    void setClusterJson(std::function<std::string()> nodes) { nodesJson_ = std::move(nodes); }
    // /api/metrics?query -> JSON (MetricsHistory::queryJson)
    void setMetrics(std::function<std::string(const std::string&)> fn) { metricsJson_ = std::move(fn); }

    // Generic process counters shared by every role (sockets, bytes, pool, loops, uptime).
    static std::string baseStatsJson(const ServerSettings& settings, const ThreadPool& pool, const std::vector<net::IoLoop*>& loops);

private:
    std::function<std::string()> nodesJson_;
    std::function<std::string(const std::string&)> metricsJson_;
    const ServerSettings& settings_;
    game::Lobby& lobby_;
    ThreadPool& pool_;
    std::vector<net::IoLoop*> loops_;
};

} // namespace arena::web
