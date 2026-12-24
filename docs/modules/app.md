# Module: app - Session, GameSession, ClientDispatcher, GameServer, main

Purpose: glue. `Session` is the game layers' view of a client, `GameSession` is the local-socket
implementation, `ClientDispatcher` routes decoded frames, `GameServer` builds the process for its
`node_role`, `main.cpp` handles configuration and signals. Files: `server/src/app/Session.h/.cpp`,
`GameSession.h/.cpp`, `ClientDispatcher.h/.cpp`, `GameServer.h/.cpp`, `server/src/main.cpp`.

## Session (base class)

| Group | Members | Notes |
|---|---|---|
| transport (any thread, virtual) | `send(frame)`, `close(reason)`, `isClosed()`, `connectionId()`, `peer()`, `rttMs()`, `ownerNode()` | `ownerNode()` is empty for a socket in this process, a gateway id otherwise |
| helpers | `sendMsg(m)` (counts `messagesOut`), `kick(reason, msg)` (`Kick` then `close`) | |
| binding (lobby strand writes, I/O threads read) | `bind(accountId, name)`, `unbind()`, `accountId()`, `name()` | |
| routing | `setRoom/room()` (local `weak_ptr<Room>`), `setRemoteRoute/remoteRoute()` (battle node id + room id) | one of the two is set while the player is in a room |

Implementations: `GameSession` (here) and `cluster::RemoteSession` (see
[mesh-cluster.md](mesh-cluster.md)). `Room`, `LoginManager` and `BattleCoordinator` only ever see
`std::shared_ptr<Session>`.

## GameSession (`Session` + `ConnectionHandler`)

| Member | Thread | Behaviour |
|---|---|---|
| `onConnected(c)` | I/O | stores `weak_ptr<Connection>`, connection id, peer, `connectedAtMs_` |
| `onData(c, in)` | I/O | `FrameParser::consume`; `messagesIn++`; `C2S_Ping` answered in place (`rttMs_` from `lastRttMs`); every other frame -> `dispatchClientFrame`; `NotLoggedIn`/`ProtocolError` results -> `protocolError` (`Error` frame, eleventh error -> `Kick(ProtocolError)`); malformed stream -> `abort` |
| `onClosed(c, reason)` | I/O | `closed_ = true`; bound sessions call `Lobby::onSessionClosed(shared_from_this())` |
| `send`, `close`, `isClosed`, `connectionId`, `peer`, `rttMs` | any | forwarded to the `Connection` / atomics; `ownerNode()` returns `""` |

## ClientDispatcher

```cpp
DispatchResult dispatchClientFrame(Lobby&, const shared_ptr<Session>&, MsgId, const uint8_t* body, size_t len, std::string* err);
// Ok | Ignored | ProtocolError (err set) | NotLoggedIn
```

```
C2S_LoginReq / ReconnectReq   -> lobby.handleLogin / handleReconnect
--- accountId == 0 beyond this point: BattleInput -> Ignored, anything else -> NotLoggedIn ---
C2S_LogoutReq                 -> lobby.handleLogout
C2S_MatchReq / MatchCancel    -> lobby.handleMatch / handleMatchCancel
C2S_LeaveRoom                 -> lobby.handleLeaveRoom            (answered with RoomLeft)
C2S_ReadyReq                  -> lobby.handleReady
C2S_BattleInput               -> session->room() ? room strand handleInput
                               : remoteRoute() set ? lobby.forwardBattleFrame (mesh to the battle node)
                               : Ignored
unknown id / undecodable body -> ProtocolError
```

`Ping` is deliberately not here: whoever owns the socket (a `GameSession` or a gateway) answers it.
The lobby's gateway hub calls the same function for frames relayed in `ClientFrame`.

## GameServer

Members: `ServerSettings`, `NodeRole role_`, `nodeId_`, `TlsContext`, `ThreadPool pool_`
(`worker_threads`), `BattleWorkerPool battleWorkers_` (`battle_workers`), `Scheduler`,
`unique_ptr<AccountRepository> repo_`, IoLoops, `Acceptor`, `unique_ptr<MeshNode> mesh_`,
`unique_ptr<Lobby>`, `unique_ptr<Dashboard>`, `unique_ptr<LobbyClusterService>`,
`unique_ptr<GatewayService>`, `unique_ptr<BattleNodeService>`.

`start(err)`:

1. `platform::init()`, `Stats.startedAtMs`; parse `node_role` (`all|gateway|lobby|battle`, else error);
   `nodeId_ = node_id` or `<role>-<pid>`.
2. Derived flags: `hasLobby` (all, lobby), `hasBattles` (all, battle), `servesClients` (gateway, all,
   lobby with `lobby_accepts_clients`), `useMesh` (role != all, or `mesh_listen_port != 0`).
