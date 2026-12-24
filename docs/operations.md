# Operations Guide

## Configuration

The server reads `config/server.conf` (key = value, `#` or `;` comments) and then applies
command-line overrides of the form `--key=value`. `--config=<path>` selects another file.
Values are parsed by `ServerSettings::fromConfig` in `server/src/core/Config.cpp`.

### Network

| Key | Default | Meaning |
|---|---|---|
| `bind_address` | `0.0.0.0` | IPv4 address for both listeners (`*` or empty = any) |
| `listen_port` | `7777` | game port; TLS when `tls_enabled` |
| `dashboard_port` | `8080` | plain HTTP monitoring page + JSON API; `0` disables it |
| `metrics_sample_sec` | `5` | sampling period of the host/game metrics behind `/api/metrics` |
| `metrics_history_hours` | `24` | metrics retention per node (about 10 MB of RAM for 24 h at 5 s) |
| `web_root` | *(empty)* | separate web page: directory holding `monitor.html` (+ css/js/images), read on every request so edits are live without a rebuild; empty = the page embedded in the binary |
| `tls_enabled` | `true` | wrap game connections in TLS (build must have `ARENA_ENABLE_TLS=ON`) |
| `tls_cert` | `certs/server.crt` | PEM certificate chain |
| `tls_key` | `certs/server.key` | PEM private key |
| `io_threads` | `4` | `IoLoop` threads (minimum 1) |
| `max_connections` | `12000` | total sockets across all loops; extra connections are accepted and closed at once |
| `listen_backlog` | `1024` | `listen()` backlog for the game port (dashboard uses 64) |
| `handshake_timeout_sec` | `10` | TLS handshake must finish within this time |
| `heartbeat_timeout_sec` | `30` | close a game connection with no inbound frame for this long |
| `max_send_buffer_bytes` | `1048576` | per-connection outbound limit; exceeding it aborts the connection |

### Threads

| Key | Default | Meaning |
|---|---|---|
| `worker_threads` | `4` | general `ThreadPool`: lobby strand, password hashing (minimum 1) |
| `battle_workers` | `8` | pinned battle threads; every room lives on exactly one (minimum 1) |

### Game

| Key | Default | Meaning |
|---|---|---|
| `tick_ms` | `100` | simulation step (minimum 20) |
| `snapshot_every_ticks` | `2` | full snapshot every N steps (minimum 1) |
| `battle_max_sec` | `600` | time limit; higher base hp wins, equal = draw |
| `battle_countdown_sec` | `3` | delay between `BattleStart` and `Running` |
| `ready_timeout_sec` | `15` | start the countdown anyway when not every human pressed Ready; `0` = no ready step, countdown starts with `RoomEnter` |
| `reconnect_grace_sec` | `120` | how long a disconnected lobby player (or a player after battle end) keeps their token |
| `match_bot_fill_sec` | `0` | `>0`: a player waiting longer than this gets a room filled with server bots |
| `room_idle_close_sec` | `60` | end a room after no human has been connected for this long (also during ready-up) |

### Accounts and storage

| Key | Default | Meaning |
|---|---|---|
| `auto_register` | `true` | unknown username at login creates the account |
| `db_type` | `file` | `file` (TSV in `data_dir`) or `mysql` |
| `data_dir` | `data` | directory for `accounts.tsv` (file backend) |
| `account_save_interval_sec` | `30` | periodic save of the file backend when accounts changed |
| `mysql_host` | `127.0.0.1` | |
| `mysql_port` | `3306` | |
| `mysql_user` | `arena` | |
| `mysql_password` | `arena` | prefer passing it on the command line or in a root-only config file |
| `mysql_database` | `arena` | |
| `mysql_pool_size` | `4` | DB threads = connections (minimum 1) |
| `mysql_connect_timeout_sec` | `5` | connect, read and write timeout per query |
| `mysql_auto_schema` | `true` | run `CREATE TABLE IF NOT EXISTS` for `accounts`, `battles`, `battle_players`, `sessions` and the `portal_*` tables at startup |

