# Testing the server with the C# client

All commands run from `client/`. Add `--tls false` whenever the server runs with
`tls_enabled=false`; add `--host/--port` for a remote server.

## 1. Offline protocol check

```bash
dotnet run --project ArenaTestClient -c Release -- selftest
```
Expected: every line `[PASS]`, final `== 39 passed, 0 failed ==`, exit code 0.
A failure here means the C# codec no longer matches `docs/protocol.md`; fix before touching the server.

## 2. Server-logic scenario suite

Start the server (defaults: port 7777, TLS on, `auto_register=true`, `battle_countdown_sec=3`), then:

```bash
dotnet run --project ArenaTestClient -c Release -- scenario
dotnet run --project ArenaTestClient -c Release -- scenario --long            # waits for a complete battle (<= battle_max_sec)
dotnet run --project ArenaTestClient -c Release -- scenario --latency 150     # every frame delayed 75 ms each way (3G-like)
dotnet run --project ArenaTestClient -c Release -- scenario --ready-timeout 3 # server started with --ready_timeout_sec=3
```

| Case | What it proves on the server |
|---|---|
| login_ok | account auto-registration, token issued, state Lobby |
| login_bad_password | password check |
| duplicate_login_kicks_old | second login kicks the first connection with `Kick(DuplicateLogin)`; new one keeps working |
| ping_pong | heartbeat echo (same `clientTimeMs`, plausible server time) |
| match_invalid_size | `MatchReq(3)` rejected with `InvalidParameter` |
| match_cancel | Lobby → Matching → Lobby transitions; double `MatchReq` rejected with `InvalidState` |
| match_2_and_battle_start | two players matched into one room (phase Waiting), different slots and teams; both receive `RoomReady` for both slots (`needed = 2`, final `readyCount = 2`); `BattleStart` arrives after both ready and within ~2 s (+ `--latency`) of the last ready, not after the 15 s timeout; running snapshot with 2 heroes + 2 bases |
| input_moves_hero | `Move` input is applied by the simulation (hero x approaches the target) |
| reconnect_restores_battle | hard drop → other player sees `RoomPlayerStatus(connected=0)` → `ReconnectReq` → `Ok/InBattle/same room`, `RoomEnter`+`BattleStart`+snapshot re-sent, other player sees `connected=1`. With `--alt-port <port>` the reconnect goes through that second gateway (printed) and the restore must still succeed |
| reconnect_bad_token | wrong token → `InvalidToken`; right token still works |
| leave_room_returns_to_lobby | `LeaveRoom` during battle → `RoomLeft(Ok, same roomId)`; leaver is in Lobby and stays there even when late frames arrive (`--latency`), can match again; second `LeaveRoom` → `InvalidState`; battle continues for the other, leaver's hero flagged disconnected |
| ready_timeout_starts_anyway (`--ready-timeout N`) | two clients with `AutoReady=false` match and never send `ReadyReq`; `BattleStart` still arrives between N−1 s and N+3 s after `RoomEnter`, then a running snapshot follows. Start the server with the same `ready_timeout_sec` (e.g. 3) so the case stays short |
| battle_ends_by_timeout_or_base (`--long`) | both heroes fight with the bot AI until `BattleEnd` (base destroyed or time limit); both players back in Lobby |

Reading the output: `[PASS] name (ms)`, `[FAIL] name -- reason`, `[SKIP] name -- why`.
Exit code 1 if anything failed. Rerunning is safe: user names carry a time stamp.
Add `--verbose` to print exception stacks and client debug logs.

## 3. Interactive poking

```bash
dotnet run --project ArenaTestClient -c Release -- play --user alice --pass pw
```
Typical session for a single tester (server with `match_bot_fill_sec=5` fills the room with bots):
```
match 2
# ... RoomEnter (Waiting); with the default --auto-ready true a ReadyReq is sent for you and RoomReady lines appear
# with --auto-ready false type:  ready
# ... RoomEnter, BattleStart, state InBattle
status
units
attack 2
drop                 # watch "connection lost" then "reconnected", RoomEnter/BattleStart again
blackhole on         # stop pings; after heartbeat_timeout_sec the server closes us; reconnect follows
```

Simulating a slow link: add `--latency 150` to any command. Each frame is held 75 ms before it is
written and 75 ms before it is dispatched; `status` then shows `rtt≈150ms`, and the server's
dashboard shows the same value because every Ping reports `lastRttMs`.

## 3b. Gateway cluster
Start two gateway processes (e.g. ports 7777 and 7778) in front of the same game/lobby tier, then:
```bash
dotnet run --project ArenaTestClient -c Release -- scenario --port 7777 --alt-port 7778
dotnet run --project ArenaTestClient -c Release -- bots --count 500 --chaos 0.05 --port 7777 --alt-port 7778 --duration 300
```
`crossGatewayReconnects` in the bots summary should be about half of `reconnects`; a value stuck at 0
with `reconnects` growing means the alternate gateway refuses the tokens.

Lobby restart: with bots in battle run `tools/run_cluster.sh restart lobby` (from the repository root).
Each bot receives one `SessionReset` and resumes on its open socket, so `sessionResets` and
`reconnects` grow by the bot count while `kicks`, `disconnects` and `connFail` stay 0 and
`connected`/`inBattle` do not dip. A `disconnects` increase means the resume failed (`ReconnectRes`
other than `Ok`/`InvalidToken`/`TokenExpired`) and the client fell back to the reconnect loop.

## 4. Load test

```bash
ulimit -n 65535                       # Linux: one fd per bot
dotnet run --project ArenaTestClient -c Release -- bots --count 1000 --room 2 --ramp-per-sec 300 --duration 300
dotnet run --project ArenaTestClient -c Release -- bots --count 5000 --room 8 --ramp-per-sec 500 --chaos 0.02 --duration 600
```
What to look at in the 5-second summary line:

* `connected` / `loggedIn` should reach `bots` and stay there (chaos makes them dip briefly).
* `inBattle` should be most of the bots once rooms are full; `matching` stays low unless the
  count is not divisible by the room size (the remainder waits forever, or until bot fill).
* `reconnects` should track `disconnects` when `--chaos` is on; `kicks`, `errors`, `connFail`,
  `loginFail` should stay 0.
* `sessionResets` stays 0 unless the lobby of a cluster was restarted; then it equals the bot count
  and `reconnects` grows by the same amount without any `disconnects`.
* `snap/s` ≈ `inBattle × (1000 / tick_ms) / snapshot_every_ticks` (5 per bot per second with defaults).
* `avgRtt` on localhost is a few ms (or `--latency` plus a few ms); growth means the server's I/O threads or worker pool are saturated. The same number reaches the server inside every Ping (`lastRttMs`).
* `inRoom` should be transient: with AutoReady every bot is ready at once, so rooms start after the countdown (3 s); a persistent `inRoom` count means ready-up is stuck (check `ready_timeout_sec`).
* `battlesDone` increases as battles end (2 to 10 minutes each).

For 10 000 bots on one machine run two processes with `--count 5000` and `--start 0` / `--start 5000`
(different user names), or raise the thread pool with `DOTNET_ThreadPool_MinThreads`.
Watch the server dashboard (`http://<server>:8080`) at the same time.
