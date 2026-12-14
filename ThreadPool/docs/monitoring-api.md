# Monitoring API and panel specification

Both monitoring front ends, the web page served by every node (`server/web/monitor.html`, embedded in the binary or served from `web_root`) and the
`arena_monitor` Qt desktop application, read the same JSON API and draw the same
panels with the same palette. This file is the contract between them.

## Endpoints (every node, dashboard port, plain HTTP)

| Path | Purpose |
|---|---|
| `GET /` | Monitoring web page (no external assets): the embedded copy, or `<web_root>/monitor.html` when `web_root` is set |
| `GET /api/metrics?range=S&points=N[&series=a,b]` | Time series of host + game metrics for the last `S` seconds (default 3600, max = retention), downsampled to at most `N` points (default 300, max 2000) |
| `GET /api/stats` | Current counters (unchanged) |
| `GET /api/nodes`, `/api/rooms`, `/api/players`, `/api/registry` | Lobby node only: cluster tables |
| `GET /healthz` | `ok` |

### `/api/metrics` response

```json
{
  "node": "lobby", "role": "lobby", "hostname": "csbiweb", "os": "Linux 6.8.0", "version": "1.0.0",
  "now": 1765640000, "sampleSec": 5, "step": 10, "retentionSec": 86400,
  "t": [1765636400, 1765636410],
  "series": { "cpu_busy": [12.3, null], "net_rx.eth0": [1200.0, 980.5] },
  "latest": { "cpu_busy": 12.3, "load5": 1.1 },
  "host": { "cores": 4, "memTotal": 24696061952, "swapTotal": 8589934592, "uptimeSec": 4233600,
            "loadAvailable": true, "psiAvailable": true, "rootFsMount": "/", "rootFsTotal": 980000000000 },
  "fs":  [ { "mount": "/", "device": "/dev/md2", "fstype": "ext4", "total": 980000000000, "used": 217000000000 } ],
  "net": [ "eth0", "docker0" ]
}
```

* `t` is ascending epoch seconds (end of each bucket); every array in `series` has the same length as `t`;
  `null` means no sample (series did not exist yet, counter reset, or the node was down).
* Downsampling averages the raw 5 s samples per bucket; `step` is the bucket width in seconds.
* `latest` holds the most recent raw sample of every series (gauges and stat tiles use it).

### Series names and units

| Series | Unit | Notes |
|---|---|---|
| `cpu_busy`, `cpu_system`, `cpu_user`, `cpu_iowait`, `cpu_irq`, `cpu_other`, `cpu_idle` | percent 0..100 | busy = 100 - idle; irq = irq + softirq; other = nice + steal + guest. Windows: system, user, idle only (others 0) |
| `load1`, `load5`, `load15` | load average | `null` on Windows (`host.loadAvailable` = false) |
| `mem_total`, `mem_used`, `mem_cache`, `mem_free`, `swap_total`, `swap_used` | bytes | used = total - free - cache (Linux: Buffers + Cached + SReclaimable) |
| `psi_cpu`, `psi_mem`, `psi_io` | percent | `/proc/pressure/*` "some avg10"; `null` when unavailable |
| `fs_used_pct.<mount>` | percent | one per real filesystem; Windows: `fs_used_pct.C:` |
| `net_rx.<iface>`, `net_tx.<iface>` | bits per second | per interface, loopback excluded |
| `proc_cpu` | percent of one core | this server process |
| `proc_rss` | bytes | resident set size |
| `proc_threads`, `proc_fds` | count | fds = open handles on Windows |
| `conn_current` | count | client sockets |
| `msg_in_rate`, `msg_out_rate` | per second | game messages |
| `bytes_in_rate`, `bytes_out_rate` | bits per second | client traffic |
| `players_online`, `players_lobby`, `players_matching`, `players_in_battle`, `players_dc_in_battle` | count | lobby / all |
| `rooms_active` | count | rooms this node knows (lobby: all; battle node: hosted) |
| `battles_started_rate`, `battles_finished_rate` | per minute | |
| `logins_rate`, `logins_failed_rate`, `reconnects_rate`, `reconnects_failed_rate` | per minute | |
| `tick_avg_us`, `tick_max_us` | microseconds | battle tick time (avg over the sample, max since start) |
| `rtt_avg_ms`, `rtt_max_ms` | milliseconds | client RTT as reported in Ping; lobby only |
| `db_pending`, `db_queries_rate`, `db_errors_rate` | count, per second, per minute | storage layer |
| `mesh_peers`, `mesh_in_rate`, `mesh_out_rate` | count, per second | internal links |
| `pool_queued` | count | thread pool backlog |
| `protocol_errors_rate`, `tls_handshake_rate` | per minute | |
| `registry_sessions`, `queue_2`, `queue_4`, `queue_8` | count | lobby only |
| `gw_clients`, `gw_to_lobby_rate`, `gw_to_battle_rate`, `gw_to_clients_rate` | count, per second | gateway only |
| `bn_rooms`, `bn_members`, `bn_inputs_rate`, `bn_queued` | count, per second, count | battle node only |

## Page layout (identical in the web page and the Qt app)

Grid of 24 columns like Grafana; `w` is the width in columns, `h` the height in
pixels. Rows are collapsible headers ("› Title (n panels)"); the first two are
open by default, the rest collapsed.

**Top bar**: "Arena Server Monitoring"; Node selector (this node, plus other nodes
the user added); time range picker (Last 5 minutes, 15 minutes, 1 hour, 6 hours,
24 hours); zoom-out; refresh button with interval (Off, 5s, 10s, 30s, 1m).

