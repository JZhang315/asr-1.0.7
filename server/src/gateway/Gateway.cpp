// virtualcity-gateway: login service for cluster mode (PROTOCOL.md §9.1).
//  * register / login (PBKDF2 on worker threads) / resume routing / city directory
//  * picks a game server from the Redis registry and returns a signed join ticket
//  * stateless: run several behind a TCP/HTTPS load balancer
#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <thread>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>
#include <openssl/opensslv.h>

#include "cluster/Ticket.h"
#include "cluster/Redis.h"
#include "common/Config.h"
#include "common/Crypto.h"
#include "common/Json.h"
#include "common/Log.h"
#include "common/Time.h"
#include "db/Db.h"
#include "net/Listener.h"

using namespace vc;
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace ssl = asio::ssl;
using tcp = asio::ip::tcp;

namespace {

struct GatewayConfig {
    std::string baseDir;
    std::string gatewayId = "gw-01";
    std::string bind = "0.0.0.0";
    int port = 9445;
    int ioThreads = 2;
    int workers = 8;     // PBKDF2 + DB work; ~ number of cores
    int maxQueue = 2000; // requests waiting for a worker before answering 503
    std::string certFile, keyFile, tlsMinVersion = "1.3";
    std::string adminToken;
    std::string worldFile = "config/world.json";
    std::string defaultCity = "city_b";
    db::DbConfig db;
    ClusterConfig cluster;
    int pbkdf2Iterations = 100000;
    int loginPerIpPerMin = 30, registerPerIpPerMin = 10, resumePerIpPerMin = 60;
    int maxFailedLogins = 10, lockoutSec = 300;
    std::string logLevel = "info", logFile;
    std::string path(const std::string& rel) const {
        std::filesystem::path p(rel);
        if (p.is_absolute() || baseDir.empty()) return rel;
        return (std::filesystem::path(baseDir) / p).string();
    }
};

GatewayConfig loadConfig(const std::string& file) {
    using namespace ju;
    GatewayConfig c;
    auto v = readJsonFile(file);
    if (!v.is_object()) throw std::runtime_error("gateway config must be a JSON object");
    auto& o = v.as_object();
    c.baseDir = std::filesystem::absolute(file).parent_path().parent_path().string();
    auto sub = [&](const char* k) -> const json::object& {
        static const json::object empty;
        auto p = obj(o, k);
        return p ? *p : empty;
    };
    c.gatewayId = str(o, "gatewayId", c.gatewayId);
    c.bind = str(o, "bind", c.bind);
    c.port = static_cast<int>(i64(o, "port", c.port));
    c.ioThreads = static_cast<int>(i64(o, "ioThreads", c.ioThreads));
    c.workers = static_cast<int>(i64(o, "workers", c.workers));
    c.maxQueue = static_cast<int>(i64(o, "maxQueue", c.maxQueue));
    const auto& t = sub("tls");
    c.certFile = c.path(str(t, "certFile", "certs/server.crt"));
    c.keyFile = c.path(str(t, "keyFile", "certs/server.key"));
    c.tlsMinVersion = str(t, "minVersion", "1.3");
    c.adminToken = str(o, "adminToken");
    if (const char* e = std::getenv("VC_GATEWAY_ADMIN_TOKEN")) c.adminToken = e;
    c.worldFile = c.path(str(o, "worldFile", c.worldFile));
    c.defaultCity = str(o, "defaultCity", c.defaultCity);
    c.db = dbConfigFromJson(sub("database"), [&](const std::string& p) { return c.path(p); });
    c.cluster = clusterConfigFromJson(sub("cluster"));
    c.cluster.enabled = true;
    if (c.cluster.ticketKey.size() < 32) throw std::runtime_error("cluster.ticketKey must be at least 32 characters (same as the game servers)");
    const auto& sec = sub("security");
    c.pbkdf2Iterations = static_cast<int>(i64(sec, "pbkdf2Iterations", c.pbkdf2Iterations));
    c.maxFailedLogins = static_cast<int>(i64(sec, "maxFailedLogins", c.maxFailedLogins));
    c.lockoutSec = static_cast<int>(i64(sec, "lockoutSec", c.lockoutSec));
    const auto& rl = sub("rateLimits");
    c.loginPerIpPerMin = static_cast<int>(i64(rl, "loginPerIpPerMin", c.loginPerIpPerMin));
    c.registerPerIpPerMin = static_cast<int>(i64(rl, "registerPerIpPerMin", c.registerPerIpPerMin));
    c.resumePerIpPerMin = static_cast<int>(i64(rl, "resumePerIpPerMin", c.resumePerIpPerMin));
    const auto& l = sub("log");
    c.logLevel = str(l, "level", "info");
    c.logFile = str(l, "file", "");
    if (c.adminToken.size() < 16) throw std::runtime_error("adminToken must be >= 16 chars");
    if (c.workers < 1 || c.workers > 256) throw std::runtime_error("workers must be 1..256");
    if (c.pbkdf2Iterations < 10000) throw std::runtime_error("security.pbkdf2Iterations must be >= 10000");
    return c;
}

// ------------------------------------------------------------------------------------------------

struct ServerInfo {
    std::string id, host, status;
    int port = 0;
    int64_t ts = 0;
    json::object cities;
};

bool validUsername(const std::string& u) {
    if (u.size() < 3 || u.size() > 24) return false;
    return std::all_of(u.begin(), u.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; });
}
bool validDisplay(const std::string& s, size_t maxLen) {
    if (s.empty() || s.size() > maxLen) return false;
    for (unsigned char c : s) if (c < 0x20 || c == 0x7f) return false;
    return true;
}
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

