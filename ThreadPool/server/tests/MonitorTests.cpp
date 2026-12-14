// MonitorTests.cpp - host metric parsers and the /api/metrics history store.
#include "TestHarness.h"
#include "monitor/HostMetrics.h"
#include "monitor/MetricsHistory.h"
#include "core/Platform.h"

#include <cmath>

using namespace arena;
using namespace arena::monitor;

TEST(host_parsers_proc_stat_meminfo_loadavg_netdev_pressure) {
    CpuTimes a, b;
    int cores = 0;
    const char* stat1 = "cpu  1000 10 300 8000 100 20 30 5 0 0\ncpu0 250 2 75 2000 25 5 7 1 0 0\ncpu1 250 3 75 2000 25 5 8 1 0 0\ncpu2 250 2 75 2000 25 5 7 1 0 0\ncpu3 250 3 75 2000 25 5 8 2 0 0\nintr 1 2 3\nctxt 42\n";
    const char* stat2 = "cpu  1500 10 400 8800 150 30 40 5 0 0\ncpu0 1 1 1 1 1 1 1 1 0 0\ncpu1 1 1 1 1 1 1 1 1 0 0\ncpu2 1 1 1 1 1 1 1 1 0 0\ncpu3 1 1 1 1 1 1 1 1 0 0\n";
    CHECK(parseProcStat(stat1, a, &cores));
    CHECK_EQ(cores, 4);
    CHECK(parseProcStat(stat2, b, nullptr));
    HostSample s;
    cpuPercentages(a, b, s);
    // deltas: user 500, system 100, idle 800, iowait 50, irq 10+10, nice 0, steal 0 -> total 1470
    CHECK_NEAR(s.cpuUser, 100.0 * 500 / 1470, 0.01);
    CHECK_NEAR(s.cpuSystem, 100.0 * 100 / 1470, 0.01);
    CHECK_NEAR(s.cpuIdle, 100.0 * 800 / 1470, 0.01);
    CHECK_NEAR(s.cpuIowait, 100.0 * 50 / 1470, 0.01);
    CHECK_NEAR(s.cpuIrq, 100.0 * 20 / 1470, 0.01);
    CHECK_NEAR(s.cpuBusy, 100.0 - s.cpuIdle, 0.001);
    cpuPercentages(b, b, s);
    CHECK_NEAR(s.cpuIdle, 100.0, 0.001);
    CHECK_NEAR(s.cpuBusy, 0.0, 0.001);

    MemInfo m;
    CHECK(parseMeminfo("MemTotal:       24117248 kB\nMemFree:         4000000 kB\nMemAvailable:   15000000 kB\nBuffers:          500000 kB\nCached:         10000000 kB\nSwapCached:            0 kB\nSReclaimable:     700000 kB\nSwapTotal:       8388608 kB\nSwapFree:        4857856 kB\n", m));
    CHECK_EQ(m.total, 24117248ull * 1024);
    CHECK_EQ(m.cached, 10000000ull * 1024);
    CHECK_EQ(m.sreclaimable, 700000ull * 1024);
    CHECK_EQ(m.swapTotal - m.swapFree, (8388608ull - 4857856ull) * 1024);

    double l1, l5, l15;
    CHECK(parseLoadavg("1.08 0.97 0.89 2/1234 56789\n", l1, l5, l15));
    CHECK_NEAR(l5, 0.97, 1e-9);

    std::vector<NetInfo> net;
    CHECK(parseNetDev("Inter-|   Receive                                                |  Transmit\n face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
                      "    lo: 1000 10 0 0 0 0 0 0 1000 10 0 0 0 0 0 0\n  eth0: 123456789 1000 0 0 0 0 0 0 987654321 2000 0 0 0 0 0 0\n", net));
    CHECK_EQ(net.size(), (size_t)1);   // lo skipped
    CHECK_EQ(net[0].name, std::string("eth0"));
    CHECK_EQ(net[0].rxBytes, 123456789ull);
    CHECK_EQ(net[0].txBytes, 987654321ull);

    double psi = 0;
    CHECK(parsePressure("some avg10=11.42 avg60=9.00 avg300=5.10 total=12345\nfull avg10=0.00 avg60=0.00 avg300=0.00 total=0\n", psi));
    CHECK_NEAR(psi, 11.42, 1e-9);
    CHECK(!parsePressure("", psi));
    CHECK(isRealFilesystem("ext4"));
    CHECK(!isRealFilesystem("tmpfs"));
    CHECK(!isRealFilesystem("overlay"));
}

