// Sha256.h - standalone SHA-256 (no OpenSSL dependency so password hashing
// works even in a -DARENA_ENABLE_TLS=OFF build).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace arena {

std::array<uint8_t, 32> sha256(const void* data, size_t len);
std::string sha256Hex(const std::string& s);

// Incremental form for data that does not fit in memory (file uploads).
class Sha256Stream {
public:
    void update(const void* data, size_t len);
    std::string finishHex();      // the object must not be used afterwards
private:
    uint32_t h_[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    uint8_t buf_[64] = {};
    size_t used_ = 0;
    uint64_t total_ = 0;
};

// Salted, iterated hash for stored passwords: hex( SHA256^iter( salt || password ) ).
std::string hashPassword(const std::string& password, const std::string& salt, int iterations = 2000);

} // namespace arena
