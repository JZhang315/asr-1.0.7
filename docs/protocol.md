# Wire Protocol Reference

Transport: TCP, optionally wrapped in TLS 1.2+ (OpenSSL on the server, `SslStream` on the C# client).
Byte order: **little-endian everywhere**. Strings are UTF-8 with a `u16` byte-length prefix.
Floats are IEEE-754 binary32.

Source of truth in code: `server/src/proto/MsgId.h`, `server/src/proto/Messages.cpp`,
`client/ArenaClient/Protocol/*.cs`.

## Frame

```
+---------+---------+------------------+
| u16 len | u16 id  | body (len bytes) |
+---------+---------+------------------+
```

* `len` is the body length only (0..65535). Header is 4 bytes.
* `id` is a `MsgId`. `id == 0` is a protocol error and the server closes the connection.
* Multiple frames may share one TCP segment; a frame may span segments. Both sides must buffer.

## Enumerations

| Enum | Values |
|---|---|
| `Result` (u8) | 0 Ok, 1 InvalidCredentials, 2 AccountNotFound, 3 AlreadyLoggedIn, 4 InvalidToken, 5 TokenExpired, 6 InvalidState, 7 InvalidParameter, 8 ServerFull, 9 VersionMismatch, 10 NotLoggedIn, 11 InternalError, 12 AccountBanned |
| `PlayerState` (u8) | 0 Offline, 1 Lobby, 2 Matching, 3 InRoom, 4 InBattle |
| `KickReason` (u8) | 1 DuplicateLogin, 2 ServerShutdown, 3 ProtocolError, 4 Timeout, 5 Admin |
| `RoomPhase` (u8) | 0 Waiting (ready-up, then countdown), 1 Running, 2 Finished |
| `InputCmd` (u8) | 0 None, 1 Move(x,y), 2 Attack(target), 3 Skill(target or x,y), 4 Stop |
| `UnitType` (u8) | 1 Hero, 2 Creep, 3 Base |
| Unit `flags` (u8 bits) | bit0 dead, bit1 moving, bit2 attacking, bit3 owner disconnected, bit4 skill ready |
| `BattleEventType` (u8) | 1 Kill(A killed B, value=A level), 2 Respawn(A), 3 SkillCast(A on B, value=dmg; B=0 miss), 4 BaseDamaged(A, value=hp), 5 LevelUp(A, value=level), 6 CreepWave(value=count per team) |
| `BattleEndReason` (u8) | 1 BaseDestroyed, 2 TimeLimit, 3 Abandoned, 4 ServerStop |

Special values: team `255` = none/draw, slot `255` = none, unit id `0` = none.

## Messages

Direction C2S = client to server, S2C = server to client.

| Id | Name | Dir | Body |
|---|---|---|---|
| 1 | Ping | C2S | `u32 clientTimeMs, u16 lastRttMs` (the `u16` is optional: a 4-byte body is accepted and means "not reported") |
| 2 | Pong | S2C | `u32 clientTimeMs, u64 serverTimeMs` |
| 10 | LoginReq | C2S | `str username, str password, u16 clientVersion` |
| 11 | LoginRes | S2C | `u8 result, u64 accountId, str sessionToken, u8 playerState, u32 roomId, u32 wins, u32 losses` |
| 12 | ReconnectReq | C2S | `u64 accountId, str sessionToken` |
| 13 | ReconnectRes | S2C | `u8 result, u8 playerState, u32 roomId` |
| 14 | LogoutReq | C2S | (empty) |
| 15 | Kick | S2C | `u8 reason, str message` |
| 16 | SessionReset | S2C | `str message` (gateway only: the lobby restarted; the socket stays open, re-authenticate on it with `ReconnectReq`) |
| 20 | MatchReq | C2S | `u8 roomSize` (2, 4 or 8) |
| 21 | MatchRes | S2C | `u8 result, u8 roomSize, u8 playerState` |
| 22 | MatchCancel | C2S | (empty) |
| 30 | RoomEnter | S2C | `u32 roomId, u8 roomSize, u8 yourSlot, u8 yourTeam, u8 phase, u8 count, count × { u8 slot, u8 team, u64 accountId, str name, u8 isBot, u8 connected, u8 ready }` |
| 31 | RoomPlayerStatus | S2C | `u32 roomId, u8 slot, u8 connected` |
| 32 | BattleStart | S2C | `u32 roomId, u32 startInMs, u16 mapW, u16 mapH, u32 battleMaxSec, u32 tickMs, u64 seed` |
| 33 | ReadyReq | C2S | (empty) |
| 34 | RoomReady | S2C | `u32 roomId, u8 slot, u8 ready, u8 readyCount, u8 needed` |
| 40 | BattleInput | C2S | `u8 cmd, f32 x, f32 y, u16 targetUnitId` |
| 41 | BattleSnapshot | S2C | `u32 tick, u32 elapsedMs, u8 phase, u16 count, count × { u16 unitId, u8 type, u8 team, u8 ownerSlot, f32 x, f32 y, u16 hp, u16 maxHp, u8 level, u8 flags, u16 targetId, u16 respawnMs }` |
| 42 | BattleEvent | S2C | `u32 tick, u8 type, u16 unitA, u16 unitB, i32 value` |
| 43 | BattleEnd | S2C | `u32 roomId, u8 winnerTeam, u8 reason, u32 durationSec, u8 count, count × { u8 slot, u8 team, u64 accountId, u16 kills, u16 deaths, u8 won, u16 level }` |
| 44 | LeaveRoom | C2S | (empty) |
| 45 | RoomLeft | S2C | `u32 roomId, u8 result` (reply to LeaveRoom; `InvalidState` with `roomId = 0` when not in a room) |
| 50 | PortalInfo | S2C | `u16 port, u8 tls, str publicUrl, str token` (after every `LoginRes`/`ReconnectRes` with `Ok`, unless the portal is off) |
| 51 | RewardNotice | S2C | `u8 kind, u32 streakDays, u64 amount, u64 balance, str message` (kind: 1 daily login, 2 birthday, 3 victory, 4 days in a row) |
| 90 | Error | S2C | `u16 code, str message` (code is a `Result` value) |

## Flows

### Heartbeat and RTT
* Client sends `Ping` every 5 s once connected (even before login) and puts its last measured RTT
  (now minus the `clientTimeMs` echoed in the previous `Pong`) in `lastRttMs`; `0` = unknown.
* Server replies `Pong` immediately from the I/O thread, stores `lastRttMs` per session, and shows the
  average/maximum on the dashboard.
* Server closes a connection that sends nothing for `heartbeat_timeout_sec` (default 30 s). Any frame
  counts as activity. The TLS handshake must finish within `handshake_timeout_sec` (default 10 s).

### Login
1. Client connects (TLS handshake if enabled) and sends `LoginReq`.
2. Server looks the account up in storage (file or MySQL) and verifies the password off the lobby
   thread, then replies `LoginRes`.
   * `result != 0` → nothing changes, connection stays open, client may retry.
   * `result == 0` → the connection is bound to the account. `sessionToken` must be stored for
     reconnection. `playerState` tells the client where it is: a player who was in a room and logs in
     again with a password receives `playerState = 3/4` and `roomId`, and the server immediately
     re-sends `RoomEnter`, then `BattleStart` if the countdown already began, then a `BattleSnapshot`
     if the battle is running.
3. If the account is already online on another connection, that old connection receives
   `Kick(DuplicateLogin)` and is closed. The new connection wins.
4. With `auto_register=true` (default, for testing) an unknown username is created on first login.
   With `auto_register=false` it receives `AccountNotFound`.

5. A banned account receives `LoginRes(AccountBanned)`, after the password was checked. Banning a player who
   is online sends `Kick(Admin, reason)`; the session token is void, so the client must not reconnect.

### Player portal
1. Right after `LoginRes(Ok)` or `ReconnectRes(Ok)` the server sends `PortalInfo`. The portal is at
   `publicUrl` when that is set, otherwise at `http(s)://<host of the game connection>:<port>`. The client
   sends `Authorization: Bearer <token>` ([portal-api.md](portal-api.md)). Each `PortalInfo` replaces the
   previous token.
2. The client shows the start sequence from `GET /api/home`: image advertisements, news, main page.
3. `RewardNotice` can arrive at any time: after a login (daily, days in a row, birthday), or after
   `BattleEnd` for a victory. It is information only; `GET /api/me` has the current balance.
4. A client that does not know these two messages can ignore them.

### Reconnect (3G drop)
1. Client detects the socket is gone (read error, write error, or no `Pong` for 15 s).
2. Client reconnects with exponential back-off (1 s, 2 s, 4 s, 8 s, then 15 s) and sends
   `ReconnectReq(accountId, sessionToken)` instead of `LoginReq`.
3. Server replies `ReconnectRes`:
   * `Ok` → `playerState`/`roomId` describe the restored state. In a room the server re-sends
     `RoomEnter` (with every member's `connected` and `ready` flags), `BattleStart` if the countdown
     began (with the remaining `startInMs`), and a `BattleSnapshot` if `Running`. Other members receive
     `RoomPlayerStatus(slot, connected=1)`.
   * `InvalidToken` / `TokenExpired` → client must do a normal `LoginReq`.
4. Server keeps a disconnected player's state for `reconnect_grace_sec` (default 120 s) when they are
   in the lobby, and for the whole battle when they are in a room (the grace period then starts at
   battle end). A player who was `Matching` is removed from the queue on disconnect and is back in
   `Lobby` after reconnecting.
5. While a player is disconnected during a battle their hero stands still (it still auto-attacks
   enemies in range) and is marked with the `disconnected` flag in snapshots. Other players see
   `RoomPlayerStatus(slot, connected=0)`.

### Session reset (lobby restart behind a gateway)
1. When the lobby node of a cluster restarts, the gateways keep every client socket open. Once the new
   lobby is up each gateway sends `SessionReset(message)` to each of its clients. No socket is closed,
   so there is no TLS handshake and no reconnect storm.
2. The client re-authenticates **on the same connection**: `ReconnectReq(accountId, sessionToken)`
   (or `LoginReq` when it has no token). The new lobby reloaded the session registry (MySQL storage,
   same `node_id`), so `ReconnectRes(Ok, playerState, roomId)` puts the player back where it was,
   including a seat in a room that kept running on a battle node (`InRoom`/`InBattle`). A player who
   was `Matching` comes back in `Lobby` and must send `MatchReq` again.
3. Battles are not interrupted: `BattleInput` travels gateway -> battle node and snapshots battle node
   -> gateway -> client while the lobby is away. A client that resumes on the very connection the
   registry recorded gets **no** `RoomEnter`/`BattleStart`/snapshot replay (the battle node still
   holds that session); a client that resumes on a new connection gets the usual replay.
4. `InvalidToken` / `TokenExpired` -> fall back to `LoginReq`. Any other failure: close the socket and
   use the normal reconnect loop above.
5. Until the client re-authenticates, requests other than `Ping`, `LoginReq`, `ReconnectReq` and
   `BattleInput` are answered with `Error(NotLoggedIn)` by the new lobby.

If the lobby stays down longer than `gateway_lobby_grace_sec` (5 s) the gateway sends
`Kick(ServerShutdown, "lobby unavailable")` and closes instead; if it stays down longer than
`battle_lobby_grace_sec` (10 s) the battle nodes end their rooms with `BattleEnd(ServerStop)`.

### Matchmaking and room
1. `MatchReq(roomSize)` from `Lobby` state → `MatchRes(Ok, roomSize, Matching)`. From any other state →
   `MatchRes(InvalidState, ...)`; a size other than 2, 4, 8 → `InvalidParameter`.
2. `MatchCancel` while `Matching` → `MatchRes(Ok, 0, Lobby)`.
3. When `roomSize` players are queued for that size the server creates a room on the least-loaded
   battle worker. Slots are assigned in queue order; **team = slot mod 2**, so 2 → 1v1, 4 → 2v2,
   8 → 4v4. Every member receives `RoomEnter` with `phase = Waiting` (state becomes `InRoom`).
4. **Ready-up.** Each human sends `ReadyReq`; the server broadcasts `RoomReady(slot, 1, readyCount,
   needed = roomSize)`; `readyCount` counts bots as ready. When every human (who has not left) is
   ready, or after `ready_timeout_sec` (default 15 s), the server sends `BattleStart` with
   `startInMs = battle_countdown_sec × 1000` (default 3 s). With `ready_timeout_sec = 0` the server
   sends `BattleStart` right after `RoomEnter` and the ready step is skipped (sending `ReadyReq` is
   still allowed and harmless).
5. When the countdown ends the phase becomes `Running`, state becomes `InBattle`, and snapshots start.
6. If `match_bot_fill_sec > 0` and a player has waited longer than that, the room is filled with
   server-side bots (`isBot = 1`) so a single tester can play alone.

### Battle
* Server simulation step = `tick_ms` (default 100 ms, 10 Hz). A `BattleSnapshot` is sent every
  `snapshot_every_ticks` ticks (default 2 → 5 Hz). Snapshots are full state, so a client can recover
  from any number of lost snapshots and after a reconnect.
* `BattleInput` is accepted at most 20 times per second per player; extra inputs are dropped. The
  latest order wins. Commands:
  * `Move(x,y)` walk to the point. Coordinates are clamped to the map.
  * `Attack(target)` chase and auto-attack the unit until it dies or a new command arrives.
  * `Skill(target)` cast the hero's skill (150 damage, range 10, 8 s cooldown) on an enemy unit. If
    the target is **out of range the cast is queued**: the hero chases it and casts as soon as it is
    within range (so a target that drifted away during the network delay is still hit). `Move`,
    `Attack`, `Stop`, a dead target or the hero's own death cancel the queued cast.
  * `Skill` with `targetUnitId == 0` casts at `(x,y)` (point within range 10) and hits the closest
    enemy within 3 units of the point; it starts the cooldown even when nothing is hit.
  * `Stop` clear orders.
* `BattleEvent` messages are sent on the tick they happen, before the next snapshot.
* The battle ends when a Base reaches 0 hp, when `battle_max_sec` (default 600 s) elapses (team with
  the higher base hp wins, equal hp = draw), or when nobody has been connected for
  `room_idle_close_sec`. `BattleEnd` is sent to all connected members; each member's state returns to
  `Lobby` automatically. The room is destroyed; no `LeaveRoom` is required.
* `LeaveRoom` during a room (ready-up or battle) = surrender for that player: the server replies
  `RoomLeft(roomId, Ok)`, the player is back in `Lobby`, their hero is left idle and flagged
  disconnected. The battle continues for the others; when every human has left the room ends with
  `Abandoned`. **Client rule:** after `RoomLeft(Ok)` ignore any `BattleSnapshot`, `BattleEvent`,
  `RoomReady`, `RoomPlayerStatus` or `BattleEnd` for that `roomId` that is still in flight (with a
  room hosted on another node a few frames can arrive after the reply).

### Map and units
* Map is `mapW × mapH` = 120 × 60 world units. Team 0 base at (10, 30), team 1 base at (110, 30).
  Heroes spawn beside their base (x = 16 / 104).
* Hero: 600 hp, 50 damage, range 6, speed 8 units/s, attack every 1 s. Levels come from xp: a hero
  kill is worth 1.0, a creep kill 0.34; level = 1 + floor(xp), max 20. Each level adds 60 max hp
  (and heals 60) and 8 damage. Respawn after 5 s + 2 s per level above 1, at full health beside the base.
* Base: 3000 hp × (roomSize / 2). Shoots the nearest non-base enemy within 8 units for 40 damage per
  second. `BaseDamaged` is emitted when a base crosses a 10 percent hp boundary, not on every hit.
* Creeps: first wave 10 s after `Running`, then every 20 s; each team spawns `roomSize/2 + 1` creeps
  (200 hp, 20 dmg, speed 5, range 2, aggro 8), never more than 12 alive per team. They walk down the
  lane to the enemy base and attack anything hostile in range.
* Server bots think every 5th tick (2 Hz).

### Error handling
* Malformed frame → the connection is closed. Unknown message id or a body that fails to decode →
  `Error(code, message)`; the eleventh protocol error on a connection sends `Kick(ProtocolError)` and closes.
* Messages that require login (everything except `Ping`, `LoginReq`, `ReconnectReq`) before login →
  `Error(NotLoggedIn)`, except `BattleInput`, which is dropped silently.
* Server shutdown of a single process (`node_role = all`) → `BattleEnd(ServerStop)` to rooms, then
  `Kick(ServerShutdown)` to everyone, then sockets are closed. A shutdown of the **lobby node** of a
  cluster kicks only the lobby's direct clients: rooms on battle nodes keep running, gateway clients
  keep their sockets and receive `SessionReset` when the new lobby is up (see "Session reset" above).

## Clarifications

Behaviour that the tables above leave implicit, as implemented in `server/src/app/GameSession.cpp`,
`game/LoginManager.cpp`, `game/Lobby.cpp`, `game/BattleCoordinator.cpp`, `game/Room.cpp` and `game/Battle.cpp`.

### Replies and connection handling

| Situation | Server behaviour |
|---|---|
| `LeaveRoom` | Reply `RoomLeft(roomId, Ok)`; the player is in `Lobby` afterwards. Other members receive `RoomPlayerStatus(slot, 0)`. When not in a room: `RoomLeft(0, InvalidState)`. Frames of the left room still in flight must be ignored by the client. |
| Connected through a gateway | `Ping` is answered by the gateway (same `Pong`); the RTT reaches the lobby in `ClientRtt`. While the gateway has no lobby link, `LoginReq`/`ReconnectReq` get `InternalError` and other requests `Error(InternalError, "lobby unavailable")` immediately. A gateway kicks all its clients with `Kick(ServerShutdown, "lobby unavailable")` after `gateway_lobby_grace_sec` without a lobby. When the lobby comes back sooner the gateway sends `SessionReset("lobby restarted, resume your session")` and keeps the sockets open; the client answers with `ReconnectReq` on the same connection (tokens and seats survive a lobby restart with MySQL storage). |
| `SessionReset` | Gateway only, never followed by a close. The resumed session keeps its room and `ReconnectRes` reports the same `roomId`; a resume on the connection the registry recorded produces no `RoomEnter` replay, a resume on a new connection does. If the room ended on its battle node while the lobby was away, the client receives that battle's `BattleEnd` (the result is still recorded); if the battle node no longer has the room, `BattleEnd(roomId, 255, ServerStop)`; either way the player is back in `Lobby`. |
| Battle node lost | Members receive `BattleEnd(roomId, winnerTeam = 255, reason = ServerStop)` from the lobby and are back in `Lobby`; no statistics are recorded. |
| `ReadyReq` | No direct reply; everyone in the room (including the sender) receives `RoomReady`. Repeated `ReadyReq`, `ReadyReq` from a bot slot, after leaving, or after the room finished are ignored. When not in a room: `Error(InvalidState, "not in a room")`. |
| `LogoutReq` | No reply frame. The server removes the player (state `Offline`, token invalidated, room left as with `LeaveRoom`) and closes the socket after flushing. The client must not auto-reconnect. |
| `Kick` | Always followed by a graceful close (flush up to 2 s, then close). `Kick(DuplicateLogin)` is sent for a second `LoginReq` **and** for a second `ReconnectReq` on an account that already has a live connection; the newest connection wins in both cases. |
| `BattleInput` before login, or while not in a room | Silently ignored, no `Error`. |
| Other messages before login | `Error(NotLoggedIn)`. |
| Unknown message id, undecodable body | `Error(InvalidParameter, text)`; the eleventh protocol error → `Kick(ProtocolError)` + close. |
| `LoginReq` on a connection that is already logged in, or while a login/reconnect is still being processed on that connection | `LoginRes(InvalidState)`; the existing binding is unchanged. Same for `ReconnectReq` (`ReconnectRes(InvalidState)`). |
| `LoginReq` with `clientVersion != 1` | `LoginRes(VersionMismatch)`. |
| `LoginReq` with a username outside `1..24` chars of `[A-Za-z0-9_.-]`, or an empty / >128 byte password | `LoginRes(InvalidParameter)`. |
| Storage error during login (database unreachable) | `LoginRes(InternalError)`; the client may retry later. |
| Login or reconnect while the server is shutting down | `InternalError`. |
| `ReconnectReq` for an unknown account or an expired player | `TokenExpired` (fall back to `LoginReq`). Wrong token for a live player: `InvalidToken`. |
| `RoomEnter` after reconnect during ready-up | Sent with the current `ready` flags; a player who had not pressed Ready must send `ReadyReq` again. `BattleStart` follows only if the countdown has already begun. |

### Sizes (body bytes, add 4 for the frame header)

| Message | Body size |
|---|---|
| Ping | 6 (legacy clients: 4) |
| Pong | 12 |
| LoginReq | 6 + len(username) + len(password) |
| LoginRes | 24 + len(token) = 56 with the 32-char token |
| ReconnectReq | 10 + len(token) = 42 |
| ReconnectRes | 6 |
| LogoutReq, MatchCancel, ReadyReq, LeaveRoom | 0 |
| Kick | 3 + len(message) |
| SessionReset | 2 + len(message) |
| MatchReq | 1 |
| MatchRes | 3 |
| RoomEnter | 9 + sum over players of (15 + len(name)) |
| RoomPlayerStatus | 6 |
| BattleStart | 28 |
| RoomReady | 8 |
| BattleInput | 11 |
| BattleSnapshot | 11 + 23 × unitCount (unit record: u16 id, u8 type, u8 team, u8 ownerSlot, f32 x, f32 y, u16 hp, u16 maxHp, u8 level, u8 flags, u16 targetId, u16 respawnMs) |
| BattleEvent | 13 |
| BattleEnd | 11 + 17 × playerCount |
| RoomLeft | 5 |
| Error | 4 + len(message) |

A 4v4 snapshot with 4 heroes, 2 bases and 24 creeps is 11 + 23 × 30 = 701 bytes (705 on the wire).
The u16 body length caps a snapshot at 2848 units; the battle never exceeds 8 heroes + 2 bases + 24 creeps.

### Slots and teams

Slots are assigned in queue order starting at 0; **team = slot mod 2**. For a room filled with bots
the humans take the lowest slots, so a single tester is always slot 0 / team 0. Hero unit id =
`10 + slot`; base unit ids are 1 (team 0) and 2 (team 1); creeps start at 100.

### Rate limits and timeouts (server side)

* `BattleInput`: at most 20 per rolling second per member; extra inputs are dropped without a reply.
* One login or reconnect in flight per connection.
* Inbound buffer: 256 KiB per connection; outbound: `max_send_buffer_bytes` (1 MiB). Exceeding either
  closes the connection.
* Idle: no inbound frame for `heartbeat_timeout_sec` (30 s) closes the connection ("idle timeout").
* TLS handshake: `handshake_timeout_sec` (10 s).
* Ready-up: `ready_timeout_sec` (15 s) after `RoomEnter`, then the countdown starts regardless.

### Game rule details

* Skill on an out-of-range target is queued (hero chases, casts when within 10) and does not start the
  cooldown until the cast happens; a ground cast within range always starts the cooldown.
* Levels, respawn, creeps, bases: see "Map and units" above.
* The time-limit winner is the team with more base hp; equal hp is a draw (`winnerTeam = 255`).
  `Abandoned` and `ServerStop` endings use the same rule.
* `BattleEnd.durationSec` counts from `Running`, not from `RoomEnter`.
* Statistics: `wins`/`losses` change only when `winnerTeam != 255`; `battles`, `kills`, `deaths` always.

### Reconnect timing

* While in a room (`InRoom`/`InBattle`) the player record never expires; the slot is held until
  `BattleEnd`. After the battle the normal `reconnect_grace_sec` (120 s) applies from the moment the
  battle ended.
* A disconnected `Matching` player is dropped from the queue immediately and reconnects into `Lobby`.
* `ReconnectRes(Ok)` is followed by `RoomEnter`, then `BattleStart` (only if the countdown began;
  `startInMs` = remaining or 0), then one `BattleSnapshot` (only if running), before the next regular
  snapshot. Exception: a resume after `SessionReset` on the connection the registry recorded, where
  the battle node never lost the session and nothing is replayed.
* After a lobby restart (cluster, MySQL storage) the seat comes back from the session registry: a
  player whose row says `InRoom`/`InBattle` on a battle node is recreated in that state and the room
  is adopted from the battle node when it reports it. A seat whose room the node never reports is
  released with `BattleEnd(ServerStop)` after `battle_lobby_grace_sec` + 20 s at the latest.

### Internal (mesh) protocol

Nodes of a cluster talk over a separate protocol (`u32 len | u16 type` frames, plain TCP on the
internal network). Client frames are carried verbatim inside `ClientFrame`, so nothing above changes
for a client whether it is connected to a single node or to a gateway. The message table is in
[modules/mesh-cluster.md](modules/mesh-cluster.md#meshmeshproto).

See [latency.md](latency.md) for the end-to-end timing budget and [modules/client.md](modules/client.md)
for how the C# client applies these rules.
