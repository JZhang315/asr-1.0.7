#pragma once
#include <array>
#include <cstdint>
#include <utility>

namespace wf {

// xoshiro256**. Used instead of <random> distributions because those are not
// specified bit-for-bit, and replays must match across standard libraries.
// Not for secrets: session tokens come from std::random_device.
class Rng {
 public:
  explicit Rng(std::uint64_t seed) {
    for (auto& word : s_) {
      seed += 0x9e3779b97f4a7c15ULL;
      std::uint64_t z = seed;
      z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
      z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
      word = z ^ (z >> 31);
    }
  }

  std::uint64_t next() {
    const std::uint64_t result = rotl(s_[1] * 5, 7) * 9;
    const std::uint64_t t = s_[1] << 17;
    s_[2] ^= s_[0];
    s_[3] ^= s_[1];
    s_[1] ^= s_[2];
    s_[0] ^= s_[3];
    s_[2] ^= t;
    s_[3] = rotl(s_[3], 45);
    return result;
  }

  // Uniform in [0, n). n must be positive.
  int below(int n) {
    const auto bound = static_cast<std::uint64_t>(n);
    const std::uint64_t limit = UINT64_MAX - UINT64_MAX % bound;
    std::uint64_t v = next();
    while (v >= limit) v = next();
    return static_cast<int>(v % bound);
  }

  bool percent(int p) { return p > 0 && below(100) < p; }

  template <class Container>
  void shuffle(Container& c) {
    for (int i = static_cast<int>(c.size()) - 1; i > 0; --i)
      std::swap(c[static_cast<std::size_t>(i)], c[static_cast<std::size_t>(below(i + 1))]);
  }

 private:
  static std::uint64_t rotl(std::uint64_t x, int k) { return (x << k) | (x >> (64 - k)); }
  std::array<std::uint64_t, 4> s_{};
};

}  // namespace wf
