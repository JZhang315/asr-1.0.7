// Virtual City game server entry point (Windows + Linux).
#include <csignal>
#include <filesystem>
#include <iostream>
#include <thread>
#include <vector>

#include <boost/asio.hpp>
#include <openssl/opensslv.h>

#include "cluster/Redis.h"
#include "admin/AdminHttpServer.h"
#include "common/Config.h"
#include "common/Log.h"
#include "game/GameServer.h"
#include "net/Listener.h"
#include "telemetry/HostMetrics.h"

using namespace vc;
namespace asio = boost::asio;

static void usage() {
    std::cout << "virtualcity-server " << VC_VERSION << "\n"
              << "Usage: virtualcity-server [--config config/server.json]\n"
              << "  --config <file>   server configuration (paths inside are relative to the config dir's parent)\n"
              << "  --version         print version\n";
}

int main(int argc, char** argv) {
    std::string configPath = "config/server.json";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if ((a == "--config" || a == "-c") && i + 1 < argc) configPath = argv[++i];
        else if (a == "--version") { std::cout << VC_VERSION << "\n"; return 0; }
        else if (a == "--help" || a == "-h") { usage(); return 0; }
        else { std::cerr << "unknown argument: " << a << "\n"; usage(); return 2; }
    }
    ServerConfig cfg;
    WorldConfig world;
    try {
        cfg = ServerConfig::load(configPath);
        log::init(log::parseLevel(cfg.logLevel), cfg.logFile.empty() ? "" : cfg.path(cfg.logFile));
        world = WorldConfig::load(cfg.path(cfg.worldFile));
    } catch (const std::exception& e) {
        std::cerr << "configuration error: " << e.what() << "\n";
        return 1;
    }
    log::info("Virtual City server {} starting (id={}, {}, devMode={})", VC_VERSION, cfg.serverId, OPENSSL_VERSION_TEXT, cfg.devMode);
    if (cfg.devMode) log::warn("devMode is ON: developer ops (devTeleport, devGrantExp, devSetCurrency) are enabled. Disable in production!");

    asio::io_context netIo(cfg.ioThreads);
    asio::io_context logicIo(1);
    asio::thread_pool cryptoPool(2);
    auto netGuard = asio::make_work_guard(netIo);
    auto logicGuard = asio::make_work_guard(logicIo);

    std::shared_ptr<asio::ssl::context> tls;
    std::unique_ptr<game::GameServer> game;
    std::shared_ptr<net::Listener> listener;
    std::shared_ptr<admin::AdminHttpServer> adminSrv;
    std::shared_ptr<cluster::Redis> redis, redisSub;
    telemetry::HostMetrics host(netIo);
    try {
        tls = net::makeServerTlsContext(cfg.path(cfg.certFile), cfg.path(cfg.keyFile), cfg.tlsMinVersion);
        game = std::make_unique<game::GameServer>(cfg, std::move(world), logicIo, cryptoPool);
        game->setHostMetrics(&host);
        if (cfg.cluster.enabled) {
            cluster::RedisOptions vo;
            vo.host = cfg.cluster.redis.host;
            vo.port = cfg.cluster.redis.port;
            vo.user = cfg.cluster.redis.user;
            vo.password = cfg.cluster.redis.password;
            vo.db = cfg.cluster.redis.db;
            redis = cluster::Redis::create(netIo, vo, cfg.serverId + "-cmd");
            redisSub = cluster::Redis::create(netIo, vo, cfg.serverId + "-sub");
            auto* g = game.get();
            redisSub->setSubscriptions({"vc:srv:" + cfg.serverId, "vc:all"},
                                        [g](const std::string& ch, const std::string& msg) { g->onClusterMessage(ch, msg); });
            redis->onConnected([g] { g->onRedisConnected(); });
            game->setCluster(redis, redisSub);
        }
        net::SessionOptions so;
        so.maxFrameBytes = cfg.maxFrameBytes;
        so.maxReliableQueueBytes = cfg.maxReliableQueueBytes;
        so.pingIntervalMs = cfg.pingIntervalMs;
        so.idleTimeoutSec = cfg.idleTimeoutSec;
        listener = std::make_shared<net::Listener>(netIo, *tls, cfg.bind, cfg.port, cfg.maxConnections, *game, so);
        if (cfg.adminEnabled)
            adminSrv = std::make_shared<admin::AdminHttpServer>(netIo, *tls, cfg.adminBind, cfg.adminPort, cfg.serverId, cfg.readToken,
                                                                cfg.adminToken, *game);
    } catch (const std::exception& e) {
        log::error("startup failed: {}", e.what());
        return 1;
    }

    std::atomic<bool> stopping{false};
    game->onShutdownComplete = [&] {
        log::info("shutdown complete");
        listener->stop();
        if (adminSrv) adminSrv->stop();
        host.stop();
        if (redis) redis->stop();
        if (redisSub) redisSub->stop();
        netGuard.reset();
        logicGuard.reset();
        netIo.stop();
        logicIo.stop();
    };

    asio::signal_set signals(netIo, SIGINT, SIGTERM);
    std::function<void(boost::system::error_code, int)> onSignal = [&](boost::system::error_code ec, int sig) {
        if (ec) return;
        if (stopping.exchange(true)) {
            log::warn("second signal: exiting immediately");
            std::_Exit(130);
        }
        log::info("signal {} received: graceful shutdown", sig);
        listener->stop();
        game->requestShutdown(2, "signal");
        signals.async_wait(onSignal);
    };
    signals.async_wait(onSignal);

    listener->start();
    if (adminSrv) adminSrv->start();
    host.start();
    if (redis) { redis->start(); redisSub->start(); }
    game->start();
    log::info("game endpoint  tls://{}:{} (TLS >= {})", cfg.bind, cfg.port, cfg.tlsMinVersion);
    if (adminSrv) log::info("admin endpoint https://{}:{}/api/v1/", cfg.adminBind, cfg.adminPort);
    if (cfg.cluster.enabled)
        log::info("cluster mode: redis {}:{}, public address {}:{}, cities {}", cfg.cluster.redis.host, cfg.cluster.redis.port,
                  cfg.cluster.publicHost, cfg.cluster.publicPort, cfg.cluster.cities.empty() ? std::string("all") : [&] {
                      std::string s;
                      for (auto& c : cfg.cluster.cities) s += (s.empty() ? "" : ",") + c;
                      return s;
                  }());

    std::thread logicThread([&] { logicIo.run(); });
    std::vector<std::thread> io;
    for (int i = 0; i < std::max(1, cfg.ioThreads); ++i) io.emplace_back([&] { netIo.run(); });
    for (auto& t : io) t.join();
    logicThread.join();
    cryptoPool.join();
    game.reset();
    log::info("bye");
    return 0;
}