http::status statusFor(const std::string& code) {
    if (code == "BAD_REQUEST") return http::status::bad_request;
    if (code == "INVALID_CREDENTIALS" || code == "RESUME_INVALID" || code == "UNAUTHORIZED") return http::status::unauthorized;
    if (code == "ACCOUNT_BANNED" || code == "FORBIDDEN") return http::status::forbidden;
    if (code == "NOT_FOUND") return http::status::not_found;
    if (code == "USERNAME_TAKEN") return http::status::conflict;
    if (code == "RATE_LIMITED") return http::status::too_many_requests;
    if (code == "SERVER_FULL" || code == "MAINTENANCE" || code == "CLUSTER_UNAVAILABLE" || code == "SERVER_BUSY")
        return http::status::service_unavailable;
    return http::status::internal_server_error;
}

class Gateway {
public:
    Gateway(GatewayConfig cfg, WorldConfig world, asio::io_context& io)
        : cfg_(std::move(cfg)), world_(std::move(world)), pool_(static_cast<size_t>(cfg_.workers)) {
        cluster::RedisOptions vo;
        vo.host = cfg_.cluster.redis.host;
        vo.port = cfg_.cluster.redis.port;
        vo.user = cfg_.cluster.redis.user;
        vo.password = cfg_.cluster.redis.password;
        vo.db = cfg_.cluster.redis.db;
        redis_ = cluster::Redis::create(io, vo, cfg_.gatewayId);
        bool cityKnown = false;
        for (auto& c : world_.cities) cityKnown = cityKnown || c.id == cfg_.defaultCity;
        if (!cityKnown) throw std::runtime_error("defaultCity '" + cfg_.defaultCity + "' is not in " + cfg_.worldFile);
        // schema check / migration with a startup connection (same schema as the game servers)
        auto conn = db::connect(cfg_.db);
        db::migrate(*conn);
    }
    void start() {
        redis_->start();
        registryThread_ = std::thread([this] { registryLoop(); });
    }
    void stop() {
        {
            std::lock_guard lk(mu_);
            stopping_ = true;
        }
        cv_.notify_all();
        redis_->stop(); // first: pending blocking calls fail immediately instead of waiting for their timeout
        if (registryThread_.joinable()) registryThread_.join();
        pool_.join();
    }

    const GatewayConfig& cfg() const { return cfg_; }
    asio::thread_pool& pool() { return pool_; }
    std::atomic<int> queued{0};

