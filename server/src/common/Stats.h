#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <vector>

#include "common/Time.h"

namespace vc {

struct Percentiles {
    size_t samples = 0;
    double min = 0, mean = 0, max = 0, p50 = 0, p95 = 0, p99 = 0;
};

inline std::optional<Percentiles> computePercentiles(std::vector<double> v) {
    if (v.empty()) return std::nullopt;
    std::sort(v.begin(), v.end());
    Percentiles p;
    p.samples = v.size();
    p.min = v.front();
    p.max = v.back();
    double sum = 0;
    for (double x : v) sum += x;
    p.mean = sum / static_cast<double>(v.size());
    auto at = [&](double q) {
        size_t idx = static_cast<size_t>(std::ceil(q * static_cast<double>(v.size()))) ;
        if (idx > 0) --idx;
        return v[std::min(idx, v.size() - 1)];
    };
    p.p50 = at(0.50);
    p.p95 = at(0.95);
    p.p99 = at(0.99);
    return p;
}

// Thread-safe ring of timestamped samples (used for global RTT window).
class SampleWindow {
public:
    explicit SampleWindow(double windowSec = 60.0, size_t maxSamples = 50000) : window_(windowSec), max_(maxSamples) {}
    void add(double v) {
        std::lock_guard lk(m_);
        auto n = time::now();
        q_.push_back({n, v});
        while (q_.size() > max_) q_.pop_front();
    }
    std::vector<double> values() {
        std::lock_guard lk(m_);
        auto cutoff = time::now() - std::chrono::duration_cast<time::Clock::duration>(std::chrono::duration<double>(window_));
        while (!q_.empty() && q_.front().first < cutoff) q_.pop_front();
        std::vector<double> out;
        out.reserve(q_.size());
        for (auto& [t, v] : q_) out.push_back(v);
        return out;
    }
private:
    std::mutex m_;
    double window_;
    size_t max_;
    std::deque<std::pair<time::TimePoint, double>> q_;
};

// Samples a monotonically increasing counter once per second; gives per-sec and per-min rates.
class RateTracker {
public:
    void sample(uint64_t total) {
        hist_[pos_ % hist_.size()] = total;
        ++pos_;
    }
    double perSec(size_t windowSec = 10) const { return rate(windowSec); }
    double perMin() const { return rate(60) * 60.0; }
private:
    double rate(size_t w) const {
        if (pos_ < 2) return 0;
        size_t avail = std::min<size_t>(pos_ - 1, std::min(w, hist_.size() - 1));
        uint64_t last = hist_[(pos_ - 1) % hist_.size()];
        uint64_t prev = hist_[(pos_ - 1 - avail) % hist_.size()];
        return avail ? static_cast<double>(last - prev) / static_cast<double>(avail) : 0;
    }
    std::array<uint64_t, 62> hist_{};
    size_t pos_ = 0;
};

// Token bucket rate limiter
struct TokenBucket {
    double capacity = 10, refillPerSec = 1, tokens = 10;
    time::TimePoint last = time::now();
    TokenBucket() = default;
    TokenBucket(double cap, double perSec) : capacity(cap), refillPerSec(perSec), tokens(cap) {}
    bool take(double n = 1) {
        auto t = time::now();
        tokens = std::min(capacity, tokens + time::seconds(last, t) * refillPerSec);
        last = t;
        if (tokens < n) return false;
        tokens -= n;
        return true;
    }
};

} // namespace vc
