// HostMetrics.h - host and process metrics ("node exporter" built into the
// server): CPU split, load, memory, swap, PSI pressure, filesystems, network
// interface counters, uptime, and this process's CPU/RSS/threads/fds.
// Linux reads /proc and statvfs; Windows uses GetSystemTimes, GlobalMemoryStatusEx,
// GetDiskFreeSpaceEx, GetIfTable2 and psapi. The parsers are plain functions so
// the unit tests can feed them text.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace arena::monitor {

struct CpuTimes {
    uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0, guest = 0;
    uint64_t total() const { return user + nice + system + idle + iowait + irq + softirq + steal; }
};

struct MemInfo {
    uint64_t total = 0, free = 0, available = 0, buffers = 0, cached = 0, sreclaimable = 0, swapTotal = 0, swapFree = 0;   // bytes
};

struct FsInfo { std::string mount, device, fstype; uint64_t total = 0, used = 0; };
struct NetInfo { std::string name; uint64_t rxBytes = 0, txBytes = 0; };   // cumulative counters

struct HostSample {
    int64_t atMs = 0;                    // monotonic
    // percent of elapsed CPU time since the previous sample
    double cpuBusy = 0, cpuUser = 0, cpuSystem = 0, cpuIowait = 0, cpuIrq = 0, cpuOther = 0, cpuIdle = 100;
    bool loadAvailable = false;
    double load1 = 0, load5 = 0, load15 = 0;
    int cores = 1;
    uint64_t memTotal = 0, memUsed = 0, memCache = 0, memFree = 0, swapTotal = 0, swapUsed = 0;
    bool psiAvailable = false;
    double psiCpu = 0, psiMem = 0, psiIo = 0;   // "some avg10" percent
    uint64_t uptimeSec = 0;
    std::string rootFsMount;             // "/" or "C:"
    std::vector<FsInfo> fs;
    std::vector<NetInfo> net;            // cumulative bytes; the history turns them into bit/s
    double procCpu = 0;                  // percent of one core since the previous sample
    uint64_t procRss = 0;
    int procThreads = 0;
    int procFds = 0;
};

// ---- pure parsers (Linux text formats; used by the tests on every platform)
bool parseProcStat(const std::string& text, CpuTimes& out, int* cores);
bool parseMeminfo(const std::string& text, MemInfo& out);
bool parseLoadavg(const std::string& text, double& l1, double& l5, double& l15);
bool parseNetDev(const std::string& text, std::vector<NetInfo>& out);
bool parsePressure(const std::string& text, double& someAvg10);
// Fills the cpu* percentages of `s` from two readings; identical readings give idle 100.
void cpuPercentages(const CpuTimes& prev, const CpuTimes& cur, HostSample& s);
// Linux /proc/mounts filter: real filesystems only (no tmpfs, overlay, squashfs, proc...).
bool isRealFilesystem(const std::string& fstype);

class HostMetrics {
public:
    HostMetrics();
    // Call periodically from one thread. The first call reports 0 % CPU.
    HostSample sample();
    static std::string hostname();
    static std::string osDescription();

private:
    CpuTimes prevCpu_;
    bool havePrev_ = false;
    uint64_t prevProcCpu_ = 0;      // process cpu time, microseconds
    int64_t prevAtMs_ = 0;
};

} // namespace arena::monitor
