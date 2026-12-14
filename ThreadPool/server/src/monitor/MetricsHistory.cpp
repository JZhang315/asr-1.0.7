#include "monitor/MetricsHistory.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Stats.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace arena::monitor {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

std::string jsonEscape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 4);
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
                else o.push_back((char)c);
        }
    }
    return o;
}

void putNumber(std::string& out, double v) {
    if (std::isnan(v) || std::isinf(v)) { out += "null"; return; }
    char b[32];
    if (std::fabs(v) < 9.0e15 && v == std::floor(v)) std::snprintf(b, sizeof(b), "%lld", (long long)v);
    else std::snprintf(b, sizeof(b), "%.6g", v);
    out += b;
}

std::string urlDecode(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) { o.push_back((char)std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16)); i += 2; }
        else if (s[i] == '+') o.push_back(' ');
        else o.push_back(s[i]);
    }
    return o;
}

std::unordered_map<std::string, std::string> parseQuery(const std::string& q) {
    std::unordered_map<std::string, std::string> m;
    size_t pos = 0;
    while (pos <= q.size()) {
        size_t amp = q.find('&', pos);
        if (amp == std::string::npos) amp = q.size();
        std::string kv = q.substr(pos, amp - pos);
        size_t eq = kv.find('=');
        if (!kv.empty()) {
            if (eq == std::string::npos) m[urlDecode(kv)] = "";
            else m[urlDecode(kv.substr(0, eq))] = urlDecode(kv.substr(eq + 1));
        }
        pos = amp + 1;
    }
    return m;
}

} // namespace

// ---------------------------------------------------------------- SampleBuilder

SampleBuilder::SampleBuilder(std::unordered_map<std::string, double>& prevCounters, double elapsedSec)
    : prev_(prevCounters), elapsed_(elapsedSec) {}

void SampleBuilder::gauge(const std::string& name, double value) { values_.emplace_back(name, value); }

void SampleBuilder::counter(const std::string& name, double cumulative, double scale) {
    auto it = prev_.find(name);
    double v = kNaN;
    if (it != prev_.end() && elapsed_ > 0 && cumulative >= it->second) v = (cumulative - it->second) / elapsed_ * scale;
    prev_[name] = cumulative;
    values_.emplace_back(name, v);
}

void SampleBuilder::deltaRatio(const std::string& name, double num, double den) {
    auto n = prev_.find(name + "#n");
    auto d = prev_.find(name + "#d");
    double v = kNaN;
    if (n != prev_.end() && d != prev_.end() && den > d->second && num >= n->second) v = (num - n->second) / (den - d->second);
    prev_[name + "#n"] = num;
    prev_[name + "#d"] = den;
    values_.emplace_back(name, v);
}

// ---------------------------------------------------------------- MetricsHistory

MetricsHistory::MetricsHistory(std::string nodeId, std::string role, std::string version, int sampleSec, int retentionSec)
    : nodeId_(std::move(nodeId)), role_(std::move(role)), version_(std::move(version)),
      sampleSec_(std::max(1, sampleSec)), retentionSec_(std::max(60, retentionSec)) {
    hostname_ = HostMetrics::hostname();
    os_ = HostMetrics::osDescription();
}

MetricsHistory::~MetricsHistory() = default;

void MetricsHistory::setExtraProvider(ExtraProvider fn) { extra_ = std::move(fn); }

void MetricsHistory::start(Scheduler& sched, ThreadPool& pool) {
    stopped_ = false;
    sampleNow();   // establishes the counter baselines; the first row has no rates
    timer_ = sched.scheduleRepeat((int64_t)sampleSec_ * 1000, [this, &pool] {
        if (stopped_) return;
        if (sampling_.exchange(true)) return;   // previous sample still running (slow disk?)
        bool queued = pool.submit([this] {
            if (!stopped_) sampleNow();
            sampling_ = false;
        });
        if (!queued) sampling_ = false;
    });
    LOG_INFO() << "metrics: sampling every " << sampleSec_ << "s, keeping " << retentionSec_ / 3600 << "h (" << os_ << ", " << hostname_ << ")";
}

