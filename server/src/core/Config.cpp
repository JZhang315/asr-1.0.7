#include "core/Config.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace arena {

static std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

bool Config::loadFile(const std::string& path, std::string* err) {
    std::ifstream in(path);
    if (!in) {
        if (err) *err = "cannot open " + path;
        return false;
    }
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        auto hash = line.find_first_of("#;");
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) {
            if (err) *err = path + ":" + std::to_string(lineNo) + ": expected key=value";
            continue;
        }
        values_[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return true;
}

void Config::applyArgs(int argc, char** argv, std::vector<std::string>* rest) {
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a.rfind("--", 0) == 0) {
            auto eq = a.find('=');
            if (eq != std::string::npos) {
                values_[a.substr(2, eq - 2)] = a.substr(eq + 1);
                continue;
            }
        }
        if (rest) rest->push_back(a);
    }
}

std::string Config::getString(const std::string& key, const std::string& def) const {
    auto it = values_.find(key);
    return it == values_.end() ? def : it->second;
}

int64_t Config::getInt(const std::string& key, int64_t def) const {
    auto it = values_.find(key);
    if (it == values_.end() || it->second.empty()) return def;
    try { return std::stoll(it->second); } catch (...) { return def; }
}

double Config::getDouble(const std::string& key, double def) const {
    auto it = values_.find(key);
    if (it == values_.end() || it->second.empty()) return def;
    try { return std::stod(it->second); } catch (...) { return def; }
}

bool Config::getBool(const std::string& key, bool def) const {
    auto it = values_.find(key);
    if (it == values_.end()) return def;
    std::string v = it->second;
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    return def;
}

