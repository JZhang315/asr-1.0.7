# Arena Server

A C++17 game server for a small DOTA-style arena: accounts and login, matchmaking into rooms of
2, 4 or 8 players split into two teams (1v1, 2v2, 4v4), a ready-up step, server-authoritative
battles that last 2 to 10 minutes, TLS via OpenSSL, session-token reconnection for flaky mobile
(3G, 100 to 150 ms round trips) links, MySQL or file storage, and built-in web dashboards. One
process (`node_role = all`) serves a few thousand players; for 10k+ the same binary runs as a
cluster of gateway, lobby and battle nodes. It runs on Linux (production target) and Windows
(Visual Studio 2022). A C# .NET 8 test client drives it: interactive play, automated server-logic
scenarios, and load bots.

## Five layers

```
 1. CLIENTS                 C# client: TLS, reconnect with session token, Ping with RTT, --latency simulation
        |  TLS 7777/7778
 2. GATEWAY TIER            node_role=gateway (N processes): TLS termination, Ping answered locally,
    (connection routing)    BattleInput -> battle node, everything else -> lobby; no game state
        |  mesh (plain TCP, internal)                         ^ ClientFrame / RouteSet / NodeList
 3. LOBBY + SESSION         node_role=lobby (1 process): LoginManager, Matchmaker, BattleCoordinator,
    REGISTRY                SessionRegistry (authoritative in memory, write-behind to MySQL)
        |  RoomCreate / RoomMemberSession / RoomReady ...    ^ RoomRunning / RoomFinished / RoomAdopt / NodeStats
 4. BATTLE NODES            node_role=battle (M processes): BattleWorkerPool hosts rooms, members are
                            RemoteSessions, snapshots go back through the owning gateway
        |  async repository calls (lobby only)
 5. STORAGE                 db/: FileAccountRepository (TSV) or MySqlAccountRepository
                            (accounts, battles, battle_players, sessions)
```

`node_role = all` folds layers 2 to 4 into one process (the single-node deployment); it still accepts
gateways and battle nodes on `mesh_listen_port` and prefers remote battle nodes when any is connected.

## Requirements and where they are met

