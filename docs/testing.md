# Testing

Three layers: C++ unit tests for the building blocks and the battle simulation, the C# scenario
suite for end-to-end server logic over TLS, and C# bots for load and reconnection behaviour.
Client-side details: [testing-client.md](testing-client.md).

## C++ unit tests (`arena_tests`, 51 cases)

```bash
cmake --build --preset linux-release
./build/linux-release/bin/arena_tests            # all
./build/linux-release/bin/arena_tests battle     # substring filter
ctest --preset linux-release --output-on-failure
```

Harness: `server/tests/TestHarness.h` (`TEST`, `CHECK`, `CHECK_EQ`, `CHECK_NEAR`), no dependencies.
Cases live in `CoreTests.cpp`, `ProtoTests.cpp`, `GameTests.cpp`, `ClusterTests.cpp`, `MonitorTests.cpp` and `WebTests.cpp` (embedded page, `web_root` serving, path validation)
(host metric parsers, a live `HostMetrics::sample()` smoke test, `MetricsHistory` downsampling and JSON).

| Test | Verifies |
|---|---|
| `sha256_known_vectors` | SHA-256 standard vectors incl. the two-block padding case; salted hashes differ per salt |
| `random_token_unique` | unique 32-hex tokens; deterministic `Rng`; `unit()` in [0,1) |
| `config_parse_and_override` | comments, trailing `;`, bad lines reported, `--key=value` overrides, `ServerSettings` mapping |
| `threadpool_runs_all_tasks` | 1000 tasks executed, `completed()` counter, drain on stop |
| `strand_serializes_and_orders` | 5000 posts on an 8-thread pool run strictly one at a time, in order |
| `scheduler_once_repeat_cancel` | one-shot once, repeat at interval, cancel before and after firing |
| `battle_worker_pool_pins_and_balances` | `leastLoaded()` picks the lowest index on ties then balances by room count; tasks submitted to a worker run on that worker's thread |
| `matchmaker_groups_and_bot_fill` | size validation, full groups per size in queue order, `stillWaiting` filter, bot fill after `botFillSec`, `remove`/`contains` |
| `battle_setup_and_snapshot` | bases and heroes created, base hp 3000 for 2 players, spawn sides, bases first in the snapshot |
| `battle_move_order` | 8 units/s movement, arrival stops the hero, NaN rejected |
| `battle_attack_kill_level_respawn` | chase, defender's first-hit advantage, kill/level-up events, +60 hp heal, respawn after 5 s |
| `battle_skill_walks_into_range` | a skill on an out-of-range target sets `pendingSkill`, the hero walks in and `SkillCast` fires when within 10 units |
| `battle_base_destroyed_ends_game` | base kill ends the battle with the right winner and `BaseDamaged` events |
| `battle_time_limit_winner_by_base_hp` | `maxDurationSec` ends the battle; equal base hp = draw |
| `battle_creeps_spawn_and_march` | wave size `roomSize/2 + 1` per team; creeps advance toward the enemy base |
| `battle_bots_finish_a_game_deterministically` | a 2v2 bot game ends; same seed gives the same length and winner |
| `battle_disconnected_hero_idles` | `setDisconnected` clears orders and sets the snapshot flag |
| `account_store_create_verify_persist` | username validation, create/duplicate, verify, save and reload (file backend) |
| `bytestream_roundtrip` | little-endian layout, every scalar type, strings, over-read detection |
| `messages_roundtrip` | encode/decode of the main messages, snapshot size `11 + 23 x units`, truncated body fails |
| `ping_optional_rtt_field` | a legacy 4-byte `Ping` decodes with `lastRttMs = 0`; the new one is 6 bytes and round-trips |
| `frame_parser_split_and_merged` | byte-by-byte and merged frames, msgId 0 rejected |
| `mesh_room_adopt_roundtrip` | `RoomAdopt` (roster with a gateway member and a bot) through `meshPack` + `MeshParser`, `RoomAdoptDone` round trip, `SessionReset` frame is `4 + 2 + len(message)` bytes with id 16 |
| `lobby_restart_adopts_rooms_and_releases_lost_seats` | a `Lobby` with a fake `RemoteBattleHost`: registry rows restore seats (`InBattle`/`InRoom` keep `roomId`, `restoredOwner`/`restoredConnId`; `Matching` becomes `Lobby`); `adoptRoom` links the seat and is idempotent; `nodeReported` releases seats in rooms the node did not list; a row arriving after the report is released at once; a queued result for an unknown room releases its players; `releaseStaleRestored` honours the wait; a finished adopted room frees the room and the player; `terminateAll(localOnly)` sends no `RoomTerminate`, `terminateAll()` does |

