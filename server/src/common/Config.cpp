#include "common/Config.h"

#include <algorithm>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdlib>
#include <stdexcept>

namespace vc {
using namespace ju;

json::value readJsonFile(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + file);
    std::stringstream ss;
    ss << in.rdbuf();
    boost::system::error_code ec;
    json::parse_options opt;
    opt.allow_comments = true;
    opt.allow_trailing_commas = true;
    std::string text = ss.str();
    // Windows editors (Notepad, PowerShell 5 "Set-Content -Encoding utf8") write a UTF-8 byte order mark: skip it.
    if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    auto v = json::parse(text, ec, {}, opt);
    if (ec) throw std::runtime_error("JSON parse error in " + file + ": " + ec.message());
    return v;
}

std::string ServerConfig::path(const std::string& rel) const {
    std::filesystem::path p(rel);
    if (p.is_absolute() || baseDir.empty()) return rel;
    return (std::filesystem::path(baseDir) / p).string();
}

static const json::object& sub(const json::object& o, const char* k) {
    static const json::object empty;
    auto p = obj(o, k);
    return p ? *p : empty;
}

ServerConfig ServerConfig::load(const std::string& file) {
    ServerConfig c;
    auto v = readJsonFile(file);
    const auto& o = v.as_object();
    auto abs = std::filesystem::absolute(file);
    // config/server.json -> base dir is parent of config dir
    c.baseDir = abs.parent_path().parent_path().string();
    c.serverId = str(o, "serverId", c.serverId);
    c.worldFile = str(o, "worldFile", c.worldFile);
    c.devMode = boolean(o, "devMode", false);
    const auto& g = sub(o, "game");
    c.bind = str(g, "bind", c.bind);
    c.port = static_cast<int>(i64(g, "port", c.port));
    c.maxConnections = static_cast<int>(i64(g, "maxConnections", c.maxConnections));
    c.ioThreads = static_cast<int>(i64(g, "ioThreads", c.ioThreads));
    c.maxFrameBytes = static_cast<size_t>(i64(g, "maxFrameBytes", static_cast<int64_t>(c.maxFrameBytes)));
    const auto& t = sub(o, "tls");
    c.certFile = str(t, "certFile", "certs/server.crt");
    c.keyFile = str(t, "keyFile", "certs/server.key");
    c.tlsMinVersion = str(t, "minVersion", "1.3");
    const auto& a = sub(o, "admin");
    c.adminEnabled = boolean(a, "enabled", true);
    c.adminBind = str(a, "bind", c.adminBind);
    c.adminPort = static_cast<int>(i64(a, "port", c.adminPort));
    c.readToken = str(a, "readToken");
    c.adminToken = str(a, "adminToken");
    c.db = dbConfigFromJson(sub(o, "database"), [&](const std::string& p) { return c.path(p); });

    const auto& s = sub(o, "session");
    c.resumeTokenTtlSec = static_cast<int>(i64(s, "resumeTokenTtlSec", c.resumeTokenTtlSec));
    c.linkdeadGraceSec = static_cast<int>(i64(s, "linkdeadGraceSec", c.linkdeadGraceSec));
    c.matchGraceSec = static_cast<int>(i64(s, "matchGraceSec", c.matchGraceSec));
    c.idleTimeoutSec = static_cast<int>(i64(s, "idleTimeoutSec", c.idleTimeoutSec));
    c.pingIntervalMs = static_cast<int>(i64(s, "pingIntervalMs", c.pingIntervalMs));
    c.maxReliableQueueBytes = static_cast<size_t>(i64(s, "maxReliableQueueBytes", static_cast<int64_t>(c.maxReliableQueueBytes)));
    const auto& r = sub(o, "rateLimits");
    c.requestsPerSec = num(r, "requestsPerSec", c.requestsPerSec);
    c.requestBurst = num(r, "requestBurst", c.requestBurst);
    c.chatBurst = num(r, "chatBurst", c.chatBurst);
    c.chatWindowSec = num(r, "chatWindowSec", c.chatWindowSec);
    c.loginPerIpPerMin = static_cast<int>(i64(r, "loginPerIpPerMin", c.loginPerIpPerMin));
    c.registerPerIpPerMin = static_cast<int>(i64(r, "registerPerIpPerMin", c.registerPerIpPerMin));
    const auto& sec = sub(o, "security");
    c.pbkdf2Iterations = static_cast<int>(i64(sec, "pbkdf2Iterations", c.pbkdf2Iterations));
    c.maxFailedLogins = static_cast<int>(i64(sec, "maxFailedLoginsPerAccount", c.maxFailedLogins));
    c.lockoutSec = static_cast<int>(i64(sec, "lockoutSec", c.lockoutSec));
    const auto& ph = sub(o, "photos");
    c.mediaBaseUrl = str(ph, "mediaBaseUrl", c.mediaBaseUrl);
    c.mediaSigningKey = str(ph, "signingKey");
    if (const char* k = std::getenv("VC_MEDIA_SIGNING_KEY")) c.mediaSigningKey = k;
    c.uploadTokenTtlSec = static_cast<int>(i64(ph, "uploadTokenTtlSec", c.uploadTokenTtlSec));
    c.downloadUrlTtlSec = static_cast<int>(i64(ph, "downloadUrlTtlSec", c.downloadUrlTtlSec));
    c.maxPhotosPerUser = static_cast<int>(i64(ph, "maxPhotosPerUser", c.maxPhotosPerUser));
    c.uploadsPerHour = static_cast<int>(i64(ph, "uploadsPerHour", c.uploadsPerHour));
    c.maxUploadBytes = i64(ph, "maxUploadBytes", c.maxUploadBytes);
    if (c.mediaSigningKey.size() < 32) throw std::runtime_error("photos.signingKey must be at least 32 characters (shared with the media service)");
    const auto& ch = sub(o, "chat");
    c.chatDmRetentionDays = static_cast<int>(i64(ch, "dmRetentionDays", c.chatDmRetentionDays));
    c.chatRoomHistory = std::clamp(static_cast<int>(i64(ch, "roomHistory", c.chatRoomHistory)), 0, 1000);
    c.chatPublicHistory = std::clamp(static_cast<int>(i64(ch, "publicHistory", c.chatPublicHistory)), 0, 200);
    c.typingMinIntervalMs = std::clamp(static_cast<int>(i64(ch, "typingMinIntervalMs", c.typingMinIntervalMs)), 0, 60000);
    if (c.chatDmRetentionDays < 0) throw std::runtime_error("chat.dmRetentionDays must be >= 0");
    c.tickRateHz = static_cast<int>(i64(o, "tickRateHz", c.tickRateHz));
    c.mapUpdateSec = static_cast<int>(i64(o, "mapUpdateSec", c.mapUpdateSec));
    const auto& l = sub(o, "log");
    c.logLevel = str(l, "level", "info");
    c.logFile = str(l, "file", "");
    c.cluster = clusterConfigFromJson(sub(o, "cluster"));
    if (c.cluster.publicPort == 0) c.cluster.publicPort = c.port;
    if (c.tickRateHz < 5 || c.tickRateHz > 60) throw std::runtime_error("tickRateHz must be 5..60");
    if (c.readToken.size() < 16 || c.adminToken.size() < 16) throw std::runtime_error("admin tokens must be >= 16 chars");
    return c;
}

