#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace vc::crypto {
std::string randomHex(size_t bytes);
uint64_t randomU64();
std::string sha256Hex(std::string_view data);
// PBKDF2-HMAC-SHA256; returns hex digest (32 bytes)
std::string pbkdf2(std::string_view password, std::string_view saltHex, int iterations);
bool constantTimeEquals(std::string_view a, std::string_view b);
std::string hmacSha256Hex(std::string_view key, std::string_view data);
std::string hmacSha256Raw(std::string_view key, std::string_view data);
std::string sha256Raw(std::string_view data);
std::string toHex(std::string_view raw);
std::optional<std::string> base64Decode(std::string_view in, size_t maxDecoded);
std::string base64Encode(std::string_view in);
} // namespace vc::crypto
