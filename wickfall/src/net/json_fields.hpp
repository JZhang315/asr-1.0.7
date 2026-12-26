#pragma once
#include <boost/json.hpp>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace wf {

namespace json = boost::json;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

// Field access for untrusted messages: nullopt if missing or the wrong type.
std::optional<std::int64_t> getInt(const json::object& o, std::string_view key);
std::optional<int> getInt(const json::object& o, std::string_view key, int min, int max);
std::optional<std::string> getString(const json::object& o, std::string_view key, std::size_t maxLength);
std::optional<double> getNumber(const json::object& o, std::string_view key);  // finite and not negative
bool getBool(const json::object& o, std::string_view key, bool fallback);

}  // namespace wf
