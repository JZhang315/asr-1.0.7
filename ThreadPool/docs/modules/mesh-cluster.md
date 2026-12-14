# Modules: mesh and cluster

Purpose: let one `gameserver` binary run as several cooperating processes. `mesh/` is the
node-to-node transport and protocol; `cluster/` holds the three role services; `app/Session.h`
and `app/ClientDispatcher` make the game layers independent of where a client's socket lives;
`game/SessionRegistry` persists where every account is. Directories: `server/src/mesh/`,
`server/src/cluster/`, plus the named files in `app/` and `game/`.

```
gateway process                lobby process                            battle process
GatewayClientHandler           LobbyClusterService (MeshHandler,        BattleNodeService (MeshHandler,
  -> GatewayService              RemoteBattleHost, LobbyClusterHooks)    RoomHost)
     (MeshHandler)             RemoteSession per gateway client          RemoteSession per member
        |  MeshNode  <----------->  MeshNode  <------------------------->  MeshNode
```

## mesh/MeshProto

Frame: `u32 bodyLen | u16 type | body`, little-endian, 6-byte header, body up to 4 MiB
(`kMeshMaxBody`), `kMeshVersion = 1`. Same `ByteWriter`/`ByteReader` as the client protocol.
`MeshParser::consume` mirrors the client `FrameParser`. `wrapClientFrame(connId, ...)` builds a
`ClientFrame` around a complete client frame without re-encoding the body, so gateways relay game
messages they never parse.

