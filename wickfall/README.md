# Wickfall

A C++20 backend for an eight-player auto-battler, with a Unity client package. A
game coordinator handles everything around a match; a fleet of match servers runs
the matches. The bundled game has 60 heroes, 22 traits and 50 items
([list](docs/heroes-and-items.md)); names, designs and numbers are original and there
to be replaced.

```
 Unity client ──── login, party, lobby, queue ────► GAME COORDINATOR
      │            ◄─── shared objects ────               │
      │                                    allocate match │ ▲ results,
      │                                                   ▼ │ heartbeats
      └────────── ticket for one seat ───────────► MATCH SERVERS (per region)
                  ◄─── snapshots, events, result ───
```

## Guides

- [Glossary](docs/glossary.md): what is a coordinator, a roster, a strand?
- [System architecture](docs/architecture.md): how it is divided, and why
- [Protocol](docs/protocol.md): every message and error code
- [Synchronization](docs/synchronization.md): how all clients of a match stay in step
- [Unstable connections](docs/unstable-connections.md): 3G, tunnels, changing networks
- [Going live](docs/going-live.md): encryption, operators, maintenance, backups, alarms
- [Replays](docs/replays.md): watching finished matches again, and the file format
- [Every module](docs/README.md): what it does, its rules and limits, and how to change it
- [Tools and tests](docs/tools-and-tests.md): building, testing, measuring, balancing

## Run it

