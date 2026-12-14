#include "monitor/HostMetrics.h"
#include "core/Platform.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <windows.h>
#  include <iphlpapi.h>
#  include <psapi.h>
#  include <tlhelp32.h>
#else
#  include <dirent.h>
#  include <sys/statvfs.h>
#  include <sys/utsname.h>
#  include <unistd.h>
#endif

namespace arena::monitor {

// ---------------------------------------------------------------- parsers

bool parseProcStat(const std::string& text, CpuTimes& out, int* cores) {
    std::istringstream in(text);
    std::string line;
    bool found = false;
    int n = 0;
    while (std::getline(in, line)) {
        if (line.compare(0, 3, "cpu") != 0) continue;
        if (line.size() > 3 && line[3] == ' ') {
            std::istringstream ls(line.substr(4));
            CpuTimes t;
            ls >> t.user >> t.nice >> t.system >> t.idle >> t.iowait >> t.irq >> t.softirq >> t.steal >> t.guest;
            if (ls.fail() && t.idle == 0) return false;   // need at least user..idle
            out = t;
            found = true;
        } else if (line.size() > 3 && line[3] >= '0' && line[3] <= '9') {
            ++n;
        }
    }
    if (cores) *cores = n > 0 ? n : 1;
    return found;
}

bool parseMeminfo(const std::string& text, MemInfo& out) {
    std::istringstream in(text);
    std::string key;
    uint64_t v;
    std::string unit;
    bool total = false;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        if (!(ls >> key >> v)) continue;
        unit.clear();
        ls >> unit;
        uint64_t bytes = (unit == "kB") ? v * 1024 : v;
        if (key == "MemTotal:") { out.total = bytes; total = true; }
        else if (key == "MemFree:") out.free = bytes;
        else if (key == "MemAvailable:") out.available = bytes;
        else if (key == "Buffers:") out.buffers = bytes;
        else if (key == "Cached:") out.cached = bytes;
        else if (key == "SReclaimable:") out.sreclaimable = bytes;
        else if (key == "SwapTotal:") out.swapTotal = bytes;
        else if (key == "SwapFree:") out.swapFree = bytes;
    }
    return total;
}

bool parseLoadavg(const std::string& text, double& l1, double& l5, double& l15) {
    std::istringstream in(text);
    return static_cast<bool>(in >> l1 >> l5 >> l15);
}

bool parseNetDev(const std::string& text, std::vector<NetInfo>& out) {
    std::istringstream in(text);
    std::string line;
    bool any = false;
    while (std::getline(in, line)) {
        auto colon = line.find(':');
        if (colon == std::string::npos) continue;   // the two header lines
        NetInfo n;
        n.name = line.substr(0, colon);
        n.name.erase(0, n.name.find_first_not_of(" \t"));
        std::istringstream ls(line.substr(colon + 1));
        uint64_t f[16] = {0};
        int k = 0;
        while (k < 16 && (ls >> f[k])) ++k;
        if (k < 9) continue;
        n.rxBytes = f[0];
        n.txBytes = f[8];
        if (n.name == "lo") continue;
        out.push_back(std::move(n));
        any = true;
    }
    return any || text.find("Receive") != std::string::npos;
}

bool parsePressure(const std::string& text, double& someAvg10) {
    auto p = text.find("some avg10=");
    if (p == std::string::npos) return false;
    someAvg10 = std::atof(text.c_str() + p + 11);
    return true;
}

void cpuPercentages(const CpuTimes& prev, const CpuTimes& cur, HostSample& s) {
    auto d = [](uint64_t a, uint64_t b) { return b >= a ? (double)(b - a) : 0.0; };
    double total = d(prev.total(), cur.total());
    if (total <= 0) { s.cpuBusy = 0; s.cpuUser = s.cpuSystem = s.cpuIowait = s.cpuIrq = s.cpuOther = 0; s.cpuIdle = 100; return; }
    s.cpuUser = 100.0 * d(prev.user, cur.user) / total;
    s.cpuSystem = 100.0 * d(prev.system, cur.system) / total;
    s.cpuIowait = 100.0 * d(prev.iowait, cur.iowait) / total;
    s.cpuIrq = 100.0 * (d(prev.irq, cur.irq) + d(prev.softirq, cur.softirq)) / total;
    s.cpuOther = 100.0 * (d(prev.nice, cur.nice) + d(prev.steal, cur.steal)) / total;
    s.cpuIdle = 100.0 * d(prev.idle, cur.idle) / total;
    s.cpuBusy = std::max(0.0, 100.0 - s.cpuIdle);
}

