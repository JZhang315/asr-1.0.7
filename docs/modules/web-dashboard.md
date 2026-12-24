# Module: web + monitor - HttpHandler, MonitorPage, StaticFiles, Dashboard routes, MetricsHistory

Purpose: the monitoring web page and its JSON APIs, served by the same event loops as the game
traffic on a separate plain-TCP port, on every node role. Files: **`server/web/monitor.html`** (the
page source: HTML + CSS + JS in one file), `server/src/web/HttpHandler.h/.cpp`, `MonitorPage.h/.cpp`
(accessors to the copy embedded at build time), `StaticFiles.h/.cpp` (the separate copy served from
`web_root`), `Dashboard.h/.cpp` (lobby routes), `NodeDashboard.h/.cpp` (gateway and battle node
routes), `server/src/monitor/HostMetrics.h/.cpp` (host collectors),
`server/src/monitor/MetricsHistory.h/.cpp` (time series + `/api/metrics`), `cmake/EmbedFile.cmake`
(file → C++ byte array).

The page and the Qt desktop application (`monitor/`, see [monitor/README.md](../../monitor/README.md))
share one contract: [docs/monitoring-api.md](../monitoring-api.md) lists the endpoints, the series
names and units, the panel layout and the palette. Change that file first when you add a metric.

## HttpHandler (a `ConnectionHandler`)

Minimal HTTP/1.1 for `GET`/`HEAD`, one request per connection: 10 s idle timeout, waits for
`\r\n\r\n`, `413` over 16 KiB, parses the request line, splits path and query, calls the
`HttpRouter`, answers with `Content-Type`, `Content-Length`, `Cache-Control: no-store`,
`Access-Control-Allow-Origin: *` (so the page of one node can read other nodes), `Connection: close`,
then `conn.close()`. Other methods `405`, empty request line `400`. `Stats.httpRequests++`.

## MonitorPage (`/` on every role)

One HTML file, `server/web/monitor.html` (about 33 KB, no external assets), in the Grafana dark
style. The same file is delivered in two versions, chosen by the `web_root` setting:

