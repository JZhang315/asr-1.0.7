# Architecture

## The four layers (one process, `node_role = all`)

```
                       1. CLIENT / NETWORK LAYER
 C# client ---TLS/TCP--> acceptor thread -> io-0 .. io-(N-1)   (net/, app/GameSession)
                         accept, round-robin   epoll/WSAPoll, TLS, frame parsing, Ping/Pong
                                 |  Strand::post (login, match, ready, leave)        ^ send()
                                 v                                                   |
                       2. GAME MANAGEMENT LAYER  (game/Lobby and its managers)
         lobby strand on ThreadPool "worker" (worker_threads = 4)
           LoginManager        accounts, sessions, tokens, Player state, grace sweep
           Matchmaker          queues per size, team = slot % 2, bot fill
           BattleCoordinator   room registry, picks the least-loaded battle worker
                                 |  createRoom / attach / detach / leave / ready     ^ onRoomRunning
                                 v                                                   | onRoomFinished
                       3. BATTLE PROCESSING LAYER  (game/BattleWorker, Room, Battle)
         battle-0 .. battle-(M-1) pinned threads (battle_workers = 8), each hosting many rooms
           Room strand created on its worker  ->  ready-up, countdown, tick(), broadcast
           Battle                              ->  deterministic simulation
                                 |  findByName / create / touchLogin /                ^ callbacks posted
                                 |  applyBattleResult / recordBattle                 | to the lobby strand
                                 v                                                   |
                       4. DATA STORAGE LAYER  (db/)
           AccountRepository  <-  FileAccountRepository (TSV, inline)
                              <-  MySqlAccountRepository (db-0 .. db-(K-1), mysql_pool_size = 4)

         scheduler thread: posts room ticks (tick_ms), matchmaking (500 ms), grace sweep (5 s), dashboard refresh (1 s)
```

Threads with the default configuration: 1 main (waits for the stop signal), 1 acceptor, 4 I/O
loops, 4 general workers, 8 battle workers, 1 scheduler, plus 4 DB threads when `db_type=mysql`,
plus 1 mesh dialer thread when the process dials other nodes. The count does not grow with the
number of clients or rooms. The same layers can be split over several processes; see
"Cluster roles" below and [cluster.md](cluster.md).

### Layer 1: client / network

* **Acceptor** owns the listening sockets (game port, dashboard port), polls them with a 500 ms
  timeout, accepts in a loop until `EAGAIN`, enforces `max_connections`, creates the protocol handler
  from the listener's factory and hands the socket to `loops[next++ % n]->adopt(...)`.
* **IoLoop** is one thread with one level-triggered `Poller` (`epoll` on Linux, `WSAPoll` on Windows)
  and a `Wakeup` fd (`eventfd` or a loopback UDP socket). Loop body: wait (512 events, 500 ms) ->
  `Connection::handleEvents` per event -> posted tasks -> once a second timeout sweep -> free
  connections closed in this batch. `post()` coalesces wake-ups.
* **Connection** does the OpenSSL handshake, non-blocking reads and writes, buffering and timeouts.
  Outbound bytes from other threads land in `pending_` under a small mutex and are moved to the
  loop-owned `outBuf_` by the loop thread.
* **GameSession** (app/) parses frames on the I/O thread and routes them (see "Message routing").
  It records the client-reported RTT from `Ping.lastRttMs`.

### Layer 2: game management

Everything runs on **one strand** (`Lobby::strand_`) over the general `ThreadPool`, so the three
managers share state without locks:

| Manager | Owns | Talks to |
|---|---|---|
| `LoginManager` | `players_` (account id -> `Player`), `inFlight_` login set, tokens, `PlayerState` counters | storage layer (async), `Lobby` hooks `onPlayerBound/Disconnected/Logout` |
| `Matchmaker` | queues per room size (pure logic, no sessions) | driven by `Lobby::doMatch/runMatchmaking` |
| `BattleCoordinator` | `rooms_`, `roomPlayers_`, `roomWorker_`, bot id counter | `BattleWorkerPool::leastLoaded()`, room strands, storage (`applyBattleResult`, `recordBattle`) |