Needs CMake, a C++20 compiler and OpenSSL; Boost is included, and
[no network is needed](docs/tools-and-tests.md#building-offline). The tests also use
GoogleTest, Python 3 and, for the Unity client's code, .NET 8.

```sh
cmake -S . -B build && cmake --build build -j 8
ctest --test-dir build -j 5 --output-on-failure

export WICKFALL_NODE_SECRET=$(openssl rand -hex 16)   # same for every process
./build/wickfall_coordinator &
./build/wickfall_matchserver --node node-1 --region local --port 7100 &
./build/wickfall_matchserver --node node-2 --region local --port 7101 &
```

An unknown option prints the full list. Everything listens on 127.0.0.1 unless told
otherwise; on a match server, `--public-host` is the address players are sent.
For the client, see [the Unity package](unity/com.wickfall.client/README.md).

To watch the servers in a browser, see [Monitor](docs/modules/coordinator/monitor.md).

| Tool | What for |
| --- | --- |
| `./build/wickfall_sim 500` | Bot-only matches: how long they run, how often each trait wins |
| `./build/wickfall_bench` | CPU time of a battle, a message, a match |
| `python3 tests/load.py build 300 20` | A real server with 300 matches of eight connected players at 20x speed |

## From login to rewards

| Step | Where |
| --- | --- |
| 1. The player authenticates through Steam | `authenticator`; the Unity package's Steam sample |
| 2. The client connects to the coordinator | `coordinator`, `session_manager` |
| 3. The player, or their party, joins the queue | `matchmaker`; `MatchmakingRequest` |
| 4. The matchmaker selects compatible players | `matchmaker` |
| 5. A lobby is created for them | `group_manager`, shared object `lobby` |
| 6. A dedicated server in their region is allocated | `server_allocation` |
| 7. Each player receives the address and a personal ticket | `MatchFound`, then `ServerConnectionInfo` |
| 8. The match server runs the match | `src/matchserver` |
| 9. It submits the result, until acknowledged | `match_server` |
| 10. Rating, rewards and progression are updated in one write | `ranking`, `progression`, `profile_store` |

The `workflow` scenario in `tests/e2e.py` walks through all ten and checks their order.

### Steam login

```sh
export WICKFALL_STEAM_KEY=...   # publisher Web API key: server only, never in the client
./build/wickfall_coordinator --auth steam --steam-app-id <your app id>
```

The client gets a ticket from Steam for the identity `wickfall`; the coordinator asks
Steam whose it is, over verified HTTPS, and never takes the client's word for it. If
Steam cannot be reached, logins fail with `auth_unavailable` and clients retry;
players already logged in are not affected. The default, `--auth dev`, lets anyone
create an account and is for development only.

Steam's documentation does not describe the reply to
[AuthenticateUserTicket](https://partner.steamgames.com/doc/webapi/ISteamUserAuth).
`SteamAuthenticator::interpret` expects `response.params` with `result` and `steamid`,
and refuses everything else. The tests use a stand-in for Steam, so try it once with
your own key and app id before relying on it.

### Rewards

`progression.cpp` holds the tables. Better places earn more XP and wax (the account's
currency); a new level adds a gift of wax; a match against only bots pays half. There
is nothing to spend wax on yet.

## Game coordinator (`src/coordinator`)

One process, one thread. It knows no game rules. `coordinator.cpp` takes requests
and connects the parts, which do not know each other.

| Part | File |
| --- | --- |
| Authentication | `authenticator` — Steam, or tokens for development |
| Session manager | `session_manager` — who is connected; survives short disconnects |
| Party manager, lobby manager | `group_manager` — parties of up to 4 queue and enter lobbies together; every match has a lobby |
| Matchmaking | `matchmaker` — by region and rating, widening while waiting; bots fill gaps |
| Player profile | `profile_store` — record, recent matches, leaderboard; journaled to a file |
| Ranking / MMR | `ranking` — Elo over the final standings, rank names |
| Rewards and progression | `progression` — account XP, levels, currency |
| Moderation | `moderation`, `operator` — bans, reports, notices, maintenance |
| Backups | `journal`, `backup` — copies of profiles every few hours |
| Replays | `replay_store` — recorded matches, for those who played in them |
| Monitor | `monitor`, `status`, `metrics` — a web page with load, matches and trouble, controls for operators, and numbers for alarms |
| Server allocation | `server_allocation`, `node_registry` — places matches, retries, recovers |
| Shared object cache | `shared_objects` — see below |

**Shared objects.** Anything lasting that a player should know (`profile`, `party`,
`lobby`, `queue`) is a versioned object with an audience. The coordinator
says what an object is now; the cache sends it to whoever needs it. Clients mirror
them and get the full set on login, so there is no state to rebuild after a dropped
connection.

## Match server (`src/matchserver`)

```
 network thread            worker pool, shared by all matches
 ┌───────────────────┐     ┌─────────────────────────────────────────────┐
 │ connections       │     │ match A ─ commands, phases, replication     │
 │ dispatcher:       │────►│ match B ─ ...                               │
 │  ticket + command │     │ combat instance 1  2  3  4  (of match A)    │
 │  validation       │◄────│ combat instance 1  2 ...    (of match B)    │
 └───────────────────┘     └─────────────────────────────────────────────┘
```

| Module | Responsibility | File |
| --- | --- | --- |
| Network manager | Send and receive messages, with size, rate, idle and backlog limits | `net/line_conn`, `matchserver/player_link` |
| Session manager | Player connections and reconnection, by ticket | `matchserver/session_manager` |
| Command validator | Purchases, movement and upgrades: well formed, then allowed | `matchserver/command_validator`, then `Match::act` |
| Round manager | Preparation, combat and result phases | `matchserver/match_runner` (clock), `game/match` (phases), `game/round_manager` (pairing, damage) |
| Economy manager | Oil, experience and income | `game/economy` |
| Hero pool manager | Shared unit availability and random selection | `game/pool`, `game/shop` |
| Board manager | Grid, unit positions and bench | `game/roster` |
| Combat engine | Simulate automatic battles | `combat/combat_instance` |
| AI engine | Target selection and ability decisions | `combat/combat_ai`, `combat/grid` (pathfinding) |
| Ability system | Spells, buffs, debuffs and cooldowns | `combat/ability_system`, `combat/status_effects` |
| Damage system | Damage, armor, healing and death | `combat/damage_system` |
| Replication manager | Synchronize game state | `matchserver/replication_manager`, `matchserver/game_json` |
| Spectator manager | Observe ongoing battles | `matchserver/spectator_manager` |
| Result manager | Placement and match results | `game/result_manager` |
| Replay recorder | Write the match down, to be [watched again](docs/replays.md) | `matchserver/replay_recorder` |

Each match runs on a strand: one task at a time, on whichever worker is free. So a
match needs no locks, and a few threads carry many matches. When a round's opponents
are drawn, its battles go to the pool as separate tasks on copied inputs, while the
match keeps answering its players. `--workers` sets the pool size (default: one per
core, minus one). A fault in one match voids that match and leaves the rest running.

### How a battle reaches the screen

Hybrid: the server decides, the client animates. Each battle is simulated in one go
when opponents are drawn, then told in pieces of three seconds, each sent one second
before it is needed. The Unity package fills in the movement between events.

| Approach | CPU per match | Sent to each player | Can a player know the end early? |
| --- | --- | --- | --- |
| All at once (`--battle-chunk-ms 0`) | 91 ms | 282 KB | Yes |
| **In pieces (default)** | 106 ms | 290 KB | No |
| Every 0.1 s, close to real time (`--battle-chunk-ms 100 --battle-lead-ms 0`) | 371 ms | 646 KB | No |

That is with 100 matches at 30x speed (`tests/load.py`), without recording replays, which adds
about 21 ms to each. The middle row keeps most of
the savings. It matters that the end stays secret,
because the shop is open during battles: a modified client could otherwise spend its
oil knowing the result. What does show is how long the round's longest battle lasts,
from the countdown in `ends_in_ms`. Offline matches are told all at once.

### Performance

Players decide, battles run by themselves. That shapes where the time goes:

- **Between decisions a match costs nothing.** There is no tick loop; a match wakes up
  for a request or when a phase ends.
- **Battles are simulated at once, not in real time,** in about 17 microseconds. The
  simulation jumps from one event to the next instead of stepping through every tick,
  and the 48-cell grid fits in one 64-bit word.
- **Most of the cost is talking to players.** Snapshots and battles are written
  straight to text (`net/json_writer.hpp`), and everything one request causes goes out
  in a single write.

Measured with `tests/load.py` on eight cores: about 130 ms of CPU per match of eight
connected players, nearly half of it in the operating system's network code and 21 ms for
recording the replay; 300 matches at
20x speed, as much work as 6000 real ones, kept the network thread 32% busy, with half
of all requests answered within 0.2 ms and 99% within 1 ms. Encryption adds about 18 ms
per match. That is over loopback, so measure again on your own machines. `--capacity` defaults to a
cautious 200 matches, because losing a server loses all of them.

### Watching battles

- **Players** can follow another seat's battles with `watch`, for example after they
  are out.
- **Anyone else** who is logged in can ask the coordinator to `spectate` a player and
  gets a ticket for that match. `--max-spectators` limits them per match; 0 turns
  spectating off.

Neither sees anything that opponents could not find out by scouting: boards, health
and battles, but never oil, shops or benches. When the player being watched is out,
the view moves to the leader. There is no delay and no permission to give; add both in
`Coordinator::spectate` if your game needs them.

### Why this threading model

| Model | Scales | |
| --- | --- | --- |
| A thread per player, battle or match | Poorly to moderately | Thousands of threads, nearly all of them waiting |
| **Worker pool and match actors** | Well | **What this server does** |
| Worker pool, ECS and job system | Best on paper | Would speed up the part that costs least |

Every match is an actor: it runs one task at a time on whichever worker is free, and
none at all while it waits for players or a timer. Measured with four workers:

- 5000 matches in preparation need five threads, 40 MB and no measurable CPU time.
- When all 5000 go into combat at the same instant, a request waits 0.03 ms (median),
  15 ms (99%), 28 ms at worst.

Battles need no locks either. A job gets copies of both crews and a seed, and its
result goes back through the match's own queue. Four jobs a round cost about 17% more
CPU than one job doing all four battles, but that is less than 1% of a match.

An ECS with a job system would make the simulation faster still. But all battles of a
match together take about 2 ms of its roughly 130 ms of CPU, so even an infinitely fast
engine would save less than 2%. It becomes worthwhile if battles grow to hundreds of units,
or for tools that simulate millions of them. What will be full first is the single
network thread, at about three times the load measured above. The answer to that is
another match server process.

## Simulation engine (`src/game`, `src/combat`)

No networking, clocks or threads. A match depends only on its seed and actions.

An ability needs full mana, its cooldown over, and its caster not silenced. It can
leave a side effect on everyone it touches: `haste`, `might` and `guard` help;
`slow`, `weaken`, `sunder` and `silence` hinder, besides `stun` and `venom`. Equal
kinds do not add up; the better one stays.

Round loop: `preparation` → `combat_init` (opponents drawn, battles simulated) →
`combat` (clients play the battle back) → `settlement` (damage, income,
elimination) → next round, or `finished`.

To run a different game, replace these two folders and adapt `match_runner`,
`command_validator` and `game_json`. The coordinator only assumes up to eight seats and a
final placement.

## Offline play

`src/offline` runs the same engine inside the client: one player against seven bots,
with the same messages as a match server but no server, account or rewards. It is a
native library with six C functions (`plugin.cpp`). The Unity package contains it for
64-bit Windows and Linux; build it for other platforms, and again after changing the
rules, with

```sh
cmake -S . -B build-plugin -DWICKFALL_PLUGIN_ONLY=ON   # needs only a compiler
cmake --build build-plugin --target unity_plugin       # builds it and copies it into the package
```

## When things fail

| Failure | Result |
| --- | --- |
| Player disconnects | They reconnect with the same ticket and are told the results they missed, even if the match has ended meanwhile. Unanswered actions are sent again and count once. Party and lobby are kept (`--session-grace-ms`), and for a shorter time the place in the queue (`--queue-grace-ms`) |
| The link dies without a word | The client notices after 12 seconds, or 3 if the phone has changed networks, and reconnects |
| Two match servers have the same name | The second is turned away until the first is gone |
| Match server refuses or does not answer | The match is offered to another server in the region |
| Match server dies | After `--node-grace-ms` its matches are void and ratings unchanged |
| Coordinator dies | Matches continue. Servers reconnect, hand back their matches, and resend results until acknowledged; each counts once. Parties, lobbies and the queue are lost |
| Steam cannot be reached | New logins fail and are retried by the client; everyone else carries on |
| Region is full | Players keep their place in the queue |
| SIGTERM to a match server | Takes no new matches, finishes and reports current ones, exits. A second signal quits at once |

## Protocol

One JSON object per line over TCP. The [protocol guide](docs/protocol.md) has every message with
recorded examples, all error codes, and the link between the servers.

## Before putting this on the internet

Follow the checklist in [Going live](docs/going-live.md). In short: `--auth steam`, a certificate, the node port on a
private network, backups on another disk, and an alarm that reaches you. What stays:

- **One coordinator.** Matches survive its restart, but nobody can log in or queue while it is down.
- **Profiles are in one file,** kept in memory, with copies every few hours. `ProfileStore` is the place to plug in a
  database.
- **Never tried on real players.** Load, networks and attacks were simulated on one machine.

## Relation to Dota Underlords

Valve has not published that server's design or code, and none of it is used here.
The split into a [game coordinator](https://partner.steamgames.com/doc/api/ISteamGameCoordinator),
[dedicated servers](https://partner.steamgames.com/doc/features/multiplayer/game_servers)
and [tickets](https://partner.steamgames.com/doc/features/multiplayer/steamdatagramrelay)
is the general pattern Valve documents publicly. Everything else is this project's own.