bool isRealFilesystem(const std::string& t) {
    static const std::set<std::string> real = {"ext2", "ext3", "ext4", "xfs", "btrfs", "zfs", "f2fs", "jfs", "reiserfs", "vfat", "exfat",
                                               "ntfs", "ntfs3", "fuseblk", "nfs", "nfs4", "cifs", "smb3", "hfsplus", "apfs", "ufs"};
    return real.count(t) != 0;
}

HostMetrics::HostMetrics() = default;

#ifndef _WIN32
// ================================================================ Linux

namespace {

std::string readFile(const char* path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

void readProcessLinux(HostSample& s, uint64_t& cpuUs) {
    // /proc/self/status: VmRSS, Threads
    std::istringstream st(readFile("/proc/self/status"));
    std::string line;
    while (std::getline(st, line)) {
        if (line.compare(0, 6, "VmRSS:") == 0) s.procRss = std::strtoull(line.c_str() + 6, nullptr, 10) * 1024;
        else if (line.compare(0, 8, "Threads:") == 0) s.procThreads = std::atoi(line.c_str() + 8);
    }
    // /proc/self/stat: utime (14) stime (15), after "pid (comm) state ..."
    std::string stat = readFile("/proc/self/stat");
    auto rp = stat.rfind(')');
    if (rp != std::string::npos) {
        std::istringstream ss(stat.substr(rp + 2));
        std::string tok;
        uint64_t utime = 0, stime = 0;
        for (int i = 3; i <= 15 && (ss >> tok); ++i) {
            if (i == 14) utime = std::strtoull(tok.c_str(), nullptr, 10);
            if (i == 15) stime = std::strtoull(tok.c_str(), nullptr, 10);
        }
        long hz = sysconf(_SC_CLK_TCK);
        if (hz <= 0) hz = 100;
        cpuUs = (utime + stime) * 1000000ull / (uint64_t)hz;
    }
    int fds = 0;
    if (DIR* d = opendir("/proc/self/fd")) {
        while (readdir(d)) ++fds;
        closedir(d);
        fds -= 3;   // ".", ".." and the directory handle itself
    }
    s.procFds = fds > 0 ? fds : 0;
}

void readFilesystemsLinux(HostSample& s) {
    std::istringstream in(readFile("/proc/mounts"));
    std::string dev, mount, type, rest;
    std::set<std::string> seenDev;
    while (in >> dev >> mount >> type && std::getline(in, rest)) {
        if (!isRealFilesystem(type)) continue;
        if (!seenDev.insert(dev).second) continue;   // bind mounts
        // /proc/mounts escapes spaces as \040
        std::string m;
        for (size_t i = 0; i < mount.size(); ++i) {
            if (mount[i] == '\\' && i + 3 < mount.size()) { m.push_back((char)std::strtol(mount.substr(i + 1, 3).c_str(), nullptr, 8)); i += 3; }
            else m.push_back(mount[i]);
        }
        struct statvfs vfs;
        if (statvfs(m.c_str(), &vfs) != 0 || vfs.f_blocks == 0) continue;
        FsInfo f;
        f.mount = m;
        f.device = dev;
        f.fstype = type;
        f.total = (uint64_t)vfs.f_blocks * vfs.f_frsize;
        f.used = (uint64_t)(vfs.f_blocks - vfs.f_bfree) * vfs.f_frsize;
        s.fs.push_back(std::move(f));
        if (s.fs.size() >= 64) break;
    }
    s.rootFsMount = "/";
}

} // namespace

HostSample HostMetrics::sample() {
    HostSample s;
    s.atMs = platform::monotonicMs();

    CpuTimes cur;
    int cores = 1;
    if (parseProcStat(readFile("/proc/stat"), cur, &cores)) {
        s.cores = cores;
        if (havePrev_) cpuPercentages(prevCpu_, cur, s);
        prevCpu_ = cur;
    }
    s.loadAvailable = parseLoadavg(readFile("/proc/loadavg"), s.load1, s.load5, s.load15);

    MemInfo mi;
    if (parseMeminfo(readFile("/proc/meminfo"), mi)) {
        s.memTotal = mi.total;
        s.memCache = mi.buffers + mi.cached + mi.sreclaimable;
        s.memFree = mi.free;
        s.memUsed = mi.total > mi.free + s.memCache ? mi.total - mi.free - s.memCache : 0;
        s.swapTotal = mi.swapTotal;
        s.swapUsed = mi.swapTotal > mi.swapFree ? mi.swapTotal - mi.swapFree : 0;
    }
    {
        double up = 0;
        std::istringstream u(readFile("/proc/uptime"));
        if (u >> up) s.uptimeSec = (uint64_t)up;
    }
    {
        double c = 0, m = 0, io = 0;
        bool a = parsePressure(readFile("/proc/pressure/cpu"), c);
        bool b = parsePressure(readFile("/proc/pressure/memory"), m);
        bool d = parsePressure(readFile("/proc/pressure/io"), io);
        s.psiAvailable = a || b || d;
        s.psiCpu = c; s.psiMem = m; s.psiIo = io;
    }
    parseNetDev(readFile("/proc/net/dev"), s.net);
    readFilesystemsLinux(s);

    uint64_t cpuUs = 0;
    readProcessLinux(s, cpuUs);
    if (havePrev_ && s.atMs > prevAtMs_ && cpuUs >= prevProcCpu_)
        s.procCpu = 100.0 * (double)(cpuUs - prevProcCpu_) / 1000.0 / (double)(s.atMs - prevAtMs_);
    prevProcCpu_ = cpuUs;
    prevAtMs_ = s.atMs;
    havePrev_ = true;
    return s;
}

std::string HostMetrics::hostname() {
    char buf[256] = {0};
    if (gethostname(buf, sizeof(buf) - 1) != 0) return "localhost";
    return buf;
}

std::string HostMetrics::osDescription() {
    std::string pretty;
    std::istringstream in(readFile("/etc/os-release"));
    std::string line;
    while (std::getline(in, line)) {
        if (line.compare(0, 12, "PRETTY_NAME=") == 0) {
            pretty = line.substr(12);
            pretty.erase(std::remove(pretty.begin(), pretty.end(), '"'), pretty.end());
        }
    }
    struct utsname u;
    if (uname(&u) == 0) {
        std::string k = std::string(u.sysname) + " " + u.release;
        return pretty.empty() ? k : pretty + " (" + k + ")";
    }
    return pretty.empty() ? "Linux" : pretty;
}

#else
// ================================================================ Windows

namespace {

uint64_t ftToU64(const FILETIME& ft) { return ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime; }

std::string narrow(const wchar_t* w) {
    if (!w || !*w) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

void readFilesystemsWindows(HostSample& s) {
    wchar_t drives[512] = {0};
    DWORD len = GetLogicalDriveStringsW(510, drives);
    for (wchar_t* p = drives; p < drives + len && *p; p += wcslen(p) + 1) {
        if (GetDriveTypeW(p) != DRIVE_FIXED) continue;
        ULARGE_INTEGER freeToCaller, total, totalFree;
        if (!GetDiskFreeSpaceExW(p, &freeToCaller, &total, &totalFree) || total.QuadPart == 0) continue;
        FsInfo f;
        f.mount = narrow(p);
        if (f.mount.size() >= 2) f.mount = f.mount.substr(0, 2);   // "C:"
        wchar_t fsName[64] = {0};
        if (GetVolumeInformationW(p, nullptr, 0, nullptr, nullptr, nullptr, fsName, 64)) f.fstype = narrow(fsName);
        f.device = f.mount;
        f.total = total.QuadPart;
        f.used = total.QuadPart - totalFree.QuadPart;
        s.fs.push_back(std::move(f));
    }
    wchar_t win[MAX_PATH] = {0};
    if (GetWindowsDirectoryW(win, MAX_PATH) >= 2) s.rootFsMount = narrow(win).substr(0, 2);
    else s.rootFsMount = "C:";
}

void readNetworkWindows(HostSample& s) {
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table) return;
    for (ULONG i = 0; i < table->NumEntries; ++i) {
        const MIB_IF_ROW2& r = table->Table[i];
        if (r.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        if (r.OperStatus != IfOperStatusUp) continue;
        if (!r.InterfaceAndOperStatusFlags.HardwareInterface && r.Type != IF_TYPE_ETHERNET_CSMACD && r.Type != IF_TYPE_IEEE80211) continue;
        NetInfo n;
        n.name = narrow(r.Alias);
        if (n.name.empty()) n.name = narrow(r.Description);
        n.rxBytes = r.InOctets;
        n.txBytes = r.OutOctets;
        s.net.push_back(std::move(n));
        if (s.net.size() >= 32) break;
    }
    FreeMibTable(table);
}

void readProcessWindows(HostSample& s, uint64_t& cpuUs) {
    HANDLE me = GetCurrentProcess();
    PROCESS_MEMORY_COUNTERS pmc;
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(me, &pmc, sizeof(pmc))) s.procRss = pmc.WorkingSetSize;
    DWORD handles = 0;
    if (GetProcessHandleCount(me, &handles)) s.procFds = (int)handles;
    FILETIME c, e, k, u;
    if (GetProcessTimes(me, &c, &e, &k, &u)) cpuUs = (ftToU64(k) + ftToU64(u)) / 10;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        THREADENTRY32 te;
        te.dwSize = sizeof(te);
        DWORD pid = GetCurrentProcessId();
        int n = 0;
        if (Thread32First(snap, &te)) {
            do { if (te.th32OwnerProcessID == pid) ++n; } while (Thread32Next(snap, &te));
        }
        s.procThreads = n;
        CloseHandle(snap);
    }
}

} // namespace