**Row 1 "Quick CPU / Mem / Disk"** (h = 130)

| Panel | Type | w | Value | Thresholds (orange, red) |
|---|---|---|---|---|
| Pressure | 3 bars CPU / Mem / I/O | 3 | `psi_cpu`, `psi_mem`, `psi_io` (N/A when unavailable) | 50, 80 |
| CPU Busy | gauge | 3 | `cpu_busy` | 85, 95 |
| Sys Load | gauge | 3 | `load5 / cores * 100` (N/A when `loadAvailable` is false) | 85, 95 |
| RAM Used | gauge | 3 | `mem_used / mem_total * 100` | 80, 90 |
| SWAP Used | gauge | 3 | `swap_used / swap_total * 100` (N/A when `swapTotal` = 0) | 10, 25 |
| Root FS Used | gauge | 3 | `fs_used_pct.<rootFsMount>` | 80, 90 |
| stat block | 2 × 3 tiles | 6 | CPU Cores, RAM Total, SWAP Total / RootFS Total, Uptime (spans 2) | |

**Row 2 "Basic CPU / Mem / Net / Disk"** (h = 260, two panels per line, w = 12)

| Panel | Series (legend name → series, color) | Draw |
|---|---|---|
| CPU Basic | Busy System → `cpu_system` #EAB839; Busy User → `cpu_user` #1F78C1; Busy Iowait → `cpu_iowait` #E24D42; Busy IRQs → `cpu_irq` #EF843C; Busy Other → `cpu_other` #BA43A9; Idle → `cpu_idle` #052B51 | stacked, 0..100 % |
| Memory Basic | Total → `mem_total` #FFFFFF line; Used → `mem_used` #EAB839; Cache + Buffer → `mem_cache` #1F78C1; Free → `mem_free` #7EB26D; Swap used → `swap_used` #E24D42 | stacked areas except Total; bytes |
| Network Traffic Basic | Rx `<iface>` → `net_rx.<iface>`; Tx `<iface>` → `-net_tx.<iface>` (negated) | lines with 10 % fill; bits/s; palette by index |
| Disk Space Used Basic | `<mount>` → `fs_used_pct.<mount>` | lines with 10 % fill; 0..100 % |

**Row 3 "Game Server"** (collapsed by default on gateway and battle nodes it still shows what the node has)

| Panel | Type | w | Content |
|---|---|---|---|
| Average latency [ms] | gauge | 6 | `rtt_avg_ms`, thresholds 100, 150, max 300 |
| Players Online | stat | 3 | `players_online` |
| Rooms Active | stat | 3 | `rooms_active` (battle node: `bn_rooms`) |
| Players | time series | 12 | Online, In lobby, Matching, In battle, Disconnected in battle |
| Messages per second | time series | 8 | In, Out |
| Logins & reconnects per minute | time series | 8 | Logins ok, Logins failed, Reconnects ok, Reconnects failed |
| Battles per minute | time series | 8 | Started, Finished, Rooms active (count) |
| Tick time | time series | 12 | avg µs, max µs |
| Client latency | time series | 12 | avg ms, max ms |
| Gateway / battle node extras | time series | 12 | gateway: clients, frames to lobby/battle/clients per s; battle: rooms, members, inputs per s, queued |

**Row 4 "Process & Storage"**: Process CPU (%), Memory RSS (bytes), Threads & open files,
Thread pool queue, Storage (pending, queries/s, errors/min), Mesh (peers, frames in/out per s),
Connections (current, TLS handshakes/min, protocol errors/min). Each w = 8, h = 220.

**Row 5 "Cluster"** (lobby only): tables Gateways, Battle nodes, Rooms (first 50), Session registry (first 50).

## Palette and style (Grafana dark)

| Token | Value |
|---|---|
| page background | `#111217` |
| panel background / border | `#181b1f` / `#2c3235` (1 px, radius 2) |
| text / muted / axis | `#ccccdc` / `#8e8e8e` / `#9fa7b3` |
| grid line | `rgba(204,204,220,0.07)` |
| row header | bold 15 px `#ccccdc`, chevron `›`/`⌄`, panel count in italics muted |
| gauge | arc from -210° to +30°; thick value arc colored by threshold; thin outer threshold arc segments green `#73BF69`, orange `#FF9830`, red `#F2495C`; background arc `#2b2f36`; value text bold 22 px in the same color; title 13 px above |
| stat tile | title 13 px, value bold 20 px `#ccccdc` |
| series palette (by index) | `#7EB26D #EAB839 #6ED0E0 #EF843C #E24D42 #1F78C1 #BA43A9 #705DA0 #508642 #CCA300 #447EBC #C15C17 #890F02 #0A437C #6D1F62 #584477 #B7DBAB #F4D598 #70DBED #F9BA8F` |
| area fill | series color at 25 % alpha (stacked) or 10 % (lines) |
| line width | 1 px; markers only in tooltips |
| legend | below the plot, 12 px, colored 14 × 3 px bar before the name, wraps, scrolls when taller than 60 px |
| tooltip | vertical crosshair, box with time and one line per series (color bar, name, value with unit) |
| fonts | Inter, -apple-system, "Segoe UI", Roboto, Helvetica, Arial, sans-serif |

Units: percent → `12.3%`; bytes → IEC (`1.5 GiB`); bits/s → `1.2 Mb/s`; durations → `7.0 weeks`,
`3.2 days`, `5.1 hours`, `12 min`; µs/ms as given; counts short (`12.5 K`).
