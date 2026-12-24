// Config.h - key=value configuration file + command line overrides.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace arena {

class Config {
public:
    // Parses "key = value" lines; '#' and ';' start comments. Returns false if the file can't be opened.
    bool loadFile(const std::string& path, std::string* err = nullptr);
    // Applies "--key=value" arguments; other arguments are returned in `rest`.
    void applyArgs(int argc, char** argv, std::vector<std::string>* rest = nullptr);

    void set(const std::string& key, const std::string& value) { values_[key] = value; }
    bool has(const std::string& key) const { return values_.count(key) != 0; }

    std::string getString(const std::string& key, const std::string& def = "") const;
    int64_t     getInt(const std::string& key, int64_t def = 0) const;
    double      getDouble(const std::string& key, double def = 0.0) const;
    bool        getBool(const std::string& key, bool def = false) const;

    const std::map<std::string, std::string>& all() const { return values_; }

private:
    std::map<std::string, std::string> values_;
};

// Strongly-typed view of the settings the server uses.
struct ServerSettings {
    // network
    std::string bindAddress = "0.0.0.0";
    uint16_t    gamePort = 7777;
    uint16_t    dashboardPort = 8080;
    int         metricsSampleSec = 5;        // /api/metrics sampling period
    int         metricsHistoryHours = 24;    // /api/metrics retention
    std::string webRoot;                     // directory with monitor.html (+assets) served live; empty = page embedded in the binary
    bool        tlsEnabled = true;
    std::string tlsCert = "certs/server.crt";
    std::string tlsKey  = "certs/server.key";
    int         ioThreads = 4;
    int         workerThreads = 4;           // general pool: lobby strand, password hashing, misc
    int         battleWorkers = 8;           // pinned battle threads; each room lives on exactly one
    int         maxConnections = 12000;
    int         listenBacklog = 1024;
    int         handshakeTimeoutSec = 10;
    int         heartbeatTimeoutSec = 30;
    int         maxSendBufferBytes = 1024 * 1024;
    // game
    int         tickMs = 100;
    int         snapshotEveryTicks = 2;
    int         battleMaxSec = 600;
    int         battleCountdownSec = 3;
    int         readyTimeoutSec = 15;        // start anyway when not everybody pressed Ready (0 = no ready step)
    int         reconnectGraceSec = 120;
    int         matchBotFillSec = 0;         // 0 = never fill with bots
    int         roomIdleCloseSec = 60;       // end battle when nobody connected for this long
    // accounts / storage
    bool        autoRegister = true;
    std::string dbType = "file";             // file | mysql
    std::string dataDir = "data";
    int         accountSaveIntervalSec = 30;
    std::string mysqlHost = "127.0.0.1";
    int         mysqlPort = 3306;
    std::string mysqlUser = "arena";
    std::string mysqlPassword = "arena";
    std::string mysqlDatabase = "arena";
    int         mysqlPoolSize = 4;
    int         mysqlConnectTimeoutSec = 5;
    bool        mysqlAutoSchema = true;
    // player portal (roles all and lobby)
    uint16_t    portalPort = 8090;           // 0 = no portal and no rewards
    bool        portalTls = true;            // follows tls_enabled unless portal_tls is set
    std::string portalPublicUrl;             // what clients open, e.g. https://play.example.com; empty = <game host>:portalPort
    std::string portalWebRoot = "portal";    // built React application
    int         portalThreads = 4;
    int         portalMaxConnections = 2000;
    int         portalMaxUploadMb = 1024;
    bool        portalAllowRegister = true;
    std::string portalAdminUser = "admin";   // created on the first start when there is no administrator
    std::string portalAdminPassword;         // empty = generate one, see <data_dir>/portal/initial-admin-password.txt
    std::string portalUtcOffsetMin = "local"; // when a reward day begins: server time zone, or minutes east of UTC
    // cluster
    std::string nodeRole = "all";            // all | gateway | lobby | battle
    std::string nodeId;                      // empty = "<role>-<pid>"
    std::string meshBindAddress = "0.0.0.0";
    uint16_t    meshListenPort = 7800;       // lobby and battle nodes accept links here (0 = off)
    std::string meshAdvertise;               // "host:port" other nodes dial; empty = 127.0.0.1:meshListenPort
    std::string lobbyMeshAddr = "127.0.0.1:7800";   // gateway and battle nodes dial the lobby here
    std::string battleMeshAddrs;             // optional static "host:port,host:port" for gateways; else learned from the lobby
    int         gatewayLobbyGraceSec = 5;    // gateway closes its clients if the lobby stays down this long
    int         battleLobbyGraceSec = 10;    // battle node ends its rooms if the lobby stays down this long
    bool        lobbyAcceptsClients = true;  // lobby role: also serve direct clients on listen_port (dev)

    // logging
    std::string logLevel = "info";
    std::string logFile = "";

    static ServerSettings fromConfig(const Config& cfg);
    std::string describe() const;
};

} // namespace arena
