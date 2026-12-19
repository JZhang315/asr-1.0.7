#include "telemetry/HostMetrics.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#include "common/Time.h"

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#else
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace vc::telemetry {
namespace fs = std::filesystem;

struct CpuTimes { uint64_t idle = 0, total = 0; };

struct HostMetrics::Impl {
    std::string hostname, os, osFamily, kernel;
    int cores = 0, threads = 0;
    CpuTimes lastTotal;
    std::vector<CpuTimes> lastPerCore;
    uint64_t lastProcCpu = 0; // in platform units
    std::chrono::steady_clock::time_point lastSample = std::chrono::steady_clock::now();
    std::map<std::string, std::pair<uint64_t, uint64_t>> lastNet;  // if -> rx, tx
    std::map<std::string, std::pair<uint64_t, uint64_t>> lastDisk; // dev -> read, write bytes
    std::chrono::steady_clock::time_point processStart = std::chrono::steady_clock::now();
    double cpuPercent = 0, rss = 0;
};

static double pct(uint64_t busy, uint64_t total) { return total ? 100.0 * static_cast<double>(busy) / static_cast<double>(total) : 0.0; }
static double round2(double v) { return static_cast<double>(static_cast<int64_t>(v * 100.0 + (v >= 0 ? 0.5 : -0.5))) / 100.0; }

#ifndef _WIN32
static std::string readFile(const std::string& p) {
    std::ifstream in(p);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
static std::vector<CpuTimes> readProcStat() {
    std::vector<CpuTimes> v; // [0]=total, then per core
    std::ifstream in("/proc/stat");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("cpu", 0) != 0) break;
        std::istringstream ss(line);
        std::string name;
        uint64_t u = 0, n = 0, s = 0, idle = 0, io = 0, irq = 0, sirq = 0, steal = 0;
        ss >> name >> u >> n >> s >> idle >> io >> irq >> sirq >> steal;
        CpuTimes t;
        t.idle = idle + io;
        t.total = u + n + s + idle + io + irq + sirq + steal;
        v.push_back(t);
    }
    return v;
}
#endif

HostMetrics::HostMetrics(boost::asio::io_context& io) : impl_(std::make_unique<Impl>()), timer_(io) {
    auto& I = *impl_;
    I.threads = static_cast<int>(std::thread::hardware_concurrency());
#ifdef _WIN32
    I.osFamily = "windows";
    char name[256]; DWORD n = sizeof name;
    if (GetComputerNameA(name, &n)) I.hostname = name;
    using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
    if (auto mod = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(mod, "RtlGetVersion"))) {
            RTL_OSVERSIONINFOW vi{}; vi.dwOSVersionInfoSize = sizeof vi;
            if (fn(&vi) == 0) {
                I.os = "Windows " + std::to_string(vi.dwMajorVersion) + "." + std::to_string(vi.dwMinorVersion) + " (build " + std::to_string(vi.dwBuildNumber) + ")";
                I.kernel = std::to_string(vi.dwMajorVersion) + "." + std::to_string(vi.dwMinorVersion) + "." + std::to_string(vi.dwBuildNumber);
            }
        }
    }
    DWORD len = 0;
    GetLogicalProcessorInformation(nullptr, &len);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> buf(len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION) + 1);
    if (GetLogicalProcessorInformation(buf.data(), &len))
        for (size_t i = 0; i < len / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION); ++i)
            if (buf[i].Relationship == RelationProcessorCore) ++I.cores;
#else
    I.osFamily = "linux";
    char hn[256] = {0};
    if (gethostname(hn, sizeof hn - 1) == 0) I.hostname = hn;
    std::ifstream osr("/etc/os-release");
    std::string line;
    while (std::getline(osr, line))
        if (line.rfind("PRETTY_NAME=", 0) == 0) {
            I.os = line.substr(12);
            if (I.os.size() >= 2 && I.os.front() == '"') I.os = I.os.substr(1, I.os.size() - 2);
        }
    utsname u{};
    if (uname(&u) == 0) { I.kernel = u.release; if (I.os.empty()) I.os = u.sysname; }
    std::set<std::pair<std::string, std::string>> coreIds;
    std::ifstream ci("/proc/cpuinfo");
    std::string phys = "0";
    while (std::getline(ci, line)) {
        if (line.rfind("physical id", 0) == 0) phys = line.substr(line.find(':') + 1);
        else if (line.rfind("core id", 0) == 0) coreIds.insert({phys, line.substr(line.find(':') + 1)});
    }
    I.cores = coreIds.empty() ? I.threads : static_cast<int>(coreIds.size());
    auto st = readProcStat();
    if (!st.empty()) { I.lastTotal = st[0]; I.lastPerCore.assign(st.begin() + 1, st.end()); }
#endif
}