3. TLS context only when `servesClients && tls_enabled`.
4. **Storage** only when `hasLobby`: `createAccountRepository` + `start` (fail fast).
5. `pool_.start()`, `battleWorkers_.start()` when `hasBattles`, `sched_.start()`.
6. `io_threads` loops (TLS context only when serving TLS clients) and the `Acceptor`.
7. `MeshNode(nodeId, role, advertise = mesh_advertise or 127.0.0.1:<mesh_listen_port>, loops, sched)` when `useMesh`.
8. Role services:
   * lobby roles: `Lobby(pool, battleWorkers, sched, repo, settings, nodeId, localBattles = hasBattles)` +
     `start()`; `Dashboard`; with a mesh: `LobbyClusterService` as mesh handler, `coordinator().setRemoteHost`,
     `lobby->setClusterHooks`, dashboard cluster JSON, mesh listener on `mesh_listen_port`; client listener
     (factory `make_shared<GameSession>(lobby)`) when serving clients; dashboard listener.
   * battle: `BattleNodeService(mesh, battleWorkers, pool, sched, settings)` as mesh handler; mesh listener
     (error if `mesh_listen_port == 0`); `mesh->dial(lobby_mesh_addr)`; node dashboard with rooms.
   * gateway: `GatewayService(mesh, settings, sched)` as mesh handler; `dial(lobby_mesh_addr)` and each
     entry of `battle_mesh_addrs`; client listener (`makeClientHandler`); node dashboard.
9. `mesh->start()`, `lobbyCluster/battleNode/gateway->start()`, `acceptor->start()`.

Any failure after step 3 calls `teardown()`.

`stop()` -> `teardown()` (also from the destructor; each step is skipped when the member does not exist):

```
acceptor stop
gateway stop ; battleNode stop ; lobbyCluster stop            (timers)
lobby shutdownAll(preserveRemote = role == lobby) (<= 5 s):
    role all   : terminateAll(ServerStop) local + RoomTerminate remote, kickAll(ServerShutdown), file save
    role lobby : terminateAll(ServerStop, localOnly) -- rooms on battle nodes keep running --, kickAll(directOnly) -- gateway sessions stay --, file save
sleep 300 ms
mesh stop                                                     (links closed; peers apply their grace rules: gateways and battle
                                                               nodes wait for the next lobby incarnation, which adopts the sessions and rooms)
loops closeAll ; sleep 100 ms ; loops stop + join
scheduler stop ; battleWorkers stop (drain) ; pool stop (drain) ; lobby stop
repo stop                                                     (drains MySQL jobs incl. registry writes / saves the file)
reset: acceptor, gateway, battleNode, lobbyCluster, dashboard, lobby, mesh, loops, repo
```

## main.cpp

1. `Config::applyArgs` collects `--key=value`; `--help`/`--version`; other positionals exit 2.
2. Loads `--config` (default `config/server.conf`); command-line values win. Missing file = warning.
3. `ServerSettings::fromConfig`, logger level and optional file.
4. Signal handlers (`SIGINT`/`SIGTERM`, or `SetConsoleCtrlHandler`) set an atomic flag polled every 100 ms.
5. `GameServer::start`; on failure log and exit 1. On the flag: `stop()`, `platform::shutdown()`, exit 0.

## Threading contract

`GameServer::start/stop` and `main` run on the main thread. `GameSession` follows the
`ConnectionHandler` rules (see [net.md](net.md)); `Session` binding fields are written on the lobby
strand and read on I/O threads under `mu_`; transport methods are safe from any thread.

## Config keys read

`GameServer`: `node_role`, `node_id`, `mesh_*`, `lobby_mesh_addr`, `battle_mesh_addrs`,
`lobby_accepts_clients`, `tls_*`, `io_threads`, `worker_threads`, `battle_workers`, `max_connections`,
`bind_address`, `listen_port`, `dashboard_port`, `listen_backlog`, `heartbeat_timeout_sec`,
`handshake_timeout_sec`, `max_send_buffer_bytes`, and the `db_type`/`mysql_*`/`data_dir` keys via the
repository factory (lobby roles). `main`: `config`, `log_level`, `log_file`.

## Stats updated

`messagesIn`, `messagesOut`, `protocolErrors`, `startedAtMs`.

## Extension points

* **Per-message rate limits or auth checks**: `dispatchClientFrame` is the single choke point for
  both direct and relayed clients.
* **Multiple game listeners**: another `addClientListener` call with the same factory.
* **Hot config reload**: re-read the file on `SIGHUP` and apply the safe subset (log level,
  `match_bot_fill_sec`, `ready_timeout_sec`, timeouts); thread counts, roles, mesh and storage need a restart.
* **New role**: add a `NodeRole`, a service implementing `MeshHandler`, and a branch in `start()`.
* **Embedding in tests**: `GameServer` has no globals except `Stats` and `Logger`; a test can start one
  with `node_role=all`, `db_type=file`, a temp `data_dir`, `mesh_listen_port=0` and ephemeral ports.