    // Runs on a worker thread. Returns HTTP status + JSON body.
    std::pair<http::status, std::string> handle(http::verb method, const std::string& path, const std::string& body,
                                                const std::string& authHeader, const std::string& ip) {
        auto t0 = time::now();
        try {
            json::object res;
            if (method == http::verb::get && path == "/v1/health") res = health();
            else if (method == http::verb::get && path == "/v1/cities") res = cities();
            else if (method == http::verb::get && (path == "/v1/servers" || path == "/v1/metrics")) {
                std::string tok = authHeader.rfind("Bearer ", 0) == 0 ? authHeader.substr(7) : std::string();
                if (tok.empty() || !crypto::constantTimeEquals(tok, cfg_.adminToken)) throw ApiError("UNAUTHORIZED", "admin token required");
                res = path == "/v1/servers" ? serversJson() : metrics();
            } else if (method == http::verb::post && (path == "/v1/login" || path == "/v1/register" || path == "/v1/resume")) {
                boost::system::error_code ec;
                auto v = json::parse(body, ec);
                if (ec || !v.is_object()) throw ApiError("BAD_REQUEST", "JSON object body required");
                auto& req = v.as_object();
                if (path == "/v1/login") res = login(req, ip);
                else if (path == "/v1/register") res = registerUser(req, ip);
                else res = resume(req, ip);
            } else if (path.rfind("/v1/", 0) == 0) {
                throw ApiError(method == http::verb::get || method == http::verb::post ? "NOT_FOUND" : "BAD_REQUEST", "not found");
            } else {
                throw ApiError("NOT_FOUND", "not found");
            }
            res["ok"] = true;
            latency_.add(time::seconds(t0, time::now()) * 1000.0);
            return {http::status::ok, json::serialize(res)};
        } catch (const ApiError& e) {
            countError(e.code);
            return {statusFor(e.code), json::serialize(json::object{{"ok", false}, {"error", e.code}, {"message", e.what()}})};
        } catch (const std::exception& e) {
            countError("INTERNAL");
            log::error("gateway {} {}: {}", std::string(http::to_string(method)), path, e.what());
            return {http::status::internal_server_error, json::serialize(json::object{{"ok", false}, {"error", "INTERNAL"}, {"message", "internal error"}})};
        }
    }

private:
    // ---- database connection per worker thread
    db::Connection& conn() {
        thread_local std::unique_ptr<db::Connection> c;
        if (!c) c = db::connect(cfg_.db);
        return *c;
    }

    bool rateLimited(std::map<std::string, std::deque<time::TimePoint>>& m, const std::string& ip, int perMin) {
        std::lock_guard lk(rlMu_);
        auto& q = m[ip];
        auto now = time::now();
        while (!q.empty() && time::seconds(q.front(), now) > 60) q.pop_front();
        if (static_cast<int>(q.size()) >= perMin) return true;
        q.push_back(now);
        if (m.size() > 100000) m.clear(); // bound memory under address-spoofing floods
        return false;
    }

