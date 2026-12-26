#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace wf {

// How much this process uses, for monitoring.

double threadCpuSeconds();   // of the calling thread
double processCpuSeconds();  // of all threads together
double memoryMb();           // 0 where the system does not say

// Turns a counter that only ever rises into what happened per second since it was last asked.
// Asked again too soon to tell, it repeats itself.
class Rate {
 public:
  explicit Rate(double start = 0) : last_(start) {}
  double next(double total, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) {
    const double seconds = std::chrono::duration<double>(now - at_).count();
    if (seconds < 0.5) return rate_;
    rate_ = std::max(0.0, (total - last_) / seconds);
    last_ = total;
    at_ = now;
    return rate_;
  }

 private:
  double last_;
  double rate_ = 0;
  std::chrono::steady_clock::time_point at_ = std::chrono::steady_clock::now();
};

// Everything that went through this process's connections since it was started.
struct NetTotals {
  std::atomic<std::uint64_t> received{0};   // messages
  std::atomic<std::uint64_t> sentBytes{0};
  std::atomic<std::uint64_t> dropped{0};    // connections closed for breaking a limit
};
NetTotals& netTotals();

// How long things take, from any thread. Counts in steps of about 19%, which is plenty to
// tell a good minute from a bad one.
class Stopwatches {
 public:
  void add(std::chrono::steady_clock::duration took) {
    const double us = std::max(1.0, std::chrono::duration<double, std::micro>(took).count());
    const auto step = static_cast<std::size_t>(std::log2(us) * kPerDoubling);
    steps_[std::min(step, kSteps - 1)].fetch_add(1, std::memory_order_relaxed);
  }
  // Below what time `share` of all stayed, in milliseconds, and start counting anew. 0 if there were none.
  double takeMs(double share) {
    std::array<std::uint32_t, kSteps> counts;
    std::uint64_t total = 0;
    for (std::size_t i = 0; i < kSteps; ++i) total += counts[i] = steps_[i].exchange(0, std::memory_order_relaxed);
    if (total == 0) return 0;
    const auto wanted = static_cast<std::uint64_t>(std::ceil(share * static_cast<double>(total)));
    std::uint64_t seen = 0;
    std::size_t i = 0;
    while (i + 1 < kSteps && (seen += counts[i]) < wanted) ++i;
    return std::exp2(static_cast<double>(i + 1) / kPerDoubling) / 1000;
  }

 private:
  static constexpr double kPerDoubling = 4;
  static constexpr std::size_t kSteps = 104;  // up to about a minute
  std::array<std::atomic<std::uint32_t>, kSteps> steps_{};
};

}  // namespace wf
