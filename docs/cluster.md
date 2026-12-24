# Cluster Deployment Guide

One binary, four roles. Below `node_role = all` is the single-process deployment documented
everywhere else; this page covers running gateways, a lobby and battle nodes as separate processes
for 10k+ concurrent clients.

```
                clients (TLS)                      clients (TLS)
                     |                                  |
            +--------v--------+                +--------v--------+
            |   gateway-1     |                |   gateway-2     |    node_role=gateway
            |  :7777 clients  |                |  :7778 clients  |    TLS termination, frame routing,
            |  dash :8084     |                |  dash :8085     |    no game state
            +---+---------+---+                +---+---------+---+
                |         | mesh (plain TCP)       |         |
   non-input    |         +------------------------+---------+-------- BattleInput -> battle node
   frames       |                                  |
            +---v----------------------------------v---+
            |              lobby  (node_role=lobby)     |   mesh :7800, dash :8080, clients :7779 (dev)
            |  LoginManager  Matchmaker  BattleCoordinator  SessionRegistry  |
            +---------+------------------------+---------+
                      | RoomCreate ...         | RoomCreate ...
            +---------v---------+    +---------v---------+
            |     battle-1      |    |     battle-2      |   node_role=battle
            |  mesh :7801       |    |  mesh :7802       |   BattleWorkerPool hosts rooms,
            |  dash :8082       |    |  dash :8083       |   members are RemoteSessions
            +-------------------+    +-------------------+
                      |  (lobby only) async repository calls
                 MySQL: accounts, battles, battle_players, sessions
```

## Roles

| `node_role` | Runs | Listens | Dials | Needs storage | Dashboard |
|---|---|---|---|---|---|
| `all` (default) | everything in one process | clients on `listen_port`, mesh on `mesh_listen_port` (0 = off) | nothing | yes | full lobby dashboard |
| `gateway` | `cluster/GatewayService`: TLS termination and frame routing | clients on `listen_port`; `mesh_listen_port` is normally 0 | `lobby_mesh_addr`, `battle_mesh_addrs` (static list) and every battle node announced by the lobby | no | node dashboard (counters, peers) |
| `lobby` | `game/Lobby` with `LoginManager`, `Matchmaker`, `BattleCoordinator`, `SessionRegistry`, `cluster/LobbyClusterService` | mesh on `mesh_listen_port`; clients on `listen_port` when `lobby_accepts_clients` (default true, for development) | nothing | yes | full lobby dashboard + gateway/battle tables + `/api/nodes`, `/api/registry` |
| `battle` | `cluster/BattleNodeService` over a `BattleWorkerPool` | mesh on `mesh_listen_port` (required) | `lobby_mesh_addr` | no | node dashboard (counters, peers, rooms) |

Placement policy (`BattleCoordinator`): a `lobby` node never hosts rooms itself; with no battle node
connected, matchmaking pauses and players stay `Matching`. An `all` node prefers a connected battle
node (the one with the fewest rooms) and falls back to its own workers when none is connected.

Node identity: `node_id` defaults to `<role>-<pid>`. Give the lobby a **fixed** `node_id` (the
script uses `lobby`): the session registry reloads only rows written under the same id, so a lobby
that restarts with a new pid would not recover its sessions or the seats in rooms the battle nodes
kept running.

## Configuration keys

| Key | Default | Meaning |
|---|---|---|
| `node_role` | `all` | `all`, `gateway`, `lobby`, `battle` |
| `node_id` | `<role>-<pid>` | name used in logs, mesh handshakes, the registry and dashboards |
| `mesh_bind_address` | `0.0.0.0` | interface for the mesh listener; bind to the internal interface in production |
| `mesh_listen_port` | `7800` | where lobby, battle and `all` nodes accept links; `0` = no listener |
| `mesh_advertise` | empty = `127.0.0.1:<mesh_listen_port>` | `host:port` other nodes should dial to reach this node (battle nodes publish it to gateways) |
| `lobby_mesh_addr` | `127.0.0.1:7800` | gateways and battle nodes dial the lobby here |
| `battle_mesh_addrs` | empty | optional static `host:port,host:port` list for gateways; otherwise learned from the lobby (`NodeList`) |
| `gateway_lobby_grace_sec` | `5` | gateway closes its clients (`Kick(ServerShutdown, "lobby unavailable")`) when the lobby link stays down this long; a lobby that is back sooner only costs the clients a `SessionReset` (they re-authenticate on their open sockets) |
| `battle_lobby_grace_sec` | `10` | battle node ends its rooms (`BattleEnd(ServerStop)`) when the lobby link stays down this long; a lobby restart that completes within it keeps every battle (the node hands its rooms to the new lobby with `RoomAdopt`) |
| `lobby_accepts_clients` | `true` | lobby role also serves direct clients on `listen_port` (useful for development; set `false` so every client goes through a gateway) |

