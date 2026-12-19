#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "common/Json.h"
#include "db/Db.h"

namespace vc {

struct Rect {
    double x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    bool contains(double x, double z, double margin = 0) const {
        return x >= x0 - margin && x <= x1 + margin && z >= z0 - margin && z <= z1 + margin;
    }
    json::object toJson() const { return {{"x0", x0}, {"z0", z0}, {"x1", x1}, {"z1", z1}}; }
};

// Cluster mode (PROTOCOL.md §9): Redis connection + join tickets. Shared by game servers and the gateway.
struct RedisCfg {
    std::string host = "127.0.0.1";
    int port = 6379;
    std::string user, password; // env VC_REDIS_PASSWORD
    int db = 0;
};
struct ClusterConfig {
    bool enabled = false;
    RedisCfg redis;
    std::string ticketKey;            // shared HMAC key (env VC_TICKET_KEY), >= 32 chars
    int ticketTtlSec = 30;
    std::string publicHost = "localhost"; // game server: host name clients use to reach it
    int publicPort = 0;                    // game server: 0 = same as `port`
    std::vector<std::string> cities;       // game server: hosted cities (empty = all cities in world.json)
    int heartbeatSec = 2, serverTtlSec = 10;
    bool allowDirectLogin = false;         // game server: accept register/login without the gateway
};
ClusterConfig clusterConfigFromJson(const json::object& o);

struct ServerConfig {
    std::string baseDir; // directory of server.json's parent (paths are relative to it)
    std::string serverId = "gs-01";
    std::string worldFile = "config/world.json";
    bool devMode = false;
    // game
    std::string bind = "0.0.0.0";
    int port = 7777;
    int maxConnections = 5000;
    int ioThreads = 4;
    size_t maxFrameBytes = 262144;
    // tls
    std::string certFile, keyFile;
    std::string tlsMinVersion = "1.3";
    // admin
    bool adminEnabled = true;
    std::string adminBind = "127.0.0.1";
    int adminPort = 8443;
    std::string readToken, adminToken;
    // database (sqlite for development, mysql for production)
    db::DbConfig db;
    // session
    int resumeTokenTtlSec = 86400;
    int linkdeadGraceSec = 60;
    int matchGraceSec = 30;
    int idleTimeoutSec = 45;
    int pingIntervalMs = 2000;
    size_t maxReliableQueueBytes = 1 << 20;
    // rate limits
    double requestsPerSec = 40, requestBurst = 80;
    double chatBurst = 5, chatWindowSec = 5;
    int loginPerIpPerMin = 30, registerPerIpPerMin = 10;
    // security
    int pbkdf2Iterations = 100000;
    int maxFailedLogins = 10;
    int lockoutSec = 300;
    // photos / media service
    std::string mediaBaseUrl = "https://localhost:9444";
    std::string mediaSigningKey;
    int uploadTokenTtlSec = 300, downloadUrlTtlSec = 600, maxPhotosPerUser = 50, uploadsPerHour = 20;
    int64_t maxUploadBytes = 2 * 1024 * 1024;
    // chat (docs/ARCHITECTURE.md §6)
    int chatDmRetentionDays = 90;   // private messages in the DB; 0 = keep forever
    int chatRoomHistory = 100;      // messages kept in memory per room conversation
    int chatPublicHistory = 20;     // ... per public area conversation
    int typingMinIntervalMs = 1500; // typing indicators faster than this are dropped
    int tickRateHz = 20;
    int mapUpdateSec = 5;
    ClusterConfig cluster;
    std::string logLevel = "info", logFile;

    std::string path(const std::string& rel) const;
    static ServerConfig load(const std::string& file);
};

struct ActorModel { std::string id, gender, name; };

struct ModeCfg {
    std::string id;
    int teamSize = 1, teams = 2, minTeams = 0, minTeamFill = 0;
    bool judged = false;
    int minLevel = 0, maxLevel = 1000;
};

struct SportCfg {
    std::string id, name, instanceKind;
    std::vector<std::string> skills;
    std::map<std::string, std::vector<std::string>> trainings;
    std::map<std::string, ModeCfg> modes;
};

struct ProductCfg {
    std::string id, name, category, department, slot;
    int64_t price = 0;
    int64_t stock = -1;      // -1 = unlimited
    int purchaseLimit = 0;   // 0 = unlimited (per user)
    int minLevel = 0;
    bool offer = false;
};

struct MenuItemCfg { std::string id, name; int64_t price = 0; int minLevel = 0; };

struct RoomCfg { std::string id, name; int capacity = 4, minLevel = 0; };

struct FacilityCfg {
    std::string id, name, type, category, sport, parent, menu;
    int capacity = 0, minLevel = 0, instances = 0;
    bool interaction = true;
    Rect rect;
    double entranceX = 0, entranceZ = 0;
    std::vector<std::string> productCategories;
    std::vector<RoomCfg> rooms;
};

struct ZoneCfg { std::string id, name; bool interaction = true; Rect rect; };
struct RoadCfg { std::string id, name, kind; double width = 0; std::vector<std::pair<double, double>> points; };
struct VehicleCfg { std::string id; double x = 0, z = 0, yaw = 0; int seats = 4; };

struct CityCfg {
    std::string id, name, status = "online";
    int capacity = 100, minLevel = 0;
    double width = 100, depth = 100;
    double spawnX = 0, spawnZ = 0, spawnYaw = 0;
    ZoneCfg defaultZone;
    std::vector<ZoneCfg> zones;
    std::vector<RoadCfg> roads;
    std::vector<VehicleCfg> vehicles;
    std::vector<FacilityCfg> facilities;
};

struct WorldConfig {
    std::vector<ActorModel> models;
    std::map<std::string, std::vector<std::string>> appearanceOptions;
    json::object defaultAppearance;
    // progression
    int64_t startCurrency = 1000;
    double expPerLevelFactor = 100;
    int trainingExp = 5, matchParticipationExp = 20, matchWinExp = 30, photoExp = 5;
    int matchWinCurrency = 40, matchParticipationCurrency = 10;
    double startRating = 1000, eloK = 32;
    // movement
    double walkSpeed = 2.5, runSpeed = 6, vehicleSpeed = 20, budgetCapSec = 5, toleranceFactor = 1.25;
    double nearRadius = 60, interestRadius = 250, vehicleEnterDistance = 6;
    int maxInterest = 100, nearHz = 10, farHz = 2;
    // activities
    double trainingCooldownSec = 2;
    int matchDurationSec = 8, queueFillSec = 3, readyTimeoutSec = 30, inviteTimeoutSec = 60, partyCapacity = 6;
    double ratingWindow = 200, ratingWindowGrowthPerSec = 50;
    int orderPrepareSec = 3;

    std::map<std::string, SportCfg> sports;
    std::vector<ProductCfg> products;
    std::map<std::string, std::vector<MenuItemCfg>> menus;
    std::vector<CityCfg> cities;

    static WorldConfig load(const std::string& file);
};

json::value readJsonFile(const std::string& file);
// Parses a "database" config object; `resolve` turns relative paths into absolute ones.
db::DbConfig dbConfigFromJson(const json::object& d, const std::function<std::string(const std::string&)>& resolve);

} // namespace vc