| Requirement | Implementation | Doc |
|---|---|---|
| Login management | `game/LoginManager` (async lookup through `db/AccountRepository`, hashing on the pool, duplicate-login kick, tokens, grace sweep) + `game/SessionRegistry` | [modules/game-lobby.md](docs/modules/game-lobby.md) |
| Battle game, simple DOTA logic | `game/Battle`: heroes, bases, creep waves, auto-attack, queued skill, levels, respawn, win by base kill or time limit | [modules/game-room-battle.md](docs/modules/game-room-battle.md) |
| 3G network, frequent disconnects, 100-150 ms RTT | Heartbeat with RTT reporting, session tokens, `ReconnectReq` through any gateway, seat held for the whole battle, skill commands that walk into range | [latency.md](docs/latency.md), [data-flow.md](docs/data-flow.md) |
| 5000 to 10000+ clients | epoll event loops, pinned battle workers, one strand per room; gateway tier for TLS termination, battle nodes for rooms; measured at 10000 TLS clients over two gateways | [cluster.md](docs/cluster.md), [architecture.md](docs/architecture.md) |
| Rooms of 2, 4, 8 in two teams | `game/Matchmaker` + `game/BattleCoordinator`; slot `i` is on team `i % 2`; ready-up before the countdown | [modules/game-lobby.md](docs/modules/game-lobby.md) |
| SSL | OpenSSL TLS 1.2+ on client ports (gateway or single node); `-DARENA_ENABLE_TLS=OFF` builds without it | [modules/net.md](docs/modules/net.md) |
| Battle 2 to 10 minutes | `battle_max_sec` (600 s) and base hit points scaled by room size | [operations.md](docs/operations.md) |
| Event-driven, thread pool, worker threads | `net/IoLoop` + `net/Poller`; `core/ThreadPool`; `game/BattleWorker`; `core/Strand` over `core/Executor` | [architecture.md](docs/architecture.md) |
| Database | `db/MySqlAccountRepository` (bundled MariaDB Connector/C, or an installed libmysqlclient / Connector C, auto schema, `tools/schema.sql`, sessions table); file backend for offline use | [modules/db-storage.md](docs/modules/db-storage.md) |
| Monitoring web page | Grafana-style page on every node (source `server/web/monitor.html`, embedded into the binary at build time or served live from `web_root`): host gauges (CPU, load, RAM, swap, root FS, pressure), CPU/memory/network/disk history, game server, process/storage and cluster rows; data from `/api/metrics` (`monitor/MetricsHistory`, 24 h in memory) | [modules/web-dashboard.md](docs/modules/web-dashboard.md), [docs/monitoring-api.md](docs/monitoring-api.md) |
| Qt monitoring app | `monitor/` (`arena_monitor`, Qt 6 Widgets, Linux and Windows): the same panels and palette as the web page, several nodes, no QtCharts dependency | [monitor/README.md](monitor/README.md) |
| Linux and Visual Studio 2022 | CMake 3.16+, `CMakePresets.json`, `_WIN32` branches in `core/Platform` and `net/Poller` | [build.md](docs/build.md) |
| C# client for server logic testing | `client/ArenaClient` + `client/ArenaTestClient` (`selftest`, `play`, `bots`, `scenario`, `--latency`) | [modules/client.md](docs/modules/client.md), [testing-client.md](docs/testing-client.md) |
| Reconnection logic | Server: `LoginManager::reconnect`, `BattleCoordinator::attach`; transparent lobby restart (registry reload with seats, rooms adopted from battle nodes with `RoomAdopt`, `SessionReset` to clients on their open sockets). Client: back-off 1,2,4,8,15 s, `ReconnectReq` then `LoginReq` fallback, resume in place after `SessionReset` | [data-flow.md](docs/data-flow.md) |
| Offline build | Self-contained tree: LibreSSL (TLS) and MariaDB Connector/C (MySQL client) ship as source in `third_party/` and build with the project; no FetchContent, no package downloads, no dev packages to install; C# has no NuGet references; only the optional Qt monitor app needs an external SDK | [build.md](docs/build.md), [third_party/README.md](third_party/README.md) |
| Player portal: accounts, ads, news, uploads, rewards, app updates, feedback | `server/src/portal` (rules, storage, HTTP API), `web/portal` (React page for players and administrators, prebuilt), `client/ArenaClient/Portal` | [portal.md](docs/portal.md), [portal-api.md](docs/portal-api.md) |
| Client status management | `game/Player` state machine Offline, Lobby, Matching, InRoom, InBattle; per-player table and `/api/registry` on the dashboard | [modules/game-lobby.md](docs/modules/game-lobby.md) |
| Multi-process scale-out | `mesh/` node links, `cluster/` gateway, lobby and battle node services, lobby restart without losing clients or battles, `tools/run_cluster.sh` (`start`, `stop`, `status`, `restart <node>`) | [cluster.md](docs/cluster.md), [modules/mesh-cluster.md](docs/modules/mesh-cluster.md) |
| Technical reference, data flow, module guide | the `docs/` tree | table below |

![Monitoring web page](docs/images/monitor-web.png)

*The monitoring page served by every node (`docs/images/monitor-web-all.png` shows all rows expanded).*

## Repository layout

