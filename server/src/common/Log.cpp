#include "common/Log.h"
#include "common/Time.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <thread>

namespace vc::log {
namespace {
std::atomic<int> g_level{static_cast<int>(Level::Info)};
std::mutex g_mutex;
std::ofstream g_file;
const char* name(Level l) {
    switch (l) {
    case Level::Debug: return "DEBUG";
    case Level::Info: return "INFO ";
    case Level::Warn: return "WARN ";
    default: return "ERROR";
    }
}
} // namespace

void init(Level level, const std::string& filePath) {
    setLevel(level);
    if (!filePath.empty()) {
        std::error_code ec;
        auto parent = std::filesystem::path(filePath).parent_path();
        if (!parent.empty()) std::filesystem::create_directories(parent, ec);
        std::lock_guard lk(g_mutex);
        g_file.open(filePath, std::ios::app);
    }
}
void setLevel(Level level) { g_level = static_cast<int>(level); }
bool enabled(Level level) { return static_cast<int>(level) >= g_level.load(std::memory_order_relaxed); }
Level parseLevel(std::string_view s) {
    if (s == "debug") return Level::Debug;
    if (s == "warn") return Level::Warn;
    if (s == "error") return Level::Error;
    return Level::Info;
}
void write(Level level, std::string_view msg) {
    std::string line = std::format("{} [{}] {}\n", time::isoUtc(time::wallMs()), name(level), msg);
    std::lock_guard lk(g_mutex);
    (level >= Level::Warn ? std::cerr : std::cout) << line << std::flush;
    if (g_file.is_open()) { g_file << line; g_file.flush(); }
}
} // namespace vc::log