### Player portal

`portal_*` keys, first sign-in, backup and security: [portal.md](portal.md#configuration-configserverconf).

### Cluster (optional)

| Key | Default | Meaning |
|---|---|---|
| `node_role` | `all` | `all` (single process), `gateway`, `lobby`, `battle` |
| `node_id` | `<role>-<pid>` | node name for logs, mesh handshakes, registry rows and dashboards; give the lobby a fixed id so it can reload its registry (sessions and seats) after a restart |
| `mesh_bind_address` | `0.0.0.0` | interface for the mesh listener (internal network only) |
| `mesh_listen_port` | `7800` | lobby, battle and `all` nodes accept links here; `0` = off (gateways) |
| `mesh_advertise` | empty = `127.0.0.1:<mesh_listen_port>` | `host:port` other nodes dial for this node |
| `lobby_mesh_addr` | `127.0.0.1:7800` | gateways and battle nodes dial the lobby here |
| `battle_mesh_addrs` | empty | optional static `host:port,host:port` list for gateways (else learned from the lobby) |
| `gateway_lobby_grace_sec` | `5` | gateway kicks its clients ("lobby unavailable") after the lobby link has been down this long; a lobby back sooner only sends the clients a `SessionReset` (they re-authenticate on their open sockets) |
| `battle_lobby_grace_sec` | `10` | battle node ends its rooms after the lobby link has been down this long; a lobby restart must complete within it for the battles to survive (the node hands its rooms to the new lobby) |
| `lobby_accepts_clients` | `true` | lobby role also serves direct clients on `listen_port` |

See [cluster.md](cluster.md) for the deployment guide.

### Logging

| Key | Default | Meaning |
|---|---|---|
| `log_level` | `info` | `trace`, `debug`, `info`, `warn`, `error`, `off` |
| `log_file` | empty | append log to this file in addition to the console (directory created) |

Examples:

```bash
./gameserver                                           # defaults from config/server.conf
./gameserver --listen_port=9000 --io_threads=8 --battle_workers=16
./gameserver --tls_enabled=false --match_bot_fill_sec=5 --ready_timeout_sec=0 --battle_max_sec=120   # solo testing
./gameserver --db_type=mysql --mysql_host=db.internal --mysql_password="$ARENA_DB_PW"
./gameserver --config=/etc/arena/server.conf --log_file=/var/log/arena/server.log
./gameserver --node_role=lobby --node_id=lobby --mesh_listen_port=7800 --lobby_accepts_clients=false --db_type=mysql
./gameserver --node_role=battle --node_id=battle-a --mesh_listen_port=7801 --mesh_advertise=10.0.0.21:7801 --lobby_mesh_addr=10.0.0.10:7800
./gameserver --node_role=gateway --node_id=gw-a --listen_port=7777 --mesh_listen_port=0 --lobby_mesh_addr=10.0.0.10:7800
./gameserver --help ; ./gameserver --version
```

Relative paths resolve against the working directory. The build copies `config/` and `certs/` next
to the binary so running from `build/<preset>/bin` works.

## MySQL setup

One-time, as a MySQL administrator (adjust the password):

```bash
mysql -u root -p < tools/schema.sql
# or by hand:
mysql -u root -p -e "CREATE DATABASE arena CHARACTER SET utf8mb4;
  CREATE USER 'arena'@'%' IDENTIFIED BY 'change-me';
  GRANT SELECT, INSERT, UPDATE ON arena.* TO 'arena'@'%';"
```

`tools/schema.sql` creates the database, the user (`arena`/`arena`, change it) and the three tables.
With `mysql_auto_schema=true` (default) the server runs the same `CREATE TABLE IF NOT EXISTS`
statements itself at startup, so the user needs `CREATE` once; afterwards `SELECT, INSERT, UPDATE`
is enough and `mysql_auto_schema=false` can be set.

Then:

```bash
./gameserver --db_type=mysql --mysql_host=127.0.0.1 --mysql_user=arena --mysql_password=change-me --mysql_database=arena
# log: storage: mysql://arena@127.0.0.1:3306/arena (N accounts)
```

Pool sizing: each `mysql_pool_size` thread holds one connection and runs one query at a time. A login
is one `SELECT` (plus one `INSERT` for registration and one `UPDATE last_login_ms`); a battle end is
one `UPDATE` per human and two `INSERT`s. 4 connections cover thousands of logins per minute on a
LAN database. Raise it if the dashboard "Storage" tile shows `pending` growing while the average query
time stays low; raise `mysql_connect_timeout_sec` for a remote database with high latency.

When the database is down:

| Moment | Behaviour |
|---|---|
| startup | `start()` probes the connection and schema synchronously; failure -> `startup failed: mysql connect: ...`, exit code 1 (fail fast, nothing listens) |
| runtime | jobs queue (`pending` on the dashboard); each query error increments `errors`; the thread reconnects on 2006/2013 and otherwise waits 1 s between connect attempts |
| logins | `LoginRes(InternalError)`; clients may retry; `loginsFailed` increments |
| battle results | written when the connection is back only if the job runs then; a job that fails is not retried, so statistics for battles that ended during the outage are lost (the dashboard error count tells you how many) |
| shutdown | `stop()` drains the queue before joining the DB threads |

The file backend (`db_type=file`) needs nothing: it writes `data/accounts.tsv` every
`account_save_interval_sec` and at shutdown, and keeps no battle history.

## Running as a service

systemd unit (Linux):

```ini
[Unit]
Description=Arena game server
After=network-online.target mysql.service

[Service]
User=arena
WorkingDirectory=/opt/arena
EnvironmentFile=-/etc/arena/env            # e.g. ARENA_DB_PW=...
ExecStart=/opt/arena/gameserver --config=/etc/arena/server.conf --log_file=/var/log/arena/server.log --mysql_password=${ARENA_DB_PW}
Restart=on-failure
LimitNOFILE=65536
KillSignal=SIGINT
TimeoutStopSec=15

[Install]
WantedBy=multi-user.target
```

For a cluster, one unit per node with the role arguments in `ExecStart` (template units such as
`arena-gateway@.service` with `--node_id=%i` work well; the lobby unit must always pass the same
`--node_id`). Start order does not matter: gateways and battle nodes redial the lobby every 2 s.

Restarting the lobby unit (`systemctl restart`, SIGINT) is transparent as long as the new process is
up within `gateway_lobby_grace_sec` (5 s): the old lobby leaves rooms on battle nodes and gateway
sessions in place, the new one reloads the `sessions` rows, adopts the rooms the battle nodes report
and the gateways send `SessionReset` so every client re-authenticates on its open socket. Results of
rooms that finish during the restart are queued on the battle nodes and recorded afterwards. Past
`battle_lobby_grace_sec` (10 s) the battle nodes end their rooms, so keep the lobby's startup (MySQL
reachable, schema in place) fast. For the local test cluster `tools/run_cluster.sh restart <node>
[extra args]` does the stop-wait-relaunch (extra args default to those saved at `start` in
`build/cluster/extra.args`).