    // ---- registry (background thread, every second)
    void registryLoop() {
        while (true) {
            {
                std::unique_lock lk(mu_);
                if (cv_.wait_for(lk, std::chrono::seconds(1), [this] { return stopping_; })) return;
            }
            refreshRegistry();
            // DB health
            try {
                auto t0 = time::now();
                dbHealth().query("SELECT 1", {});
                dbOk_ = true;
                dbLatencyMs_ = time::seconds(t0, time::now()) * 1000.0;
            } catch (const std::exception& e) {
                if (dbOk_) log::warn("gateway: database check failed: {}", e.what());
                dbOk_ = false;
                dbHealthConn_.reset();
            }
        }
    }
    db::Connection& dbHealth() {
        if (!dbHealthConn_) dbHealthConn_ = db::connect(cfg_.db);
        return *dbHealthConn_;
    }
    void refreshRegistry() {
        auto ids = redis_->call({"SMEMBERS", "vc:servers"});
        if (ids.type != cluster::Reply::Type::Array) { registryOk_ = false; return; }
        std::vector<ServerInfo> list;
        if (!ids.arr.empty()) {
            std::vector<std::string> args{"MGET"};
            for (auto& e : ids.arr) args.push_back("vc:server:" + e.str);
            auto r = redis_->call(args);
            if (r.type != cluster::Reply::Type::Array || r.arr.size() != ids.arr.size()) { registryOk_ = false; return; }
            for (size_t i = 0; i < r.arr.size(); ++i) {
                if (!r.arr[i].isStr()) continue; // expired; game servers clean up the set
                boost::system::error_code ec;
                auto v = json::parse(r.arr[i].str, ec);
                if (ec || !v.is_object()) continue;
                auto& o = v.as_object();
                ServerInfo s;
                s.id = ids.arr[i].str;
                s.host = ju::str(o, "host");
                s.port = static_cast<int>(ju::i64(o, "port", 0));
                s.status = ju::str(o, "status", "online");
                s.ts = ju::i64(o, "ts", 0);
                if (auto c = ju::obj(o, "cities")) s.cities = *c;
                list.push_back(std::move(s));
            }
        }
        std::lock_guard lk(regMu_);
        servers_ = std::move(list);
        placements_.clear(); // the fresh heartbeats include them
        registryOk_ = true;
    }
    std::vector<ServerInfo> servers() {
        std::lock_guard lk(regMu_);
        std::vector<ServerInfo> out;
        int64_t now = time::wallMs();
        for (auto& s : servers_)
            if (now - s.ts < cfg_.cluster.serverTtlSec * 1000LL) out.push_back(s);
        return out;
    }
    // Fill-first among online servers whose instance of `cityId` has room. Logins placed since the last heartbeat are
    // added to the reported counts so a burst does not overfill one instance; if that leaves no room anywhere, the
    // reported counts decide (the game server enforces capacity itself when the player enters the city).
    std::optional<ServerInfo> pick(const std::string& cityId) {
        auto list = servers();
        auto choose = [&](bool withPlacements) -> const ServerInfo* {
            const ServerInfo* best = nullptr;
            int64_t bestUsers = -1;
            std::lock_guard lk(regMu_);
            for (auto& s : list) {
                if (s.status != "online") continue;
                auto ci = s.cities.if_contains(cityId);
                if (!ci || !ci->is_object()) continue;
                auto& o = ci->as_object();
                if (ju::str(o, "status", "online") != "online") continue;
                int64_t users = ju::i64(o, "users", 0), cap = ju::i64(o, "capacity", 0);
                if (withPlacements)
                    if (auto it = placements_.find(s.id + "|" + cityId); it != placements_.end()) users += it->second;
                if (users >= cap) continue;
                if (users > bestUsers) { best = &s; bestUsers = users; }
            }
            return best;
        };
        const ServerInfo* best = choose(true);
        if (!best) best = choose(false);
        if (!best) return std::nullopt;
        std::lock_guard lk(regMu_);
        ++placements_[best->id + "|" + cityId];
        return *best;
    }
    std::optional<ServerInfo> serverById(const std::string& id) {
        for (auto& s : servers()) if (s.id == id) return s;
        return std::nullopt;
    }
    // where the user currently is (if on a live server)
    std::optional<ServerInfo> presenceServer(int64_t uid) {
        auto r = redis_->call({"GET", "vc:presence:" + std::to_string(uid)});
        if (r.isErr()) throw ApiError("CLUSTER_UNAVAILABLE", "cluster registry unavailable");
        if (!r.isStr()) return std::nullopt;
        return serverById(r.str.substr(0, r.str.find('|')));
    }
    std::string ticketFor(int64_t uid, const std::string& serverId, const std::string& cityId, int64_t& expMs) {
        cluster::Ticket t;
        t.userId = uid;
        t.serverId = serverId;
        t.cityId = cityId;
        t.expMs = expMs = time::wallMs() + cfg_.cluster.ticketTtlSec * 1000LL;
        t.nonce = crypto::randomHex(8);
        t.reason = "login";
        return cluster::signTicket(t, cfg_.cluster.ticketKey);
    }
    const CityCfg* cityCfg(const std::string& id) const {
        for (auto& c : world_.cities) if (c.id == id) return &c;
        return nullptr;
    }