void MetricsHistory::stop(Scheduler& sched) {
    stopped_ = true;
    if (timer_) { sched.cancel(timer_); timer_ = 0; }
}

size_t MetricsHistory::sampleCount() const {
    std::lock_guard<std::mutex> lk(mu_);
    return rows_.size();
}

size_t MetricsHistory::seriesIndex(const std::string& name) {
    auto it = index_.find(name);
    if (it != index_.end()) return it->second;
    size_t id = names_.size();
    names_.push_back(name);
    index_[name] = id;
    return id;
}

void MetricsHistory::append(int64_t tSec, const std::vector<std::pair<std::string, double>>& values) {
    std::lock_guard<std::mutex> lk(mu_);
    Row r;
    r.t = tSec;
    for (const auto& kv : values) {
        size_t id = seriesIndex(kv.first);
        if (r.v.size() <= id) r.v.resize(id + 1, kNaN);
        r.v[id] = kv.second;
    }
    rows_.push_back(std::move(r));
    int64_t cutoff = tSec - retentionSec_;
    size_t maxRows = (size_t)(retentionSec_ / sampleSec_) + 16;
    while (!rows_.empty() && (rows_.front().t < cutoff || rows_.size() > maxRows)) rows_.pop_front();
}

void MetricsHistory::collectHost(SampleBuilder& b, const HostSample& h) {
    b.gauge("cpu_busy", h.cpuBusy);
    b.gauge("cpu_system", h.cpuSystem);
    b.gauge("cpu_user", h.cpuUser);
    b.gauge("cpu_iowait", h.cpuIowait);
    b.gauge("cpu_irq", h.cpuIrq);
    b.gauge("cpu_other", h.cpuOther);
    b.gauge("cpu_idle", h.cpuIdle);
    b.gauge("load1", h.loadAvailable ? h.load1 : kNaN);
    b.gauge("load5", h.loadAvailable ? h.load5 : kNaN);
    b.gauge("load15", h.loadAvailable ? h.load15 : kNaN);
    b.gauge("mem_total", (double)h.memTotal);
    b.gauge("mem_used", (double)h.memUsed);
    b.gauge("mem_cache", (double)h.memCache);
    b.gauge("mem_free", (double)h.memFree);
    b.gauge("swap_total", (double)h.swapTotal);
    b.gauge("swap_used", (double)h.swapUsed);
    b.gauge("psi_cpu", h.psiAvailable ? h.psiCpu : kNaN);
    b.gauge("psi_mem", h.psiAvailable ? h.psiMem : kNaN);
    b.gauge("psi_io", h.psiAvailable ? h.psiIo : kNaN);
    for (const auto& f : h.fs) b.gauge("fs_used_pct." + f.mount, f.total ? 100.0 * (double)f.used / (double)f.total : kNaN);
    for (const auto& n : h.net) {
        b.counter("net_rx." + n.name, (double)n.rxBytes, 8.0);
        b.counter("net_tx." + n.name, (double)n.txBytes, 8.0);
    }
    b.gauge("proc_cpu", h.procCpu);
    b.gauge("proc_rss", (double)h.procRss);
    b.gauge("proc_threads", h.procThreads);
    b.gauge("proc_fds", h.procFds);
}

