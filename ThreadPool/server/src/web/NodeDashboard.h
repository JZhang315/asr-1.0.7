// NodeDashboard.h - routes for gateway and battle nodes: the shared monitoring
// page (embedded, or from web_root), /api/metrics, /api/stats, the battle
// node's /api/rooms, /healthz and static assets placed in web_root.
#pragma once

#include "web/HttpHandler.h"

#include <functional>
#include <string>

namespace arena::web {

HttpResponse nodeRoute(const std::string& webRoot, const std::string& path, const std::string& query,
                       const std::function<std::string()>& statsJson,
                       const std::function<std::string()>& roomsJson,
                       const std::function<std::string(const std::string&)>& metricsJson);

} // namespace arena::web