The `Lobby` facade exposes the posting shims the I/O threads call (`handleLogin`, `handleMatch`,
`handleReady`, ...), the hooks rooms call (`onRoomRunning`, `onRoomFinished`) and the cached
dashboard JSON. Blocking work never runs on this strand: password hashing goes to the pool,
storage round trips go to the DB threads, and both post their results back.

### Layer 3: battle processing ("worker thread mode")

`BattleWorkerPool` starts `battle_workers` threads named `battle-N`. Each `BattleWorker` is an
`Executor` with its own queue and condition variable. `BattleCoordinator::createRoom` picks
`leastLoaded()` (fewest rooms, lowest index on ties), increments its room count, and constructs the
`Room` with that worker as executor. `Room` creates its `Strand` on it, so every task of that room
(members, ticks, inputs, reconnects) runs on that one thread for the room's whole life. A worker
hosts many rooms; rooms never migrate. When the room finishes, `onRoomFinished` decrements the count.

Why pin: a room's working set stays hot in one core's cache, tick jitter does not depend on other
rooms' scheduling, and `Battle` needs no synchronisation at all. The cost is that one long tick
delays the other rooms on the same worker; the tick is sub-millisecond, so with 8 workers the budget
is thousands of rooms (see Scaling).

### Layer 4: data storage

`db::AccountRepository` is an asynchronous interface: `findByName` and `create` take an `Executor&`
to reply on (always the lobby strand) and a callback; `touchLogin`, `applyBattleResult` and
`recordBattle` are fire-and-forget. `FileAccountRepository` wraps the TSV `AccountStore` and runs
inline, posting the callback back so the contract is identical. `MySqlAccountRepository` keeps
`mysql_pool_size` threads (`db-N`) each with one connection and a shared job queue; it validates
the connection and schema synchronously in `start()` so a bad configuration fails at startup.
`RepositoryFactory` chooses by `db_type`. Details: [modules/db-storage.md](modules/db-storage.md).

## Cluster roles (several processes)

For 10k+ clients the layers run as separate processes connected by the **mesh** (`mesh/MeshNode`,
plain TCP, `u32 len | u16 type` frames). `node_role` selects what a process does:

```
 clients --TLS--> [gateway x N] --mesh--> [lobby x 1] --mesh--> [battle x M]      lobby --async--> storage
                  TLS termination,        LoginManager,         BattleWorkerPool
                  frame routing,          Matchmaker,           hosts rooms;
                  no game state           BattleCoordinator,    members are
                                          SessionRegistry        RemoteSessions
                                          (RemoteSession per
                                           gateway client)
```