void MetricsHistory::collectStats(SampleBuilder& b) {
    auto& S = Stats::instance();
    b.gauge("conn_current", (double)S.connectionsCurrent.load());
    b.counter("msg_in_rate", (double)S.messagesIn.load());
    b.counter("msg_out_rate", (double)S.messagesOut.load());
    b.counter("bytes_in_rate", (double)S.bytesIn.load(), 8.0);
    b.counter("bytes_out_rate", (double)S.bytesOut.load(), 8.0);
    b.gauge("players_online", (double)S.playersOnline.load());
    b.gauge("players_lobby", (double)S.playersInLobby.load());
    b.gauge("players_matching", (double)S.playersMatching.load());
    b.gauge("players_in_battle", (double)S.playersInBattle.load());
    b.gauge("players_dc_in_battle", (double)S.playersDisconnectedInBattle.load());
    b.gauge("rooms_active", (double)S.roomsActive.load());
    b.counter("battles_started_rate", (double)S.battlesStarted.load(), 60.0);
    b.counter("battles_finished_rate", (double)S.battlesFinished.load(), 60.0);
    b.counter("logins_rate", (double)S.loginsOk.load(), 60.0);
    b.counter("logins_failed_rate", (double)S.loginsFailed.load(), 60.0);
    b.counter("reconnects_rate", (double)S.reconnectsOk.load(), 60.0);
    b.counter("reconnects_failed_rate", (double)S.reconnectsFailed.load(), 60.0);
    b.deltaRatio("tick_avg_us", (double)S.tickTimeUsTotal.load(), (double)S.ticksTotal.load());
    b.gauge("tick_max_us", (double)S.tickTimeUsMax.load());
    int64_t rttAvg = S.rttAvgMs.load(), rttMax = S.rttMaxMs.load();
    b.gauge("rtt_avg_ms", rttAvg >= 0 ? (double)rttAvg : kNaN);
    b.gauge("rtt_max_ms", rttMax >= 0 ? (double)rttMax : kNaN);
    b.gauge("db_pending", (double)S.dbPending.load());
    b.counter("db_queries_rate", (double)S.dbQueries.load());
    b.counter("db_errors_rate", (double)S.dbErrors.load(), 60.0);
    b.gauge("mesh_peers", (double)S.meshPeers.load());
    b.counter("mesh_in_rate", (double)S.meshFramesIn.load());
    b.counter("mesh_out_rate", (double)S.meshFramesOut.load());
    b.counter("protocol_errors_rate", (double)S.protocolErrors.load(), 60.0);
    b.counter("tls_handshake_rate", (double)S.tlsHandshakesOk.load(), 60.0);
    if (role_ == "lobby" || role_ == "all") {
        b.gauge("registry_sessions", (double)S.registrySessions.load());
        b.gauge("registry_connected", (double)S.registryConnected.load());
        b.gauge("queue_2", (double)S.queue2.load());
        b.gauge("queue_4", (double)S.queue4.load());
        b.gauge("queue_8", (double)S.queue8.load());
        b.gauge("logins_in_flight", (double)S.loginsInFlight.load());
    }
}

void MetricsHistory::sampleNow() {
    HostSample h = host_.sample();
    double elapsed = prevSampleMs_ ? (double)(h.atMs - prevSampleMs_) / 1000.0 : 0.0;
    prevSampleMs_ = h.atMs;
    SampleBuilder b(prevCounters_, elapsed);
    collectHost(b, h);
    collectStats(b);
    if (extra_) extra_(b);
    {
        std::lock_guard<std::mutex> lk(mu_);
        lastHost_ = h;
    }
    append(platform::wallClockMs() / 1000, b.values());
}

