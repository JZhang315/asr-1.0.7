#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>

#include "coordinator/coordinator.hpp"

int main(int argc, char** argv) {
  try {
    const wf::Options opt(argc, argv,
                          {{"bind", "127.0.0.1"},
                           {"port", "7000"},
                           {"node-bind", "127.0.0.1"},
                           {"node-port", "7001"},
                           {"monitor-bind", "127.0.0.1"},
                           {"monitor-port", "7080"},
                           {"monitor-files", "monitor/dist"},
                           {"data", "profiles.jsonl"},
                           {"moderation", "moderation.jsonl"},
                           {"backups", "backups"},
                           {"backup-minutes", "360"},
                           {"backup-count", "28"},
                           {"tls-cert", ""},
                           {"tls-key", ""},
                           {"allow-plain", "off"},
                           {"replays", "replays"},
                           {"replay-days", "30"},
                           {"replay-mb", "10000"},
                           {"max-clients", "10000"},
                           {"max-unknown-per-address", "100"},
                           {"auth", "dev"},
                           {"steam-app-id", "0"},
                           {"steam-identity", "wickfall"},
                           {"steam-host", "partner.steam-api.com"},
                           {"steam-port", "443"},
                           {"queue-wait-ms", "20000"},
                           {"session-grace-ms", "90000"},
                           {"queue-grace-ms", "15000"},
                           {"node-grace-ms", "30000"}});
    wf::CoordinatorConfig config;
    config.bind = opt.text("bind");
    config.port = static_cast<unsigned short>(opt.number("port", 0, 65535));
    config.dataPath = opt.text("data");
    config.replays = {opt.text("replays"), static_cast<int>(opt.number("replay-days", 1, 36500)), opt.number("replay-mb", 1, 100000000)};
    config.servers.wantsReplays = !config.replays.folder.empty();
    config.moderationPath = opt.text("moderation");
    config.backupFolder = opt.text("backups");
    config.backupEvery = std::chrono::minutes(opt.number("backup-minutes", 1, 1000000));
    config.backupsKept = static_cast<std::size_t>(opt.number("backup-count", 1, 100000));
    config.tlsCert = opt.text("tls-cert");
    config.tlsKey = opt.text("tls-key");
    config.allowPlain = opt.flag("allow-plain");
    if (config.tlsCert.empty() != config.tlsKey.empty()) throw std::invalid_argument("--tls-cert and --tls-key belong together");
    config.maxUnknown = static_cast<std::size_t>(opt.number("max-unknown-per-address", 1, 1000000));
    config.maxClients = static_cast<std::size_t>(opt.number("max-clients", 1, 1000000));
    config.matchmaking.maxWait = static_cast<double>(opt.number("queue-wait-ms", 0, 600000)) / 1000;
    config.sessionGrace = wf::milliseconds(opt.number("session-grace-ms", 0, 600000));
    config.queueGrace = wf::milliseconds(opt.number("queue-grace-ms", 0, 600000));
    config.servers.bind = opt.text("node-bind");
    config.servers.port = static_cast<unsigned short>(opt.number("node-port", 0, 65535));
    config.servers.secret = wf::nodeSecretFromEnv();
    config.servers.nodeGrace = wf::milliseconds(opt.number("node-grace-ms", 0, 600000));

    const std::string viewKey = wf::keyFromEnv("WICKFALL_MONITOR_KEY"), adminKey = wf::keyFromEnv("WICKFALL_ADMIN_KEY");
    if (!viewKey.empty() || !adminKey.empty()) {
      config.monitor = {.bind = opt.text("monitor-bind"),
                        .port = static_cast<unsigned short>(opt.number("monitor-port", 0, 65535)),
                        .key = viewKey,
                        .adminKey = adminKey,
                        .files = opt.text("monitor-files")};
      if (!wf::asio::ip::make_address(config.monitor->bind).is_loopback())
        wf::logLine("WARNING: the monitor is reachable from outside, and does not encrypt: put it behind a proxy that does");
    }

    if (config.tlsCert.empty() && !wf::asio::ip::make_address(config.bind).is_loopback())
      wf::logLine("WARNING: logins and tickets are not encrypted; see --tls-cert");
    if (opt.text("auth") == "steam") {
      const char* key = std::getenv("WICKFALL_STEAM_KEY");  // not an option: those show in process listings
      config.steam = {.host = opt.text("steam-host"),
                      .port = opt.text("steam-port"),
                      .key = key != nullptr ? key : "",
                      .appId = opt.number("steam-app-id", 0, 4294967295L),
                      .identity = opt.text("steam-identity")};
    } else if (opt.text("auth") != "dev") {
      throw std::invalid_argument("--auth must be dev or steam");
    } else if (!wf::asio::ip::make_address(config.bind).is_loopback()) {
      wf::logLine("WARNING: --auth dev on a public address lets anyone create accounts; use --auth steam");
    }

    wf::asio::io_context io;
    wf::Coordinator coordinator(io, config);
    wf::asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](boost::system::error_code, int) { io.stop(); });
    std::printf("ready clients=%d nodes=%d", coordinator.clientPort(), coordinator.nodePort());
    if (config.monitor) std::printf(" monitor=%d", coordinator.monitorPort());
    std::printf("\n");
    std::fflush(stdout);
    io.run();
    wf::logLine("coordinator stopped");
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "coordinator: %s\n", e.what());
    return 1;
  }
}