HostSample HostMetrics::sample() {
    HostSample s;
    s.atMs = platform::monotonicMs();

    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user)) {
        CpuTimes cur;
        cur.idle = ftToU64(idle);
        cur.system = ftToU64(kernel) - cur.idle;   // kernel time includes idle
        cur.user = ftToU64(user);
        if (havePrev_) cpuPercentages(prevCpu_, cur, s);
        prevCpu_ = cur;
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    s.cores = (int)si.dwNumberOfProcessors;
    s.loadAvailable = false;

    MEMORYSTATUSEX ms;
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        s.memTotal = ms.ullTotalPhys;
        uint64_t avail = ms.ullAvailPhys;
        PERFORMANCE_INFORMATION pi;
        pi.cb = sizeof(pi);
        uint64_t cache = 0;
        if (GetPerformanceInfo(&pi, sizeof(pi))) cache = (uint64_t)pi.SystemCache * pi.PageSize;
        s.memCache = std::min(cache, avail);
        s.memFree = avail - s.memCache;
        s.memUsed = s.memTotal > avail ? s.memTotal - avail : 0;
        uint64_t pageTotal = ms.ullTotalPageFile, pageAvail = ms.ullAvailPageFile;
        s.swapTotal = pageTotal > ms.ullTotalPhys ? pageTotal - ms.ullTotalPhys : 0;
        uint64_t committed = pageTotal > pageAvail ? pageTotal - pageAvail : 0;
        uint64_t physUsed = s.memUsed;
        s.swapUsed = s.swapTotal == 0 ? 0 : std::min(s.swapTotal, committed > physUsed ? committed - physUsed : 0);
    }
    s.uptimeSec = GetTickCount64() / 1000;
    s.psiAvailable = false;
    readNetworkWindows(s);
    readFilesystemsWindows(s);

    uint64_t cpuUs = 0;
    readProcessWindows(s, cpuUs);
    if (havePrev_ && s.atMs > prevAtMs_ && cpuUs >= prevProcCpu_)
        s.procCpu = 100.0 * (double)(cpuUs - prevProcCpu_) / 1000.0 / (double)(s.atMs - prevAtMs_);
    prevProcCpu_ = cpuUs;
    prevAtMs_ = s.atMs;
    havePrev_ = true;
    return s;
}

std::string HostMetrics::hostname() {
    wchar_t buf[256] = {0};
    DWORD n = 255;
    if (GetComputerNameExW(ComputerNameDnsHostname, buf, &n)) return narrow(buf);
    return "localhost";
}

std::string HostMetrics::osDescription() {
    typedef LONG(WINAPI * RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
    RTL_OSVERSIONINFOW v;
    ZeroMemory(&v, sizeof(v));
    v.dwOSVersionInfoSize = sizeof(v);
    if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")))) {
            if (fn(&v) == 0) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "Windows %lu.%lu build %lu", (unsigned long)v.dwMajorVersion, (unsigned long)v.dwMinorVersion, (unsigned long)v.dwBuildNumber);
                return buf;
            }
        }
    }
    return "Windows";
}

#endif

} // namespace arena::monitor
