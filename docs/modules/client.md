# Module: C# Test Client (`client/`)

The client exists to test the server. It is a faithful implementation of the protocol and the
reconnect rules, written in plain .NET 8 with no external packages, so it also serves as a
reference for the real game client.

## Classes

| Class | File | Role |
|---|---|---|
| `ByteWriter` / `ByteReader` | `ArenaClient/Protocol/ByteWriter.cs`, `ByteReader.cs` | little-endian primitives, `u16`-prefixed UTF-8 strings. Reader never throws; check `Ok` once. |
| `MsgId`, `Result`, `PlayerState`, ... | `Protocol/MsgId.cs` | all enums and flag constants, identical to `server/src/proto/MsgId.h` |
| `*Msg`, `LoginReq`, `LoginRes`, ... | `Protocol/Messages.cs` | one class per message: `Encode(ByteWriter)` and `static Decode(ReadOnlySpan<byte>)` (returns `null` on a short body) |
| `Frame` | `Protocol/Messages.cs` | builds `u16 len + u16 id + body` |
| `FrameParser` | `Net/FrameParser.cs` | incremental extraction of frames from a stream of bytes (split / merged frames) |
| `GameConnection` | `Net/GameConnection.cs` | one socket lifetime: `TcpClient` + optional `SslStream`, receive loop, serialized writes, `HardDrop()`, optional latency simulation |
| `GameClient` | `GameClient.cs` | one player: state machine, request/response correlation, heartbeat, auto-reconnect, session resume after `SessionReset`, cached room/battle state |
| `PortalClient` | `Portal/PortalClient.cs`, `PortalModels.cs` | HTTP side of the [player portal](../portal.md): start sequence, rewards, feedback, updates with resume and SHA-256 check. `GameClient.Portal`, `WaitForPortalAsync()`, event `RewardReceived` |
| `SimpleLog` | `Util/SimpleLog.cs` | process-wide console logger with a verbosity switch |

Test tool (`ArenaTestClient/`): `Program.cs` dispatcher, `Options.cs` argument parsing,
`SelfTest.cs`, `PlayCommand.cs`, `BotsCommand.cs` (also hosts the bot AI), `ScenarioCommand.cs`,
`PortalConsole.cs` (start sequence and main page of `play`), `PortalScenario.cs`,
`FrameLog.cs` (records inbound frames so a test can await "the next X").

## Threading model

* No dedicated threads. Each `GameConnection` runs one receive-loop `Task`; each `GameClient`
  runs one heartbeat `Task` per connection and, while reconnecting, one reconnect `Task`.
  10 000 clients = 10 000 small async state machines on the shared thread pool.
* Writes are serialized per connection by a `SemaphoreSlim(1,1)`.
* Events (`RoomEntered`, `SnapshotReceived`, ...) are raised on the receive loop. Handlers must
  not block; hand heavy work to another task.
* `GameClient` state is guarded by one lock; `State` is a volatile read.

## State machine

```
                 ConnectAsync()                  LoginRes.Ok / ReconnectRes.Ok
 Disconnected ──────────────► Connecting ──► Connected ───────────────────────┐
      ▲                                           ▲                            │
      │ socket closed (any reason)                │ LogoutAsync / Kick          ▼
      │◄──────────────────────────────────────────┼───────────────── Lobby ◄────────────┐
      │                                           │                   │  ▲              │
      │                                           │   MatchRes.Ok     │  │ MatchRes.Ok  │ BattleEnd
      │                                           │   (Matching)      ▼  │ (Lobby)      │ LeaveRoomAsync
      │                                           │               Matching ─────────────┤
      │                                           │                   │ RoomEnter        │
      │                                           │                   ▼                  │
      │                                           │                InRoom ──► ReadyReq (AutoReady) ◄─ RoomReady × N
      │                                           │                   │ BattleStart (all ready or ready_timeout_sec), then
      │                                           │                   │ Snapshot.phase==Running
      │                                           │                   ▼                  │
      │                                           └──────────────  InBattle ─────────────┘
      │
      └── auto-reconnect loop (if logged in before): back-off → ConnectAsync → ReconnectReq
```

