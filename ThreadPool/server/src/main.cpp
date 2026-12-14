// main.cpp - gameserver entry point.
//   gameserver [--config=path] [--key=value ...]
#include "app/GameServer.h"
#include "core/Config.h"
#include "core/Logger.h"
#include "core/Platform.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <thread>

#ifdef _WIN32
  #include <windows.h>
#endif

namespace {

std::atomic<bool> g_stop{false};

#ifdef _WIN32
BOOL WINAPI consoleHandler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop.store(true);
        return TRUE;
    }
    return FALSE;
}
#else
void signalHandler(int) { g_stop.store(true); }
#endif

void installSignalHandlers() {
#ifdef _WIN32
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#else
    std::signal(SIGINT, signalHandler);
    std::signal(SIGTERM, signalHandler);
#endif
}

void usage() {
    std::puts("usage: gameserver [--config=config/server.conf] [--key=value ...]\n"
              "  Any key from the config file can be overridden on the command line, e.g.\n"
              "    gameserver --listen_port=7777 --tls_enabled=false --io_threads=8\n"
              "  --help      show this message\n"
              "  --version   print version");
}

} // namespace

int main(int argc, char** argv) {
    using namespace arena;

    Config cfg;
    std::vector<std::string> rest;
    cfg.applyArgs(argc, argv, &rest);
    for (const auto& a : rest) {
        if (a == "--help" || a == "-h") { usage(); return 0; }
        if (a == "--version") { std::puts("arena gameserver 1.0.0"); return 0; }
        std::fprintf(stderr, "unknown argument: %s\n", a.c_str());
        usage();
        return 2;
    }

    // Command line overrides win over the file, so load the file into a
    // separate object and let the explicit values take precedence.
    std::string configPath = cfg.getString("config", "config/server.conf");
    Config fileCfg;
    std::string err;
    if (!fileCfg.loadFile(configPath, &err)) {
        std::fprintf(stderr, "warning: %s (using defaults)\n", err.c_str());
    } else if (!err.empty()) {
        std::fprintf(stderr, "warning: %s\n", err.c_str());
    }
    for (const auto& kv : cfg.all()) fileCfg.set(kv.first, kv.second);

    ServerSettings settings = ServerSettings::fromConfig(fileCfg);
    Logger::instance().setLevel(Logger::parseLevel(settings.logLevel));
    if (!settings.logFile.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path(settings.logFile).parent_path(), ec);
        if (!Logger::instance().openFile(settings.logFile))
            std::fprintf(stderr, "warning: cannot open log file %s\n", settings.logFile.c_str());
    }

    installSignalHandlers();
    GameServer server(settings);
    if (!server.start(&err)) {
        LOG_ERROR() << "startup failed: " << err;
        return 1;
    }

    while (!g_stop.load()) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    LOG_INFO() << "shutdown signal received";
    server.stop();
    platform::shutdown();
    return 0;
}
