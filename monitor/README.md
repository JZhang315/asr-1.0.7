# arena_monitor - Qt desktop monitoring for Arena server nodes

`arena_monitor` is a Qt Widgets application that shows the host and game
metrics of one or more Arena server nodes as a Grafana style dark dashboard
("Node Exporter Full" look): gauge row, stacked CPU / memory charts, network
and disk charts, game server panels, process / storage panels and, for the
lobby node, the cluster tables. It reads the same JSON API as the web page
embedded in every node and draws the same panels with the same palette, so
both front ends look alike. Gauges and charts are painted with `QPainter`;
no QtCharts, QtWebEngine or network access at build time is needed.

Layout, series, colors and units are specified in
[`docs/monitoring-api.md`](../docs/monitoring-api.md); `src/PanelSpec.h`
mirrors that document row by row.

## Screenshots

Rendered headless from the synthetic fixture (`tools/metrics_fixture.py`):

| | |
|---|---|
| All rows open (`--expand-all`) | [`docs/screenshot.png`](docs/screenshot.png) |
| Default view (first two rows open) | [`docs/screenshot-default.png`](docs/screenshot-default.png) |

![arena_monitor dashboard](docs/screenshot-default.png)

```sh
QT_QPA_PLATFORM=offscreen build/monitor/bin/arena_monitor \
    --fixture /tmp/metrics_fixture.json --expand-all \
    --screenshot monitor/docs/screenshot.png --width 1500 --height 3300
```

## Build on Linux

```sh
sudo apt install cmake g++ qt6-base-dev          # or: qtbase5-dev (Qt 5.15)
cd ThreadPool
cmake -S monitor -B build/monitor -DCMAKE_BUILD_TYPE=Release
cmake --build build/monitor -j8
build/monitor/bin/arena_monitor --url http://127.0.0.1:8080
```

The project finds Qt 6 first and falls back to Qt 5.15 (`Widgets`, `Network`).
To build it together with the server, pass `-DARENA_BUILD_MONITOR=ON` to the
top-level configure; the binary then lands in `build/<dir>/bin/arena_monitor`
next to `gameserver`.

Without a display (CI, SSH) use the offscreen platform plugin:
`QT_QPA_PLATFORM=offscreen arena_monitor --fixture ... --screenshot out.png`.

## Build on Windows (Visual Studio 2022)

Install Visual Studio 2022 with the "Desktop development with C++" workload
and CMake, then Qt in one of two ways:

*Qt online installer* (https://www.qt.io/download-qt-installer): select
Qt 6.x.y → MSVC 2019 64-bit (or MSVC 2022 64-bit); only `qtbase` is needed.

```bat
cd ThreadPool
cmake -S monitor -B build\monitor -G "Visual Studio 17 2022" -A x64 ^
      -DCMAKE_PREFIX_PATH=C:/Qt/6.x.y/msvc2019_64
cmake --build build\monitor --config Release
C:\Qt\6.x.y\msvc2019_64\bin\windeployqt.exe build\monitor\bin\Release\arena_monitor.exe
```

*vcpkg*:

```bat
vcpkg install qtbase:x64-windows
cmake -S monitor -B build\monitor -G "Visual Studio 17 2022" -A x64 ^
      -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build\monitor --config Release
```

`windeployqt` copies the Qt DLLs and the `platforms\qwindows.dll` plugin next
to the executable so it runs on machines without Qt. With vcpkg the DLLs are
copied automatically at build time.

## Command line

| Option | Meaning |
|---|---|
| `--url http://host:port` | Dashboard URL of a node. Repeatable; the first one is selected, all are added to the node list. |
| `--fixture file.json` | Load an `/api/metrics` response from a file instead of polling (offline UI work; the time range picker slices the file). |
| `--range sec` | Initial time range in seconds (default 3600). Values not in the picker are added to it. |
| `--refresh sec` | Auto refresh interval in seconds, `0` = off (default 10). |
| `--expand-all` | Open every dashboard row (rows 3 to 5 are collapsed by default). |
| `--screenshot out.png` | Render the window once the first data arrived (or the first error), save it as PNG and exit. |
| `--width px`, `--height px` | Window size (default 1500 x 1300). |
| `--help`, `--version` | |

Examples:

```sh
arena_monitor --url http://10.0.0.5:8080 --url http://10.0.0.6:8081 --range 21600 --refresh 30
arena_monitor --fixture /tmp/metrics_fixture.json --expand-all
```

## Using the dashboard

* **Node** combo: the nodes you configured; *Add node…* asks for another
  `http://host:port` and switches to it. The list and the selected node are
  stored with `QSettings("Arena", "Monitor")` - `~/.config/Arena/Monitor.conf`
  on Linux, `HKEY_CURRENT_USER\Software\Arena\Monitor` on Windows. To remove a
  node, edit that list (key `nodes`).
* **Time range**: Last 5 minutes / 15 minutes / 1 hour / 6 hours / 24 hours.
  The zoom-out button steps to the next larger range. Each change requests
  `points` ≈ half the plot width in pixels (max 2000) so the server downsamples
  to what can be displayed.
* **Refresh**: interval Off / 5s / 10s / 30s / 1m plus a refresh-now button.
* **Rows** collapse and expand by clicking their header; collapsed headers
  show the panel count. The *Cluster* row only exists on lobby nodes, the
  *Game Server* row adapts to the node role (gateway / battle extras).
* Hovering a chart shows a crosshair with markers and a tooltip listing the
  time and every series value with its unit; the legend wraps and scrolls
  when it grows beyond 60 px.
* Gauges show `N/A` when a value is unavailable (no swap, no load average on
  Windows, no PSI, no RTT on non-lobby nodes).
* The status bar shows the node, `hostname / os [role node] version`, the time
  of the last update and, in red, the last error. On errors the previous data
  stays on screen and polling continues.

## API it reads

All endpoints are plain HTTP on the node's dashboard port; see
[`docs/monitoring-api.md`](../docs/monitoring-api.md) for the exact JSON.

| Request | Used for |
|---|---|
| `GET /api/metrics?range=S&points=N` | Every panel: `t`, `series` (`null` = gap), `latest` (gauges and stat tiles), `host`, `fs`, `net`, role / node / hostname. |
| `GET /api/stats` | Current counters (kept with the data; not displayed as a panel). |
| `GET /api/nodes`, `/api/rooms`, `/api/registry` | Lobby nodes only: the Gateways, Battle nodes, Rooms (first 50) and Session registry (first 50) tables. |

In fixture mode the cluster tables are filled with a few sample rows because
the fixture file contains no cluster data.

## Source layout

```
monitor/
  CMakeLists.txt             target arena_monitor (C++17, AUTOMOC, Qt6 or Qt5)
  src/main.cpp               command line, dark Fusion palette + stylesheet
  src/Theme.h                colors, fonts, stylesheet (palette table of the spec)
  src/Units.*                percent / IEC bytes / bits/s / durations / short counts
  src/MetricsClient.*        HTTP + fixture loading, MetricsData
  src/PanelSpec.h            the dashboard as data (rows 1..5 of the spec)
  src/DashboardPage.*        24 column grid, collapsible rows, panel updates
  src/TopBar.*               title, node / range / refresh controls
  src/MainWindow.*           top bar + page + status bar, polling, QSettings, screenshots
  src/widgets/               PanelFrame, RowHeader, GaugeWidget, StatWidget,
                             PressureWidget, TimeSeriesWidget, TableWidget
  docs/                      screenshots
```
