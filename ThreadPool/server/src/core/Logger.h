// Logger.h - small thread-safe logger (console + optional file).
#pragma once

#include <sstream>
#include <string>
#include <mutex>
#include <fstream>
#include <atomic>

namespace arena {

enum class LogLevel : int { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4, Off = 5 };

class Logger {
public:
    static Logger& instance();

    void setLevel(LogLevel lvl) { level_.store((int)lvl); }
    LogLevel level() const { return (LogLevel)level_.load(); }
    bool enabled(LogLevel lvl) const { return (int)lvl >= level_.load(); }

    // Opens (appends) a log file. Empty path = console only.
    bool openFile(const std::string& path);
    void setConsole(bool on) { console_ = on; }

    void write(LogLevel lvl, const char* file, int line, const std::string& msg);

    static LogLevel parseLevel(const std::string& s);
    static const char* levelName(LogLevel lvl);

private:
    Logger() = default;
    std::atomic<int> level_{(int)LogLevel::Info};
    bool console_ = true;
    std::mutex mu_;
    std::ofstream file_;
};

// RAII stream collector: LOG_INFO() << "x=" << x;
class LogLine {
public:
    LogLine(LogLevel lvl, const char* file, int line) : lvl_(lvl), file_(file), line_(line) {}
    ~LogLine() { Logger::instance().write(lvl_, file_, line_, os_.str()); }
    std::ostringstream& stream() { return os_; }
private:
    LogLevel lvl_;
    const char* file_;
    int line_;
    std::ostringstream os_;
};

} // namespace arena

#define ARENA_LOG(lvl) \
    if (!::arena::Logger::instance().enabled(lvl)) {} else ::arena::LogLine(lvl, __FILE__, __LINE__).stream()

#define LOG_TRACE() ARENA_LOG(::arena::LogLevel::Trace)
#define LOG_DEBUG() ARENA_LOG(::arena::LogLevel::Debug)
#define LOG_INFO()  ARENA_LOG(::arena::LogLevel::Info)
#define LOG_WARN()  ARENA_LOG(::arena::LogLevel::Warn)
#define LOG_ERROR() ARENA_LOG(::arena::LogLevel::Error)