HostMetrics::~HostMetrics() = default;

void HostMetrics::start() { sample(); schedule(); }
void HostMetrics::stop() { stopped_ = true; timer_.cancel(); }
void HostMetrics::schedule() {
    timer_.expires_after(std::chrono::seconds(1));
    timer_.async_wait([this](boost::system::error_code ec) {
        if (ec || stopped_) return;
        sample();
        schedule();
    });
}
json::object HostMetrics::snapshot() const { std::lock_guard lk(m_); return last_; }
double HostMetrics::cpuPercent() const {
    std::lock_guard lk(m_);
    auto c = last_.if_contains("cpu");
    if (!c || !c->is_object()) return 0;
    auto u = c->as_object().if_contains("usagePercent");
    return u && u->is_number() ? u->to_number<double>() : 0;
}
double HostMetrics::processRssBytes() const {
    std::lock_guard lk(m_);
    auto c = last_.if_contains("memory");
    if (!c || !c->is_object()) return 0;
    auto u = c->as_object().if_contains("processRssBytes");
    return u && u->is_number() ? u->to_number<double>() : 0;
}

void HostMetrics::sample() {
    auto& I = *impl_;
    auto now = std::chrono::steady_clock::now();
    double dt = std::chrono::duration<double>(now - I.lastSample).count();
    if (dt <= 0) dt = 1;
    I.lastSample = now;
    json::object h;
    h["hostname"] = I.hostname;
    h["os"] = I.os;
    h["osFamily"] = I.osFamily;
    h["kernel"] = I.kernel;
    h["processUptimeSec"] = static_cast<int64_t>(std::chrono::duration<double>(now - I.processStart).count());
    json::object cpu{{"cores", I.cores}, {"threads", I.threads}};
    json::object mem;
    json::array disks, nets;
    json::object proc;
    json::value temp = nullptr;
    double rss = 0;

#ifdef _WIN32
    h["uptimeSec"] = static_cast<int64_t>(GetTickCount64() / 1000);
    FILETIME idleT, kernT, userT;
    if (GetSystemTimes(&idleT, &kernT, &userT)) {
        auto u64 = [](FILETIME f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
        CpuTimes t{u64(idleT), u64(kernT) + u64(userT)}; // kernel time includes idle
        uint64_t dTotal = t.total - I.lastTotal.total, dIdle = t.idle - I.lastTotal.idle;
        if (I.lastTotal.total) I.cpuPercent = pct(dTotal - dIdle, dTotal);
        I.lastTotal = t;
    }
    cpu["usagePercent"] = round2(I.cpuPercent);
    cpu["perCorePercent"] = nullptr; // per-core counters require PDH; not collected
    FILETIME c, e, k, us;
    if (GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &us)) {
        auto u64 = [](FILETIME f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
        uint64_t pc = u64(k) + u64(us); // 100ns units
        if (I.lastProcCpu) cpu["processPercent"] = round2(100.0 * static_cast<double>(pc - I.lastProcCpu) / 1e7 / dt / std::max(1, I.threads));
        else cpu["processPercent"] = nullptr;
        I.lastProcCpu = pc;
    }
    MEMORYSTATUSEX ms{}; ms.dwLength = sizeof ms;
    if (GlobalMemoryStatusEx(&ms)) {
        mem["totalBytes"] = static_cast<int64_t>(ms.ullTotalPhys);
        mem["usedBytes"] = static_cast<int64_t>(ms.ullTotalPhys - ms.ullAvailPhys);
        mem["usagePercent"] = round2(pct(ms.ullTotalPhys - ms.ullAvailPhys, ms.ullTotalPhys));
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) rss = static_cast<double>(pmc.WorkingSetSize);
    mem["processRssBytes"] = static_cast<int64_t>(rss);
    DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) continue;
        std::string root = std::string(1, static_cast<char>('A' + i)) + ":\\";
        if (GetDriveTypeA(root.c_str()) != DRIVE_FIXED) continue;
        ULARGE_INTEGER freeB, totalB, totalFree;
        if (GetDiskFreeSpaceExA(root.c_str(), &freeB, &totalB, &totalFree)) {
            disks.push_back(json::object{{"mount", root}, {"totalBytes", static_cast<int64_t>(totalB.QuadPart)},
                {"usedBytes", static_cast<int64_t>(totalB.QuadPart - totalFree.QuadPart)},
                {"usagePercent", round2(pct(totalB.QuadPart - totalFree.QuadPart, totalB.QuadPart))},
                {"readBytesPerSec", nullptr}, {"writeBytesPerSec", nullptr}});
        }
    }
    MIB_IF_TABLE2* table = nullptr;
    if (GetIfTable2(&table) == NO_ERROR) {
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            auto& r = table->Table[i];
            if (r.Type == IF_TYPE_SOFTWARE_LOOPBACK || !r.InterfaceAndOperStatusFlags.HardwareInterface) continue;
            char nameBuf[512] = {0};
            WideCharToMultiByte(CP_UTF8, 0, r.Alias, -1, nameBuf, sizeof nameBuf - 1, nullptr, nullptr);
            std::string name = nameBuf;
            uint64_t rx = r.InOctets, tx = r.OutOctets;
            json::object n{{"name", name}, {"up", r.OperStatus == IfOperStatusUp}};
            auto it = I.lastNet.find(name);
            n["rxBytesPerSec"] = it != I.lastNet.end() ? round2(static_cast<double>(rx - it->second.first) / dt) : 0.0;
            n["txBytesPerSec"] = it != I.lastNet.end() ? round2(static_cast<double>(tx - it->second.second) / dt) : 0.0;
            I.lastNet[name] = {rx, tx};
            nets.push_back(n);
        }
        FreeMibTable(table);
    }
    DWORD handles = 0;
    proc["handles"] = GetProcessHandleCount(GetCurrentProcess(), &handles) ? json::value(static_cast<int64_t>(handles)) : json::value(nullptr);
    int threads = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te{}; te.dwSize = sizeof te;
        DWORD pid = GetCurrentProcessId();
        if (Thread32First(snap, &te)) do { if (te.th32OwnerProcessID == pid) ++threads; } while (Thread32Next(snap, &te));
        CloseHandle(snap);
    }
    proc["threads"] = threads;
    proc["sockets"] = nullptr;
