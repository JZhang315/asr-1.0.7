# Module: game (management layer) - Lobby, LoginManager, Matchmaker, BattleCoordinator, Player

Purpose: the game management layer: login and client status, matchmaking, room registry and battle
placement (local workers or remote battle nodes), plus the session registry. Everything runs on the
lobby strand (over the general `ThreadPool`), so there are no locks in this code. Files:
`server/src/game/Lobby.h/.cpp`, `LoginManager.h/.cpp`, `Matchmaker.h/.cpp`,
`BattleCoordinator.h/.cpp`, `SessionRegistry.h/.cpp` (described in
[mesh-cluster.md](mesh-cluster.md#gamesessionregistry)), `Player.h`, `AccountStore.h/.cpp` (used by
the file storage backend). Sessions are `std::shared_ptr<Session>`: a `GameSession` for a socket in
this process or a `cluster::RemoteSession` for a gateway client.

```
                 Lobby (facade, RoomHost; owns the strand, the timers and the SessionRegistry)
                  |-- LoginManager        players_, tokens, state counters, grace sweep, registry sync
                  |-- Matchmaker          queues per size (pure logic)
                  '-- BattleCoordinator   RoomRef per room (local Room or remote node), placement, routes
   I/O threads / gateway hub -> handle*() shims -> strand      Room strands or battle nodes -> onRoomRunning/onRoomFinished -> strand
   storage callbacks -> strand (Executor& replyTo)             RemoteBattleHost / LobbyClusterHooks -> cluster/LobbyClusterService
```

## Lobby (facade)

| Group | Methods | Caller | Effect |
|---|---|---|---|
| lifecycle | `start(err)`, `stop()` | `GameServer` | timers: matchmaking 500 ms, grace sweep 5 s, dashboard refresh 1 s, file-backend save every `account_save_interval_sec`; `start` also calls `registry_.load(reconnect_grace_sec)` and `restoreSessions` (players recreated as disconnected-in-grace with their tokens; a row seated in a room on a battle node keeps `roomId`/`battleNode`/state until the node reports the room, see `LoginManager::restore`) |
| cluster integration | `setClusterHooks(LobbyClusterHooks*)`, `forwardBattleFrame(s, battleNode, id, body, len)`, `nodeId()`, `registry()` | `GameServer`, `ClientDispatcher` | a direct client's `BattleInput` for a room on a battle node is wrapped and sent over the mesh by the hooks implementation |
| `RoomHost` | `onRoomRunning(roomId)`, `onRoomFinished(roomId, end, rec)` | local room strands | the lobby is the host of rooms it runs in-process; `BattleNodeService` is the host on battle nodes |
| from sessions | `handleLogin`, `handleReconnect`, `handleLogout`, `handleMatch`, `handleMatchCancel`, `handleLeaveRoom`, `handleReady`, `onSessionClosed` | I/O threads | post to the strand, then `LoginManager` or `do*` |
| from rooms | `onRoomRunning(roomId)`, `onRoomFinished(roomId, BattleEndMsg, BattleRecord)` | battle workers | post to the strand -> `BattleCoordinator` |
| cross-manager hooks | `onPlayerBound(p, s)`, `onPlayerDisconnected(p)`, `onPlayerLogout(p)` | `LoginManager` (strand) | bound: `coordinator.attach` when the player has a room, then `restoredOwner`/`restoredConnId` cleared. Disconnected: `Matching` -> leave queue, `Lobby`; in room -> `coordinator.detach`. Logout: leave queue; in room -> `coordinator.leave` |
| shutdown | `shutdownAll(preserveRemote = false)`, `stopping()` | `GameServer::teardown` (passes `role == lobby`) | `stopping_ = true`; `coordinator.terminateAll(ServerStop, localOnly = preserveRemote)`, `logins.kickAll(ServerShutdown, directOnly = preserveRemote)`, file save; waits up to 5 s. With `preserveRemote` (lobby node of a cluster) rooms on battle nodes keep running and gateway sessions stay open for the next incarnation; log `lobby shutdown: keeping N rooms on battle nodes and M gateway sessions for the next incarnation (session registry)`. `LobbyClusterService::peerDown` checks `stopping()` so the registry rows are not rewritten while the links close |
| dashboard | `lobbyJson()`, `roomsJson()`, `playersJson()`, `workersJson()`, `registryJson()` | HTTP handler | cached strings behind `jsonMu_` |

`doMatch`, `doMatchCancel`, `runMatchmaking`, `doLeaveRoom`, `doReady` are the lobby's own strand
functions. `runMatchmaking` returns early while `coordinator_.canAllocate()` is false (lobby role
without a battle node), so players stay `Matching` until a node joins. `doLeaveRoom` replies
`RoomLeft(roomId, Ok)` or `RoomLeft(0, InvalidState)`. `refreshDashboard` builds the JSON (lobby
counters incl. RTT aggregate, registry size/connected/writes and `nodeId`, rooms from `RoomRef`
(with a `node` column), first 200 players with `rttMs`, battle workers, first 500 registry rows).

## Player (client status record)

```
Offline --login--> Lobby --MatchReq--> Matching --matched--> InRoom --countdown ends--> InBattle
   ^                 ^                    |                    |                          |
   |                 +----MatchCancel-----+                    +--- LeaveRoom / BattleEnd ---+
   +--- logout, or reconnect grace expired (Lobby, connected=false, no room)
```

| Field | Meaning |
|---|---|
| `accountId`, `name` | identity |
| `state` | `PlayerState`; changed only through `LoginManager::setState`, which keeps the `Stats` counters consistent |
| `session`, `connected`, `loginAtMs`, `disconnectedAtMs` | current connection and timing |
| `token`, `tokenIssuedMs` | reconnect credential; new token on every password login |
| `roomId`, `room`, `slot`, `battleNode` | set by `BattleCoordinator::createRoom` (`room` is null and `battleNode` set when the room runs on a battle node), or by `LoginManager::restore` / `BattleCoordinator::adoptRoom` after a lobby restart; cleared by `forgetMembership`/`onRoomFinished` |
| `matchSize`, `matchQueuedAtMs` | queue bookkeeping |
| `wins`, `losses` | cached for `LoginRes`; updated from battle results |
| `reconnects` | dashboard |
| `countedDcInBattle` | whether this player currently contributes to `Stats.playersDisconnectedInBattle`; makes the counter idempotent across disconnect/reconnect/leave/finish |
| `restoredOwner`, `restoredConnId` | set by `LoginManager::restore` from the registry row: the connection the previous lobby incarnation last saw. `BattleCoordinator::attach` skips `RoomMemberSession` when the resumed session is that very connection (the battle node still holds it, so the client sees no `RoomEnter` replay); cleared once the player is bound |
| `roomRestoredAtMs` | non-zero while a restored seat waits for its battle node to report the room (`RoomAdopt`); `releaseStaleRestored` frees the seat after `battle_lobby_grace_sec` + 20 s |

## LoginManager

Owns `players_` and `inFlight_` (connections with a login or reconnect in progress, keyed by
`ownerNode#connId` so gateway and direct connections never collide). `syncRegistry(p)` publishes the
player's `SessionLocation` (owner, connId, token, state, room, battle node, connected) to the
`SessionRegistry` after login, reconnect, disconnect, match/cancel, room creation, leave and battle
end; `removePlayer` removes the row. `restore(row)` recreates a player from a registry row after a
lobby restart: disconnected, grace restarted, token kept, `restoredOwner`/`restoredConnId` from the
row. A row with `roomId`, `battleNode` and state `InRoom`/`InBattle` keeps the seat (`roomId`,
`battleNode`, that state) and calls `coordinator.attachRestored`; every other row (including
`Matching`) comes back as `Lobby`. Rows without a token or account id are ignored. `Lobby::restoreSessions`
logs `session registry: restored N sessions, K seated in rooms on battle nodes (clients resume with
their tokens)`.

**login(s, req)**: rejects when stopping (`InternalError`), already bound or in flight on this
connection (`InvalidState`), invalid username/password (`InvalidParameter`; username 1..24 of
`[A-Za-z0-9_.-]`, password 1..128 bytes), `clientVersion != 1` (`VersionMismatch`). Then:

1. `inFlight_.insert(connId)`; `repo.findByName(user, lobbyStrand, cb)`.
2. Callback on the strand: storage error -> `InternalError`; record found -> `verifyAndFinish`;
   not found -> `AccountNotFound` unless `auto_register`, then `registerAndFinish`.
3. `verifyAndFinish`: the iterated SHA-256 runs on the general pool (`lobby.pool().submit`),
   constant-time compare, result posted back; mismatch -> `InvalidCredentials`, match -> `finishLogin`.
4. `registerAndFinish`: salt + hash on the pool, then `repo.create` from the strand; created ->
   `finishLogin`; duplicate (someone registered the name first) -> `findByName` again -> `verifyAndFinish`.
5. `finishLogin`: returns if the session closed or got bound meanwhile; finds or creates the `Player`;
   `kickOtherSession` (`Kick(DuplicateLogin)` to a live older connection, which is unbound first);
   `bindSession` (session, `connected`, `countedDcInBattle` cleared, `s.bind`, `s.setRoom(p.room)`);
   new token; `repo.touchLogin`; `Offline -> Lobby` (a stale `Matching` is reset); `LoginRes(Ok, ...)`;
   `lobby.onPlayerBound`; finally re-checks `s->isClosed()` and calls `sessionClosed(s)` if the socket
   died in between, because `onClosed` could not have notified an unbound session.

`failLogin` counts `loginsFailed` and keeps the connection open.

**reconnect(s, req)**: same stopping / bound / in-flight checks; unknown or `Offline` player ->
`TokenExpired`; wrong token -> `InvalidToken`; otherwise `kickOtherSession`, `bindSession`,
`reconnects++`, `ReconnectRes(Ok, state, roomId)`, `onPlayerBound`, and the same `isClosed()` re-check.

**logout(s)**: `onPlayerLogout` (queue, room), `s.unbind()`, `removePlayer` (`Offline`, erased, token
gone), `s.close("logout")`.

**sessionClosed(s)**: ignored unless `s` is the bound session; clears the session, stamps
`disconnectedAtMs`, calls `lobby.onPlayerDisconnected`.

**sweepGrace(now)** (every 5 s): first `coordinator.releaseStaleRestored(now, battle_lobby_grace_sec
× 1000 + 20 000)`, then `removePlayer` for players with no connection and no room older than
`reconnect_grace_sec` (a seat in a remote room counts as a room). **kickAll(reason, message,
directOnly)** at shutdown; with `directOnly` (lobby node of a cluster) sessions owned by a gateway are
skipped and survive the restart. **markDisconnectedInBattle(p, on)** toggles the counter through
`countedDcInBattle`.

## Matchmaker

Pure logic, unit-tested without sessions:

| Member | Behaviour |
|---|---|
| `validSize(n)` | 2, 4 or 8 |
| `teamForSlot(slot)` | `slot % 2` |
| `enqueue(id, size, nowMs)` / `remove(id)` / `contains(id)` | per-size `deque<Entry{accountId, queuedAtMs}>` |
| `run(nowMs, stillWaiting)` | pops full groups per size in queue order, skipping ids for which `stillWaiting` is false; with `botFillSec > 0` the head entry older than that forms one group per size with `bots = size - humans` |
| `queued(size)`, `queuedTotal()` | dashboard |

`Lobby::runMatchmaking` runs it on every `MatchReq` and every 500 ms, then calls
`coordinator.createRoom(size, players, bots)`; players that vanished between `run` and lookup are
replaced by bots.

## BattleCoordinator

"Battle server allocation". Owns the room registry (`rooms_`: roomId -> `RoomRef{id, size, node,
local Room, worker, running, createdMs, names, members}`; `members` is the `RemoteMember` list of a
remote room, used to find the slot of a restored player), `roomPlayers_`, `reportedNodes_` (battle
nodes whose `RoomAdopt` list completed since this lobby started), the bot id counter, and decides
where each room runs: on a battle node reachable through `RemoteBattleHost` (fewest rooms first), or
on this process's `BattleWorkerPool` when `localBattlesAllowed` (role `all`). Room ids carry a 12-bit
incarnation prefix taken from the start time, so a restarted lobby never reuses the id of a room still
alive on a battle node.

| Member | Behaviour |
|---|---|
| `canAllocate()` | true when `pickBattleNode()` returns a node or local battles are allowed; `Lobby::runMatchmaking` pauses otherwise |
| `createRoom(size, players, bots)` -> roomId or 0 | picks `node = remote->pickBattleNode()`; `RoomRef`; per human: `InRoom`, `roomId`, `slot`, `battleNode`, registry sync. **Local**: `leastLoaded()` worker, `Room(id, size, lobby as RoomHost, worker, ...)`, `session.setRoom`, `addMember`/`start` posts. **Remote**: `RemoteMember{accountId, slot, name, isBot, ownerNode, connId}` list, `remote->roomCreate(node, ...)`, then `remote->routeSet(session, node, roomId)` per human so inputs are routed to the node. Humans take slots 0..k-1 (`team = slot % 2`), bots the rest (`Bot-<id & 0xFFFF>`); `roomsActive++` |
| `attach(p, s)` | reconnected session: local -> `setRoom` + `memberReconnected`; remote -> `roomMemberSession(node, roomId, aid, owner, connId)` + `routeSet`. After a lobby restart `roomMemberSession` is skipped when `s` is the connection the registry recorded (`restoredOwner`/`restoredConnId` match `s`): the battle node still holds that session, so only the route is refreshed and the client sees no `RoomEnter` replay. Clears `restoredOwner`/`restoredConnId` |
| `detach(p)` | connection lost: local -> `memberDisconnected`; remote -> `roomMemberSession(..., "", 0)`; `markDisconnectedInBattle(p, true)` |
| `leave(p)` | surrender / logout: local -> `memberLeft`; remote -> `roomMemberLeft`; `forgetMembership` (room pointers and route cleared, `setRoom(nullptr)`, counter off), state `Lobby`, registry sync |
| `ready(p)` | local -> `memberReady`; remote -> `roomReady` |
| `onRoomRunning(roomId)` | `InRoom -> InBattle` for the room's players; `RoomRef::running` |
| `onRoomFinished(roomId, end, rec, recordStats = true)` | per human: stats delta (`counted = winner != draw`), cached wins/losses, room pointers and route cleared (`routeSet(s, "", 0)` for remote rooms), counter off, state `Lobby`, grace timer restarted when disconnected, registry sync; when `recordStats`: `repo.applyBattleResult`, `repo.recordBattle`; local worker `removeRoom()`; `rooms_.erase`; `roomsActive--`, `battlesFinished++`. **Unknown room** (a queued result of the previous lobby incarnation, delivered after `RoomAdoptDone`): the record and the stats deltas are still written from `rec.players` when `recordStats`, every player whose `roomId` references it is released (`releasePlayer`: the `BattleEnd` is forwarded if connected, `Lobby`, grace starts, registry sync); log `room X (previous lobby incarnation) finished on its battle node: result recorded, N players returned to the lobby` |
| `onBattleNodeDown(node)` | `reportedNodes_.erase`; restored seats on that node whose room was never adopted are released (`releaseUnknownRoomsOn`); then every `RoomRef` on that node: `BattleEnd{roomId, winner 255, ServerStop, players}` to connected members, then `onRoomFinished(roomId, end, {}, recordStats = false)` |
| `terminateAll(reason, localOnly = false)` | local rooms `terminate(reason)`; remote rooms `roomTerminate(node, roomId, reason)` unless `localOnly` (a lobby-node shutdown leaves them running for the next incarnation) |
| `adoptRoom(node, AdoptedRoom)` | from `RoomAdopt`; idempotent (a known id is ignored, link blips re-announce). Creates a remote `RoomRef` (`running`, `createdMs`, `names`, `members`), fills `roomPlayers_`, and for every human already known to `LoginManager`: `roomId`, `battleNode`, `slot`, state `InBattle`/`InRoom`, `roomRestoredAtMs = 0`, registry sync; a player who already resumed (`session` set) is announced to the node now via `attach`. `roomsActive++`; log `adopted room X from battle node N: size=.. humans=.. linked=..` |
| `nodeReported(node)` | from `RoomAdoptDone`: `reportedNodes_.insert`, then `releaseUnknownRoomsOn(node)`: players whose `roomId`/`battleNode` point at a room the node did not list get `BattleEnd(roomId, 255, ServerStop)` if connected and return to `Lobby` |
| `attachRestored(p)` | from `LoginManager::restore`: room already adopted -> seat linked (slot from `RoomRef::members`, state from `running`); node already in `reportedNodes_` without that room -> released at once; otherwise `roomRestoredAtMs = now` and the seat waits for the node's list |
| `releaseStaleRestored(now, maxWait)` | from `LoginManager::sweepGrace` with `maxWait = battle_lobby_grace_sec × 1000 + 20 000`: waiting seats older than that are released with `BattleEnd(ServerStop)` (log `restored room X of Y was never reported by N: back to the lobby`) |
| `hasRoom(roomId)` | used by `LobbyClusterService` to count newly adopted rooms in `roomsRemote` |
| `roomsJson()`, `roomCount()`, `remoteRoomCount()` | dashboard; local rooms carry the live `RoomSummary`, remote rooms the `RoomRef` data and the `node` id |

`RemoteBattleHost` (implemented by `cluster/LobbyClusterService`): `pickBattleNode`, `roomCreate`,
`roomMemberSession` (empty owner + connId 0 = disconnected), `roomMemberLeft`, `roomReady`,
`roomTerminate`, `routeSet(session, node, roomId)` (node `""` clears). Without a cluster service
(`setRemoteHost` never called) every room is local.

## AccountStore (file backend only)

TSV store used by `db::FileAccountRepository`: `load(dir)`, `save()` (tmp + rename, copy fallback on
Windows), `saveIfDirty()`, `find`, `findById`, `create(username, password)`, `createWithHash(username,
salt, hash, createdMs)`, `verifyPassword` (constant time), `validUsername`. Fields: `id, username,
salt, passHash, wins, losses, kills, deaths, battles, createdMs, lastLoginMs`. Not thread-safe; only
touched on the lobby strand.

## Threading contract

Only the `handle*`/`on*` shims, `shutdownAll`, `start/stop` and the `*Json()` getters may be called
from other threads. Storage callbacks arrive through `Executor::submit` on the strand; mesh events
are posted by `LobbyClusterService`. `Session` pointers are `shared_ptr`s, and `playerOf(s)` checks
that `s` is the bound session, so requests from a kicked or stale connection are harmless.

## Config keys read

`reconnect_grace_sec`, `match_bot_fill_sec`, `auto_register`, `account_save_interval_sec` (file
backend timer); `tick_ms`, `snapshot_every_ticks`, `battle_*`, `ready_timeout_sec`,
`room_idle_close_sec` are passed through to `Room`.

## Stats updated

`loginsOk`, `loginsFailed`, `reconnectsOk`, `reconnectsFailed`, `playersOnline`, `playersInLobby`,
`playersMatching`, `playersInBattle` (InRoom and InBattle share it), `playersDisconnectedInBattle`,
`accountsTotal`, `roomsActive`, `battlesFinished`.

## Extension points

* **Skill-based matchmaking**: `Matchmaker::run` is the only grouping code; replace the FIFO deque
  with a rating-sorted container, keep the `MatchGroup` output.
* **Parties**: add a party id to `Entry` and group by it in `run`.
* **Smarter placement**: `RemoteBattleHost::pickBattleNode` (fewest rooms) is the only policy point;
  `BattleCoordinator` does not care how the node was chosen.
* **Lobby failover**: the `SessionRegistry` persists what a standby lobby needs for players and
  `adoptRoom` takes the rooms from whichever battle nodes dial it (`RoomAdopt`); a standby would need
  the same `node_id` and the gateways and battle nodes pointed at it.
* **Admin kick**: `logins.find(id)->session->kick(KickReason::Admin, msg)` inside a posted task.
* **Login throttling**: `inFlight_` already caps one login per connection; add a per-IP map in
  `LoginManager::login` for brute-force protection.