```
.
├── CMakeLists.txt            top-level build (C++17; ARENA_ENABLE_TLS, ARENA_BUILD_TESTS)
├── CMakePresets.json         linux-release, linux-debug, windows-vs2022, windows-vs2022-notls
├── config/server.conf        runtime configuration (copied next to the binary at build time)
├── cmake/                    EmbedFile.cmake: turns server/web/monitor.html into a C++ byte array at build time
├── third_party/              LibreSSL 4.4.1 + MariaDB Connector/C 3.4.12 sources, built with the project (offline, no system packages)
├── certs/                    self-signed development certificate (tools/gen_cert.*)
├── tools/                    gen_cert.sh, gen_cert.ps1, schema.sql, run_cluster.sh, toolchain-mingw64.cmake, windows/ (Node.js installer)
├── server/
│   ├── CMakeLists.txt        arena_core lib, gameserver exe, arena_tests exe, ARENA_ENABLE_MYSQL
│   ├── src/
│   │   ├── core/             Platform, Logger, Config, Executor, ThreadPool, Strand, Scheduler, Random, Sha256, Stats
│   │   ├── net/              Poller (epoll/WSAPoll), Wakeup, TlsContext, Connection, IoLoop, Acceptor
│   │   ├── proto/            ByteStream, MsgId, Messages (client wire format)
│   │   ├── mesh/             MeshProto, MeshNode (node-to-node links)
│   │   ├── game/             Lobby, LoginManager, Matchmaker, BattleCoordinator, SessionRegistry, BattleWorker, Room, Battle, Player, AccountStore
│   │   ├── cluster/          GatewayService, LobbyClusterService, BattleNodeService, RemoteSession
│   │   ├── db/               AccountRepository, FileAccountRepository, MySqlAccountRepository, RepositoryFactory
│   │   ├── web/              HttpHandler, MonitorPage (embedded copy), StaticFiles (web_root copy), Dashboard/NodeDashboard routes
│   │   ├── monitor/          HostMetrics (Linux + Windows collectors), MetricsHistory (/api/metrics)
│   │   ├── portal/           PortalService (rewards, sessions, bans), PortalApi (HTTP), FilePortalStore, MySqlPortalStore
│   │   ├── app/              Session, GameSession, ClientDispatcher, GameServer (roles), main.cpp
│   ├── web/                  monitor.html - the monitoring page source (edit here; embedded at build time, or served live via web_root)
│   └── tests/                51 unit tests with a self-contained harness
├── web/portal/               React web page of the player portal (src/, and dist/ = the built files the server ships)
├── client/                   C# .NET 8: ArenaClient (library) + ArenaTestClient (CLI)
└── docs/                     this documentation
```

## Quick start

### Single process (Linux)

```bash
cmake --preset linux-release && cmake --build --preset linux-release -j
ctest --preset linux-release                     # 51 unit tests
cd build/linux-release/bin
./gameserver                                     # node_role=all, file storage, TLS on 7777, dashboard 8080
./gameserver --tls_enabled=false --match_bot_fill_sec=5 --ready_timeout_sec=0   # solo testing
./gameserver --db_type=mysql --mysql_host=127.0.0.1 --mysql_user=arena --mysql_password=arena   # MySQL
xdg-open http://localhost:8080/                  # monitoring
xdg-open https://localhost:8090/                 # player portal; administrator password: data/portal/initial-admin-password.txt

cd client && dotnet build -c Release
dotnet run --project ArenaTestClient -c Release -- scenario
dotnet run --project ArenaTestClient -c Release -- play --user alice --pass pw --latency 150
dotnet run --project ArenaTestClient -c Release -- bots --count 1000 --room 4 --chaos 0.01 --duration 120
```

### Cluster (Linux, one machine)

```bash
tools/run_cluster.sh start            # lobby :7779/:8080/mesh :7800, battle-1 :7801/:8082, battle-2 :7802/:8083,
                                      # gateway-1 clients :7777/:8084, gateway-2 clients :7778/:8085
tools/run_cluster.sh status           # pids + /api/nodes of the lobby
cd client && dotnet run --project ArenaTestClient -c Release -- scenario --port 7777      # through gateway-1
dotnet run --project ArenaTestClient -c Release -- bots --count 5000 --room 8 --port 7777 --duration 120 &
dotnet run --project ArenaTestClient -c Release -- bots --count 5000 --room 8 --port 7778 --start 5000 --duration 120
tools/run_cluster.sh restart lobby    # while bots play: clients and battles survive (SessionReset + RoomAdopt)
tools/run_cluster.sh stop
```

Each role is the same binary with `--node_role=`; see [docs/cluster.md](docs/cluster.md) for
production layouts, scaling and the failure matrix.

### Windows, Visual Studio 2022

```powershell
# nothing to install besides VS 2022: TLS and the MySQL client are built from third_party/
cmake --preset windows-vs2022 ; cmake --build --preset windows-vs2022-release ; ctest --preset windows-vs2022
powershell -ExecutionPolicy Bypass -File tools\gen_cert.ps1
cd build\windows-vs2022\bin\Release ; .\gameserver.exe ; start http://localhost:8080/
cd client ; dotnet build -c Release ; dotnet run --project ArenaTestClient -c Release -- scenario
```