ClusterConfig clusterConfigFromJson(const json::object& o) {
    ClusterConfig c;
    c.enabled = boolean(o, "enabled", false);
    const auto& v = obj(o, "redis") ? sub(o, "redis") : sub(o, "valkey"); // "valkey" accepted as an alias (protocol-compatible)
    c.redis.host = str(v, "host", c.redis.host);
    c.redis.port = static_cast<int>(i64(v, "port", c.redis.port));
    c.redis.user = str(v, "user");
    c.redis.password = str(v, "password");
    c.redis.db = static_cast<int>(i64(v, "db", 0));
    if (const char* pw = std::getenv("VC_REDIS_PASSWORD")) c.redis.password = pw;
    c.ticketKey = str(o, "ticketKey");
    if (const char* k = std::getenv("VC_TICKET_KEY")) c.ticketKey = k;
    c.ticketTtlSec = static_cast<int>(i64(o, "ticketTtlSec", c.ticketTtlSec));
    c.publicHost = str(o, "publicHost", c.publicHost);
    c.publicPort = static_cast<int>(i64(o, "publicPort", 0));
    if (auto a = o.if_contains("cities"); a && a->is_array())
        for (auto& x : a->as_array())
            if (x.is_string()) c.cities.emplace_back(x.as_string());
    c.heartbeatSec = static_cast<int>(i64(o, "heartbeatSec", c.heartbeatSec));
    c.serverTtlSec = static_cast<int>(i64(o, "serverTtlSec", c.serverTtlSec));
    c.allowDirectLogin = boolean(o, "allowDirectLogin", false);
    if (c.enabled) {
        if (c.ticketKey.size() < 32) throw std::runtime_error("cluster.ticketKey must be at least 32 characters (shared by gateway and game servers)");
        if (c.heartbeatSec < 1 || c.serverTtlSec < 2 * c.heartbeatSec) throw std::runtime_error("cluster: serverTtlSec must be >= 2 x heartbeatSec");
        if (c.ticketTtlSec < 5 || c.ticketTtlSec > 300) throw std::runtime_error("cluster.ticketTtlSec must be 5..300");
    }
    return c;
}