std::string MetricsHistory::queryJson(const std::string& query) const {
    auto q = parseQuery(query);
    int64_t range = retentionSec_;
    if (q.count("range")) range = std::atoll(q["range"].c_str());
    range = std::max<int64_t>(sampleSec_, std::min<int64_t>(range, retentionSec_));
    int points = 300;
    if (q.count("points")) points = std::atoi(q["points"].c_str());
    points = std::max(2, std::min(points, 2000));
    std::vector<std::string> wanted;
    if (q.count("series") && !q["series"].empty()) {
        std::istringstream ss(q["series"]);
        std::string s;
        while (std::getline(ss, s, ',')) if (!s.empty()) wanted.push_back(s);
    }

    std::lock_guard<std::mutex> lk(mu_);
    int64_t now = platform::wallClockMs() / 1000;
    int64_t from = now - range;
    size_t first = 0;
    while (first < rows_.size() && rows_[first].t < from) ++first;
    size_t n = rows_.size() - first;
    size_t stride = std::max<size_t>(1, (n + points - 1) / points);
    size_t buckets = (n + stride - 1) / stride;

    // which series to emit
    std::vector<size_t> ids;
    if (wanted.empty()) { for (size_t i = 0; i < names_.size(); ++i) ids.push_back(i); }
    else { for (const auto& w : wanted) { auto it = index_.find(w); if (it != index_.end()) ids.push_back(it->second); } }

    std::string out;
    out.reserve(4096 + buckets * ids.size() * 8);
    out += "{\"node\":\"" + jsonEscape(nodeId_) + "\",\"role\":\"" + jsonEscape(role_) + "\",\"hostname\":\"" + jsonEscape(hostname_)
         + "\",\"os\":\"" + jsonEscape(os_) + "\",\"version\":\"" + jsonEscape(version_) + "\"";
    out += ",\"now\":" + std::to_string(now) + ",\"sampleSec\":" + std::to_string(sampleSec_) + ",\"step\":" + std::to_string((int64_t)stride * sampleSec_)
         + ",\"retentionSec\":" + std::to_string(retentionSec_) + ",\"rangeSec\":" + std::to_string(range);

    // timestamps
    out += ",\"t\":[";
    for (size_t bkt = 0; bkt < buckets; ++bkt) {
        size_t end = std::min(n, (bkt + 1) * stride);
        if (bkt) out += ",";
        out += std::to_string(rows_[first + end - 1].t);
    }
    out += "],\"series\":{";
    bool firstSeries = true;
    std::vector<double> sum(buckets), cnt(buckets);
    for (size_t id : ids) {
        std::fill(sum.begin(), sum.end(), 0.0);
        std::fill(cnt.begin(), cnt.end(), 0.0);
        for (size_t i = 0; i < n; ++i) {
            const Row& r = rows_[first + i];
            if (id >= r.v.size()) continue;
            double v = r.v[id];
            if (std::isnan(v)) continue;
            sum[i / stride] += v;
            cnt[i / stride] += 1;
        }
        if (!firstSeries) out += ",";
        firstSeries = false;
        out += "\"" + jsonEscape(names_[id]) + "\":[";
        for (size_t bkt = 0; bkt < buckets; ++bkt) {
            if (bkt) out += ",";
            putNumber(out, cnt[bkt] > 0 ? sum[bkt] / cnt[bkt] : kNaN);
        }
        out += "]";
    }
    out += "},\"latest\":{";
    if (!rows_.empty()) {
        const Row& last = rows_.back();
        bool firstL = true;
        for (size_t id = 0; id < last.v.size(); ++id) {
            if (std::isnan(last.v[id])) continue;
            if (!firstL) out += ",";
            firstL = false;
            out += "\"" + jsonEscape(names_[id]) + "\":";
            putNumber(out, last.v[id]);
        }
    }
    // host facts
    const HostSample& h = lastHost_;
    uint64_t rootTotal = 0;
    for (const auto& f : h.fs) if (f.mount == h.rootFsMount) rootTotal = f.total;
    out += "},\"host\":{\"cores\":" + std::to_string(h.cores) + ",\"memTotal\":" + std::to_string(h.memTotal) + ",\"swapTotal\":" + std::to_string(h.swapTotal)
         + ",\"uptimeSec\":" + std::to_string(h.uptimeSec) + ",\"loadAvailable\":" + (h.loadAvailable ? "true" : "false")
         + ",\"psiAvailable\":" + (h.psiAvailable ? "true" : "false") + ",\"rootFsMount\":\"" + jsonEscape(h.rootFsMount) + "\",\"rootFsTotal\":" + std::to_string(rootTotal) + "}";
    out += ",\"fs\":[";
    for (size_t i = 0; i < h.fs.size(); ++i) {
        const auto& f = h.fs[i];
        out += std::string(i ? "," : "") + "{\"mount\":\"" + jsonEscape(f.mount) + "\",\"device\":\"" + jsonEscape(f.device) + "\",\"fstype\":\"" + jsonEscape(f.fstype)
             + "\",\"total\":" + std::to_string(f.total) + ",\"used\":" + std::to_string(f.used) + "}";
    }
    out += "],\"net\":[";
    for (size_t i = 0; i < h.net.size(); ++i) out += std::string(i ? "," : "") + "\"" + jsonEscape(h.net[i].name) + "\"";
    out += "]}";
    return out;
}

} // namespace arena::monitor