`PortalTests.cpp` (21 cases) covers the portal: JSON and calendar, HTTP ranges, each reward rule with a clock
the test moves (30 and 60 day streaks, missed days, leap-day birthdays, repeated and simultaneous sign-ins,
the same battle twice), a journal torn by a crash, and the HTTP API: access rules, password guessing, bans,
uploads, start sequence, app updates, feedback, statistics.

These cases use the file backend. To run them on MySQL, name an empty database; its name must contain
`test`, because the tests **drop** its `portal_*` and `accounts` tables:

```bash
ARENA_TEST_MYSQL=127.0.0.1:3306:user:password:arena_test ./build/linux-release/bin/arena_tests
```

The other parts of the MySQL backend are not unit-tested; see the manual procedure below.

## C# selftest (no server)

```bash
cd client && dotnet run --project ArenaTestClient -c Release -- selftest
```

39 cases: round-trips every message type (including `SessionResetMsg`) through the C# codec,
re-encodes byte-identically, checks the little-endian layout, frame header, split/merged frames and
the documented sizes. Because the C++ tests check the same sizes, the two codecs are verified against
each other.

## C# scenario suite (server logic)

```bash
./build/linux-release/bin/gameserver                 # auto_register=true, file storage
cd client && dotnet run --project ArenaTestClient -c Release -- scenario --host 127.0.0.1 --port 7777
dotnet run --project ArenaTestClient -c Release -- scenario --latency 150     # same, with 150 ms simulated RTT
```

| Case | Server behaviour under test |
|---|---|
| `portal_daily_reward_after_login` | `PortalInfo`, `RewardNotice`, amount within the limits, second login of the day not paid |
| `portal_profile_and_feedback` | profile, birthday reward and lock, feedback, new token after a reconnect |
| `portal_winner_reward` | a won battle pays the victory reward (needs `match_bot_fill_sec`; use `--battle_max_sec=40` to keep it short) |
| `portal_admin_ban_rewards_releases` | with `--admin-pass`: upload a version, update with checksum and resume, ban ends the session and blocks the login |
| `login_ok` | auto-register through the repository, `LoginRes(Ok)` with token, state Lobby |
| `login_bad_password` | `InvalidCredentials` |
| `duplicate_login_kicks_old` | first connection receives `Kick(DuplicateLogin)` and is closed; second stays |
| `ping_pong` | `Pong` echoes `clientTimeMs` |
| `match_invalid_size` | `MatchReq(3)` -> `InvalidParameter` |
| `match_cancel` | Lobby -> Matching -> Lobby, double match -> `InvalidState` |
| `match_2_and_battle_start` | two clients matched, different slots/teams, `RoomEnter`, ready-up (auto-ready), `BattleStart`, `Running` snapshot with 2 heroes + 2 bases |
| `input_moves_hero` | `Move` changes the hero position in the right direction |
| `reconnect_restores_battle` | hard drop, `ReconnectReq` -> `Ok/InBattle`, `RoomEnter` + `BattleStart` + snapshot replayed, other client sees `RoomPlayerStatus` 0 then 1 |
| `reconnect_bad_token` | `InvalidToken` |
| `leave_room_returns_to_lobby` | `LeaveRoom` then `MatchReq` succeeds |
| `battle_ends_by_timeout_or_base` (`--long`) | `BattleEnd` arrives; quick check against `--battle_max_sec=40` |