All other keys keep their meaning per role: `io_threads`, `max_connections`, TLS and heartbeat keys
matter on gateways; `battle_workers` on battle nodes; `worker_threads`, `db_*`, matchmaking and
grace keys on the lobby. Per-node overrides go on the command line (`--node_role=gateway --listen_port=7777 ...`).

## Local test cluster

```bash
tools/run_cluster.sh start                     # five processes, logs in build/cluster/logs/<node>.log
tools/run_cluster.sh status                    # pids and the lobby's /api/nodes
tools/run_cluster.sh stop                      # SIGINT to every node, waits for clean exit
tools/run_cluster.sh start --db_type=mysql --mysql_password=arena   # extra args apply to every node
tools/run_cluster.sh restart lobby             # one node: SIGINT, wait for exit, relaunch with the same role args
```

`restart <node> [extra args]` reuses the extra arguments given at `start` (saved in
`build/cluster/extra.args`) unless new ones are passed. Pids are looked up by pid file, falling back
to the process whose command line starts with the binary and carries `--node_id=<node>`, so a stale
pid file does not break `status`, `stop` or `restart`.

| Node | Role | Client port | Dashboard | Mesh |
|---|---|---|---|---|
| `lobby` | lobby | 7779 (direct, dev) | 8080 | listens 7800 |
| `battle-1` | battle | | 8082 | listens 7801, advertises 127.0.0.1:7801, dials 7800 |
| `battle-2` | battle | | 8083 | listens 7802, advertises 127.0.0.1:7802, dials 7800 |
| `gateway-1` | gateway | 7777 | 8084 | dials 7800, then the battle nodes it learns |
| `gateway-2` | gateway | 7778 | 8085 | same |

Clients connect to 7777 or 7778 exactly as they would to a single node. Point them at the lobby's
7779 to bypass the gateways (the lobby then owns those sockets; `lobby_accepts_clients=false` turns
this off).

## Scaling

* **More clients**: add gateways. A gateway needs only `--node_role=gateway --listen_port=<p>
  --lobby_mesh_addr=<lobby>`; it learns the battle nodes from the lobby's `NodeList`. Gateways hold
  no game state, so capacity grows linearly: put them behind a TCP load balancer or DNS round-robin
  with the same certificate. Clients reconnecting to a *different* gateway keep their session
  (tokens are validated by the lobby).
* **More battles**: add battle nodes with `--node_role=battle --mesh_listen_port=<p>
  --mesh_advertise=<host:p> --lobby_mesh_addr=<lobby>`. The lobby announces them to every gateway
  and starts placing new rooms on the least-loaded node immediately; running rooms never move.
* **The lobby** is one process per cluster. It handles logins, matchmaking and room bookkeeping,
  not game ticks or client I/O, so a single lobby covers tens of thousands of players; `io_threads`
  there only serve mesh links and optional direct clients. It can be restarted in place (deploy):
  within the grace periods clients and battles survive (see the failure matrix).
* **Storage** is used by the lobby only; size `mysql_pool_size` for login rate plus one registry
  upsert per login, reconnect, disconnect, match and room change.

Production layout suggestion: 2+ gateways (public interface, TLS), 1 lobby and 2+ battle nodes on
the internal network, MySQL reachable from the lobby, mesh ports firewalled from the internet.

## Failure matrix

