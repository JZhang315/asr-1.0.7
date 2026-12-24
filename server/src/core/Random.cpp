#include "core/Random.h"

#include <random>

namespace arena {

std::string randomToken() {
    static const char* hex = "0123456789abcdef";
    std::random_device rd;
    std::string out;
    out.reserve(32);
    for (int i = 0; i < 4; ++i) {
        uint32_t v = rd();
        for (int j = 0; j < 8; ++j) {
            out.push_back(hex[v & 0xF]);
            v >>= 4;
        }
    }
    return out;
}

uint64_t randomSeed() {
    std::random_device rd;
    return ((uint64_t)rd() << 32) ^ rd();
}

} // namespace arena
