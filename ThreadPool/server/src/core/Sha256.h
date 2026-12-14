// Sha256.h - standalone SHA-256 (no OpenSSL dependency so password hashing
// works even in a -DARENA_ENABLE_TLS=OFF build).
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace arena {

std::array<uint8_t, 32> sha256(const void* data, size_t len);
std::string sha256Hex(const std::string& s);

// Salted, iterated hash for stored passwords: hex( SHA256^iter( salt || password ) ).
std::string hashPassword(const std::string& password, const std::string& salt, int iterations = 2000);

} // namespace arena