`KillSignal=SIGINT` gives clients `Kick(ServerShutdown)` and flushes storage before exit; on a lobby
node only its direct clients are kicked, gateway clients and battle-node rooms wait for the next
incarnation. On Windows
run `gameserver.exe` from a console (Ctrl-C stops it cleanly) or wrap it with NSSM; set the working
directory to the folder containing `config\` and `certs\`, and put the OpenSSL and MySQL connector
DLLs next to the executable.

## Dashboard

`http://<host>:<dashboard_port>/` is the Grafana-style monitoring page (every role): gauges for CPU, load,
RAM, swap and root filesystem, CPU/memory/network/disk history, game server, process/storage and cluster rows,
time range from 5 minutes to 24 hours, auto refresh. Append `?open=all` to expand every row (wall screens) and
`?node=http://other:8084` to watch another node. The Qt desktop application in `monitor/` shows the same panels.

| Path | Content |
|---|---|
| `/` | monitoring page |
| `/api/metrics?range=S&points=N` | host + game time series for the last `S` seconds in at most `N` buckets, plus `latest`, `host`, `fs`, `net` ([docs/monitoring-api.md](monitoring-api.md)) |
| `/api/stats` | counters below plus `uptimeSec`, `tls`, `gamePort`, `ioThreads`, `workerThreads`, `battleWorkerThreads`, `tickMs`, `maxConnections`, `ioLoops[]`, `battleWorkers[] {index, rooms, queued, executed}`, `poolQueued/Active/Completed`, `dbQueries`, `dbErrorsTotal`, `dbReconnects`, `dbTimeUsTotal`, and from the lobby: `accounts`, `players`, `loginsInFlight`, `queue2/4/8`, `rooms`, `rttAvgMs`, `rttMaxMs`, `rttSamples`, `db`, `dbPending`, `dbErrors` |
| `/api/rooms` | `id, size, worker, phase (0 Waiting, 1 Running, 2 Finished), tick, elapsedSec, humans, bots, connected, ready, baseHp[2], baseMaxHp[2], createdMs, names[]` |
| `/api/players` | first 200 players: `accountId, name, state, connected, roomId, reconnects, rttMs, peer` |
| `/api/registry` | first 500 session registry rows: `accountId, name, owner (gateway id or empty), connId, state, roomId, battleNode, connected, updatedMs`. These rows are what a restarted lobby starts from: `state`/`roomId`/`battleNode` put the player back in its seat (the battle node confirms the room with `RoomAdopt`), `owner`/`connId` identify the connection that may resume without a `RoomEnter` replay, `connected` goes back to 1 as the clients resume |
| `/api/nodes` | cluster view: `node, gateways[] {nodeId, addr, sessions, upSec}, battleNodes[] {nodeId, addr, rooms, clients, queued, executed, up, upSec}, directRouted, framesFromGateways, framesToDirect, roomsRemote, peers[]` |
| `/healthz` | `ok` |

