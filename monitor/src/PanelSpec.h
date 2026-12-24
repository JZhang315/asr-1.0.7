// PanelSpec.h - declarative description of the dashboard: rows 1 to 5 of
// docs/monitoring-api.md (titles, widths, heights, series keys, colors,
// units, thresholds). DashboardPage turns this table into widgets.
#pragma once

#include "Units.h"

#include <QString>
#include <QVector>

#include <cmath>

namespace arena::monitor {

enum class PanelKind { Pressure, Gauge, Stat, StatBlock, TimeSeries, Table };

// What a gauge / stat tile shows (computed from MetricsData by DashboardPage).
enum class ValueId {
    None, CpuBusy, SysLoad, RamUsed, SwapUsed, RootFsUsed,
    CpuCores, RamTotal, SwapTotal, RootFsTotal, Uptime,
    RttAvg, PlayersOnline, RoomsActive
};

enum class Expand { None, NetRxTx, FsMounts };
enum class TableId { None, Gateways, BattleNodes, Rooms, Registry };

struct SeriesSpec {
    QString name;                                   // legend name
    QString key;                                    // series key in /api/metrics
    QString color;                                  // "#RRGGBB" or empty = palette by index
    units::Unit unit = units::Unit::Short;          // tooltip unit
    bool stacked = true;                            // part of the stack (stacked panels only)
    bool negate = false;                            // plot -value (Tx traffic)
};

struct PanelSpec {
    QString title;
    PanelKind kind = PanelKind::TimeSeries;
    int w = 12;                                     // grid columns (of 24)
    int h = 260;                                    // pixels
    QString description;
    QString roles;                                  // "" = every role, else e.g. "gateway" / "battle" / "lobby,all"
    int count = 1;                                  // panels this entry counts as in "(n panels)"
    // gauge / stat
    ValueId value = ValueId::None;
    double warn = 0, crit = 0, max = 100;
    // time series
    units::Unit unit = units::Unit::Short;
    bool stacked = false;
    double fixedMin = std::nan(""), fixedMax = std::nan("");
    Expand expand = Expand::None;
    QVector<SeriesSpec> series;
    // table
    TableId table = TableId::None;
};

struct RowSpec {
    QString title;
    bool openByDefault = false;
    QString roles;                                  // "" = every role
    QVector<PanelSpec> panels;
};

inline PanelSpec gauge(const QString& title, int w, int h, ValueId v, double warn, double crit, double max, const QString& desc) {
    PanelSpec p; p.title = title; p.kind = PanelKind::Gauge; p.w = w; p.h = h; p.value = v;
    p.warn = warn; p.crit = crit; p.max = max; p.description = desc; return p;
}
inline PanelSpec stat(const QString& title, int w, int h, ValueId v, const QString& desc, const QString& roles = QString()) {
    PanelSpec p; p.title = title; p.kind = PanelKind::Stat; p.w = w; p.h = h; p.value = v; p.description = desc; p.roles = roles; return p;
}
inline PanelSpec timeSeries(const QString& title, int w, int h, units::Unit unit, bool stacked, QVector<SeriesSpec> series,
                            const QString& desc, const QString& roles = QString()) {
    PanelSpec p; p.title = title; p.kind = PanelKind::TimeSeries; p.w = w; p.h = h; p.unit = unit; p.stacked = stacked;
    p.series = std::move(series); p.description = desc; p.roles = roles; return p;
}
inline PanelSpec table(const QString& title, int w, int h, TableId id, const QString& desc) {
    PanelSpec p; p.title = title; p.kind = PanelKind::Table; p.w = w; p.h = h; p.table = id; p.description = desc; return p;
}
inline SeriesSpec ser(const QString& name, const QString& key, units::Unit unit, const QString& color = QString(), bool stacked = true) {
    SeriesSpec s; s.name = name; s.key = key; s.unit = unit; s.color = color; s.stacked = stacked; return s;
}

// The dashboard. Row heights: 1 = 130, 2 = 260, 3 = 260, 4 = 220, 5 = 280.
inline QVector<RowSpec> dashboardRows() {
    using units::Unit;
    QVector<RowSpec> rows;

    // Row 1 "Quick CPU / Mem / Disk" ---------------------------------------------------
    {
        RowSpec r; r.title = "Quick CPU / Mem / Disk"; r.openByDefault = true;
        PanelSpec pressure; pressure.title = "Pressure"; pressure.kind = PanelKind::Pressure; pressure.w = 3; pressure.h = 130;
        pressure.warn = 50; pressure.crit = 80;
        pressure.description = "Linux PSI \"some avg10\" for CPU, memory and I/O (psi_cpu, psi_mem, psi_io). N/A when /proc/pressure is unavailable.";
        r.panels << pressure;
        r.panels << gauge("CPU Busy", 3, 130, ValueId::CpuBusy, 85, 95, 100, "cpu_busy = 100 - idle (percent of all cores)");
        r.panels << gauge("Sys Load", 3, 130, ValueId::SysLoad, 85, 95, 100, "load5 / cores * 100. N/A where load averages are unavailable (Windows).");
        r.panels << gauge("RAM Used", 3, 130, ValueId::RamUsed, 80, 90, 100, "mem_used / mem_total * 100 (used = total - free - cache)");
        r.panels << gauge("SWAP Used", 3, 130, ValueId::SwapUsed, 10, 25, 100, "swap_used / swap_total * 100. N/A when the host has no swap.");
        r.panels << gauge("Root FS Used", 3, 130, ValueId::RootFsUsed, 80, 90, 100, "fs_used_pct of the root filesystem (host.rootFsMount)");
        PanelSpec block; block.title = "Totals"; block.kind = PanelKind::StatBlock; block.w = 6; block.h = 130; block.count = 5;
        r.panels << block;
        rows << r;
    }

    // Row 2 "Basic CPU / Mem / Net / Disk" --------------------------------------------
    {
        RowSpec r; r.title = "Basic CPU / Mem / Net / Disk"; r.openByDefault = true;
        PanelSpec cpu = timeSeries("CPU Basic", 12, 260, Unit::Percent, true, {
            ser("Busy System", "cpu_system", Unit::Percent, "#EAB839"),
            ser("Busy User",   "cpu_user",   Unit::Percent, "#1F78C1"),
            ser("Busy Iowait", "cpu_iowait", Unit::Percent, "#E24D42"),
            ser("Busy IRQs",   "cpu_irq",    Unit::Percent, "#EF843C"),
            ser("Busy Other",  "cpu_other",  Unit::Percent, "#BA43A9"),
            ser("Idle",        "cpu_idle",   Unit::Percent, "#052B51")},
            "Basic CPU info: system, user, iowait, IRQs, other (nice + steal + guest) and idle, stacked to 100 %.");
        cpu.fixedMin = 0; cpu.fixedMax = 100;
        r.panels << cpu;
        r.panels << timeSeries("Memory Basic", 12, 260, Unit::Bytes, true, {
            ser("Total",          "mem_total", Unit::Bytes, "#FFFFFF", false),
            ser("Used",           "mem_used",  Unit::Bytes, "#EAB839"),
            ser("Cache + Buffer", "mem_cache", Unit::Bytes, "#1F78C1"),
            ser("Free",           "mem_free",  Unit::Bytes, "#7EB26D"),
            ser("Swap used",      "swap_used", Unit::Bytes, "#E24D42")},
            "Basic memory usage: used, cache + buffers, free and swap used (stacked); total as a line.");
        PanelSpec net = timeSeries("Network Traffic Basic", 12, 260, Unit::BitsPerSec, false, {},
            "Basic network info per interface: received (positive) and transmitted (negative) bits per second. Loopback excluded.");
        net.expand = Expand::NetRxTx;
        r.panels << net;
        PanelSpec disk = timeSeries("Disk Space Used Basic", 12, 260, Unit::Percent, false, {},
            "Disk space used of each real filesystem in percent.");
        disk.expand = Expand::FsMounts; disk.fixedMin = 0; disk.fixedMax = 100;
        r.panels << disk;
        rows << r;
    }

    // Row 3 "Game Server" ----------------------------------------------------------------
    {
        RowSpec r; r.title = "Game Server";
        PanelSpec lat = gauge("Average latency [ms]", 6, 260, ValueId::RttAvg, 100, 150, 300,
                              "rtt_avg_ms: average client round trip time as reported in Ping messages (lobby only).");
        r.panels << lat;
        r.panels << stat("Players Online", 3, 260, ValueId::PlayersOnline, "players_online");
        r.panels << stat("Rooms Active", 3, 260, ValueId::RoomsActive, "rooms_active (battle node: bn_rooms)");
        r.panels << timeSeries("Players", 12, 260, Unit::Short, false, {
            ser("Online",                 "players_online",       Unit::Short),
            ser("In lobby",               "players_lobby",        Unit::Short),
            ser("Matching",               "players_matching",     Unit::Short),
            ser("In battle",              "players_in_battle",    Unit::Short),
            ser("Disconnected in battle", "players_dc_in_battle", Unit::Short)},
            "Player counts by state.");
        r.panels << timeSeries("Messages per second", 8, 260, Unit::PerSecond, false, {
            ser("In",  "msg_in_rate",  Unit::PerSecond),
            ser("Out", "msg_out_rate", Unit::PerSecond)},
            "Game messages received from and sent to clients per second.");
        r.panels << timeSeries("Logins & reconnects per minute", 8, 260, Unit::PerMinute, false, {
            ser("Logins ok",         "logins_rate",            Unit::PerMinute),
            ser("Logins failed",     "logins_failed_rate",     Unit::PerMinute),
            ser("Reconnects ok",     "reconnects_rate",        Unit::PerMinute),
            ser("Reconnects failed", "reconnects_failed_rate", Unit::PerMinute)},
            "Login and reconnect attempts per minute.");
        r.panels << timeSeries("Battles per minute", 8, 260, Unit::Short, false, {
            ser("Started",      "battles_started_rate",  Unit::PerMinute),
            ser("Finished",     "battles_finished_rate", Unit::PerMinute),
            ser("Rooms active", "rooms_active",          Unit::Short)},
            "Battles started and finished per minute, and the number of active rooms.");
        r.panels << timeSeries("Tick time", 12, 260, Unit::Micros, false, {
            ser(QString::fromUtf8("avg \xC2\xB5s"), "tick_avg_us", Unit::Micros),
            ser(QString::fromUtf8("max \xC2\xB5s"), "tick_max_us", Unit::Micros)},
            "Battle tick time: average over the sample and maximum since start, in microseconds.");
        r.panels << timeSeries("Client latency", 12, 260, Unit::Millis, false, {
            ser("avg ms", "rtt_avg_ms", Unit::Millis),
            ser("max ms", "rtt_max_ms", Unit::Millis)},
            "Client round trip time as reported in Ping (lobby only).");
        r.panels << timeSeries("Gateway", 12, 260, Unit::Short, false, {
            ser("Clients",               "gw_clients",         Unit::Short),
            ser("Frames to lobby /s",    "gw_to_lobby_rate",   Unit::PerSecond),
            ser("Frames to battle /s",   "gw_to_battle_rate",  Unit::PerSecond),
            ser("Frames to clients /s",  "gw_to_clients_rate", Unit::PerSecond)},
            "Gateway node: connected clients and forwarded frames per second.", "gateway,all");
        r.panels << timeSeries("Battle node", 12, 260, Unit::Short, false, {
            ser("Rooms",      "bn_rooms",       Unit::Short),
            ser("Members",    "bn_members",     Unit::Short),
            ser("Inputs /s",  "bn_inputs_rate", Unit::PerSecond),
            ser("Queued",     "bn_queued",      Unit::Short)},
            "Battle node: hosted rooms, members, inputs per second and queued jobs.", "battle,all");
        r.panels << timeSeries("Matchmaking & registry", 12, 260, Unit::Short, false, {
            ser("Queue 2",            "queue_2",           Unit::Short),
            ser("Queue 4",            "queue_4",           Unit::Short),
            ser("Queue 8",            "queue_8",           Unit::Short),
            ser("Registry sessions",  "registry_sessions", Unit::Short)},
            "Lobby node: matchmaking queue lengths and sessions in the registry.", "lobby,all");
        rows << r;
    }

    // Row 4 "Process & Storage" ----------------------------------------------------------
    {
        RowSpec r; r.title = "Process & Storage";
        r.panels << timeSeries("Process CPU", 8, 220, Unit::Percent, false, {
            ser("CPU", "proc_cpu", Unit::Percent)}, "proc_cpu: CPU of this server process in percent of one core.");
        r.panels << timeSeries("Memory RSS", 8, 220, Unit::Bytes, false, {
            ser("RSS", "proc_rss", Unit::Bytes)}, "proc_rss: resident set size of the server process.");
        r.panels << timeSeries("Threads & open files", 8, 220, Unit::Short, false, {
            ser("Threads",    "proc_threads", Unit::Short),
            ser("Open files", "proc_fds",     Unit::Short)}, "Threads and open file descriptors (handles on Windows).");
        r.panels << timeSeries("Thread pool queue", 8, 220, Unit::Short, false, {
            ser("Queued", "pool_queued", Unit::Short)}, "pool_queued: jobs waiting in the worker thread pool.");
        r.panels << timeSeries("Storage", 8, 220, Unit::Short, false, {
            ser("Pending",      "db_pending",      Unit::Short),
            ser("Queries /s",   "db_queries_rate", Unit::PerSecond),
            ser("Errors /min",  "db_errors_rate",  Unit::PerMinute)}, "Storage layer: pending jobs, queries per second, errors per minute.");
        r.panels << timeSeries("Mesh", 8, 220, Unit::Short, false, {
            ser("Peers",          "mesh_peers",    Unit::Short),
            ser("Frames in /s",   "mesh_in_rate",  Unit::PerSecond),
            ser("Frames out /s",  "mesh_out_rate", Unit::PerSecond)}, "Internal links between nodes: peers and frames per second.");
        r.panels << timeSeries("Connections", 8, 220, Unit::Short, false, {
            ser("Current",             "conn_current",         Unit::Short),
            ser("TLS handshakes /min", "tls_handshake_rate",   Unit::PerMinute),
            ser("Protocol errors /min","protocol_errors_rate", Unit::PerMinute)}, "Client sockets, TLS handshakes and protocol errors.");
        rows << r;
    }

    // Row 5 "Cluster" (lobby only) --------------------------------------------------------
    {
        RowSpec r; r.title = "Cluster"; r.roles = "lobby,all";
        r.panels << table("Gateways", 12, 280, TableId::Gateways, "/api/nodes: gateway nodes connected to this lobby.");
        r.panels << table("Battle nodes", 12, 280, TableId::BattleNodes, "/api/nodes: battle nodes connected to this lobby.");
        r.panels << table("Rooms", 12, 280, TableId::Rooms, "/api/rooms: active rooms (first 50).");
        r.panels << table("Session registry", 12, 280, TableId::Registry, "/api/registry: player sessions known to the lobby (first 50).");
        rows << r;
    }
    return rows;
}

inline bool roleMatches(const QString& roles, const QString& role) {
    if (roles.isEmpty()) return true;
    if (role == "all") return true;
    for (const QString& r : roles.split(',')) if (r.trimmed() == role) return true;
    return false;
}

} // namespace arena::monitor