ServerSettings ServerSettings::fromConfig(const Config& c) {
    ServerSettings s;
    s.bindAddress        = c.getString("bind_address", s.bindAddress);
    s.gamePort           = (uint16_t)c.getInt("listen_port", s.gamePort);
    s.dashboardPort      = (uint16_t)c.getInt("dashboard_port", s.dashboardPort);
    s.metricsSampleSec   = c.getInt("metrics_sample_sec", s.metricsSampleSec);
    s.metricsHistoryHours= c.getInt("metrics_history_hours", s.metricsHistoryHours);
    s.webRoot            = c.getString("web_root", s.webRoot);
    s.tlsEnabled         = c.getBool("tls_enabled", s.tlsEnabled);
    s.tlsCert            = c.getString("tls_cert", s.tlsCert);
    s.tlsKey             = c.getString("tls_key", s.tlsKey);
    s.ioThreads          = (int)c.getInt("io_threads", s.ioThreads);
    s.workerThreads      = (int)c.getInt("worker_threads", s.workerThreads);
    s.battleWorkers      = (int)c.getInt("battle_workers", s.battleWorkers);
    s.maxConnections     = (int)c.getInt("max_connections", s.maxConnections);
    s.listenBacklog      = (int)c.getInt("listen_backlog", s.listenBacklog);
    s.handshakeTimeoutSec= (int)c.getInt("handshake_timeout_sec", s.handshakeTimeoutSec);
    s.heartbeatTimeoutSec= (int)c.getInt("heartbeat_timeout_sec", s.heartbeatTimeoutSec);
    s.maxSendBufferBytes = (int)c.getInt("max_send_buffer_bytes", s.maxSendBufferBytes);
    s.tickMs             = (int)c.getInt("tick_ms", s.tickMs);
    s.snapshotEveryTicks = (int)c.getInt("snapshot_every_ticks", s.snapshotEveryTicks);
    s.battleMaxSec       = (int)c.getInt("battle_max_sec", s.battleMaxSec);
    s.battleCountdownSec = (int)c.getInt("battle_countdown_sec", s.battleCountdownSec);
    s.readyTimeoutSec    = (int)c.getInt("ready_timeout_sec", s.readyTimeoutSec);
    s.reconnectGraceSec  = (int)c.getInt("reconnect_grace_sec", s.reconnectGraceSec);
    s.matchBotFillSec    = (int)c.getInt("match_bot_fill_sec", s.matchBotFillSec);
    s.roomIdleCloseSec   = (int)c.getInt("room_idle_close_sec", s.roomIdleCloseSec);
    s.autoRegister       = c.getBool("auto_register", s.autoRegister);
    s.dbType             = c.getString("db_type", s.dbType);
    s.dataDir            = c.getString("data_dir", s.dataDir);
    s.accountSaveIntervalSec = (int)c.getInt("account_save_interval_sec", s.accountSaveIntervalSec);
    s.mysqlHost          = c.getString("mysql_host", s.mysqlHost);
    s.mysqlPort          = (int)c.getInt("mysql_port", s.mysqlPort);
    s.mysqlUser          = c.getString("mysql_user", s.mysqlUser);
    s.mysqlPassword      = c.getString("mysql_password", s.mysqlPassword);
    s.mysqlDatabase      = c.getString("mysql_database", s.mysqlDatabase);
    s.mysqlPoolSize      = (int)c.getInt("mysql_pool_size", s.mysqlPoolSize);
    s.mysqlConnectTimeoutSec = (int)c.getInt("mysql_connect_timeout_sec", s.mysqlConnectTimeoutSec);
    s.mysqlAutoSchema    = c.getBool("mysql_auto_schema", s.mysqlAutoSchema);
    s.portalPort         = (uint16_t)c.getInt("portal_port", s.portalPort);
    s.portalTls          = c.getBool("portal_tls", s.tlsEnabled);
    s.portalPublicUrl    = c.getString("portal_public_url", s.portalPublicUrl);
    s.portalWebRoot      = c.getString("portal_web_root", s.portalWebRoot);
    s.portalThreads      = (int)c.getInt("portal_threads", s.portalThreads);
    s.portalMaxConnections = (int)c.getInt("portal_max_connections", s.portalMaxConnections);
    s.portalMaxUploadMb  = (int)c.getInt("portal_max_upload_mb", s.portalMaxUploadMb);
    s.portalAllowRegister= c.getBool("portal_allow_register", s.portalAllowRegister);
    s.portalAdminUser    = c.getString("portal_admin_user", s.portalAdminUser);
    s.portalAdminPassword= c.getString("portal_admin_password", s.portalAdminPassword);
    s.portalUtcOffsetMin = c.getString("portal_utc_offset_min", s.portalUtcOffsetMin);
    s.nodeRole           = c.getString("node_role", s.nodeRole);
    s.nodeId             = c.getString("node_id", s.nodeId);
    s.meshBindAddress    = c.getString("mesh_bind_address", s.meshBindAddress);
    s.meshListenPort     = (uint16_t)c.getInt("mesh_listen_port", s.meshListenPort);
    s.meshAdvertise      = c.getString("mesh_advertise", s.meshAdvertise);
    s.lobbyMeshAddr      = c.getString("lobby_mesh_addr", s.lobbyMeshAddr);
    s.battleMeshAddrs    = c.getString("battle_mesh_addrs", s.battleMeshAddrs);
    s.gatewayLobbyGraceSec = (int)c.getInt("gateway_lobby_grace_sec", s.gatewayLobbyGraceSec);
    s.battleLobbyGraceSec  = (int)c.getInt("battle_lobby_grace_sec", s.battleLobbyGraceSec);
    s.lobbyAcceptsClients  = c.getBool("lobby_accepts_clients", s.lobbyAcceptsClients);
    s.logLevel           = c.getString("log_level", s.logLevel);
    s.logFile            = c.getString("log_file", s.logFile);

    if (s.ioThreads < 1) s.ioThreads = 1;
    if (s.workerThreads < 1) s.workerThreads = 1;
    if (s.battleWorkers < 1) s.battleWorkers = 1;
    if (s.mysqlPoolSize < 1) s.mysqlPoolSize = 1;
    if (s.portalThreads < 1) s.portalThreads = 1;
    if (s.portalMaxUploadMb < 1) s.portalMaxUploadMb = 1;
    if (s.readyTimeoutSec < 0) s.readyTimeoutSec = 0;
    if (s.tickMs < 20) s.tickMs = 20;
    if (s.snapshotEveryTicks < 1) s.snapshotEveryTicks = 1;
    return s;
}

std::string ServerSettings::describe() const {
    std::ostringstream os;
    os << "role=" << nodeRole << " node_id=" << nodeId << " bind=" << bindAddress << " game_port=" << gamePort << " dashboard_port=" << dashboardPort
       << " tls=" << (tlsEnabled ? "on" : "off") << " io_threads=" << ioThreads
       << " worker_threads=" << workerThreads << " battle_workers=" << battleWorkers << " max_connections=" << maxConnections
       << " tick_ms=" << tickMs << " snapshot_every=" << snapshotEveryTicks
       << " battle_max_sec=" << battleMaxSec << " reconnect_grace_sec=" << reconnectGraceSec
       << " ready_timeout_sec=" << readyTimeoutSec
       << " match_bot_fill_sec=" << matchBotFillSec << " auto_register=" << (autoRegister ? "on" : "off")
       << " portal_port=" << portalPort << " db=" << dbType << " web_root=" << (webRoot.empty() ? "<embedded>" : webRoot);
    return os.str();
}

} // namespace arena
