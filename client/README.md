# Arena C# Test Client

.NET 8 client library and command-line tool used to exercise the C++ game server.
No NuGet packages: the build needs only the .NET 8 SDK and works offline.

```
client/
  ArenaClient.sln
  ArenaClient/            class library  (protocol, connection, GameClient state machine)
  ArenaTestClient/        console tool   (selftest | play | bots | scenario)
```

## Build

```bash
cd client
dotnet build -c Release            # Linux / macOS / Windows (same command)
# Windows: open ArenaClient.sln in Visual Studio 2022 and build, or use the command above.
```

Offline: after the SDK is installed no download happens (there are no package references).
If a machine has never restored anything, `dotnet build` still works because the only
"packages" involved are the targeting packs shipped inside the SDK.

Executable: `ArenaTestClient/bin/Release/net8.0/ArenaTestClient` (`.exe` on Windows).
During development `dotnet run --project ArenaTestClient -- <command> [options]` is the same thing.

## Common options

| Option | Default | Meaning |
|---|---|---|
| `--host` | `127.0.0.1` | server address |
| `--port` | `7777` | game port (`listen_port` in server.conf) |
| `--tls` | `true` | wrap in TLS; set `false` when the server runs with `tls_enabled=false` |
| `--insecure` | `true` | accept any certificate (dev self-signed cert) |
| `--ca <file>` | | with `--insecure false`: trust this CA / self-signed server cert (PEM, DER or PFX) |
| `--sni <name>` | host | certificate name to verify |
| `--verbose` | | debug log (play mode also prints every snapshot) |
| `--auto-reconnect` | `true` | automatic reconnection after an unexpected disconnect |
| `--request-timeout` | `10000` | ms to wait for a reply (LoginRes, MatchRes, ...) |
| `--auto-ready` | `true` | send `ReadyReq` automatically when a room is waiting for ready-up |
| `--latency <ms>` | `0` | simulate this round-trip time inside the client (half on send, half on receive, order preserved) |
| `--alt-port <port>` | `0` | second gateway port: reconnects alternate alternate/primary/alternate..., so the session token is exercised across gateway processes |

## Commands

### selftest (no server)
39 cases: encode/decode round trip for every message (including `SessionResetMsg`), frame parser
with split and merged frames, documented byte sizes.
```bash
dotnet run --project ArenaTestClient -- selftest
```

### play (interactive, one player)
```bash
dotnet run --project ArenaTestClient -- play --user alice --pass pw
dotnet run --project ArenaTestClient -- play --user alice --pass pw --tls false --port 7777
```
After the login the client shows the image advertisements, the news and the main page of the
[player portal](../docs/portal.md). A console cannot draw pictures: they are saved to `--cache-dir` (default: temp
directory) and opened in the system's picture viewer with `--open-ads`. Other switches: `--ad-seconds 3`,
`--app-version 1.0.0` (compared with the published versions), `--portal false`.

Portal commands: `ads`, `news [id]`, `rewards`, `stats`, `profile [nickname|email|birthday <value>]`,
`feedback [<category> <title> | <message>]`, `files [id]`, `update [download]`.

Then type:
```
match 2            queue for a 1v1 (2 | 4 | 8)
ready              send ReadyReq by hand (needed only with --auto-ready false)
cancel             leave the queue
move 60 30         walk to x,y
attack 7           chase and auto-attack unit 7
skill 7            cast the skill on unit 7       |  skill 60 30   cast at a point
stop               clear orders
status             state, room, my hero, base hp, rtt, reconnect count
units              dump every unit of the last snapshot
ping               measure RTT
drop               reset the socket like a 3G drop; the client reconnects on its own
blackhole on|off   stop sending Ping so the server's heartbeat timeout kicks us; then reconnect
leave              surrender / leave the room (prints the server's RoomLeft reply)
logout | login | reconnect | help | quit
```
Every server event (RoomEnter, RoomReady, BattleStart, BattleEvent, BattleEnd, Kick, Error, RoomPlayerStatus,
state changes, connection lost/reconnected) is printed on one line as it arrives.

Ready-up flow: after `RoomEnter` (phase Waiting) each human sends `ReadyReq`; the server answers
every ready change with `RoomReady(slot, ready, readyCount, needed)` and sends `BattleStart` once all
humans are ready or `ready_timeout_sec` (server default 15 s) passes. With the default
`--auto-ready true` the client sends `ReadyReq` by itself as soon as `RoomEnter` arrives.

### bots (load and behaviour)
```bash
# 10 bots, 1v1 rooms, 2 minutes
dotnet run --project ArenaTestClient -c Release -- bots --count 10 --room 2 --duration 120

# 5000 bots, 4v4, ramp 500 connections/s, 2% of bots drop their socket every second
ulimit -n 65535
dotnet run --project ArenaTestClient -c Release -- bots --count 5000 --room 8 --ramp-per-sec 500 --chaos 0.02 --duration 600

# second process with different user names
dotnet run --project ArenaTestClient -c Release -- bots --count 5000 --start 5000 --prefix bot
```
Options: `--count N` `--room 2|4|8` `--prefix bot` `--pass pw` `--ramp-per-sec 200`
`--duration 120` (0 = forever) `--chaos 0.0` (probability per bot per second of a hard drop)
`--input-hz 2` `--start 0` (first bot index).