Visual Studio can open the repository folder directly (CMake presets). `gameserver.exe` needs no
extra DLLs. Presets `windows-vs2022-systemlibs` (installed OpenSSL / MySQL client instead of
`third_party/`) and `windows-vs2022-notls` (no TLS, run with `--tls_enabled=false`) are available.

## Documentation

| Document | Content |
|---|---|
| [docs/architecture.md](docs/architecture.md) | Layers, event-driven I/O, thread pool, battle workers, strands, cluster roles, threading contract, teardown, scaling |
| [docs/portal.md](docs/portal.md) | Player portal: first start, start sequence, reward rules, administration, configuration, data, security, web development |
| [docs/portal-api.md](docs/portal-api.md) | Portal HTTP API |
| [docs/cluster.md](docs/cluster.md) | Deploying gateway / lobby / battle nodes: config, ports, scaling, failure matrix, security, measured capacity |
| [docs/data-flow.md](docs/data-flow.md) | Step-by-step sequences, single node and through the cluster (gateway, remote rooms, reconnect via another gateway, lobby restart, battle node loss) |
| [docs/latency.md](docs/latency.md) | Latency budget for 100-150 ms RTT, RTT reporting, skill queueing, interpolation advice, netem / `--latency` |
| [docs/protocol.md](docs/protocol.md) | Client wire format, every message incl. `RoomLeft`, flows, game rules, clarifications and sizes |
| [docs/build.md](docs/build.md) | Linux, Windows VS2022, bundled vs installed TLS/MySQL libraries, offline build, mingw cross-check, C# build |
| [docs/operations.md](docs/operations.md) | Config keys (incl. cluster), MySQL setup, dashboards and APIs, certificates, tuning, troubleshooting |
| [docs/testing.md](docs/testing.md) | Unit tests, scenario suite (direct and via gateway), 10k load across two gateways, failure tests, MySQL, netem |
| [docs/modules/core.md](docs/modules/core.md) | Platform, Logger, Config, Executor, ThreadPool, Strand, Scheduler, Random, Sha256, Stats |
| [docs/modules/net.md](docs/modules/net.md) | Poller, Wakeup, TlsContext, Connection, IoLoop, Acceptor |
| [docs/modules/proto.md](docs/modules/proto.md) | ByteStream, MsgId, Messages, FrameParser, adding a message |
| [docs/modules/mesh-cluster.md](docs/modules/mesh-cluster.md) | MeshProto, MeshNode/MeshLink, Session/RemoteSession, ClientDispatcher, GatewayService, LobbyClusterService, BattleNodeService, SessionRegistry |
| [docs/modules/game-lobby.md](docs/modules/game-lobby.md) | Lobby facade, LoginManager, Matchmaker, BattleCoordinator (local and remote placement), Player |
| [docs/modules/game-room-battle.md](docs/modules/game-room-battle.md) | BattleWorker, Room (ready-up, ticks, RoomHost), Battle simulation, bot AI |
| [docs/modules/db-storage.md](docs/modules/db-storage.md) | AccountRepository, file and MySQL backends, schema incl. sessions, failure behaviour |
| [docs/modules/portal.md](docs/modules/portal.md) | PortalService, PortalStore backends, PortalApi, HttpServer, threads |
| [docs/modules/web-dashboard.md](docs/modules/web-dashboard.md) | HttpHandler, MonitorPage, routes, HostMetrics, MetricsHistory |
| [docs/monitoring-api.md](docs/monitoring-api.md) | `/api/metrics` contract, series and units, panel layout and palette shared by the web page and the Qt app |
| [docs/modules/app.md](docs/modules/app.md) | Session abstraction, GameSession, ClientDispatcher, GameServer roles and teardown, main |
| [docs/modules/client.md](docs/modules/client.md) | C# client architecture |
| [docs/testing-client.md](docs/testing-client.md) | Running selftest, scenario and bots |
| [client/README.md](client/README.md) | C# client command reference |