Run the suite against both storage backends (`--db_type=file` and `--db_type=mysql`); the cases
are the same.

## MySQL backend procedure

```bash
# 1. database (once); default credentials arena/arena from tools/schema.sql, change them for anything but a test box
mysql -u root -p < tools/schema.sql
# 2. server
./build/linux-release/bin/gameserver --db_type=mysql --mysql_host=127.0.0.1 --mysql_user=arena --mysql_password=arena --mysql_database=arena
#    expect: "storage: mysql://arena@127.0.0.1:3306/arena (0 accounts)"
# 3. logic
cd client && dotnet run --project ArenaTestClient -c Release -- scenario
# 4. verify rows
mysql -u arena -parena arena -e "SELECT id, username, wins, losses, battles, last_login_ms FROM accounts ORDER BY id DESC LIMIT 5;
                                  SELECT * FROM battles ORDER BY id DESC LIMIT 3;
                                  SELECT * FROM battle_players ORDER BY battle_id DESC LIMIT 8;"
# 5. outage behaviour: stop mysqld while bots are running; dashboard Storage tile shows pending/errors,
#    logins return InternalError; start mysqld; the next queries reconnect (dbReconnects on /api/stats)
# 6. startup failure: wrong password -> "startup failed: mysql connect: Access denied", exit code 1
```

Checks to make: one `battles` row and `room_size` `battle_players` rows per finished battle (bots
included with `is_bot = 1`), `accounts.battles` incremented for humans, `wins`/`losses` untouched for
a draw, `last_login_ms` updated at every login.

## Load and reconnection test (bots)

```bash
ulimit -n 200000
cd client
dotnet run --project ArenaTestClient -c Release --no-build -- bots \
   --host 127.0.0.1 --port 7777 --count 5000 --room 4 --ramp-per-sec 500 \
   --duration 150 --chaos 0.01 --input-hz 2 --prefix lt
# meanwhile
watch -n 2 'curl -s http://127.0.0.1:8080/api/stats'
```

Result obtained **with the previous build** (rooms as strands on a shared 8-thread pool, no storage
layer; `io_threads=4 worker_threads=8`, TLS on, 32-core development machine): 5000 TLS connections,
1250 rooms running, 2641 chaos reconnects all accepted, 0 protocol errors, 0 timeouts, 0 send-buffer
overflows, about 86 % of one core and 106 MB RSS, max tick 1.2 ms. The current build (pinned battle
workers, asynchronous storage, ready-up) has not been re-measured yet; repeat the command above with
`--db_type=file` and `--db_type=mysql` and record `battleWorkers[]`, `tickTimeUsMax`, `dbPending` and
`rttAvgMs` from `/api/stats` before quoting numbers for it.

For 10000 clients run two bot processes with `--start 5000` on the second. `--chaos` makes each bot
drop its socket with the given probability per second (hard reset), back off, `ReconnectReq`, and
verify it lands back `InBattle` in the same room.

## Cluster tests

Start the five-node test cluster and run the same suites through a gateway:

```bash
tools/run_cluster.sh start                       # lobby, battle-1, battle-2, gateway-1 (:7777), gateway-2 (:7778)
cd client
dotnet run --project ArenaTestClient -c Release -- scenario --port 7777          # via gateway-1: all cases pass
dotnet run --project ArenaTestClient -c Release -- scenario --port 7779          # via the lobby's direct port
# 10k clients across two gateways, 4v4 rooms spread over two battle nodes
ulimit -n 200000
dotnet run --project ArenaTestClient -c Release --no-build -- bots --port 7777 --count 5000 --room 8 --ramp-per-sec 500 --duration 180 --prefix ga &
dotnet run --project ArenaTestClient -c Release --no-build -- bots --port 7778 --count 5000 --room 8 --ramp-per-sec 500 --duration 180 --prefix gb --start 5000
watch -n 2 'curl -s http://127.0.0.1:8080/api/nodes; curl -s http://127.0.0.1:8084/api/stats; curl -s http://127.0.0.1:8082/api/stats'
tools/run_cluster.sh stop
```