Each bot: login `{prefix}{i}` → MatchReq → in battle run a small AI (attack nearest enemy within 12,
skill when ready, otherwise walk to the enemy base) → after BattleEnd wait 1 s → MatchReq again.
A summary line is printed every 5 s and at the end:
```
14:02:10 [   2480 snap/s] bots=500 connected=500 loggedIn=500 matching=0 inRoom=0 inBattle=500 reconnects=37 crossGatewayReconnects=0 disconnects=37 kicks=0 sessionResets=0 errors=0 loginFail=0 connFail=0 battlesDone=12 avgRtt=1.3ms
```
`sessionResets` counts `SessionReset` frames (a cluster lobby restarted while the bots were connected);
each one is answered with `ReconnectReq` on the same socket and counted in `reconnects` as well.

### scenario (server-logic tests)
```bash
dotnet run --project ArenaTestClient -- scenario                 # ~30-60 s
dotnet run --project ArenaTestClient -- scenario --long          # also waits for a full battle to end
dotnet run --project ArenaTestClient -- scenario --tls false --port 7777 --verbose
dotnet run --project ArenaTestClient -- scenario --latency 150                      # same suite "on 3G"
dotnet run --project ArenaTestClient -- scenario --ready-timeout 3                  # server started with --ready_timeout_sec=3
```
Exit code 0 when every case passes, 1 otherwise. Cases: login_ok, login_bad_password,
duplicate_login_kicks_old, ping_pong, match_invalid_size, match_cancel, match_2_and_battle_start,
input_moves_hero, reconnect_restores_battle, reconnect_bad_token, leave_room_returns_to_lobby,
ready_timeout_starts_anyway (only with `--ready-timeout <sec>`, matching the server's `ready_timeout_sec`),
battle_ends_by_timeout_or_base (`--long` only). Case match_2_and_battle_start also checks that both
clients see `RoomReady` for both slots and that `BattleStart` follows within ~2 s of the last ready. User names get a time stamp suffix, so the suite
can be rerun against the same server; it needs `auto_register=true` on the server.

### Leaving a room
`LeaveRoomAsync()` sends `LeaveRoom` and awaits `RoomLeft(roomId, result)`; only on `Ok` the client
clears its room/battle caches and goes to Lobby. After that (and after `BattleEnd`) any snapshot,
battle event, RoomReady or RoomPlayerStatus that still arrives for the old room is ignored, so late
frames (for example under `--latency`) cannot flip the state back to InBattle.

### Cluster / gateway testing
With `--alt-port 7778` (a second gateway process of the same cluster) every reconnect attempt
alternates between the alternate and the primary port, starting with the alternate. `GameClient.CurrentPort`
tells which one is in use, `CrossGatewayReconnects` counts reconnects that landed on the alternate.
Scenario case `reconnect_restores_battle` then reconnects through the alternate gateway and asserts
the same room/battle is restored; `bots --chaos` reconnect through the alternate every other time and
report `crossGatewayReconnects` in the summary line.

Lobby restart: when the cluster's lobby comes back after a restart the gateway sends `SessionReset`
instead of closing the socket. `GameClient` answers with `ReconnectReq(accountId, token)` on the same
connection (`ResumeSessionAsync`; `LoginReq` fallback on `InvalidToken`/`TokenExpired` when the
credentials are known, otherwise the socket is closed and the normal reconnect loop runs), raises
`Reconnected` on success and counts the frame in `SessionResets` (event `SessionReset`). Battles
continue meanwhile; nothing is replayed when the resume happens on the same connection.

### RTT reporting
Every `Ping` carries `lastRttMs`, the client's smoothed round-trip time from the previous Pongs
(0 until the first Pong). The server aggregates it for the dashboard. `GameClient.RttMs` holds the
same value; `status` in play mode and `avgRtt` in the bots summary print it. With `--latency 150`
you should see roughly 150 ms plus the real network time.

## Using the library in your own tool

```csharp
var client = new GameClient(new GameClientOptions { Host = "10.0.0.5", Port = 7777, UseTls = true, Insecure = true, Name = "me" });
client.RoomEntered   += r => Console.WriteLine(r);
client.SnapshotReceived += s => { /* read s.Units, client.MyHero, client.MySlot */ };
client.BattleEnded   += e => Console.WriteLine(e);
var login = await client.LoginAsync("alice", "pw");          // Ok -> client.State == Lobby
var match = await client.MatchAsync(2);                      // -> Matching, then RoomEnter/BattleStart arrive as events
client.RoomReady     += r => Console.WriteLine(r);           // ready-up progress; client.MyReady, client.Room.Players[i].Ready
await client.ReadyAsync();                                   // only if Options.AutoReady == false
client.Move(60, 30); client.Attack(unitId); client.Skill(unitId);
client.HardDrop();                                           // simulate a drop; auto reconnect uses ReconnectReq(accountId, token)
client.SessionReset  += m => Console.WriteLine(m);           // lobby restarted behind the gateway; the client resumes on the same socket
client.Reconnected   += () => Console.WriteLine($"resumed, reconnects={client.Reconnects} sessionResets={client.SessionResets}");
await client.DisposeAsync();
```
Events are raised on thread-pool threads; keep handlers short. See `docs/modules/client.md`.