    // ---- endpoints
    json::object registerUser(const json::object& req, const std::string& ip) {
        auto username = ju::str(req, "username");
        auto password = ju::str(req, "password");
        auto nickname = ju::str(req, "nickname", username);
        if (!validUsername(username)) throw ApiError("BAD_REQUEST", "username must be 3-24 chars [A-Za-z0-9_]");
        if (password.size() < 8 || password.size() > 128) throw ApiError("BAD_REQUEST", "password must be 8-128 characters");
        if (!validDisplay(nickname, 24)) throw ApiError("BAD_REQUEST", "nickname must be 1-24 printable characters");
        if (rateLimited(registerByIp_, ip, cfg_.registerPerIpPerMin)) throw ApiError("RATE_LIMITED", "too many registrations");
        std::string salt = crypto::randomHex(16);
        std::string hash = crypto::pbkdf2(password, salt, cfg_.pbkdf2Iterations);
        auto& cn = conn();
        int64_t now = time::wallMs();
        db::Tx tx(cn);
        if (!cn.query("SELECT id FROM users WHERE username=?", {username}).empty()) throw ApiError("USERNAME_TAKEN", "username already exists");
        int64_t id = 0;
        try {
            id = cn.query("INSERT INTO users(username,nickname,pass_hash,salt,iterations,level,exp,currency,created_at) VALUES(?,?,?,?,?,0,0,?,?)",
                          {username, nickname, hash, salt, cfg_.pbkdf2Iterations, world_.startCurrency, now}).lastInsertId;
        } catch (const db::DbError& e) {
            if (e.duplicateKey) throw ApiError("USERNAME_TAKEN", "username already exists");
            throw;
        }
        cn.query("INSERT INTO transactions(user_id,kind,amount,balance_after,ref,created_at) VALUES(?,?,?,?,?,?)",
                 {id, "initial_grant", world_.startCurrency, world_.startCurrency, "register", now});
        tx.commit();
        ++registrations_;
        log::info("registered user {} '{}' from {}", id, username, ip);
        return {{"userId", id}};
    }

    json::object login(const json::object& req, const std::string& ip) {
        auto username = ju::str(req, "username");
        auto password = ju::str(req, "password");
        auto cityId = ju::str(req, "cityId");
        if (username.empty() || password.empty() || password.size() > 128 || username.size() > 64)
            throw ApiError("INVALID_CREDENTIALS", "invalid username or password");
        if (!cityId.empty() && !cityCfg(cityId)) throw ApiError("BAD_REQUEST", "unknown cityId");
        if (rateLimited(loginByIp_, ip, cfg_.loginPerIpPerMin)) throw ApiError("RATE_LIMITED", "too many login attempts");
        auto key = lower(username);
        {
            std::lock_guard lk(rlMu_);
            auto fl = failedLogins_.find(key);
            if (fl != failedLogins_.end() && fl->second.first >= cfg_.maxFailedLogins &&
                time::now() < fl->second.second + std::chrono::seconds(cfg_.lockoutSec))
                throw ApiError("RATE_LIMITED", "account temporarily locked after failed logins");
        }
        auto r = conn().query("SELECT id, pass_hash, salt, iterations, banned_until, COALESCE(ban_reason,'') FROM users WHERE username=?", {username});
        bool found = !r.empty();
        // always hash, even for unknown users (no user-enumeration timing oracle)
        std::string salt = found ? r.first().str(2) : std::string(32, '0');
        int iters = found ? static_cast<int>(r.first().i64(3)) : cfg_.pbkdf2Iterations;
        bool ok = crypto::constantTimeEquals(crypto::pbkdf2(password, salt, iters), found ? r.first().str(1) : std::string(64, 'x')) && found;
        if (!ok) {
            std::lock_guard lk(rlMu_);
            auto& f = failedLogins_[key];
            f.first++;
            f.second = time::now();
            ++loginsFailed_;
            throw ApiError("INVALID_CREDENTIALS", "invalid username or password");
        }
        {
            std::lock_guard lk(rlMu_);
            failedLogins_.erase(key);
        }
        int64_t uid = r.first().i64(0);
        if (r.first().i64(4) > time::wallMs()) throw ApiError("ACCOUNT_BANNED", "account suspended: " + r.first().str(5));
        // still on a live server (connected elsewhere or link-dead)? -> same server, keeps one copy of the player
        std::optional<ServerInfo> target = presenceServer(uid);
        std::string ticketCity = cityId;
        if (target) ticketCity.clear(); // the player may already be in a city there
        else {
            if (!registryOk_) throw ApiError("CLUSTER_UNAVAILABLE", "cluster registry unavailable");
            target = pick(cityId.empty() ? cfg_.defaultCity : cityId);
            if (!target) {
                bool any = false;
                for (auto& s : servers()) any = any || s.status == "online";
                throw ApiError(any ? "SERVER_FULL" : "MAINTENANCE", any ? "no game server has room in this city" : "no game server available");
            }
        }
        int64_t exp = 0;
        auto ticket = ticketFor(uid, target->id, ticketCity, exp);
        ++loginsOk_;
        log::info("login user {} from {} -> {}{}", uid, ip, target->id, ticketCity.empty() ? "" : " (" + ticketCity + ")");
        return {{"userId", uid}, {"serverId", target->id}, {"host", target->host}, {"port", target->port}, {"ticket", ticket},
                {"expiresAtMs", exp}};
    }