Result on the development machine (loopback, TLS on the gateways, file storage): 10000 connected
clients (5000 per gateway), 1244 eight-player rooms at the sampled instant split 622/622 over the two
battle nodes, `inputsDropped` 0 on both battle nodes, `droppedNoRoute`/`droppedNoLobby` 0 on both
gateways, `meshLinkDrops` 0, `sendBufferOverflows` 0, gateway RSS about 90 MB each, battle node RSS
about 17 MB each. The scenario suite passes unchanged through a gateway, including
`reconnect_restores_battle` (the client's new socket lands on the same gateway; the lobby rebinds the
new `connId` and the battle node receives `RoomMemberSession`).

Failure tests (run with bots in battle, observe the dashboards and logs):

| Test | Command | Expected (verified on the dev cluster) |
|---|---|---|
| gateway crash | `kill -9 $(cat build/cluster/gateway-2.pid)` | lobby log `gateway gateway-2 left, N sessions dropped`; battle nodes `owner gateway-2 down, N members disconnected`; rooms keep running with the other members; bots pointed at 7777 are unaffected. Restart with the same `run_cluster.sh start_node` line and reconnecting clients resume their battles |
| battle node crash | `kill -9 $(cat build/cluster/battle-1.pid)` | lobby log `battle node battle-1 down: N rooms lost`; those clients receive `BattleEnd(ServerStop, draw)` and are back in `Lobby`; `battlesFinished` grows by N with no new `battles` rows; gateways log `routes cleared`; new rooms all go to battle-2; after restarting battle-1 it reappears in `/api/nodes` and receives new rooms |
| lobby restart (MySQL) | `tools/run_cluster.sh restart lobby` (SIGINT, wait for exit, relaunch with the same args) while bots are in battle | old lobby log `lobby shutdown: keeping N rooms on battle nodes and M gateway sessions for the next incarnation`; new lobby log `session registry: restored N sessions, K seated in rooms on battle nodes` (K = N when every client was in a battle), one `adopted room` line per room and `battle node battle-k reported its rooms`; battle nodes log `reported N hosted rooms to lobby lobby and flushed K queued results`; gateways log `lobby lobby is up` and `asked N clients to resume their sessions`; `reconnectsOk` grows by the client count, `loginsOk`, `reconnectsFailed` and `Kick` counts do not move; bots stay `connected`/`inBattle` with `sessionResets` and `reconnects` equal to the bot count and `kicks=0 disconnects=0`; the adopted battles end normally later (`BattleEnd`, new `battles` rows) |
| lobby down longer than the graces | stop the lobby, wait > 5 s (> 10 s for the battle nodes) | gateways kick all clients with "lobby unavailable" after 5 s; `droppedNoLobby` counts requests made meanwhile; battle nodes terminate rooms after 10 s (`terminating N rooms`) and keep the `RoomFinished` frames queued (`resultsPending` on their dashboard) until a lobby connects; the new lobby records them (`room X (previous lobby incarnation) finished on its battle node`) and releases restored seats whose room is gone |
| mesh blip | `iptables` drop of port 7800 for 10 s | pings stop; after 20 s idle the links close and the rows above apply; shorter blips are invisible. A blip on a battle-node link makes the node re-send `RoomAdopt` for every room; the lobby ignores the ones it knows |