Server messages drive the transitions on the right-hand side; the client only *requests* changes
(`MatchAsync`, `LeaveRoomAsync`) and trusts the server's answer. After a reconnect the server
re-sends `RoomEnter` + `BattleStart` + a snapshot, so the client lands in the right state without
remembering anything except `AccountId` and `SessionToken`.

## Ready-up

`RoomEnter` with phase `Waiting` means the room is collecting ready flags. With
`GameClientOptions.AutoReady` (default on) the client sends `ReadyReq` right away unless the
`RoomEnter` entry for its own slot already says `ready` (this happens after a reconnect). Every
`RoomReady(slot, ready, readyCount, needed)` updates `Room.Players[slot].Ready`, `MyReady` and
`LastRoomReady`, and raises the `RoomReady` event. `ReadyAsync()` sends `ReadyReq` by hand
(`ready` in play mode). The server sends `BattleStart` when all humans are ready or after
`ready_timeout_sec`; bots count as ready. `MyReady` is reset on `BattleEnd` / `LeaveRoomAsync`.

## Leaving and stale frames

`LeaveRoomAsync()` is a request/response (`LeaveRoom` → `RoomLeft {roomId, result}`); only `Ok`
clears `Room`/`Battle`/`RoomId` and sets Lobby (`InvalidState` = we were not in a room). Because
frames can still be in flight (real network or `--latency`), `HandleFrame` drops anything that does
not belong to the current room: `RoomReady`, `RoomPlayerStatus`, `BattleStart`, `BattleEnd` are
matched on `roomId`; `BattleSnapshot`/`BattleEvent` carry no room id and are dropped whenever
`RoomId == 0` (no current room). An unsolicited `RoomLeft(Ok)` for the current room (server-side
removal) clears the caches the same way.

## Request / response correlation

`RequestAsync<T>(request, responseId, decode)` registers a `TaskCompletionSource` under the
expected response `MsgId`, sends the request, and awaits with `RequestTimeoutMs`. The receive loop
first applies the message to the client state (`HandleFrame`), then completes the waiter, then
raises the raw `FrameReceived` event. Only one request per response id may be in flight, which
matches how the server replies (one `MatchRes` for `MatchReq` or `MatchCancel`, etc.).
A connection loss fails every pending request with `ConnectionLostException`.

## Heartbeat and RTT reporting

`HeartbeatLoopAsync` sends `Ping(clientTimeMs = Environment.TickCount64, lastRttMs)` every
`PingIntervalMs` (5 s); `lastRttMs` is the current smoothed `RttMs` rounded to whole ms (0 while
unknown), so the server can show per-client network quality. Every `Pong` updates `RttMs`
(exponential moving average, weight 0.3) and the last-pong time. If a Ping was sent
and no Pong has arrived for `PongTimeoutMs` (15 s) the connection is closed locally with reason
"heartbeat timeout", which triggers the reconnect path. `PauseHeartbeat(true)` stops Pings so the
*server's* timeout (`heartbeat_timeout_sec`) can be tested from the `play` tool (`blackhole on`).

## Reconnect algorithm

Triggered by `GameConnection.Disconnected` when all of these hold: `AutoReconnect`, a login
succeeded before, the user did not call `DisconnectAsync`, a session token exists, and we were not
kicked (a `Kick` clears the token so two logins of the same account do not fight each other).

```
attempt = 0
loop:
    wait backoff[min(attempt, last)] seconds        // 1, 2, 4, 8, 15, 15, ...
    attempt++
    try
        ConnectAsync()                              // TCP + TLS
        res = ReconnectReq(accountId, token)
        Ok                       -> Reconnects++, raise Reconnected, stop
        InvalidToken / Expired   -> LoginReq(savedUser, savedPass); Ok -> Reconnected, stop; else give up
        anything else            -> give up (raise ReconnectFailed)
    catch transport error        -> continue loop
```

With `GameClientOptions.AltPort` set, `NextReconnectPort()` alternates the target port on every
reconnect connection attempt (1st alternate, 2nd primary, 3rd alternate, ...), both in the automatic
loop and in an explicit `ReconnectAsync()` when not connected. `CurrentPort` exposes the port of the
current connection and `CrossGatewayReconnects` counts successful reconnects on a non-primary port.

