#include "web/NodeDashboard.h"
#include "web/StaticFiles.h"

namespace arena::web {

HttpResponse nodeRoute(const std::string& webRoot, const std::string& path, const std::string& query,
                       const std::function<std::string()>& statsJson,
                       const std::function<std::string()>& roomsJson,
                       const std::function<std::string(const std::string&)>& metricsJson) {
    HttpResponse r;
    if (path == "/" || path == "/index.html") {
        r = monitorPageResponse(webRoot);
    } else if (path == "/api/stats") {
        r.contentType = "application/json";
        r.body = statsJson();
    } else if (path == "/api/metrics") {
        r.contentType = "application/json";
        r.body = metricsJson ? metricsJson(query) : "{}";
    } else if (path == "/api/rooms" && roomsJson) {
        r.contentType = "application/json";
        r.body = roomsJson();
    } else if (path == "/healthz") {
        r.body = "ok";
    } else if (serveStatic(webRoot, path, r)) {
        // css/js/images next to monitor.html in web_root
    } else {
        r.status = 404;
        r.body = "not found";
    }
    return r;
}

} // namespace arena::web
