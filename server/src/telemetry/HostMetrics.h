#pragma once
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include <boost/asio.hpp>

#include "common/Json.h"

namespace vc::telemetry {

// Samples host metrics once per second on its own timer. Unsupported metrics are reported as null.
class HostMetrics {
public:
    explicit HostMetrics(boost::asio::io_context& io);
    ~HostMetrics();
    void start();
    void stop();
    json::object snapshot() const; // thread-safe copy of last sample
    double cpuPercent() const;
    double processRssBytes() const;
private:
    void sample();
    void schedule();
    struct Impl;
    std::unique_ptr<Impl> impl_;
    boost::asio::steady_timer timer_;
    mutable std::mutex m_;
    json::object last_;
    bool stopped_ = false;
};

} // namespace vc::telemetry