`/api/stats` additionally carries `nodeId`, `registrySessions`, `registryConnected`, `registryWrites`
and the mesh counters `meshPeers`, `meshFramesIn`, `meshFramesOut`, `meshLinkDrops`; rooms carry a
`node` field (empty = hosted locally).

**Editing the page.** The source is `server/web/monitor.html`. Rebuilding embeds the new version
into the binary (`cmake/EmbedFile.cmake`, automatic). To change it without rebuilding, start the node
with `--web_root=/path/to/dir` (or set `web_root` in `server.conf`) and put `monitor.html` there:
every request re-reads the file. The file can also be opened directly from disk or hosted on any web
server with `?node=http://<host>:<port>` added to the URL.

Gateway and battle nodes serve the **same monitoring page** on their `dashboard_port` (the Game Server
row shows a Gateway or Battle node panel instead of the matchmaking one, and there is no Cluster row),
`/api/metrics` with their own `gw_*` / `bn_*` series, `/api/stats` (gateway: `clients, routedToBattle, lobby,
framesToLobby, framesToBattle, framesToClients, droppedNoLobby, droppedNoRoute, routesSet, closesFromNodes`;
battle: `lobby, rooms, members, roomsHosted, roomsFinished, inputsRouted, inputsDropped, roomsReported` (rooms
announced to a lobby with `RoomAdopt`), `resultsQueued` (results held while no lobby was connected),
`resultsPending` (still held), `battleWorkers[]`; both with the common connection/mesh/pool counters),
`/api/rooms` (battle nodes), `/healthz`.