TEST(host_metrics_live_sample_smoke) {
    HostMetrics hm;
    HostSample a = hm.sample();
    CHECK(a.cores >= 1);
    CHECK(a.memTotal > 0);
    HostSample b = hm.sample();
    CHECK(b.cpuIdle >= 0 && b.cpuIdle <= 100.0001);
    CHECK(b.cpuBusy >= 0 && b.cpuBusy <= 100.0001);
    CHECK(b.procRss > 0);
    CHECK(b.procThreads >= 1);
    CHECK(!b.rootFsMount.empty());
    CHECK(!HostMetrics::hostname().empty());
    CHECK(!HostMetrics::osDescription().empty());
}

TEST(metrics_history_downsamples_and_serializes) {
    MetricsHistory h("n1", "all", "t", 5, 3600);
    int64_t now = platform::wallClockMs() / 1000;
    for (int i = 0; i <= 10; ++i) {
        std::vector<std::pair<std::string, double>> v = {{"cpu_busy", (double)i}};
        if (i >= 9) v.push_back({"late", (double)i + 0.5});   // series that appears later
        h.addSampleForTest(now - (10 - i) * 5, v);
    }
    CHECK_EQ(h.sampleCount(), (size_t)11);
    std::string j = h.queryJson("range=60&points=3");
    // 11 samples / 3 points -> stride 4: buckets [0..3] [4..7] [8..10]
    CHECK(j.find("\"step\":20") != std::string::npos);
    CHECK(j.find("\"cpu_busy\":[1.5,5.5,9]") != std::string::npos);
    CHECK(j.find("\"late\":[null,null,10]") != std::string::npos);   // (9.5 + 10.5) / 2
    CHECK(j.find("\"latest\":{\"cpu_busy\":10,\"late\":10.5}") != std::string::npos);
    CHECK(j.find("\"node\":\"n1\"") != std::string::npos);
    CHECK(j.find("\"role\":\"all\"") != std::string::npos);
    // series filter and a window smaller than the data
    std::string k = h.queryJson("range=12&points=100&series=cpu_busy");
    CHECK(k.find("\"cpu_busy\":[8,9,10]") != std::string::npos || k.find("\"cpu_busy\":[9,10]") != std::string::npos);
    CHECK(k.find("\"late\"") == std::string::npos || k.find("\"late\":[") == std::string::npos);
    // rate builder: counter deltas, first observation is null
    std::unordered_map<std::string, double> prev;
    { SampleBuilder b(prev, 0); b.counter("c", 100, 1.0); CHECK(std::isnan(b.values()[0].second)); }
    { SampleBuilder b(prev, 5); b.counter("c", 150, 8.0); CHECK_NEAR(b.values()[0].second, 80.0, 1e-9); }   // 50 bytes / 5 s * 8 = 80 bit/s
    { SampleBuilder b(prev, 5); b.counter("c", 10, 1.0); CHECK(std::isnan(b.values()[0].second)); }        // counter reset -> null
    { SampleBuilder b(prev, 5); b.deltaRatio("avg", 1000, 10); b.deltaRatio("avg", 1000, 10); }
    { SampleBuilder b(prev, 5); b.deltaRatio("avg", 1300, 20); CHECK_NEAR(b.values()[0].second, 30.0, 1e-9); }
    // retention trims old rows
    MetricsHistory r("n", "all", "t", 5, 60);
    for (int i = 0; i < 40; ++i) r.addSampleForTest(now - (40 - i) * 5, {{"x", 1.0}});
    CHECK(r.sampleCount() <= 13);
}