| Role | Process contents | Notes |
|---|---|---|
| `all` | everything (the diagram above) | also listens on `mesh_listen_port` for gateways and battle nodes; `BattleCoordinator` prefers a connected battle node and uses local workers otherwise |
| `gateway` | `net/` + `cluster/GatewayService` | answers `Ping` itself, forwards `BattleInput` to the battle node named by `RouteSet`, everything else to the lobby inside `ClientFrame`; N gateways scale linearly because they hold no game state |
| `lobby` | `game/Lobby` + `cluster/LobbyClusterService` + storage | never hosts rooms (`canAllocate()` is false without a battle node, so players stay queued); keeps the `SessionRegistry`; can be restarted in place without losing sessions or battles (see [cluster.md](cluster.md#failure-matrix)) |
| `battle` | `game/BattleWorkerPool` + `cluster/BattleNodeService` | hosts rooms from `RoomCreate` on the least-loaded worker; reports `RoomRunning`, `RoomFinished`, `NodeStats` |

What makes this work without touching the game code:

* **`Session` abstraction** (`app/Session.h`). `Room`, `LoginManager` and `BattleCoordinator` hold
  `std::shared_ptr<Session>`. `GameSession` is a session whose socket is in this process;
  `cluster::RemoteSession` is one whose socket is on another node: `send()` wraps the frame in a
  mesh `ClientFrame` to the owner, `close()` asks the owner to close the client. A client is
  identified cluster-wide by `SessionKey = (ownerNode, connId)`.
* **`ClientDispatcher`** (`app/ClientDispatcher.cpp`) is the one routing function for decoded client
  frames, used by `GameSession` for direct sockets and by the lobby's gateway hub for relayed ones.
  `BattleInput` goes to the local room strand when the room is in this process, or over the mesh to
  the battle node recorded by `Session::setRemoteRoute`; gateways route inputs to the battle node
  directly without passing the lobby.
* **`RoomHost`** (`game/Room.h`) is who owns a room's lifecycle: the `Lobby` in-process, or the
  `BattleNodeService`, which relays `onRoomRunning`/`onRoomFinished` to the lobby over the mesh.
* **`RemoteBattleHost`** (`game/BattleCoordinator.h`) is how the coordinator drives rooms it does not
  host: `pickBattleNode`, `roomCreate`, `roomMemberSession`, `roomMemberLeft`, `roomReady`,
  `roomTerminate`, `routeSet`. The coordinator keeps a `RoomRef` per room (local `Room` or remote
  node id) and `Player::battleNode`.
* **`SessionRegistry`** (`game/SessionRegistry`) records where every account is (gateway, connection,
  state, room, battle node, token). It is authoritative in lobby memory and written behind to the
  storage layer (`sessions` table). After a lobby restart with the same `node_id`, rows younger than
  `reconnect_grace_sec` are reloaded, seats included; battle nodes report the rooms they still host
  (`RoomAdopt`) and gateways tell their clients to resume on their open sockets (`SessionReset` ->
  `ReconnectReq`), so a lobby restart that completes within the grace periods loses neither sessions
  nor battles.

Deployment, ports, scaling and the failure matrix are in [cluster.md](cluster.md); message tables
and service internals in [modules/mesh-cluster.md](modules/mesh-cluster.md).

## The three concurrency models

**Event-driven I/O** (layer 1): one thread per `IoLoop` multiplexes thousands of sockets; all
socket work is non-blocking; handlers must be short. Level-triggered polling plus an explicit
`SSL_pending()` re-read keeps the OpenSSL integration simple.

**Thread pool management** (`core/ThreadPool`): fixed size (`worker_threads`), one queue, condition
variable, `submit` from any thread, `stop(drain)` finishes queued work, exceptions isolated per task,
counters for the dashboard. It hosts the lobby strand and CPU work such as password hashing.

**Worker thread mode** (`game/BattleWorker` and `ThreadPool::workerLoop`): a thread that loops
"wait for task, pop, run". Battle workers are the dedicated form (one queue per thread, rooms pinned);
pool workers are the shared form (one queue for all threads).

**Strands** (`core/Strand`) tie them together. `Strand::create(Executor&)` works on a `ThreadPool`
(lobby) or a `BattleWorker` (rooms). `post` enqueues and, if no drain is scheduled, submits `drain()`
to the executor; `drain` runs up to 32 tasks then yields. If the executor refuses the submit because
it is stopping, `drainInline()` runs the queue to completion on the calling thread (serialisation
still holds because `scheduled_` is set), so shutdown work such as the last stat updates is not lost.

**Scheduler** (`core/Scheduler`): one timer thread; callbacks only `post` to strands. Repeating
timers re-arm from the planned deadline and skip missed slots instead of bursting.

## Threading contract

| Object | Owner / mutating thread | Access from other threads | Mechanism |
|---|---|---|---|
| `Connection` state, buffers, `SSL*` | its IoLoop thread | `send`, `close`, `abort`, `isClosed`, `peer`, `pendingOutBytes` | `pending_` mutex, `IoLoop::post`, atomics |
| `GameSession` parsing, `rttMs_` | IoLoop thread | `send`, `kick`, `close`, `rttMs` (any); `bind`, `unbind`, `setRoom` (lobby strand) | atomics + `mu_` |
| `Player`, `LoginManager`, `Matchmaker`, `BattleCoordinator` maps | lobby strand | none | everything posted to the strand |
| `Room` members, `Battle` | the room's battle worker (via its strand) | `summary()`, `phase()`, `workerIndex()` | `summaryMu_` copy, atomic phase |
| `BattleWorker::rooms_` | lobby strand (`addRoom/removeRoom`) | dashboard reads | atomic |
| `AccountStore` (file backend) | lobby strand | none | inline calls only from the strand |
| MySQL connections | each `db-N` thread owns one | jobs posted from the lobby strand | job queue mutex; replies via `Executor::submit` |
| `Stats` | any | dashboard | `std::atomic<int64_t>` |
| dashboard JSON cache | lobby strand writes every second | HTTP handler on an IoLoop thread | `jsonMu_` |
| `MeshNode` peer table | mutex; dialer thread connects; `MeshLink` parses on its I/O thread | `send(nodeId)` from any thread; `MeshHandler` callbacks on I/O threads | mutex + posting by the handler |
| `GatewayService` client table | I/O threads + grace timer | `statsJson` | one mutex (no game state) |
| `LobbyClusterService` (gateway hub, battle table, `direct_`) | lobby strand (mesh callbacks posted) | `nodesJson` | `jsonMu_` |
| `BattleNodeService` (rooms, members) | its own strand; rooms on their workers | `statsJson`, `roomsJson` | `jsonMu_` |
| `RemoteSession` | lobby strand / battle node strand write bindings | `send`, `close`, `rttMs` from any thread | atomics, `MeshNode::send` |
| `SessionRegistry` | lobby strand | dashboard via cached JSON | write-behind to the repository |

Details that came out of review and are worth knowing when touching the code:

* `Connection::pendingOutBytes_` is adjusted with `fetch_add`/`fetch_sub` on both sides: `send()` adds
  under `outMu_`, `doWrite()` subtracts on the loop thread without the mutex. A load/store pair in
  `send()` would race; the overflow check uses the value returned by `fetch_add` and undoes it when
  the limit is exceeded.
* TLS can stall in the "wrong" direction. Three flags record it: `hsWantWrite_` (handshake needs the
  socket writable), `readWantsWrite_` (`SSL_read` returned `WANT_WRITE`), `writeWantsRead_`
  (`SSL_write` returned `WANT_READ`). `updateInterest()` adds `PollOut` when any write-wanting flag is
  set, and `handleEvents` retries the stalled operation: after a readable event it calls `doWrite()`
  if `writeWantsRead_`, after a writable event it calls `doRead()` if `readWantsWrite_`.
* `Strand::drainInline()` covers the executor-stopping case described above; without it a task
  posted during shutdown (for example the room's final `onRoomFinished`) would be dropped.
* `GameServer::teardown()` is shared by `stop()` and a failed `start()`, and acts on whatever was
  started, so no thread outlives the objects it references after a partial start.
* `LoginManager::finishLogin` and `reconnect` re-check `GameSession::isClosed()` after `bind()`.
  `onClosed` only notifies the lobby when the session is bound, so a socket that died between the
  initial `isClosed()` check and `bind()` would otherwise leave a `Player` marked connected forever.
* `Player::countedDcInBattle` makes the `playersDisconnectedInBattle` counter idempotent across
  disconnect, reconnect, leave and battle end.

## Message routing

```
I/O thread (GameSession::handleFrame)
  C2S_Ping ---------------------------> store lastRttMs; Pong sent on the I/O thread
  LoginReq, ReconnectReq -------------> lobby strand -> LoginManager
  LogoutReq, MatchReq, MatchCancel,
  LeaveRoom, ReadyReq (need login) ---> lobby strand -> LoginManager / Lobby::doMatch / BattleCoordinator
  BattleInput ------------------------> room strand directly (weak_ptr<Room> cached in the session)
  anything else ----------------------> Error(InvalidParameter); 11th protocol error -> Kick(ProtocolError)
```

The same table applies to frames relayed by a gateway: the lobby's gateway hub feeds them through
`dispatchClientFrame` on a `RemoteSession` (gateways answer `Ping` themselves). `LeaveRoom` is
answered with `RoomLeft(roomId, result)`.

Battle inputs bypass the lobby: the coordinator stores the room (or the remote route) in the session
when the player enters a room and clears it when the room ends or the player leaves. On a gateway the
route arrives as `RouteSet`, so inputs travel gateway -> battle node directly; snapshots travel battle
node -> gateway -> client.

## Backpressure and protection

| Limit | Where | Default | Action |
|---|---|---|---|
| outbound buffer per connection | `Connection::send` | `max_send_buffer_bytes` = 1 MiB | `abort("send buffer overflow")`; the client reconnects and gets a fresh snapshot |
| inbound buffer per connection | `Connection::doRead` | 256 KiB | close |
| frame body | `FrameParser` | 65535 | u16 length |
| battle inputs | `Room::handleInput` | 20 per rolling second per member | excess dropped |
| protocol errors | `GameSession::protocolError` | 10 | `Kick(ProtocolError)` + close |
| idle (no inbound frame) | `Connection::checkTimeouts` | `heartbeat_timeout_sec` = 30 s | close |
| TLS handshake | `Connection::checkTimeouts` | `handshake_timeout_sec` = 10 s | close |
| graceful close flush | `Connection::close` | 2 s | forced close |
| total connections | `Acceptor` | `max_connections` = 12000 | accept then close |
| concurrent logins per connection | `LoginManager::inFlight_` | 1 | second request -> `InvalidState` |
| sim steps per tick task | `Room::tick` | 5 | drops accumulated time instead of spiralling |
| ready-up wait | `Room` | `ready_timeout_sec` = 15 s | countdown starts anyway |
| DB job queue | `MySqlAccountRepository` | unbounded, visible as `dbPending` | logins fail with `InternalError` only when a query errors |
| mesh link buffers | `MeshNode::linkLimits` | 64 MiB out, 8 MiB in, 20 s idle (5 s pings) | link closed, peer down, dialer reconnects every 2 s |
| gateway without lobby | `GatewayService` | `gateway_lobby_grace_sec` = 5 s | requests answered `InternalError` meanwhile, then all clients kicked |
| battle node without lobby | `BattleNodeService` | `battle_lobby_grace_sec` = 10 s | rooms end with `ServerStop` |

## Latency

Clients report their measured RTT in `Ping.lastRttMs`; the dashboard shows the average and
maximum. With 10 Hz simulation and 5 Hz snapshots a command is applied within one tick and its
effect appears in the next snapshot, so command-to-screen is roughly RTT + 0 to 300 ms server side
+ the client's interpolation buffer. Skills on a target that drifted out of range queue instead of
failing (`Unit::pendingSkill`). The full budget, tuning and test procedure are in
[latency.md](latency.md).

## Lifetime and shutdown

Start (`GameServer::start`), by role: parse `node_role`, derive `node_id` (`<role>-<pid>` unless set);
TLS context when the node serves clients; **storage** only on lobby roles (`createAccountRepository`
+ `start`, fails fast on a bad DB); `ThreadPool::start`, `BattleWorkerPool::start` (battle roles),
`Scheduler::start`; IoLoops and the `Acceptor`; a `MeshNode` when the role is not `all` or
`mesh_listen_port != 0`; then the role services: lobby roles create `Lobby`, `Dashboard`,
`LobbyClusterService` (mesh handler, `RemoteBattleHost`, cluster hooks), the mesh listener, the client
listener (if serving clients) and the dashboard listener; a battle node creates `BattleNodeService`,
the mesh listener (required), dials `lobby_mesh_addr`, node dashboard; a gateway creates
`GatewayService`, dials the lobby and `battle_mesh_addrs`, client listener, node dashboard. Finally
`mesh->start()`, the services' `start()`, `acceptor->start()`.

Stop (`GameServer::stop` -> `teardown`, also used after a failed start; every step checks that the
member exists):

1. `Acceptor::stop()`: listeners closed.
2. `GatewayService::stop()`, `BattleNodeService::stop()`, `LobbyClusterService::stop()`: their timers
   are cancelled.
3. `Lobby::shutdownAll(preserveRemote = role == lobby)` on the lobby strand:
   `BattleCoordinator::terminateAll(ServerStop, localOnly = preserveRemote)` (local rooms send
   `BattleEnd`; remote rooms get `RoomTerminate` only on an `all` node), `LoginManager::kickAll(ServerShutdown,
   directOnly = preserveRemote)` (a lobby node leaves gateway sessions open), file backend saved. Waits
   up to 5 s. Then a 300 ms pause so the kick frames leave the socket buffers.
   The portal's acceptor stops together with the first one; its loop is joined after the game loops, and its
   thread pool is drained before the worker pool (its jobs wait for the lobby strand). See
   [modules/portal.md](modules/portal.md).
4. `MeshNode::stop()`: internal links closed (peers see `onPeerDown` and apply their grace rules).
5. `IoLoop::closeAll`, 100 ms pause, `stop()` + `join()` for every loop.
6. `Scheduler::stop()` (no new ticks), `BattleWorkerPool::stop()` (drains queues), `ThreadPool::stop(drain)`,
   `Lobby::stop()` (cancels timers).
7. `AccountRepository::stop()` last: the drained strands have already queued their final
   `applyBattleResult`/`recordBattle`/`upsertSession` jobs; MySQL threads finish the queue, the file
   backend saves.
8. Objects destroyed in reverse order (`acceptor`, services, dashboard, lobby, mesh, loops, repository).

## Scaling guidance

* **io_threads**: about one loop per 2500 TLS clients; 4 for 10000 is adequate, 8 leaves headroom for
  reconnect storms.
* **battle_workers**: number of physical cores minus what I/O needs. A 4v4 tick with 30 units takes
  well under a millisecond; one worker sustains hundreds of rooms at 10 Hz, 8 workers thousands.
  Watch "Tick time max" and the per-worker queue on the dashboard.
* **worker_threads**: 4 is enough; the pool only runs the lobby strand and password hashing
  (about 2000 SHA-256 rounds per login, a few hundred microseconds).
* **mysql_pool_size**: 4 connections handle thousands of logins per minute; raise it if `dbPending`
  grows while the DB server is idle.
* **Memory**: a TLS connection is about 50 KB (`SSL_MODE_RELEASE_BUFFERS`), lobby and room records a
  few hundred bytes; 10000 clients fit in well under 1 GB.
* **Bandwidth**: snapshot body = `11 + 23 x units` bytes; a 4v4 room with 30 units at 5 Hz is about
  3.5 KB/s per client (28 kbit/s). Through a gateway every snapshot crosses one mesh link as well.
* **Beyond one process**: add gateways for connections and battle nodes for rooms; see
  [cluster.md](cluster.md#scaling). The lobby stays a single process.

## Measured load test

Measured on the development machine (32 cores, Ubuntu 24.04, OpenSSL 3.0.13) **before the battle
worker pinning and the storage layer were introduced** (the earlier build ran rooms as strands on a
shared 8-thread pool). Server `io_threads=4 worker_threads=8 tick_ms=100 snapshot_every_ticks=2`,
TLS on, C# bots on the same machine (`bots --count 5000 --room 4 --ramp-per-sec 500 --chaos 0.01 --input-hz 2`):

| Metric | Value |
|---|---|
| connected TLS clients | 5000 (4955 at the sampled instant, 45 mid-reconnect) |
| active rooms | 1250 rooms of 4 (2v2), all `Running` |
| server CPU | about 86 % of one core in total |
| server RSS | about 106 MB |
| max room tick | 1.2 ms |
| chaos reconnects accepted | 2641, 0 rejected |
| TLS handshakes | 7642 ok, 0 failed |
| protocol errors / timeouts / send-buffer overflows | 0 / 0 / 0 |

The pinned-worker build is expected to perform at least as well (same per-tick work, fewer queue
hand-offs); re-measurement of the single-process build is pending and the numbers above should not be
quoted for it. The cluster build was measured at 10000 TLS clients over two gateways and two battle
nodes; see [cluster.md](cluster.md#measured-capacity) and [testing.md](testing.md) for the procedure.
