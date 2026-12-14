// Random.h - small deterministic PRNG (xorshift64*) used by the battle
// simulation so a battle with the same seed replays identically, plus a
// helper for cryptographically strong tokens.
#pragma once

#include <cstdint>
#include <string>

namespace arena {

class Rng {
public:
    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ull) : s_(seed ? seed : 0x9E3779B97F4A7C15ull) {}
    uint64_t next() {
        s_ ^= s_ >> 12; s_ ^= s_ << 25; s_ ^= s_ >> 27;
        return s_ * 2685821657736338717ull;
    }
    // [0, n)
    uint32_t below(uint32_t n) { return n ? (uint32_t)(next() % n) : 0; }
    // [0, 1)
    float unit() { return (float)((next() >> 40) * (1.0 / 16777216.0)); }
    float range(float a, float b) { return a + (b - a) * unit(); }
    uint64_t state() const { return s_; }
private:
    uint64_t s_;
};

// 32 hex chars from the OS CSPRNG (std::random_device). Used for session tokens.
std::string randomToken();
uint64_t randomSeed();

} // namespace arena