#else
    {
        std::istringstream ss(readFile("/proc/uptime"));
        double up = 0; ss >> up;
        h["uptimeSec"] = static_cast<int64_t>(up);
    }
    auto st = readProcStat();
    json::array per;
    if (!st.empty()) {
        auto d = [](const CpuTimes& a, const CpuTimes& b) { uint64_t dt2 = a.total - b.total, di = a.idle - b.idle; return pct(dt2 - di, dt2); };
        I.cpuPercent = d(st[0], I.lastTotal);
        for (size_t i = 1; i < st.size(); ++i) per.push_back(round2(i - 1 < I.lastPerCore.size() ? d(st[i], I.lastPerCore[i - 1]) : 0.0));
        I.lastTotal = st[0];
        I.lastPerCore.assign(st.begin() + 1, st.end());
    }
    cpu["usagePercent"] = round2(I.cpuPercent);
    cpu["perCorePercent"] = per;
    {
        std::istringstream ss(readFile("/proc/self/stat"));
        std::string tok;
        std::vector<std::string> f;
        std::string all = ss.str();
        auto rp = all.rfind(')');
        std::istringstream rest(rp == std::string::npos ? all : all.substr(rp + 2));
        while (rest >> tok) f.push_back(tok);
        // after ')' : state(0) ... utime is field 14 overall -> index 11 here, stime index 12
        if (f.size() > 12) {
            uint64_t pc = std::stoull(f[11]) + std::stoull(f[12]); // clock ticks
            long hz = sysconf(_SC_CLK_TCK);
            if (I.lastProcCpu) cpu["processPercent"] = round2(100.0 * static_cast<double>(pc - I.lastProcCpu) / static_cast<double>(hz) / dt / std::max(1, I.threads));
            else cpu["processPercent"] = nullptr;
            I.lastProcCpu = pc;
        }
    }
    {
        std::ifstream in("/proc/meminfo");
        std::string k; uint64_t v; std::string unit;
        uint64_t total = 0, avail = 0;
        while (in >> k >> v >> unit) {
            if (k == "MemTotal:") total = v * 1024;
            else if (k == "MemAvailable:") avail = v * 1024;
        }
        mem["totalBytes"] = static_cast<int64_t>(total);
        mem["usedBytes"] = static_cast<int64_t>(total - avail);
        mem["usagePercent"] = round2(pct(total - avail, total));
    }
    {
        std::ifstream in("/proc/self/status");
        std::string line;
        int threads = 0;
        while (std::getline(in, line)) {
            if (line.rfind("VmRSS:", 0) == 0) rss = std::stod(line.substr(6)) * 1024.0;
            else if (line.rfind("Threads:", 0) == 0) threads = std::stoi(line.substr(8));
        }
        mem["processRssBytes"] = static_cast<int64_t>(rss);
        proc["threads"] = threads;
        int fds = 0, sockets = 0;
        std::error_code ec;
        for (auto& e : fs::directory_iterator("/proc/self/fd", ec)) {
            ++fds;
            auto target = fs::read_symlink(e.path(), ec);
            if (!ec && target.string().rfind("socket:", 0) == 0) ++sockets;
        }
        proc["handles"] = fds;
        proc["sockets"] = sockets;
    }
    {
        // disk usage for real filesystems + IO from /proc/diskstats
        std::map<std::string, std::pair<uint64_t, uint64_t>> io;
        std::ifstream ds("/proc/diskstats");
        std::string line;
        while (std::getline(ds, line)) {
            std::istringstream ss(line);
            uint64_t major, minor, r1, r2, rs, r4, w1, w2, ws;
            std::string name;
            if (ss >> major >> minor >> name >> r1 >> r2 >> rs >> r4 >> w1 >> w2 >> ws) io[name] = {rs * 512, ws * 512};
        }
        static const std::set<std::string> realFs = {"ext2", "ext3", "ext4", "xfs", "btrfs", "zfs", "vfat", "exfat", "ntfs", "ntfs3", "f2fs", "reiserfs", "jfs"};
        std::ifstream mounts("/proc/mounts");
        std::set<std::string> seenDev;
        while (std::getline(mounts, line)) {
            std::istringstream ss(line);
            std::string dev, mnt, type;
            ss >> dev >> mnt >> type;
            if (!realFs.contains(type) || seenDev.contains(dev)) continue;
            if (mnt.rfind("/snap/", 0) == 0 || mnt.rfind("/boot/efi", 0) == 0) continue;
            seenDev.insert(dev);
            struct statvfs sv{};
            if (statvfs(mnt.c_str(), &sv) != 0) continue;
            uint64_t total = static_cast<uint64_t>(sv.f_blocks) * sv.f_frsize;
            uint64_t freeB = static_cast<uint64_t>(sv.f_bfree) * sv.f_frsize;
            json::object d{{"mount", mnt}, {"device", dev}, {"fsType", type}, {"totalBytes", static_cast<int64_t>(total)},
                           {"usedBytes", static_cast<int64_t>(total - freeB)}, {"usagePercent", round2(pct(total - freeB, total))}};
            std::string devName = fs::path(dev).filename().string();
            std::error_code ec;
            if (fs::is_symlink(dev, ec)) devName = fs::canonical(dev, ec).filename().string();
            auto it = io.find(devName);
            if (it != io.end()) {
                auto last = I.lastDisk.find(devName);
                d["readBytesPerSec"] = last != I.lastDisk.end() ? round2(static_cast<double>(it->second.first - last->second.first) / dt) : 0.0;
                d["writeBytesPerSec"] = last != I.lastDisk.end() ? round2(static_cast<double>(it->second.second - last->second.second) / dt) : 0.0;
                I.lastDisk[devName] = it->second;
            } else {
                d["readBytesPerSec"] = nullptr;
                d["writeBytesPerSec"] = nullptr;
            }
            disks.push_back(d);
        }
    }
    {
        std::ifstream nd("/proc/net/dev");
        std::string line;
        std::getline(nd, line); std::getline(nd, line);
        while (std::getline(nd, line)) {
            auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            std::string name = line.substr(0, colon);
            name.erase(0, name.find_first_not_of(' '));
            if (name == "lo") continue;
            std::istringstream ss(line.substr(colon + 1));
            uint64_t rx, f1, f2, f3, f4, f5, f6, f7, tx;
            ss >> rx >> f1 >> f2 >> f3 >> f4 >> f5 >> f6 >> f7 >> tx;
            std::string oper = readFile("/sys/class/net/" + name + "/operstate");
            while (!oper.empty() && (oper.back() == '\n' || oper.back() == ' ')) oper.pop_back();
            json::object n{{"name", name}, {"up", oper == "up" || oper == "unknown"}};
            auto it = I.lastNet.find(name);
            n["rxBytesPerSec"] = it != I.lastNet.end() ? round2(static_cast<double>(rx - it->second.first) / dt) : 0.0;
            n["txBytesPerSec"] = it != I.lastNet.end() ? round2(static_cast<double>(tx - it->second.second) / dt) : 0.0;
            I.lastNet[name] = {rx, tx};
            nets.push_back(n);
        }
    }
    {
        double maxT = -1000;
        std::error_code ec;
        for (auto& e : fs::directory_iterator("/sys/class/thermal", ec)) {
            if (e.path().filename().string().rfind("thermal_zone", 0) != 0) continue;
            std::string t = readFile((e.path() / "temp").string());
            try { if (!t.empty()) maxT = std::max(maxT, std::stod(t) / 1000.0); } catch (...) {}
        }
        if (maxT > -1000) temp = round2(maxT);
    }
#endif
    I.rss = rss;
    h["cpu"] = cpu;
    h["memory"] = mem;
    h["disks"] = disks;
    h["network"] = nets;
    h["process"] = proc;
    h["gpu"] = nullptr; // GPU metrics are not collected (no GPU workload on game servers)
    h["temperatureC"] = temp;
    std::lock_guard lk(m_);
    last_ = std::move(h);
}

} // namespace vc::telemetry
