#include <algorithm>
#include <csignal>
#include <cstdio>
#include <exception>
#include <thread>

#include "matchserver/match_server.hpp"

int main(int argc, char** argv) {
  try {
    const wf::Options opt(argc, argv,
                          {{"node", "node-1"},
                           {"region", "local"},
                           {"bind", "127.0.0.1"},
                           {"port", "7100"},
                           {"public-host", "127.0.0.1"},
                           {"capacity", "200"},
                           {"workers", "0"},
                           {"max-spectators", "32"},
                           {"coordinator-host", "127.0.0.1"},
                           {"coordinator-port", "7001"},
                           {"coordinator-tls", "off"},
                           {"coordinator-ca", ""},
                           {"max-unknown-per-address", "100"},
                           {"join-ms", "15000"},
                           {"prep-ms", "30000"},
                           {"combat-init-ms", "2000"},
                           {"settlement-ms", "4000"},
                           {"battle-chunk-ms", "3000"},
                           {"battle-lead-ms", "1000"},
                           {"playback-percent", "100"}});
    wf::MatchServerConfig config;
    config.nodeId = opt.text("node");
    config.region = opt.text("region");
    config.bind = opt.text("bind");
    config.port = static_cast<unsigned short>(opt.number("port", 0, 65535));
    config.publicHost = opt.text("public-host");
    config.capacity = static_cast<int>(opt.number("capacity", 1, 100000));
    config.workers = static_cast<std::size_t>(opt.number("workers", 0, 1024));
    if (config.workers == 0)  // one per core, leaving one for the network thread
      config.workers = std::max(2u, std::thread::hardware_concurrency()) - 1;
    config.maxSpectators = static_cast<std::size_t>(opt.number("max-spectators", 0, 10000));
    config.coordinatorHost = opt.text("coordinator-host");
    config.coordinatorPort = opt.text("coordinator-port");
    config.nodeSecret = wf::nodeSecretFromEnv();
    config.coordinatorTls = opt.flag("coordinator-tls");
    config.coordinatorCa = opt.text("coordinator-ca");
    config.maxUnknown = static_cast<std::size_t>(opt.number("max-unknown-per-address", 1, 1000000));
    config.timing.join = wf::milliseconds(opt.number("join-ms", 0, 600000));
    config.timing.preparation = wf::milliseconds(opt.number("prep-ms", 0, 600000));
    config.timing.combatInit = wf::milliseconds(opt.number("combat-init-ms", 0, 60000));
    config.timing.settlement = wf::milliseconds(opt.number("settlement-ms", 0, 60000));
    config.timing.battleChunk = wf::milliseconds(opt.number("battle-chunk-ms", 0, 60000));
    config.timing.battleLead = wf::milliseconds(opt.number("battle-lead-ms", 0, 60000));
    config.timing.playback = static_cast<double>(opt.number("playback-percent", 0, 1000)) / 100;

    wf::asio::io_context io;
    wf::MatchServer server(io, config, [&io] { io.stop(); });
    // First signal: let running matches finish. Second: quit now.
    wf::asio::signal_set signals(io, SIGINT, SIGTERM);
    signals.async_wait([&](boost::system::error_code, int) {
      signals.async_wait([&](boost::system::error_code, int) { io.stop(); });
      server.drain();
    });
    std::printf("ready clients=%d workers=%zu\n", server.port(), config.workers);
    std::fflush(stdout);
    io.run();
    wf::logLine("match server stopped");
    return 0;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "matchserver: %s\n", e.what());
    return 1;
  }
}