| Tile / table | Source | Reading it |
|---|---|---|
| Connections | `connectionsCurrent`, `connectionsAccepted`, `max_connections` | includes dashboard connections |
| TLS handshakes | `tlsHandshakesOk/Failed` | failures: client misconfiguration, scanners, timeouts |
| Messages / Traffic in and out | per-refresh deltas | out is dominated by snapshots |
| Dropped | `timeouts + protocolErrors + sendBufferOverflows` | should stay near 0 |
| Online / In lobby / Matching / In battle | `PlayerState` counters | "In battle" counts InRoom + InBattle; sub-line shows disconnected players whose seat is held |
| Logins | `loginsOk`, `loginsFailed`, `loginsInFlight` | in flight = waiting on storage or hashing |
| Reconnects | `reconnectsOk/Failed` | rejects = expired or invalid tokens |
| Client RTT | average and max of `Ping.lastRttMs` over connected players, sample count | what players experience; `-` until clients report; through gateways the value arrives via `ClientRtt` |
| Session registry | `registrySessions`, `registryConnected`, `registryWrites`, `nodeId` | rows kept for this lobby; writes = upserts + removes sent to storage |
| Gateways table | `/api/nodes.gateways` | node id, address, sessions it holds, uptime; "no gateways" = clients connect directly |
| Battle nodes table | `/api/nodes.battleNodes` | rooms, members, link up/down; "no battle nodes" = rooms run locally (role `all`) |
| Active rooms | `roomsActive`, `battlesStarted/Finished` | |
| Ticks / s | delta of `ticksTotal` | about rooms x (1000 / tick_ms) |
| Tick time | avg and max room tick | a max above ~10 ms means an overloaded battle worker |
| Pool queue | general `ThreadPool` queued/active/completed | should hover at 0 |
| Storage | `db` type, `dbQueries`, `dbPending`, `dbErrorsTotal`, avg query ms | errors > 0 = database trouble |
| Threads table | per I/O loop connections; per battle worker rooms / queued / executed; HTTP requests | checks the spread across loops and workers |
| Rooms table | Room, Size, Worker, Phase, Elapsed, Players, base hp bars, Ready `n/size`, Online `n/size` | |
| Players table | Account, Name, State, Connected, Room, RTT, Reconnects, Peer | |
| Connections chart | sampled `connectionsCurrent`, last 5 minutes | hover for values |

The dashboard has no authentication: bind it to an internal interface, firewall the port, or set
`dashboard_port=0` and front it with a reverse proxy.

## Certificates

Development: `certs/server.crt` + `certs/server.key` (self-signed ECDSA P-256, 10 years). Regenerate
with `tools/gen_cert.sh [dir] [cn]` or `tools/gen_cert.ps1`. The C# client accepts any certificate
with `--insecure true` (default) and can pin a file with `--insecure false --ca server.crt`.

Production: `tls_cert` = full chain, `tls_key` = matching key. ECDSA roughly halves handshake CPU
compared with RSA-2048, which matters during reconnect storms. Reload requires a restart.

## Logging

`YYYY-MM-DD HH:MM:SS.mmm [LEVEL] message  (file:line)`. `info` logs logins, reconnects, disconnects,
room allocation (`room N allocated to battle-W`), battle start and finish, storage errors. `debug`
adds per-connection and per-state-change lines (not above a few hundred clients). `warn`/`error`
go to stderr, the rest to stdout; everything also goes to `log_file` when set.

## Tuning for 5000 to 10000 clients