Lobby restart, measured on the development machine (MySQL storage, lobby + 2 battle nodes + 2
gateways, 200 bots through gateway-1 in 50 rooms of 4, `--battle_max_sec=90`): the lobby was down
2.4 s; the new lobby restored 200 sessions and adopted 50 rooms (25 per battle node); the gateways
asked 200 clients to resume; 200 reconnects ok, 0 failed, 0 kicks, 0 client disconnects, 0 rooms
terminated; the bots stayed `connected=200 inBattle=200` throughout with `sessionResets=200` and
`reconnects=200`; the 50 adopted battles ended with `TimeLimit`, added 50 `battles` rows, and the
bots re-matched. Keeping the lobby down past the graces reproduced the old behaviour (kicks with
"lobby unavailable", rooms terminated after 10 s).

## Latency test (netem or `--latency`)

```bash
sudo tc qdisc add dev lo root netem delay 75ms 15ms     # 150 ms RTT +-15 ms, needs root
dotnet run --project ArenaTestClient -c Release -- scenario
dotnet run --project ArenaTestClient -c Release -- bots --count 500 --room 4 --chaos 0.02 --duration 120
sudo tc qdisc del dev lo root
# without root: the client delays frames itself
dotnet run --project ArenaTestClient -c Release -- scenario --latency 150
```

Expect: the dashboard "Client RTT" tile near 150 ms, the scenario suite still green, and in `play`
mode a `skill <id>` on a distant enemy makes the hero walk in and cast (`SkillCast` event) instead of
doing nothing. Details: [latency.md](latency.md).

## Manual reconnection testing (play mode)

```bash
./gameserver --match_bot_fill_sec=5 --ready_timeout_sec=0 --battle_max_sec=180
dotnet run --project ArenaTestClient -c Release -- play --user me --pass pw --latency 150
> match 2
> status
> drop                 # socket reset; watch "reconnected after N attempt(s)" and the replayed RoomEnter/BattleStart
> blackhole on         # stop sending Ping: after heartbeat_timeout_sec the server closes "idle timeout"
> blackhole off        # client reconnects with its token
> leave
```

## Windows checks done without a Windows machine

```bash
cmake -S . -B build/mingw-check -G Ninja -DCMAKE_TOOLCHAIN_FILE=tools/toolchain-mingw64.cmake -DARENA_ENABLE_TLS=OFF -DARENA_ENABLE_MYSQL=OFF
cmake --build build/mingw-check -j
wine build/mingw-check/bin/arena_tests.exe
```

This compiles the `_WIN32` branches (Winsock2, `WSAPoll`, UDP wakeup, `SO_EXCLUSIVEADDRUSE`,
`localtime_s`, console handler) and runs all 30 unit tests (cluster, monitor and web tests included) under wine; `gameserver.exe` itself also
runs under wine with the bundled LibreSSL and MariaDB Connector/C and passes the C# scenario suite over TLS.

Still to verify on real Windows with Visual Studio 2022:

* MSVC build of all targets with `/W4 /permissive-`.
* MSVC compile of the bundled LibreSSL and MariaDB Connector/C (`third_party/`; both are supported
  upstream on MSVC, verified here only through the mingw-w64 cross-build), TLS handshakes with the
  C# client and the scenario suite against a MySQL instance from the MSVC binary.
* The optional `windows-vs2022-systemlibs` preset (installed OpenSSL via vcpkg or `OPENSSL_ROOT_DIR`,
  MySQL Connector/C via `MYSQL_ROOT_DIR`, DLLs next to the exe).
* `WSAPoll` under load (hundreds to a few thousand sockets).
* Ctrl-C shutdown (`SetConsoleCtrlHandler`) and `AccountStore::save` rename-or-copy on Windows.
* The C# client built and run from Visual Studio against both a Windows and a Linux server.
* A mixed cluster (Windows gateway, Linux lobby/battle nodes): the mesh protocol is byte-order neutral,
  but it has only been run Linux-to-Linux so far.
