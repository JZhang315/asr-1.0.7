#pragma once
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "net/json_fields.hpp"

namespace wf {

std::string randomToken(std::size_t bytes);  // hex, from the system's secure source
std::string sha256Hex(std::string_view data);
std::string toBase64(std::string_view data);
std::optional<std::string> fromBase64(std::string_view text);
bool secretsEqual(std::string_view a, std::string_view b);  // constant time

enum class Level { Info, Warning, Error };
void logLine(std::string_view message, Level level = Level::Info);  // timestamped, to stderr
// Also hand every line to this. Set it once, before other threads start; it is called on whichever logs.
void setLogListener(std::function<void(std::string_view message, Level level)> listener);

// "--key value" command line options. Throws std::invalid_argument on unknown
// keys, missing values and out-of-range numbers.
class Options {
 public:
  Options(int argc, char** argv, std::map<std::string, std::string> defaults);
  const std::string& text(const std::string& key) const { return values_.at(key); }
  long number(const std::string& key, long min, long max) const;
  bool flag(const std::string& key) const;  // "on" or "off"

 private:
  std::map<std::string, std::string> values_;
};

// Shared secret for the coordinator <-> match server link. From the environment
// so it does not show up in process listings.
std::string nodeSecretFromEnv();
// A key for the monitor, or nothing if it is not set. Throws if it is too short to be safe.
std::string keyFromEnv(const char* name);

}  // namespace wf
