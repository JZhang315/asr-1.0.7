#pragma once
#include <atomic>
#include <cstdint>

#include "common/Stats.h"

namespace vc::net {

// Process-wide network counters (updated from IO threads, read by telemetry).
struct NetMetrics {
    std::atomic<uint64_t> bytesIn{0}, bytesOut{0}, framesIn{0}, framesOut{0};
    std::atomic<uint64_t> connects{0}, disconnects{0}, timeouts{0};
    std::atomic<uint64_t> tlsHandshakeFailures{0}, protocolErrors{0}, queueOverflows{0};
    std::atomic<uint64_t> pingsSent{0}, pongsLost{0};
    std::atomic<int64_t> connections{0};
    std::atomic<int64_t> pendingBytes{0};
    SampleWindow rttWindow{60.0, 50000};
    SampleWindow jitterWindow{60.0, 20000};
    static NetMetrics& get() { static NetMetrics m; return m; }
};

} // namespace vc::net
