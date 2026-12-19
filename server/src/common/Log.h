#pragma once
#include <format>
#include <string>
#include <string_view>

namespace vc::log {

enum class Level { Debug = 0, Info = 1, Warn = 2, Error = 3 };

void init(Level level, const std::string& filePath);
void setLevel(Level level);
Level parseLevel(std::string_view s);
bool enabled(Level level);
void write(Level level, std::string_view msg);

template <class... A> void debug(std::format_string<A...> f, A&&... a) { if (enabled(Level::Debug)) write(Level::Debug, std::format(f, std::forward<A>(a)...)); }
template <class... A> void info(std::format_string<A...> f, A&&... a)  { if (enabled(Level::Info))  write(Level::Info,  std::format(f, std::forward<A>(a)...)); }
template <class... A> void warn(std::format_string<A...> f, A&&... a)  { if (enabled(Level::Warn))  write(Level::Warn,  std::format(f, std::forward<A>(a)...)); }
template <class... A> void error(std::format_string<A...> f, A&&... a) { if (enabled(Level::Error)) write(Level::Error, std::format(f, std::forward<A>(a)...)); }

} // namespace vc::log