| Version | How | When to use |
|---|---|---|
| **Embedded** (default, `web_root` empty) | `cmake/EmbedFile.cmake` converts the file into `server/generated/MonitorPageData.cpp` (a byte array, so it also passes MSVC's 16 KB string-literal limit) during every build; `monitorHtml()` returns it. Editing the html and running `cmake --build` is enough, the embed step re-runs only when the file changed and relinks only when its bytes changed. | single-binary, offline deployment |
| **Separate** (`web_root = <dir>`) | `/` reads `<dir>/monitor.html` on every request; any `css/js/png/svg/...` placed next to it is served by extension (`StaticFiles::serveStatic`). Edits show on the next browser refresh, no rebuild or restart. If the directory has no `monitor.html` the embedded page is served and startup logs a warning. | editing the page, kiosk tweaks per machine |

A third way needs no server change at all: open `monitor.html` from disk or any static web server
and append `?node=http://<host>:<port>`; `/api/*` answers carry `Access-Control-Allow-Origin: *`.

`safeRelativePath` keeps the separate version inside `web_root`: paths must be `/seg/seg...` with
segments of `[A-Za-z0-9._-]` only; `..`, `.`, hidden files, empty segments, backslashes, spaces,
percent escapes and paths over 256 bytes are rejected (`404`). Files over 8 MiB are not served.

Page features:

* Top bar: node selector (this node plus URLs added with `+`, kept in `localStorage`), API and Stats
  links, time range (Last 5 minutes to Last 24 hours), zoom out, refresh, auto-refresh interval.
* Rows (collapsible, state remembered): **Quick CPU / Mem / Disk** (Pressure bars, gauges CPU Busy,
  Sys Load, RAM Used, SWAP Used, Root FS Used, stat tiles CPU Cores, RAM/SWAP/RootFS Total, Uptime),
  **Basic CPU / Mem / Net / Disk** (CPU Basic stacked, Memory Basic stacked, Network Traffic Basic
  with Tx negative, Disk Space Used Basic), **Game Server** (Average latency gauge, Players Online and
  Rooms Active stats, Players, Messages per second, Logins & reconnects, Battles per minute, Tick
  time, Client latency, plus a Gateway, Battle node or Matchmaking panel depending on the role),
  **Process & Storage** (process CPU, RSS, threads/fds, pool queue, storage, mesh, connections,
  client traffic, system load) and, on lobby roles, **Cluster** (Gateways, Battle nodes, Rooms,
  Session registry tables).
* Charts are Canvas 2D: stacked areas or lines with fill, nulls as gaps, nice axis ticks with units,
  the x axis always spans the selected range, hover crosshair with a tooltip listing every series,
  legend entries toggle series, the panel menu (`⋮`) switches a chart to a Last/Min/Max/Mean table.
* URL parameters: `?open=all` expands every row (kiosk screens), `?range=<sec>` presets the range,
  `?node=<url>` selects another node.
* The page requests `points` ≈ half the plot width, so a 24 h range is a few hundred buckets.

## Routes

| Route | Response |
|---|---|
| `/`, `/index.html` | the monitoring page (all roles): `<web_root>/monitor.html` when set and present, else the embedded copy |
| `/<file>` (e.g. `/css/site.css`) | only with `web_root`: the file next to `monitor.html`, MIME type by extension; `404` otherwise |
| `/api/metrics?range=S&points=N[&series=a,b]` | `MetricsHistory::queryJson`: time series of the last `S` seconds (default 3600, max retention) averaged into at most `N` buckets (default 300, max 2000), plus `latest`, `host`, `fs`, `net`; see monitoring-api.md |
| `/api/stats` | `statsJson()`: every `Stats` counter; `uptimeSec`; config summary; `battleWorkers[]`; `poolQueued/Active/Completed`; `ioLoops[]`; merged lobby JSON (`accounts`, `players`, `loginsInFlight`, `queue2/4/8`, `rooms`, `rttAvgMs`, `rttMaxMs`, `rttSamples`, `db`, `dbPending`, `dbErrors`, registry counters) |
| `/api/rooms` | lobby: `Lobby::roomsJson()`; battle node: hosted rooms |
| `/api/players` | lobby: first 200 players with `rttMs` |
| `/api/registry` | lobby: first 500 session registry rows |
| `/api/nodes` | lobby: gateways, battle nodes, routing counters, mesh peers |
| `/healthz` | `ok` |
| other | `404` |

`Dashboard` (lobby roles) and `nodeRoute()` (gateway, battle) both receive the `MetricsHistory`
query function from `GameServer`; `Dashboard::baseStatsJson(settings, pool, loops)` is the shared
block of connection, traffic, mesh, pool and I/O-loop counters that the node routes merge into their
service JSON.

## HostMetrics

`HostMetrics::sample()` returns a `HostSample`: CPU split in percent of the elapsed CPU time since
the previous call (user, system, iowait, irq + softirq, other = nice + steal, idle, busy), load
averages, cores, memory (`used = total - free - cache`, cache = Buffers + Cached + SReclaimable on
Linux, standby cache on Windows), swap, PSI pressure (`/proc/pressure/*` "some avg10"), uptime,
real filesystems (`isRealFilesystem` whitelists ext4/xfs/btrfs/vfat/ntfs/nfs..., one entry per
device, `statvfs`), network interface byte counters (loopback excluded), and this process's CPU %,
RSS, thread count and open fds/handles.

| Platform | Sources |
|---|---|
| Linux | `/proc/stat`, `/proc/loadavg`, `/proc/meminfo`, `/proc/uptime`, `/proc/pressure/{cpu,memory,io}`, `/proc/net/dev`, `/proc/mounts` + `statvfs`, `/proc/self/{status,stat,fd}`, `uname`, `/etc/os-release` |
| Windows | `GetSystemTimes` (kernel - idle = system), `GetSystemInfo`, `GlobalMemoryStatusEx` + `GetPerformanceInfo`, `GetTickCount64`, `GetLogicalDriveStringsW`/`GetDiskFreeSpaceExW` (fixed drives, mount = `C:`), `GetIfTable2` (up hardware/ethernet/wifi adapters), `GetProcessMemoryInfo`, `GetProcessHandleCount`, `GetProcessTimes`, `Thread32First`; load and PSI unavailable (`loadAvailable`/`psiAvailable` false, gauges show N/A) |

The text parsers (`parseProcStat`, `parseMeminfo`, `parseLoadavg`, `parseNetDev`, `parsePressure`,
`cpuPercentages`) are plain functions covered by `MonitorTests.cpp` on every platform.

## MetricsHistory

* One row every `metrics_sample_sec` (default 5 s): a task on the thread pool takes a `HostSample`,
  turns `Stats` counters into rates (`SampleBuilder::counter`: delta / elapsed × scale; the first
  observation and counter resets give null), computes `tick_avg_us` as Δtick time / Δticks, reads
  the lobby snapshots (`Stats::rttAvgMs`, `dbPending`, registry and queue sizes, refreshed by
  `Lobby::refreshDashboard`) and the role provider set by `GameServer` (`pool_queued`, `gw_*`,
  `bn_*`). Series are registered on first sight; rows store a vector indexed by series id, missing
  = NaN.
* Retention `metrics_history_hours` (default 24 h): 17 280 rows × ~70 doubles ≈ 10 MB per node.
* `queryJson` holds the mutex while it averages the rows of the window into `points` buckets
  (`step` = stride × sample period); numbers print as integers when integral, else `%.6g`; NaN → `null`.
* A sample that takes longer than the period is not overlapped (`sampling_` flag); the timer is
  cancelled first in `GameServer::teardown` and the object is destroyed after the pool drained.

## Threading contract

`HttpHandler` runs on the I/O thread of its connection; with `web_root` the (small) file read
happens there too, the admin port is low traffic. `Dashboard::route` reads atomics,
`ThreadPool` counters, `IoLoop::connectionCount()` and mutex-protected cached strings; it never
touches lobby, room, cluster or storage state. `MetricsHistory::queryJson` reads the row store under
its own mutex; sampling runs on one pool thread at a time.

## Config keys read

`dashboard_port` (0 disables), `bind_address`, `metrics_sample_sec`, `metrics_history_hours`,
`web_root` (directory of the separate page; empty = embedded), plus the settings echoed in `/api/stats`.

## Stats updated

`httpRequests`; read: everything. New lobby snapshot fields: `rttAvgMs`, `rttMaxMs`, `dbPending`,
`registrySessions`, `registryConnected`, `queue2/4/8`, `loginsInFlight`.

## Extension points

* **New metric**: add it to the role provider in `GameServer::start` (or to `collectStats` for a
  process-wide counter), document it in monitoring-api.md, then add a series line to a panel in
  `server/web/monitor.html` (`ROWS`) and in the Qt `DashboardPage` spec. Point `web_root` at
  `server/web` while iterating so a browser refresh shows the change; the next build embeds it.
* **New endpoint**: an `else if (path == "/api/...")` branch in `Dashboard::route` / `nodeRoute`.
* **Prometheus**: emit the latest row as `name value` lines under `/metrics`; the series names are
  already Prometheus-friendly.
* **Control actions** (kick, drain): accept `POST` in `HttpHandler`, post the action to the lobby strand; protect the port.
* **Authentication / TLS**: check an `Authorization` header before routing or set `tls = true` on the
  dashboard `ListenerConfig`; or put a reverse proxy in front.