`HardDrop()` closes the socket with `SO_LINGER=0` (RST) to imitate a sudden loss; the loop then
starts after the first back-off (1 s). On a real mobile network the server may not notice the loss
until its own heartbeat timeout; the client-side state is identical.

## Session resume after `SessionReset` (lobby restart behind a gateway)

A gateway sends `SessionReset(message)` when its lobby came back after a restart; the socket is still
open, so this does **not** go through the reconnect loop. `HandleFrame` counts it (`SessionResets`),
raises the `SessionReset` event (`Action<SessionResetMsg>`) and starts `ResumeSessionAsync`:

```
nothing to resume (never logged in, no token)   -> return (a pending login was already answered with InternalError)
res = ReconnectReq(accountId, token) on the current connection
    Ok                              -> Reconnects++ (CrossGatewayReconnects if on the alternate port), raise Reconnected
    InvalidToken / TokenExpired     -> LoginReq(savedUser, savedPass) if credentials were saved; Ok -> same as above
    anything else                   -> close the socket ("resume failed: <result>"), the reconnect loop above takes over
transport error while resuming      -> ignored here; OnDisconnected runs the reconnect loop
```

Room and battle caches are untouched: snapshots keep arriving from the battle node during the resume,
and a resume on the same connection gets no `RoomEnter` replay from the server. The bots summary line
reports the count as `sessionResets=`.

## Latency simulation (`ConnectionOptions.LatencyMs`, `--latency`)

When `LatencyMs > 0` the connection inserts one delayed FIFO per direction
(`System.Threading.Channels`, part of the BCL):

* **outbound**: `SendAsync` enqueues `(frame, due = now + L/2)`; a single send loop waits for each
  item's due time, then writes it. Items are enqueued with non-decreasing due times, so order is kept.
* **inbound**: the receive loop enqueues `(id, body, due = now + L/2)`; a single dispatch loop
  raises `FrameReceived` at the due time. `Close()` enqueues a disconnect sentinel, so frames that
  were already "in flight" are still delivered and `Disconnected` fires L/2 later, like a real link.

With `LatencyMs == 0` both queues are skipped and frames are written/dispatched directly (this is
the path the 10 000-bot load test uses). `--latency 150` is enough to make every scenario case run
with 3G-like timing without root or `tc netem`.

## Bot AI (`BotsCommand.AiStep`)

Runs every `1/input-hz` seconds on the latest snapshot, purely reactive, no memory:

1. Find my hero (`Type == Hero && OwnerSlot == MySlot`). Dead → do nothing.
2. Nearest living enemy unit within 12 → if `SkillReady` and within 10: `Skill(target)`,
   else `Attack(target)` (only re-sent when the target changes or we are not attacking).
3. Otherwise walk towards the enemy base, stopping ~4 units short so the auto-attack range reaches it,
   then `Attack(base)`.

`--chaos p` adds a per-bot, per-second probability `p` of calling `HardDrop()`, which exercises the
server's disconnect/reconnect handling under load.

## Extending

* **New message**: add the id to `MsgId.cs`, a class in `Messages.cs` with `Encode`/`Decode`,
  a round-trip case in `SelfTest.cs`, and (if the client must react) a `case` in
  `GameClient.HandleFrame` plus an event.
* **Ready-up tests**: create clients with `NewClient(name, autoReady: false)` to drive `ReadyAsync()`
  manually; `FrameLog.WaitWithTimeAsync` returns arrival times for ordering/timing assertions.
* **New scenario case**: add `await Case("name", async () => { ... Expect(cond, "msg"); });` in
  `ScenarioCommand.Run`. Use `FrameLog.WaitAsync(MsgId, decode, timeout, predicate)` to await a
  specific server message. Use `Require(...)`/`Skip(...)` for dependencies.
* **Certificate pinning**: pass `--insecure false --ca server.crt`; `GameConnection.ValidateServerCertificate`
  trusts exactly that certificate or anything it signed.
* **A real game UI** would subscribe to `SnapshotReceived` and interpolate positions between the
  5 Hz snapshots using `BattleStartMsg.TickMs`.