    json::object resume(const json::object& req, const std::string& ip) {
        auto token = ju::str(req, "resumeToken");
        if (rateLimited(resumeByIp_, ip, cfg_.resumePerIpPerMin)) throw ApiError("RATE_LIMITED", "too many resume attempts");
        if (token.size() != 64) throw ApiError("RESUME_INVALID", "invalid resume token");
        auto r = conn().query("SELECT user_id, expires_at FROM resume_tokens WHERE token_hash=?", {crypto::sha256Hex(token)});
        if (r.empty() || r.first().i64(1) <= time::wallMs()) throw ApiError("RESUME_INVALID", "resume token unknown or expired");
        int64_t uid = r.first().i64(0);
        auto target = presenceServer(uid);
        if (!target) target = pick(cfg_.defaultCity);
        if (!target)
            for (auto& s : servers()) if (s.status == "online") { target = s; break; }
        if (!target) throw ApiError("MAINTENANCE", "no game server available");
        ++resumes_;
        return {{"userId", uid}, {"serverId", target->id}, {"host", target->host}, {"port", target->port}};
    }

    json::object cities() {
        auto list = servers();
        json::array a;
        for (auto& cc : world_.cities) {
            int64_t users = 0, cap = 0;
            int minLevel = cc.minLevel;
            json::array inst;
            for (auto& s : list) {
                auto ci = s.cities.if_contains(cc.id);
                if (!ci || !ci->is_object()) continue;
                auto& o = ci->as_object();
                int64_t u = ju::i64(o, "users", 0), cp = ju::i64(o, "capacity", 0);
                std::string st = s.status == "online" ? ju::str(o, "status", "online") : s.status;
                minLevel = static_cast<int>(ju::i64(o, "minLevel", minLevel));
                if (st == "online") { users += u; cap += cp; }
                inst.push_back(json::object{{"serverId", s.id}, {"users", u}, {"capacity", cp}, {"status", st}});
            }
            a.push_back(json::object{{"id", cc.id}, {"name", cc.name}, {"minLevel", minLevel}, {"users", users}, {"capacity", cap},
                                     {"instances", inst}});
        }
        return {{"cities", a}};
    }

    json::object serversJson() {
        json::array a;
        int64_t now = time::wallMs();
        std::lock_guard lk(regMu_);
        for (auto& s : servers_)
            a.push_back(json::object{{"id", s.id}, {"host", s.host}, {"port", s.port}, {"status", s.status}, {"ts", s.ts},
                                     {"alive", now - s.ts < cfg_.cluster.serverTtlSec * 1000LL}, {"cities", s.cities}});
        return {{"servers", a}};
    }

    json::object health() {
        size_t n = servers().size();
        return {{"gatewayId", cfg_.gatewayId}, {"version", VC_VERSION}, {"redis", redis_->connected()}, {"db", dbOk_.load()},
                {"servers", n}, {"timestampMs", time::wallMs()}};
    }

    void countError(const std::string& code) {
        std::lock_guard lk(errMu_);
        ++errorsByCode_[code];
    }
    json::object metrics() {
        json::object errs;
        {
            std::lock_guard lk(errMu_);
            for (auto& [k, v] : errorsByCode_) errs[k] = v;
        }
        auto lat = latency_.snapshot();
        return {{"gatewayId", cfg_.gatewayId}, {"loginsOk", loginsOk_.load()}, {"loginsFailed", loginsFailed_.load()},
                {"registrations", registrations_.load()}, {"resumes", resumes_.load()}, {"queued", queued.load()},
                {"workers", cfg_.workers}, {"latencyMs", json::object{{"p50", lat.p50}, {"p95", lat.p95}, {"p99", lat.p99}}},
                {"errors", errs}, {"redis", redis_->connected()}, {"db", dbOk_.load()}, {"dbLatencyMs", dbLatencyMs_.load()}};
    }