db::DbConfig dbConfigFromJson(const json::object& d, const std::function<std::string(const std::string&)>& resolve) {
    db::DbConfig c;
    c.type = str(d, "type", "sqlite");
    c.path = resolve(str(d, "path", c.path));
    c.host = str(d, "host", c.host);
    c.port = static_cast<int>(i64(d, "port", c.port));
    c.user = str(d, "user", c.user);
    c.password = str(d, "password");
    c.database = str(d, "database", c.database);
    c.socket = str(d, "socket");
    c.poolSize = static_cast<int>(i64(d, "poolSize", c.poolSize));
    c.tls = boolean(d, "tls", false);
    c.tlsCaFile = str(d, "tlsCaFile").empty() ? "" : resolve(str(d, "tlsCaFile"));
    if (const char* pw = std::getenv("VC_DB_PASSWORD")) c.password = pw; // keep secrets out of config files
    if (c.type != "sqlite" && c.type != "mysql") throw std::runtime_error("database.type must be sqlite or mysql");
    return c;
}

static Rect parseRect(const json::object* r) {
    Rect x;
    if (!r) return x;
    x.x0 = num(*r, "x0"); x.z0 = num(*r, "z0"); x.x1 = num(*r, "x1"); x.z1 = num(*r, "z1");
    return x;
}
static std::vector<std::string> strList(const json::array* a) {
    std::vector<std::string> v;
    if (a) for (auto& e : *a) if (e.is_string()) v.emplace_back(e.as_string());
    return v;
}