| Failure | Immediate effect | Recovery |
|---|---|---|
| **Gateway crash** | Its clients lose their sockets. The lobby sees the gateway link drop and treats every session it hosted as disconnected (seats in rooms are kept, grace timers start). Battle nodes drop those members (`owner down`). | Clients reconnect to another gateway with `ReconnectReq`; the lobby binds the new `(gateway, connId)`, tells the battle node (`RoomMemberSession`) and the new gateway (`RouteSet`). No battle is lost. |
| **Battle node crash** | The lobby's `BattleCoordinator::onBattleNodeDown` sends `BattleEnd(ServerStop, winner = draw)` to the connected members of every room on that node, returns them to `Lobby`, frees the rooms, records no statistics. Gateways clear routes to the node (`droppedNoRoute` counts stray inputs). | Players queue again; new rooms go to the remaining battle nodes. When the node comes back it dials the lobby and is announced to gateways. |
| **Lobby restart** (planned `SIGINT`, new process up within `gateway_lobby_grace_sec` = 5 s) | The old lobby kicks only its direct clients and leaves rooms on battle nodes and gateway sessions alone (log `lobby shutdown: keeping N rooms on battle nodes and M gateway sessions for the next incarnation`); its registry rows are not rewritten while the links close. Gateways keep every client socket; login/match requests get `InternalError` meanwhile (`droppedNoLobby`). Battles continue: inputs go gateway -> battle node and snapshots battle node -> gateway. Battle nodes keep ticking and queue the `RoomFinished` of rooms that end meanwhile (`resultsPending`). | The new lobby (same `node_id`, MySQL storage) reloads the `sessions` rows younger than `reconnect_grace_sec`, seats included (`state`, `room_id`, `battle_node`). Each battle node redials it and reports its rooms (`RoomAdopt` per room, then `RoomAdoptDone`) and flushes the queued results; the coordinator adopts the rooms and links the restored seats. Gateways send `SessionReset` to every client; clients answer `ReconnectReq` on the same socket and get `Ok` with their room (no `RoomEnter` replay on the same connection). Seats whose room the node did not list are released with `BattleEnd(ServerStop)`. Measured (200 clients in 50 rooms over two battle nodes, lobby down 2.4 s): 200 resumes ok, 0 kicks, 0 client disconnects, 0 rooms terminated, the 50 battles ended normally and were recorded. With the file backend the registry is memory-only and clients fall back to `LoginReq`; the rooms are still adopted but their seats are not re-linked. |
| **Lobby down longer than the graces** (crash, slow restart) | After `gateway_lobby_grace_sec` (5 s) gateways kick everyone (`ServerShutdown`, "lobby unavailable"); `droppedNoLobby` counts the requests made meanwhile. After `battle_lobby_grace_sec` (10 s) battle nodes end their rooms with `ServerStop`. Results of rooms that finish while no lobby is connected are queued on the node (up to 4096, then dropped with a "result queue full, result lost" warning), not lost. | The new lobby reloads the registry rows; clients `ReconnectReq` through any gateway (new sockets) and land in `Lobby` without a password. Queued results arrive right after `RoomAdoptDone` and are recorded even though the new lobby never knew the rooms (`room X (previous lobby incarnation) finished on its battle node`). Restored seats whose room no node reports are released when the node sends `RoomAdoptDone`, or after `battle_lobby_grace_sec` + 20 s if the node never comes back. |
| **Mesh link flap** (network blip) | `MeshNode` pings every 5 s and times links out after 20 s; the dialing side retries every 2 s. A short blip below the idle timeout is invisible; a drop triggers the rows above for the affected pair. | Automatic; "newest link wins" when both sides reconnect at once. |
| **Database down** | Lobby logins fail with `InternalError`; registry writes and battle results queue (`dbPending`) and are lost if the job fails; gameplay continues. At startup the lobby refuses to start. | Reconnect on 2006/2013; see [modules/db-storage.md](modules/db-storage.md). |
| **Client socket drop (3G)** | Unchanged from single node: seat held, hero idles, `RoomPlayerStatus(0)`. | `ReconnectReq` through any gateway. |

What is *not* covered: a lobby outage longer than `battle_lobby_grace_sec` loses the running rooms
(battle nodes end them; a restart must finish within that time for battles to survive); there is one
lobby per cluster (no lobby failover); the mesh has no authentication or encryption.

## Security

The mesh is plain TCP with a `Hello` handshake that checks only the protocol version. Run all nodes
on a trusted internal network, bind `mesh_bind_address` to the internal interface, and firewall
`mesh_listen_port` and the dashboard ports from the internet. Only gateway client ports (and the
lobby's direct client port if used) carry TLS and are meant to be public. The dashboards have no
authentication.

## Measured capacity

Development machine (32 cores, Ubuntu 24.04, OpenSSL 3.0.13), all nodes and bots on one host over
loopback, `tools/run_cluster.sh` layout, TLS on the gateways, file storage:

| Metric | Value |
|---|---|
| clients | 10000 TLS connections: 5000 on each of two gateways |
| rooms | 1244 eight-player rooms (4v4) at the sampled instant, 622 on each battle node |
| inputs dropped at battle nodes / gateways | 0 / 0 |
| mesh link drops | 0 |
| send-buffer overflows (client or mesh links) | 0 |
| gateway RSS | about 90 MB each |
| battle node RSS | about 17 MB each |

The single-process numbers in [architecture.md](architecture.md#measured-load-test) remain the
reference for `node_role = all` deployments.