    struct Latency {
        std::mutex m;
        std::deque<double> v;
        void add(double ms) {
            std::lock_guard lk(m);
            v.push_back(ms);
            if (v.size() > 2000) v.pop_front();
        }
        struct P { double p50 = 0, p95 = 0, p99 = 0; };
        P snapshot() {
            std::vector<double> s;
            {
                std::lock_guard lk(m);
                s.assign(v.begin(), v.end());
            }
            if (s.empty()) return {};
            std::sort(s.begin(), s.end());
            auto at = [&](double q) { return std::round(s[std::min(s.size() - 1, static_cast<size_t>(q * s.size()))] * 100) / 100; };
            return {at(0.5), at(0.95), at(0.99)};
        }
    };

    GatewayConfig cfg_;
    WorldConfig world_;
    asio::thread_pool pool_;
    std::shared_ptr<cluster::Redis> redis_;
    std::thread registryThread_;
    std::mutex mu_, regMu_, rlMu_;
    std::condition_variable cv_;
    bool stopping_ = false;
    std::vector<ServerInfo> servers_;
    std::map<std::string, int64_t> placements_; // "<serverId>|<cityId>" -> logins sent there since the last refresh
    std::atomic<bool> registryOk_{false}, dbOk_{false};
    std::atomic<double> dbLatencyMs_{0};
    std::unique_ptr<db::Connection> dbHealthConn_;
    std::map<std::string, std::deque<time::TimePoint>> loginByIp_, registerByIp_, resumeByIp_;
    std::map<std::string, std::pair<int, time::TimePoint>> failedLogins_;
    std::atomic<uint64_t> loginsOk_{0}, loginsFailed_{0}, registrations_{0}, resumes_{0};
    std::mutex errMu_;
    std::map<std::string, uint64_t> errorsByCode_;
    Latency latency_;
};

// ------------------------------------------------------------------------------------------------
// HTTPS front end

class HttpSession : public std::enable_shared_from_this<HttpSession> {
public:
    HttpSession(tcp::socket s, ssl::context& ctx, Gateway& gw) : stream_(std::move(s), ctx), gw_(gw) {
        boost::system::error_code ec;
        auto ep = beast::get_lowest_layer(stream_).socket().remote_endpoint(ec);
        if (!ec) ip_ = ep.address().to_string();
    }
    void start() {
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(10));
        stream_.async_handshake(ssl::stream_base::server, [self = shared_from_this()](beast::error_code ec) {
            if (!ec) self->read();
        });
    }

private:
    void read() {
        parser_.emplace();
        parser_->body_limit(8 * 1024);
        parser_->header_limit(8 * 1024);
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(30));
        http::async_read(stream_, buffer_, *parser_, [self = shared_from_this()](beast::error_code ec, size_t) {
            if (ec == http::error::body_limit) { self->reply(http::status::payload_too_large, R"({"ok":false,"error":"BAD_REQUEST","message":"body too large"})", false); return; }
            if (ec) { self->close(); return; }
            self->req_ = self->parser_->release();
            self->dispatch();
        });
    }
    void dispatch() {
        if (gw_.queued.load() >= gw_.cfg().maxQueue) {
            reply(http::status::service_unavailable, R"({"ok":false,"error":"SERVER_BUSY","message":"gateway overloaded, retry later"})", req_.keep_alive());
            return;
        }
        ++gw_.queued;
        auto self = shared_from_this();
        asio::post(gw_.pool(), [self] {
            --self->gw_.queued;
            std::string target(self->req_.target());
            auto [st, body] = self->gw_.handle(self->req_.method(), target.substr(0, target.find('?')), self->req_.body(),
                                               std::string(self->req_[http::field::authorization]), self->ip_);
            self->reply(st, std::move(body), self->req_.keep_alive());
        });
    }
    void reply(http::status st, std::string body, bool keepAlive) {
        auto res = std::make_shared<http::response<http::string_body>>(st, 11);
        res->set(http::field::server, "virtualcity-gateway");
        res->set(http::field::content_type, "application/json");
        res->set(http::field::cache_control, "no-store");
        res->set("X-Content-Type-Options", "nosniff");
        res->keep_alive(keepAlive);
        res->body() = std::move(body);
        res->prepare_payload();
        asio::dispatch(stream_.get_executor(), [self = shared_from_this(), res] {
            beast::get_lowest_layer(self->stream_).expires_after(std::chrono::seconds(30));
            http::async_write(self->stream_, *res, [self, res](beast::error_code ec, size_t) {
                if (ec || !res->keep_alive()) { self->close(); return; }
                self->read();
            });
        });
    }
    void close() {
        beast::get_lowest_layer(stream_).expires_after(std::chrono::seconds(2));
        stream_.async_shutdown([self = shared_from_this()](beast::error_code) {
            beast::error_code ec;
            beast::get_lowest_layer(self->stream_).socket().close(ec);
        });
    }

    beast::ssl_stream<beast::tcp_stream> stream_;
    beast::flat_buffer buffer_;
    std::optional<http::request_parser<http::string_body>> parser_;
    http::request<http::string_body> req_;
    std::string ip_;
    Gateway& gw_;
};