WorldConfig WorldConfig::load(const std::string& file) {
    WorldConfig w;
    auto v = readJsonFile(file);
    const auto& o = v.as_object();
    if (auto a = arr(o, "actorModels"))
        for (auto& m : *a) {
            auto& mo = m.as_object();
            w.models.push_back({str(mo, "id"), str(mo, "gender"), str(mo, "name")});
        }
    if (auto ao = obj(o, "appearanceOptions"))
        for (auto& [k, val] : *ao) w.appearanceOptions[std::string(k)] = strList(val.is_array() ? &val.as_array() : nullptr);
    if (auto d = obj(o, "defaultAppearance")) w.defaultAppearance = *d;

    const auto& p = sub(o, "progression");
    w.startCurrency = i64(p, "startCurrency", w.startCurrency);
    w.expPerLevelFactor = num(p, "expPerLevelFactor", w.expPerLevelFactor);
    w.trainingExp = static_cast<int>(i64(p, "trainingExp", w.trainingExp));
    w.matchParticipationExp = static_cast<int>(i64(p, "matchParticipationExp", w.matchParticipationExp));
    w.matchWinExp = static_cast<int>(i64(p, "matchWinExp", w.matchWinExp));
    w.matchWinCurrency = static_cast<int>(i64(p, "matchWinCurrency", w.matchWinCurrency));
    w.matchParticipationCurrency = static_cast<int>(i64(p, "matchParticipationCurrency", w.matchParticipationCurrency));
    w.photoExp = static_cast<int>(i64(p, "photoExp", w.photoExp));
    w.startRating = num(p, "startRating", w.startRating);
    w.eloK = num(p, "eloK", w.eloK);

    const auto& m = sub(o, "movement");
    w.walkSpeed = num(m, "walkSpeed", w.walkSpeed);
    w.runSpeed = num(m, "runSpeed", w.runSpeed);
    w.vehicleSpeed = num(m, "vehicleSpeed", w.vehicleSpeed);
    w.budgetCapSec = num(m, "budgetCapSec", w.budgetCapSec);
    w.toleranceFactor = num(m, "toleranceFactor", w.toleranceFactor);
    w.nearRadius = num(m, "nearRadius", w.nearRadius);
    w.interestRadius = num(m, "interestRadius", w.interestRadius);
    w.maxInterest = static_cast<int>(i64(m, "maxInterest", w.maxInterest));
    w.nearHz = static_cast<int>(i64(m, "nearHz", w.nearHz));
    w.farHz = static_cast<int>(i64(m, "farHz", w.farHz));
    w.vehicleEnterDistance = num(m, "vehicleEnterDistance", w.vehicleEnterDistance);

    const auto& as = sub(o, "activitySettings");
    w.trainingCooldownSec = num(as, "trainingCooldownSec", w.trainingCooldownSec);
    w.matchDurationSec = static_cast<int>(i64(as, "matchDurationSec", w.matchDurationSec));
    w.queueFillSec = static_cast<int>(i64(as, "queueFillSec", w.queueFillSec));
    w.readyTimeoutSec = static_cast<int>(i64(as, "readyTimeoutSec", w.readyTimeoutSec));
    w.ratingWindow = num(as, "ratingWindow", w.ratingWindow);
    w.ratingWindowGrowthPerSec = num(as, "ratingWindowGrowthPerSec", w.ratingWindowGrowthPerSec);
    w.inviteTimeoutSec = static_cast<int>(i64(as, "inviteTimeoutSec", w.inviteTimeoutSec));
    w.partyCapacity = static_cast<int>(i64(as, "partyCapacity", w.partyCapacity));
    w.orderPrepareSec = static_cast<int>(i64(sub(o, "restaurantSettings"), "orderPrepareSec", w.orderPrepareSec));

    if (auto so = obj(o, "sports"))
        for (auto& [k, val] : *so) {
            const auto& s = val.as_object();
            SportCfg sc;
            sc.id = std::string(k);
            sc.name = str(s, "name", sc.id);
            sc.instanceKind = str(s, "instanceKind", "area");
            sc.skills = strList(arr(s, "skills"));
            if (auto t = obj(s, "trainings"))
                for (auto& [tk, tv] : *t) sc.trainings[std::string(tk)] = strList(tv.is_array() ? &tv.as_array() : nullptr);
            if (auto mo = obj(s, "modes"))
                for (auto& [mk, mv] : *mo) {
                    const auto& mm = mv.as_object();
                    ModeCfg mc;
                    mc.id = std::string(mk);
                    mc.teamSize = static_cast<int>(i64(mm, "teamSize", 1));
                    mc.teams = static_cast<int>(i64(mm, "teams", 2));
                    mc.minTeams = static_cast<int>(i64(mm, "minTeams", mc.teams));
                    mc.minTeamFill = static_cast<int>(i64(mm, "minTeamFill", mc.teamSize));
                    mc.judged = boolean(mm, "judged", false);
                    mc.minLevel = static_cast<int>(i64(mm, "minLevel", 0));
                    mc.maxLevel = static_cast<int>(i64(mm, "maxLevel", 1000));
                    if (mc.teamSize < 1 || mc.teams < 1 || mc.minTeams < 1 || mc.minTeams > mc.teams)
                        throw std::runtime_error("invalid mode " + sc.id + "/" + mc.id);
                    sc.modes[mc.id] = mc;
                }
            w.sports[sc.id] = std::move(sc);
        }

    if (auto pa = arr(o, "products"))
        for (auto& pv : *pa) {
            const auto& po = pv.as_object();
            ProductCfg pc;
            pc.id = str(po, "id"); pc.name = str(po, "name"); pc.category = str(po, "category");
            pc.department = str(po, "department"); pc.slot = str(po, "slot");
            pc.price = i64(po, "price"); pc.stock = i64(po, "stock", -1);
            pc.purchaseLimit = static_cast<int>(i64(po, "purchaseLimit", 0));
            pc.minLevel = static_cast<int>(i64(po, "minLevel", 0));
            pc.offer = boolean(po, "offer", false);
            w.products.push_back(pc);
        }
    if (auto mo = obj(o, "menus"))
        for (auto& [k, val] : *mo) {
            auto& list = w.menus[std::string(k)];
            for (auto& iv : val.as_array()) {
                const auto& io = iv.as_object();
                list.push_back({str(io, "id"), str(io, "name"), i64(io, "price"), static_cast<int>(i64(io, "minLevel"))});
            }
        }
    if (auto ca = arr(o, "cities"))
        for (auto& cv : *ca) {
            const auto& co = cv.as_object();
            CityCfg c;
            c.id = str(co, "id"); c.name = str(co, "name"); c.status = str(co, "status", "online");
            c.capacity = static_cast<int>(i64(co, "capacity", 100));
            c.minLevel = static_cast<int>(i64(co, "minLevel", 0));
            c.width = num(co, "width", 100); c.depth = num(co, "depth", 100);
            if (auto sp = obj(co, "spawn")) { c.spawnX = num(*sp, "x"); c.spawnZ = num(*sp, "z"); c.spawnYaw = num(*sp, "yaw"); }
            if (auto dz = obj(co, "defaultZone")) {
                c.defaultZone.id = str(*dz, "id", c.id + "_default");
                c.defaultZone.name = str(*dz, "name", "Default");
                c.defaultZone.interaction = boolean(*dz, "interaction", true);
                c.defaultZone.rect = {0, 0, c.width, c.depth};
            }
            if (auto za = arr(co, "zones"))
                for (auto& zv : *za) {
                    const auto& zo = zv.as_object();
                    c.zones.push_back({str(zo, "id"), str(zo, "name"), boolean(zo, "interaction", true), parseRect(obj(zo, "rect"))});
                }
            if (auto ra = arr(co, "roads"))
                for (auto& rv : *ra) {
                    const auto& ro = rv.as_object();
                    RoadCfg rc{str(ro, "id"), str(ro, "name"), str(ro, "kind", "road"), num(ro, "width", 5), {}};
                    if (auto pts = arr(ro, "points"))
                        for (auto& pt : *pts) {
                            auto& pa2 = pt.as_array();
                            rc.points.emplace_back(pa2.at(0).to_number<double>(), pa2.at(1).to_number<double>());
                        }
                    c.roads.push_back(rc);
                }
            if (auto va = arr(co, "vehicles"))
                for (auto& vv : *va) {
                    const auto& vo = vv.as_object();
                    c.vehicles.push_back({str(vo, "id"), num(vo, "x"), num(vo, "z"), num(vo, "yaw"), static_cast<int>(i64(vo, "seats", 4))});
                }
            if (auto fa = arr(co, "facilities"))
                for (auto& fv : *fa) {
                    const auto& fo = fv.as_object();
                    FacilityCfg f;
                    f.id = str(fo, "id"); f.name = str(fo, "name"); f.type = str(fo, "type");
                    f.category = str(fo, "category", f.type); f.sport = str(fo, "sport"); f.parent = str(fo, "parent");
                    f.menu = str(fo, "menu", "standard");
                    f.capacity = static_cast<int>(i64(fo, "capacity", 50));
                    f.minLevel = static_cast<int>(i64(fo, "minLevel", 0));
                    f.instances = static_cast<int>(i64(fo, "instances", 0));
                    f.interaction = boolean(fo, "interaction", true);
                    f.rect = parseRect(obj(fo, "rect"));
                    if (auto e = obj(fo, "entrance")) { f.entranceX = num(*e, "x"); f.entranceZ = num(*e, "z"); }
                    else { f.entranceX = (f.rect.x0 + f.rect.x1) / 2; f.entranceZ = (f.rect.z0 + f.rect.z1) / 2; }
                    f.productCategories = strList(arr(fo, "productCategories"));
                    if (auto rr = arr(fo, "rooms"))
                        for (auto& rv : *rr) {
                            const auto& ro = rv.as_object();
                            f.rooms.push_back({str(ro, "id"), str(ro, "name"), static_cast<int>(i64(ro, "capacity", 4)),
                                               static_cast<int>(i64(ro, "minLevel", 0))});
                        }
                    if (f.type == "sport" && !w.sports.contains(f.sport))
                        throw std::runtime_error("facility " + f.id + " references unknown sport " + f.sport);
                    c.facilities.push_back(std::move(f));
                }
            w.cities.push_back(std::move(c));
        }
    if (w.models.size() != 6) throw std::runtime_error("world.json must define exactly 6 actor models");
    return w;
}

} // namespace vc
