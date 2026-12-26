#include "net/util.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <stdexcept>
#include <vector>

namespace wf {
namespace {

std::string toHex(const unsigned char* data, std::size_t size) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(size * 2);
  for (std::size_t i = 0; i < size; ++i) {
    out += kDigits[data[i] >> 4];
    out += kDigits[data[i] & 15];
  }
  return out;
}

}  // namespace

std::string randomToken(std::size_t bytes) {
  std::vector<unsigned char> buffer(bytes);
  if (RAND_bytes(buffer.data(), static_cast<int>(bytes)) != 1)
    throw std::runtime_error("secure random source unavailable");
  return toHex(buffer.data(), bytes);
}

std::string sha256Hex(std::string_view data) {
  std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
  unsigned int size = 0;
  if (EVP_Digest(data.data(), data.size(), digest.data(), &size, EVP_sha256(), nullptr) != 1)
    throw std::runtime_error("sha256 failed");
  return toHex(digest.data(), size);
}

std::string toBase64(std::string_view data) {
  std::string out(4 * ((data.size() + 2) / 3) + 1, '\0');  // and a zero that OpenSSL adds
  const int size = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), reinterpret_cast<const unsigned char*>(data.data()),
                                   static_cast<int>(data.size()));
  out.resize(static_cast<std::size_t>(size));
  return out;
}

std::optional<std::string> fromBase64(std::string_view text) {
  if (text.empty()) return std::string();
  if (text.size() % 4 != 0 || text.find('=') < text.size() - 2) return std::nullopt;  // OpenSSL would let the latter pass
  std::string out(text.size() / 4 * 3, '\0');
  if (EVP_DecodeBlock(reinterpret_cast<unsigned char*>(out.data()), reinterpret_cast<const unsigned char*>(text.data()),
                      static_cast<int>(text.size())) < 0)
    return std::nullopt;
  out.resize(out.size() - static_cast<std::size_t>(text.ends_with("==") ? 2 : text.ends_with('=') ? 1 : 0));
  return out;
}

bool secretsEqual(std::string_view a, std::string_view b) {
  return a.size() == b.size() && CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

std::function<void(std::string_view, Level)>& logListener() {
  static std::function<void(std::string_view, Level)> listener;
  return listener;
}
void setLogListener(std::function<void(std::string_view, Level)> listener) { logListener() = std::move(listener); }

void logLine(std::string_view message, Level level) {
  if (const auto& listener = logListener()) listener(message, level);
  const std::time_t now = std::time(nullptr);
  std::tm tm{};
  gmtime_r(&now, &tm);
  char stamp[32];
  std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &tm);
  std::fprintf(stderr, "%s %.*s\n", stamp, static_cast<int>(message.size()), message.data());
}

Options::Options(int argc, char** argv, std::map<std::string, std::string> defaults)
    : values_(std::move(defaults)) {
  for (int i = 1; i < argc; i += 2) {
    const std::string arg = argv[i];
    const auto it = arg.starts_with("--") ? values_.find(arg.substr(2)) : values_.end();
    if (it == values_.end()) {
      std::string known;
      for (const auto& [key, value] : values_) known += "\n  --" + key + " (default: " + value + ")";
      throw std::invalid_argument("unknown option " + arg + "; options are:" + known);
    }
    if (i + 1 >= argc) throw std::invalid_argument("missing value for " + arg);
    it->second = argv[i + 1];
  }
}

long Options::number(const std::string& key, long min, long max) const {
  const std::string& raw = values_.at(key);
  char* end = nullptr;
  const long v = std::strtol(raw.c_str(), &end, 10);
  if (raw.empty() || *end != '\0' || v < min || v > max)
    throw std::invalid_argument("--" + key + " must be a number from " + std::to_string(min) + " to " +
                                std::to_string(max));
  return v;
}

bool Options::flag(const std::string& key) const {
  const std::string& raw = values_.at(key);
  if (raw != "on" && raw != "off") throw std::invalid_argument("--" + key + " must be on or off");
  return raw == "on";
}

std::string keyFromEnv(const char* name) {
  const char* key = std::getenv(name);
  if (key == nullptr || *key == '\0') return {};
  if (std::string_view(key).size() < 16) throw std::invalid_argument(std::string(name) + " needs at least 16 characters");
  return key;
}

std::string nodeSecretFromEnv() {
  const char* secret = std::getenv("WICKFALL_NODE_SECRET");
  if (secret == nullptr || std::string_view(secret).size() < 16)
    throw std::invalid_argument("set WICKFALL_NODE_SECRET to at least 16 characters (same on every process)");
  return secret;
}

}  // namespace wf
