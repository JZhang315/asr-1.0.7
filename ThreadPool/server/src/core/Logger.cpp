#include "core/Logger.h"
#include "core/Platform.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <algorithm>
#include <cctype>

namespace arena {

Logger& Logger::instance() {
    static Logger g;
    return g;
}

bool Logger::openFile(const std::string& path) {
    std::lock_guard<std::mutex> lk(mu_);
    if (file_.is_open()) file_.close();
    if (path.empty()) return true;
    file_.open(path, std::ios::app);
    return file_.is_open();
}

const char* Logger::levelName(LogLevel lvl) {
    switch (lvl) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
        default: return "OFF  ";
    }
}

LogLevel Logger::parseLevel(const std::string& in) {
    std::string s = in;
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (s == "trace") return LogLevel::Trace;
    if (s == "debug") return LogLevel::Debug;
    if (s == "info")  return LogLevel::Info;
    if (s == "warn" || s == "warning") return LogLevel::Warn;
    if (s == "error") return LogLevel::Error;
    if (s == "off" || s == "none") return LogLevel::Off;
    return LogLevel::Info;
}

static const char* baseName(const char* path) {
    const char* b = path;
    for (const char* p = path; *p; ++p) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

void Logger::write(LogLevel lvl, const char* file, int line, const std::string& msg) {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char ts[64];
    std::snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d.%03d",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (int)ms);

    std::string lineStr;
    lineStr.reserve(msg.size() + 96);
    lineStr += ts;
    lineStr += " [";
    lineStr += levelName(lvl);
    lineStr += "] ";
    lineStr += msg;
    lineStr += "  (";
    lineStr += baseName(file);
    lineStr += ":";
    lineStr += std::to_string(line);
    lineStr += ")\n";

    std::lock_guard<std::mutex> lk(mu_);
    if (console_) {
        std::fputs(lineStr.c_str(), lvl >= LogLevel::Warn ? stderr : stdout);
        if (lvl >= LogLevel::Warn) std::fflush(stderr); else std::fflush(stdout);
    }
    if (file_.is_open()) {
        file_ << lineStr;
        file_.flush();
    }
}

} // namespace arena