| Item | Recommendation |
|---|---|
| file descriptors | `ulimit -n` / `LimitNOFILE` at least `max_connections + 1000` |
| `net.core.somaxconn` | 4096 so reconnect bursts are not refused at the listen queue |
| `io_threads` | about one per 2500 TLS clients: 4 for 10000, 8 for headroom |
| `battle_workers` | physical cores minus I/O needs; watch "Tick time" max and per-worker `queued` |
| `worker_threads` | 4; raise only if "Pool queue" stays above 0 during login storms |
| `mysql_pool_size` | 4; raise if `dbPending` grows with low average query time |
| `max_connections` | 10 to 20 percent above the expected peak |
| `snapshot_every_ticks` | bandwidth per client per second ~ `(1000 / tick_ms / snapshot_every_ticks) x (4 + 11 + 23 x units)` bytes; 5 Hz with 30 units = 3.5 KB/s |
| `tick_ms` | 100 is enough for click-to-move; lower values multiply CPU and bandwidth |

### For 100 to 150 ms round trips

See [latency.md](latency.md) for the full budget. Operational defaults that fit it:

| Key | Value | Why |
|---|---|---|
| `heartbeat_timeout_sec` | 30 | 6 client ping intervals; survives 10 to 20 s radio stalls |
| `handshake_timeout_sec` | 10 to 20 | TLS over a slow link needs 2 round trips plus certificate transfer |
| `ready_timeout_sec` | 15 | slow loaders get in; one absent player cannot block the room |
| `reconnect_grace_sec` | 120 | tunnels and elevators; the room keeps the seat regardless |
| `room_idle_close_sec` | 60 | a room where everybody dropped ends instead of running 10 minutes |
| `snapshot_every_ticks` | 2 | 5 Hz is the sweet spot for 28 kbit/s per client; 3 for 2G-class links |
| `max_send_buffer_bytes` | 1 MiB | a stalled client can fall ~5 minutes behind before being dropped |

## Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| `startup failed: cannot load certificate` | wrong working directory or missing `certs/` | run from the build `bin` directory or pass absolute `--tls_cert`/`--tls_key` |
| `tls_enabled=true but the server was built without OpenSSL` | `ARENA_ENABLE_TLS=OFF` build | rebuild with OpenSSL or run `--tls_enabled=false` |
| `startup failed: mysql connect: Access denied` / `Can't connect` | wrong credentials/host, DB down, firewall | check `mysql -h host -u arena -p arena`; the server does not start until the DB is reachable |
| `startup failed: unknown db_type` | typo | `file` or `mysql` |
| `mysql (not compiled in)` | built with `ARENA_ENABLE_MYSQL=OFF`, or `ARENA_BUNDLED_MYSQL=OFF` on a machine without a client library | reconfigure with the defaults (the connector in `third_party/` is built automatically; look for "MySQL: enabled"), or use `db_type=file` |
| Storage tile errors climbing | DB connection flapping or schema/permission problem | check the `mysql ... failed:` lines in the log; grant `SELECT, INSERT, UPDATE` |
| `bind(0.0.0.0:7777): Address already in use` | another instance | stop it or change ports |
| `accept: out of file descriptors` | `ulimit -n` too low | raise it |
| clients see "remote certificate invalid" | self-signed cert validated by the client | client `--insecure true`, or a real certificate |
| client connects, gets nothing, dropped after 10 s | plain TCP to a TLS port or the reverse | match `--tls` with `tls_enabled` |
| `idle timeout` closes in the log | client not sending anything for `heartbeat_timeout_sec` | fix the client heartbeat (test client pings every 5 s) |
| `send buffer overflow` | client reads too slowly for the snapshot rate | increase `snapshot_every_ticks`, check the client's receive loop |
| rooms stuck in `Waiting` with Ready `1/2` | a human never sent `ReadyReq` and `ready_timeout_sec` is large | lower it, or `0` to skip ready-up; the client's `--auto-ready` must be on |
| `Kick(DuplicateLogin)` on a healthy client | same account used twice | expected: newest connection wins |
| `ReconnectRes(TokenExpired)` | offline longer than `reconnect_grace_sec`, or logged out | client falls back to `LoginReq` |
| `LoginRes(InvalidState)` | a login is already in flight on that connection, or it is already logged in | wait for the first reply |
| Tick time max grows, one worker's `queued` > 0 | too many rooms for `battle_workers`, or a saturated core | add workers / cores, raise `tick_ms` |
| Pool queue > 0 for long | login storm (hashing) or lobby strand overloaded | raise `worker_threads` |
| Client RTT tile shows `-` | clients do not fill `Ping.lastRttMs` | update the client; legacy 4-byte pings still work |
| dashboard unreachable | `dashboard_port=0`, firewall, `bind_address` | check them |
| `battle role needs mesh_listen_port` | battle node started with `mesh_listen_port=0` | set a port and `mesh_advertise` |
| `mesh: cannot reach host:port (...), retrying` every 2 s | lobby not started, wrong `lobby_mesh_addr`, firewall | start the lobby first or fix the address; the dialer keeps retrying |
| gateway log `lobby ... is up` then `asked N clients to resume their sessions` | the lobby restarted | expected: clients answer the `SessionReset` with `ReconnectReq` on the same socket; with MySQL and a fixed lobby `node_id` they resume without a password and keep their battles |
| gateway clients kicked with "lobby unavailable" | lobby down longer than `gateway_lobby_grace_sec` | restart the lobby; clients reconnect |
| clients get `BattleEnd(ServerStop)` right after a lobby restart | the lobby was down longer than `battle_lobby_grace_sec` (battle node log `terminating N rooms`), or the node reported its rooms without theirs (lobby log `restored players referenced rooms that no longer exist`) | make the restart faster (MySQL reachable, same `node_id`); the players are back in `Lobby` and can match again |
| lobby log `restored room X of Y was never reported by battle-N` | a restored seat's battle node never reconnected (or never listed the room) within `battle_lobby_grace_sec` + 20 s | expected after a battle node loss during the restart; the player is released to `Lobby` |
| players stay `Matching` forever on a `lobby` node | no battle node connected (`canAllocate` false) | start a battle node; check `/api/nodes` and `mesh_advertise` |
| `droppedNoRoute` growing on a gateway | inputs for rooms whose battle node is down or not yet set | expected briefly after a battle node crash; otherwise check `RouteSet` delivery (`routesSet`) |
| battle node `result queue full, result lost` warnings | more than 4096 rooms finished while no lobby was connected | statistics for the dropped battles are not recorded; results below the cap wait in `resultsPending` and are delivered when a lobby connects |
| registry not restored after lobby restart (`restored 0 sessions`, clients re-login, seats not re-linked) | different `node_id`, file backend, or rows older than `reconnect_grace_sec` | fix the id, use MySQL |
| high CPU at idle on Windows | `WSAPoll` with many idle sockets | development only; see build.md for IOCP/wepoll |

## Graceful shutdown

Send `SIGINT`/`SIGTERM` (Linux) or press Ctrl-C (Windows). Sequence: listeners close, every room
sends `BattleEnd(ServerStop)`, every client gets `Kick(ServerShutdown)`, sockets close, battle
workers and the pool drain, storage writes the queued results, threads join. Total time is about
one second plus whatever the database needs. Clients that receive `Kick` do not auto-reconnect.
A `kill -9` loses queued battle results and, with the file backend, up to
`account_save_interval_sec` of statistics.

On a `lobby` node the sequence differs on purpose: rooms on battle nodes are **not** terminated and
gateway clients are **not** kicked (log `lobby shutdown: keeping N rooms on battle nodes and M gateway
sessions for the next incarnation`); only the lobby's direct clients get `Kick(ServerShutdown)`. The
registry rows, the battle nodes' `RoomAdopt` and the gateways' `SessionReset` let the next lobby
process take over within the grace periods (see "Running as a service" above). Gateway and battle
nodes shut down as before: a gateway closes its sockets, a battle node's rooms are lost
(`BattleEnd(ServerStop)` from the lobby).