class Acceptor : public std::enable_shared_from_this<Acceptor> {
public:
    Acceptor(asio::io_context& io, ssl::context& ctx, Gateway& gw, const std::string& bind, int port) : io_(io), ctx_(ctx), gw_(gw), acc_(io) {
        tcp::endpoint ep(asio::ip::make_address(bind), static_cast<unsigned short>(port));
        acc_.open(ep.protocol());
        acc_.set_option(asio::socket_base::reuse_address(true));
        acc_.bind(ep);
        acc_.listen(asio::socket_base::max_listen_connections);
    }
    void start() { accept(); }
    void stop() {
        asio::post(io_, [self = shared_from_this()] {
            boost::system::error_code ec;
            self->acc_.close(ec);
        });
    }

private:
    void accept() {
        acc_.async_accept(asio::make_strand(io_), [self = shared_from_this()](boost::system::error_code ec, tcp::socket s) {
            if (ec == asio::error::operation_aborted) return;
            if (!ec) std::make_shared<HttpSession>(std::move(s), self->ctx_, self->gw_)->start();
            self->accept();
        });
    }
    asio::io_context& io_;
    ssl::context& ctx_;
    Gateway& gw_;
    tcp::acceptor acc_;
};

} // namespace

int main(int argc, char** argv) {
    std::string configPath = "config/gateway.json";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "--config" || a == "-c") && i + 1 < argc) configPath = argv[++i];
        else if (a == "--version") { std::cout << VC_VERSION << "\n"; return 0; }
        else if (a == "--help" || a == "-h") { std::cout << "virtualcity-gateway [--config config/gateway.json]\n"; return 0; }
        else { std::cerr << "unknown argument: " << a << "\n"; return 2; }
    }
    GatewayConfig cfg;
    WorldConfig world;
    try {
        cfg = loadConfig(configPath);
        log::init(log::parseLevel(cfg.logLevel), cfg.logFile.empty() ? "" : cfg.path(cfg.logFile));
        world = WorldConfig::load(cfg.worldFile);
    } catch (const std::exception& e) {
        std::cerr << "configuration error: " << e.what() << "\n";
        return 1;
    }
    log::info("Virtual City gateway {} starting (id={}, {}, workers={})", VC_VERSION, cfg.gatewayId, OPENSSL_VERSION_TEXT, cfg.workers);

    asio::io_context io(cfg.ioThreads);
    auto guard = asio::make_work_guard(io);
    std::unique_ptr<Gateway> gw;
    std::shared_ptr<ssl::context> tls;
    std::shared_ptr<Acceptor> acc;
    try {
        tls = net::makeServerTlsContext(cfg.certFile, cfg.keyFile, cfg.tlsMinVersion);
        gw = std::make_unique<Gateway>(cfg, std::move(world), io);
        acc = std::make_shared<Acceptor>(io, *tls, *gw, cfg.bind, cfg.port);
    } catch (const std::exception& e) {
        log::error("startup failed: {}", e.what());
        return 1;
    }
    gw->start();
    acc->start();
    log::info("gateway endpoint https://{}:{}/v1/ (redis {}:{}, default city {})", cfg.bind, cfg.port, cfg.cluster.redis.host,
              cfg.cluster.redis.port, cfg.defaultCity);

    asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](boost::system::error_code ec, int sig) {
        if (ec) return;
        log::info("signal {} received: stopping", sig);
        acc->stop();
        guard.reset();
        std::thread([&] {
            gw->stop();
            io.stop();
        }).detach();
    });
    std::vector<std::thread> threads;
    for (int i = 0; i < std::max(1, cfg.ioThreads); ++i) threads.emplace_back([&] { io.run(); });
    for (auto& t : threads) t.join();
    log::info("bye");
    return 0;
}