| Type | Id | Direction | Body | Purpose |
|---|---|---|---|---|
| Hello | 1 | dialer -> listener | `u16 version, str nodeId, u8 role, str advertiseAddr` | identify; version mismatch -> `HelloAck(ok=false)` and close |
| HelloAck | 2 | listener -> dialer | `str nodeId, u8 role, u8 ok, str message` | completes the handshake |
| Ping / Pong | 3 / 4 | both | `u64 timeMs` | every 5 s per side; idle timeout 20 s |
| ClientOpen | 10 | owner -> lobby | `u64 connId, str peer` | a client connected (sent lazily before its first non-Ping frame) |
| ClientFrame | 11 | owner -> service / service -> owner | `u64 connId, u16 msgId, bytes body` | a client frame to deliver (either direction) |
| ClientClose | 12 | owner -> services / service -> owner | `u64 connId, str reason` | client gone / please close the client |
| ClientRtt | 13 | owner -> lobby | `u64 connId, u16 rttMs` | RTT reported by the client, at most every 10 s |
| RouteSet | 14 | lobby -> owner | `u64 connId, str battleNode, u32 roomId` | where to send this client's `BattleInput` (empty node clears) |
| NodeList | 15 | lobby -> gateways | `[{str nodeId, u8 role, str addr}]` | battle nodes to dial; pushed on join and on every change |
| RoomCreate | 20 | lobby -> battle | `u32 roomId, u8 size, [{u64 accountId, u8 slot, str name, u8 isBot, str ownerNode, u64 connId}]` | host this room |
| RoomMemberSession | 21 | lobby -> battle | `u32 roomId, u64 accountId, str ownerNode, u64 connId` | member (re)connected; empty owner = disconnected |
| RoomMemberLeft | 22 | lobby -> battle | `u32 roomId, u64 accountId` | surrender / logout |
| RoomReady | 23 | lobby -> battle | `u32 roomId, u64 accountId` | ready-up |
| RoomTerminate | 24 | lobby -> battle | `u32 roomId, u8 reason` | end the room (`BattleEndReason`) |
| RoomRunning | 30 | battle -> lobby | `u32 roomId` | countdown finished |
| RoomFinished | 31 | battle -> lobby | `u32 roomId, bytes BattleEnd body, u8 roomSize, i64 startedMs, i64 endedMs, [{accountId, slot, team, kills, deaths, level, won, isBot}]` | result + record for storage; queued on the node while the lobby is down |
| NodeStats | 32 | battle -> lobby | `u32 rooms, u32 clients, u32 queued, u64 executed` | load report every 2 s |
| RoomAdopt | 33 | battle -> lobby | `u32 roomId, u8 size, u8 phase (RoomPhase), i64 createdWallMs (as u64), u8 n, n × {u64 accountId, u8 slot, str name, u8 isBot, str ownerNode, u64 connId}` | a room this node still hosts, with its current roster (who holds each member's socket now); sent for every hosted room each time the lobby link comes up (lobby restart or a mere link blip; the lobby ignores rooms it already knows) |
| RoomAdoptDone | 34 | battle -> lobby | `u32 rooms` | end of the RoomAdopt list; the queued `RoomFinished` frames follow |

`NodeRole` on the wire: 0 All, 1 Gateway, 2 Lobby, 3 Battle. `toString`/`parseRole` cover the
config spelling.

## mesh/MeshNode and MeshLink

`MeshNode(selfId, selfRole, advertiseAddr, loops, scheduler)`; one per process.

| Member | Behaviour |
|---|---|
| `listen(acceptor, bind, port)` | adds a plain-TCP `ListenerConfig` whose factory creates inbound `MeshLink`s with `linkLimits()` |
| `dial(addr)` / `undial(addr)` | persistent outbound link; the dialer thread retries every 2 s (loop wakes every 250 ms); idempotent |
| `start()` / `stop()` | starts the dialer thread and the 5 s ping timer; stop closes links |
| `send(nodeId, frame)` | thread-safe; `false` when the peer is not up (frame dropped, caller decides) |
| `isUp`, `peers`, `peersWithRole`, `peerCount`, `peersJson` | peer table queries |
| `setHandler(MeshHandler*)` | one handler per node (the role service) |
| `linkLimits()` | `maxInBuffer` 8 MiB, `maxOutBuffer` 64 MiB (a battle node pushes snapshots for thousands of clients through one link), `idleTimeoutMs` 20 s |

Handshake: the dialing side sends `Hello`; the listener answers `HelloAck` (closing on a version
mismatch). `linkReady` registers the peer by node id; if a peer with that id already exists the
**newest link wins** and the stale one is closed ("replacing stale link"). `linkClosed` of the
current link removes the peer, counts `Stats.meshLinkDrops`, marks the dial target for retry and
calls `onPeerDown`. Links are plain TCP `Connection`s adopted round-robin on the shared `IoLoop`s;
`Stats.meshPeers`, `meshFramesIn`, `meshFramesOut` are maintained.

`MeshHandler` contract: `onPeerUp(nodeId, role, addr)`, `onPeerDown(nodeId, role)`,
`onPeerMessage(nodeId, role, type, body, len)` are called **on I/O threads**; implementations post
to their own strand (lobby strand, battle node strand) or protect their tables with a mutex (gateway).

## app/Session, cluster/RemoteSession, app/ClientDispatcher

`Session` is what the game layers hold for a client, regardless of where the socket is:

| Method | `GameSession` (socket in this process) | `RemoteSession` (socket on another node) |
|---|---|---|
| `send(frame)` | `Connection::send` | `MeshNode::send(owner, wrapClientFrame(connId, frame))` |
| `close(reason)` | graceful close | `ClientClose` to the owner, marks closed |
| `kick(reason, msg)` | `Kick` then `close` (base class) | same |
| `isClosed`, `connectionId`, `peer`, `rttMs`, `ownerNode` | from the connection; owner `""` | stored; `rttMs` set from `ClientRtt`; owner = gateway id |
| `bind/unbind/accountId/name`, `setRoom/room`, `setRemoteRoute/remoteRoute` | common base: written on the lobby strand, read on I/O threads under `mu_` | same |

`SessionKey{owner, connId}` identifies a client connection cluster-wide (`SessionKeyHash` for maps).

`dispatchClientFrame(lobby, session, id, body, len, err)` is the single routing function used by
`GameSession::onData` (direct clients) and by the lobby's gateway hub (relayed frames):
`LoginReq`/`ReconnectReq` -> lobby; before login everything else is `NotLoggedIn` except
`BattleInput` (`Ignored`); `LogoutReq`, `MatchReq`, `MatchCancel`, `LeaveRoom`, `ReadyReq` -> lobby;
`BattleInput` -> local room strand if `session->room()`, else `Lobby::forwardBattleFrame` to the
battle node in `remoteRoute()`, else `Ignored`. `Ping` is handled by the caller because the answer
comes from whoever owns the socket (gateway or lobby).

## cluster/GatewayService

State: `clients_` (connId -> `{conn, peer, routeNode, roomId, openSent, rtt, rttSentMs}`), `lobbyId_`,
`hadLobby_`, `lobbyDownSinceMs_`, `battleAddrs_`; a mutex (no strand: the gateway has no game state).

| Event | Behaviour |
|---|---|
| client connected | table entry |
| client `Ping` | `Pong` from the I/O thread; `lastRttMs` stored and forwarded as `ClientRtt` at most every 10 s |
| client `BattleInput` | `ClientFrame` to `routeNode`; no route -> dropped (`droppedNoRoute`) |
| any other client frame | `ClientOpen` first if not yet sent, then `ClientFrame` to the lobby (`framesToLobby`). No lobby: `droppedNoLobby`, and the client gets an immediate `LoginRes`/`ReconnectRes(InternalError)` or `Error(InternalError, "lobby unavailable")` so it retries instead of timing out |
| client closed | `ClientClose` to the lobby (if opened) and to the battle route |
| `ClientFrame` from a node | written to the client socket (`framesToClients`) |
| `ClientClose` from a node | client socket closed (`closesFromNodes`) |
| `RouteSet` | `routeNode`/`roomId` updated (`routesSet`) |
| `NodeList` | dial new battle addresses, `undial` removed ones |
| lobby up | `lobbyId_` set, `openSent` reset for all clients (the next client frame re-announces the connection with `ClientOpen`); if a lobby was seen before (`hadLobby_`) `resetAllClients` sends `SessionReset("lobby restarted, resume your session")` to every client and keeps the sockets open (log `gateway: asked N clients to resume their sessions`); routes to battle nodes are untouched, so battles continue while the clients `ReconnectReq` on the same connection |
| lobby down | after `gateway_lobby_grace_sec` (checked every second, `checkLobbyGrace`) every client is kicked with `ServerShutdown`, "lobby unavailable" (`closeAllClients`) |
| battle node down | routes to it cleared |

`statsJson`: `role, node, clients, routedToBattle, lobby, framesToLobby, framesToBattle,
framesToClients, droppedNoLobby, droppedNoRoute, routesSet, closesFromNodes, peers[]`.

## cluster/LobbyClusterService (lobby node)

All state on the lobby strand; mesh callbacks post there.

* **Gateway hub**: `gateways_` (id -> `{addr, since, sessions: connId -> RemoteSession}`). A
  `RemoteSession` is created on `ClientOpen` or on the first `ClientFrame`; frames go through
  `dispatchClientFrame` (Ping ignored); `NotLoggedIn`/`ProtocolError` results are answered with
  `Error`. `ClientClose` or a gateway going down closes the session (`markClosed`, and
  `Lobby::onSessionClosed` when bound, so the player becomes disconnected-in-grace). `ClientRtt`
  updates the session's RTT.
* **Battle node table**: `battles_` (id -> `{addr, since, lastStats, rooms, clients, queued,
  executed}`). On join the lobby pushes `NodeList` to all gateways (and to a gateway when it joins);
  on leave it erases the node, calls `BattleCoordinator::onBattleNodeDown` and pushes a new list.
  `NodeStats` refreshes the load; `roomCreate` increments `rooms` optimistically.
* **`RemoteBattleHost`** for the coordinator: `pickBattleNode()` = connected node with the fewest
  rooms (`""` if none); `roomCreate` (direct clients of the lobby get `ownerNode = lobby id`);
  `roomMemberSession` (empty owner = disconnected); `roomMemberLeft`; `roomReady`; `roomTerminate`;
  `routeSet(session, node, roomId)`: for a gateway client sends `RouteSet` to the gateway, for a
  direct client calls `setRemoteRoute` and tracks it in `direct_` so frames from the battle node can
  be delivered.
* **`LobbyClusterHooks::forwardBattleFrame`**: wraps a direct client's `BattleInput` and sends it to
  the battle node.
* **From battle nodes**: `RoomRunning` -> `onRoomRunning`; `RoomFinished` -> `BattleEnd` decoded,
  `BattleRecord` rebuilt, `onRoomFinished(..., recordStats = true)` (also for rooms this lobby never
  created: queued results of the previous incarnation); `RoomAdopt` -> `game::AdoptedRoom` (`running
  = phase == Running`, members as `RemoteMember`) -> `BattleCoordinator::adoptRoom(node, ...)`,
  `roomsRemote++` when the id was unknown; `RoomAdoptDone` -> `BattleCoordinator::nodeReported(node)`;
  `ClientFrame`/`ClientClose` addressed to direct clients -> `direct_` lookup.
* **Own shutdown**: `peerDown` while `Lobby::stopping()` only erases the peer tables. Gateway
  sessions are not closed and `onBattleNodeDown` is not called, so the registry rows keep describing
  the sessions and seats the next incarnation adopts.
* `nodesJson()`: `node, gateways[] {nodeId, addr, sessions, upSec}, battleNodes[] {nodeId, addr,
  rooms, clients, queued, executed, up, upSec}, directRouted, framesFromGateways, framesToDirect,
  roomsRemote, peers[]`.

## cluster/BattleNodeService (battle node)

Service state on one strand (over the general pool); each room still runs on its pinned worker.
`rooms_` maps roomId -> `Hosted{room, worker, members, size, createdWallMs, roster}`; `roster` is the
`RoomMemberInfo` list the lobby sent in `RoomCreate`, kept current by `RoomMemberSession` (owner and
connId of the member's current socket) and `RoomMemberLeft`, and is what `RoomAdopt` reports.

| Message / event | Behaviour |
|---|---|
| `RoomCreate` | duplicate id ignored; `leastLoaded()` worker; `Room(roomId, size, *this as RoomHost, worker, ...)`; one `RemoteSession` per non-bot member keyed by `SessionKey{ownerNode, connId}`; `addMember` posts; `start()`; `roomsActive++` |
| `RoomMemberSession` | forgets any previous connection of that account in the room; roster entry updated; empty owner -> `memberDisconnected`; else new `RemoteSession` -> `memberReconnected` |
| `RoomMemberLeft` / `RoomReady` / `RoomTerminate` | forwarded to the room strand (`memberLeft`, `memberReady`, `terminate`); `RoomMemberLeft` also drops the roster entry |
| `ClientFrame` from an owner | decoded on the I/O thread, routed on the strand by `(owner, connId)`; only `BattleInput` is accepted -> `handleInput`; unknown member or room -> `inputsDropped` |
| `ClientClose` from an owner | `dropMember` -> `memberDisconnected` |
| owner (gateway or lobby) link down | every member it owned is dropped |
| lobby link up | `lobbyId_` set; `announceRooms()`: one `RoomAdopt` per hosted room (roster, phase, `createdWallMs`), then `RoomAdoptDone{rooms}`, then every frame in `pendingResults_` is sent and the queue cleared (log `battle node: reported N hosted rooms to lobby X and flushed K queued results`); then `NodeStats`. Runs on every lobby link, so after a link blip the lobby receives rooms it already knows and ignores them |
| lobby link down | after `battle_lobby_grace_sec` (checked every second) all rooms `terminate(ServerStop)`; a lobby restart must complete within that time for the rooms to survive |
| room running (`RoomHost`) | `RoomRunning` to the lobby |
| room finished (`RoomHost`) | members forgotten, worker count decremented, `battlesFinished++`; `RoomFinished` with the encoded `BattleEnd` and the record to the lobby. While the lobby is down the frame is queued in `pendingResults_` (`resultsQueued++`; at most 4096 frames, beyond that a "result queue full, result lost" warning) and delivered right after the next `RoomAdoptDone` |
| every 2 s | `NodeStats {rooms, members, queued, executed}` and JSON refresh |

`statsJson`: `role, node, lobby, rooms, members, roomsHosted, roomsFinished, inputsRouted,
inputsDropped, roomsReported` (rooms announced with `RoomAdopt`, cumulative), `resultsQueued`
(cumulative), `resultsPending` (frames waiting for a lobby), `battleWorkers[]` plus the common base
counters; `roomsJson` has the same shape as the lobby's rooms list.

## game/SessionRegistry

Authoritative map (account id -> `SessionLocation{name, ownerNode, connId, token, state, roomId,
battleNode, connected, updatedMs}`) in lobby memory, mirrored write-behind to
`AccountRepository::upsertSession/removeSession`. `LoginManager::syncRegistry(p)` is called after
login, reconnect, disconnect, match/cancel, room creation, leave and battle end; `removePlayer`
(logout, grace expiry) calls `remove`. `Lobby::start` calls `load(reconnect_grace_sec, strand, cb)`
which selects rows with `lobby_node = node_id` younger than the grace period; `LoginManager::restore`
recreates each as a disconnected `Player` with its token, grace restarted and `restoredOwner` /
`restoredConnId` = the connection the row names. A row with `room_id`, `battle_node` and state
`InRoom`/`InBattle` keeps its seat (`roomId`, `battleNode`, state) until the battle node reports the
room with `RoomAdopt` (see [game-lobby.md](game-lobby.md#battlecoordinator)); a `Matching` row comes
back as `Lobby`. Log: `session registry: restored N sessions, K seated in rooms on battle nodes
(clients resume with their tokens)`. The file backend keeps the repository defaults (no
persistence), so the registry is memory-only there. Dashboard: "Session registry" tile (`registrySessions`, `registryConnected`,
`registryWrites`, `nodeId`) and `/api/registry` (first 500 rows).

## web/NodeDashboard

`nodeRoute(path, title, statsJson, roomsJson)` serves a generic page on gateway and battle nodes:
`/` renders every scalar of `/api/stats` as a tile, the mesh peers table, the threads table (I/O
loops, battle workers) and, when `roomsJson` is provided (battle nodes), the rooms table;
`/api/stats`, `/api/rooms` (battle only, 404 otherwise), `/healthz`. The stats combine the service's
own JSON with `Dashboard::baseStatsJson` (connections, bytes, mesh counters, pool, loops).

## Threading contract

| Component | Thread |
|---|---|
| `MeshLink` parsing | I/O thread of the link |
| `MeshNode` peer table | mutex; dialer thread for connects; `send` from any thread |
| `GatewayService` tables | mutex; called from I/O threads and the grace timer |
| `LobbyClusterService` | lobby strand (all mesh callbacks posted) |
| `BattleNodeService` | its own strand; rooms on their workers |
| `RemoteSession::send/close` | any thread |
| `SessionRegistry` | lobby strand |

## Config keys read

`node_role`, `node_id`, `mesh_bind_address`, `mesh_listen_port`, `mesh_advertise`, `lobby_mesh_addr`,
`battle_mesh_addrs`, `gateway_lobby_grace_sec`, `battle_lobby_grace_sec`, `lobby_accepts_clients`,
plus `reconnect_grace_sec` for the registry reload window.

## Stats updated

`meshPeers`, `meshFramesIn`, `meshFramesOut`, `meshLinkDrops`; the role services keep their own
counters in their JSON and update `messagesIn/Out`, `protocolErrors`, `roomsActive`, `battlesFinished`.

## Extension points

* **Mesh TLS or authentication**: give the mesh listener `tls = true` and a shared secret in `Hello`;
  `MeshLink::handle` is the single place to check it.
* **Lobby failover**: run a standby lobby with the same `node_id` and the same MySQL; on takeover it
  reloads the registry and adopts the rooms the battle nodes report (`RoomAdopt`), exactly as after a
  restart. Gateways and battle nodes would need a list of lobby addresses in `lobby_mesh_addr`
  (today a single `host:port`).
* **Room migration**: `RoomAdopt` already lets any lobby take over the rooms a battle node hosts;
  moving a running room to another battle node would additionally need the simulation state.
* **Smarter placement**: `pickBattleNode` is the only policy point (currently fewest rooms); use
  `NodeStats.queued`/`executed` or a region tag.
* **Gateway affinity**: a load balancer can hash on client IP; nothing in the protocol requires a
  client to return to the same gateway.
