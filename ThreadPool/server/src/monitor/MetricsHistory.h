// MetricsHistory.h - the time-series store behind GET /api/metrics. Every
// `sampleSec` seconds one task on the thread pool takes a HostSample, derives
// rates from the process-wide Stats counters, asks the role-specific provider
// for its gauges, and appends one row. Rows older than the retention are
// dropped. Queries downsample (average per bucket) to the requested number of
// points and serialize JSON as documented in docs/monitoring-api.md.
#pragma once

#include "core/Scheduler.h"
#include "core/ThreadPool.h"
#include "monitor/HostMetrics.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace arena::monitor {

// Collects the values of one sample. Counters become rates: (now - previous) /
// elapsed seconds * scale (1 = per second, 60 = per minute, 8 = bytes -> bits/s);
// the first observation of a counter, or a counter that went backwards, yields
// no value (null in JSON).
class SampleBuilder {
public:
    SampleBuilder(std::unordered_map<std::string, double>& prevCounters, double elapsedSec);
    void gauge(const std::string& name, double value);
    void counter(const std::string& name, double cumulative, double scale = 1.0);
    // ratio of two counter deltas (e.g. tick time / ticks); null when the denominator did not move
    void deltaRatio(const std::string& name, double numeratorCumulative, double denominatorCumulative);
    const std::vector<std::pair<std::string, double>>& values() const { return values_; }

private:
    std::unordered_map<std::string, double>& prev_;
    double elapsed_;
    std::vector<std::pair<std::string, double>> values_;
};

using ExtraProvider = std::function<void(SampleBuilder&)>;

class MetricsHistory {
public:
    MetricsHistory(std::string nodeId, std::string role, std::string version, int sampleSec, int retentionSec);
    ~MetricsHistory();

    // Role-specific values (lobby queues, gateway client counts...). Runs on a
    // pool thread: only touch atomics or mutex-protected snapshots.
    void setExtraProvider(ExtraProvider fn);

    void start(Scheduler& sched, ThreadPool& pool);   // first sample now, then every sampleSec
    void stop(Scheduler& sched);                        // cancels the timer; samples in flight finish

    void sampleNow();                                   // one sample (host + Stats + provider)
    std::string queryJson(const std::string& query) const;   // "range=3600&points=300&series=a,b"

    size_t sampleCount() const;
    int sampleSec() const { return sampleSec_; }
    int retentionSec() const { return retentionSec_; }

    // Tests: append a synthetic row (wall-clock seconds).
    void addSampleForTest(int64_t tSec, const std::vector<std::pair<std::string, double>>& values) { append(tSec, values); }

private:
    struct Row {
        int64_t t = 0;                 // wall clock, seconds
        std::vector<double> v;         // index = series id; shorter than names_ when series appeared later; NaN = none
    };
    void append(int64_t tSec, const std::vector<std::pair<std::string, double>>& values);
    size_t seriesIndex(const std::string& name);   // registers new names (mu_ held)
    void collectHost(SampleBuilder& b, const HostSample& h);
    void collectStats(SampleBuilder& b);

    std::string nodeId_, role_, version_, hostname_, os_;
    int sampleSec_;
    int retentionSec_;
    ExtraProvider extra_;

    HostMetrics host_;                            // sampling task only
    std::unordered_map<std::string, double> prevCounters_;   // sampling task only
    int64_t prevSampleMs_ = 0;                    // sampling task only
    std::atomic<bool> sampling_{false};
    std::atomic<bool> stopped_{false};
    TimerId timer_ = 0;

    mutable std::mutex mu_;
    std::vector<std::string> names_;
    std::unordered_map<std::string, size_t> index_;
    std::deque<Row> rows_;
    HostSample lastHost_;
};

} // namespace arena::monitor
