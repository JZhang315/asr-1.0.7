# Replays

Every match is recorded. Its players can watch it again whenever they like: from any of the eight seats, at any
speed, from any moment, and once it is on their device without a connection.

- [How it works](#how-it-works)
- [What gets recorded](#what-gets-recorded)
- [Watching one](#watching-one)
- [Where replays are kept](#where-replays-are-kept)
- [Who may watch](#who-may-watch)
- [The file](#the-file)
- [When something goes wrong](#when-something-goes-wrong)
- [Changing it](#changing-it)

| | |
| --- | --- |
| Recording | `src/matchserver/replay_recorder.hpp`, `replay_recorder.cpp`; used by the [match runner](modules/match-server/match-runner.md) and by [offline play](modules/client/offline-play.md) |
| Keeping | `src/coordinator/replay_store.hpp`, `replay_store.cpp`; used by the [coordinator core](modules/coordinator/coordinator.md) |
| Watching | `Replay.cs`, `ReplayChannel.cs`, `ReplayLibrary.cs` and `ReplayDownload.cs` in the package's `Runtime/Core` |
| Tests | `ReplayStoreTest.*` and `Base64.*` in `tests/services_test.cpp`; `replays` in `tests/e2e.py`; `unity_client_offline`, `e2e_unity_client` and `e2e_unity_client_3g` for the client |

## How it works

```
 MATCH SERVER                    GAME COORDINATOR                 CLIENT
 records while it runs
      │ result, with the replay        │
      └───────────────────────────────►│ one file per match
                                       │        ReplayRequest, part by part
                                       │ ◄──────────────────────────────── Session
                                       └──────────────────────────────────►   │
                                                                              ▼
 OFFLINE PLUGIN ── Recording ───────────────────────────────────────► ReplayLibrary (on the device)
                                                                              │
                                                       MatchClient ◄── ReplayChannel
```

A replay is played by the same `MatchClient` as a live match. `ReplayChannel` takes the place of the connection
and sends the messages a server would have sent to that seat. So whatever draws a match can also draw a replay.

## What gets recorded

What there was to see, for all eight seats: every phase, every change to a player's crew, items, oil and shop, every
battle, every round result, and the final standings. The catalog of that day is in the file too.

The other way would have been to keep only the seed and what the players did, and to let the rules run
again. That takes far less space, but:

| | What was seen (this) | Seed and actions |
| --- | --- | --- |
| After a change to the rules | Still right | Wrong, unless every old version of the rules is kept |
| On macOS, iOS and Android | Works | Needs the native plugin, which is not built for them yet |
| Jumping to round 20 | At once | Has to play the first 19 |
| Size | 110 to 150 KB | A few KB (estimated) |

Cost, measured with `tests/load.py`: about 21 ms of CPU and 0.4 MB of memory per match on the match server.

## Watching one

```csharp
Replay replay = await session.GetReplay(matchId);       // from this device, or else from the server
MatchClient match = MatchClient.StartReplay(replay, seat);
match.StateChanged  += state => Redraw(state);          // events as in a live match
match.BattleStarted += battle => playback = new BattlePlayback(battle);
match.Jumped        += () => playback = null;           // what is on the screen no longer applies
Task joined = match.Join();                             // and call match.Poll() in Update

match.TimeScale = 0;                 // pause; 4 is four times as fast
match.Replay.JumpToRound(12);        // or JumpTo(milliseconds), JumpToNextPhase()
match.Replay.Seat = 3;               // see it through someone else's eyes
```

- `session.Coordinator.Profile.Recent` lists the last 20 matches; `HasReplay` tells whether the server
  still has the recording. `session.Replays.List()` lists those on the device, which needs no connection.
- Multiply the time you give to `BattlePlayback.Advance` by `match.TimeScale`, as in offline matches.
- `replay.Info.SeatOf(account)` finds the player's own seat. `WickfallSession.Account` remembers who that is,
  also when there is no connection.
- After an offline match, keep its recording with `session.Replays.Save(match.Recording)`.
- At the end a replay stays open, so that it can be wound back. `Dispose` closes it.
- Actions such as `Buy` fail with `replay`. `Scout` and `Watch` work.

The demo has all of this: a list of matches, a time line, and a button for each player's view.

**Mobile data.** By default a session fetches the replay of each match as soon as it is over, about 150 KB, half as
much as the match itself needed. It waits while the next match is running, and goes on where it was
after a lost connection. Untick **Save Replays** on the `WickfallSession` component to fetch only what the player
asks for.

## Where replays are kept

| Where | How long |
| --- | --- |
| On the server, in the folder `--replays` | 30 days (`--replay-days`), or until all together take more than 10 GB (`--replay-mb`). The oldest go first |
| On the server, for one player | While the match is among their last 20 |
| On the device, in `replays` below `Application.persistentDataPath` | The newest 200, or as many as you give to `ReplayLibrary` |

10 GB hold about 70,000 matches. `--replays ""` turns the server's recording off; offline matches are still recorded. The
[monitor](modules/coordinator/monitor.md) shows how many there are and how much room they take.

## Who may watch

- The server gives a replay only to accounts that played in the match, and only after it is over.
- They then see everything, also what was hidden during the match: everyone's shop, bench and oil.
- Whoever has the file can watch it. It contains the names and account numbers of the players, so treat the
  folder as personal data. Only the owner of the process may read it.

## The file

| Bytes | Contents |
| --- | --- |
| 4 | `WFR1` |
| 4 | Length of the header, little-endian |
| … | The header, a JSON object. It can be read without unpacking the rest |
| … | The recording: one JSON object per line, compressed (raw deflate) |
| 4 | CRC-32 of everything before, little-endian |

The header:

```json
{"match": "f87eba502c011082", "ended_at": 1798241176, "rounds": 24, "length_ms": 965450, "players": [{"seat": 0, "name": "Ann", "bot": false, "place": 8, "account": 1}, {"seat": 1, "name": "Bot 1", "bot": true, "place": 5}]}
```

Each line has `t`, the time in milliseconds since the match began, `seat` if it is about one player, and one of these:

| Field | Contents |
| --- | --- |
| `catalog` | As in the reply to [`CatalogRequest`](protocol.md). Always the first line |
| `events`, `statuses` | The names behind the numbers in battles. Always the second line |
| `phase` | A phase begins: also `round`, `loot`, `players` as in `MatchState`, and `pairs`: each with seat, opponent (-1: creatures), and whether the opponent is only a copy |
| `player` | All of a player's `PlayerState`. Only when a phase begins, and only if it has changed |
| `change` | What changed since, as text: how many characters of the state before stay at the front, how many at the end, and what comes between |
| `shop` | The new `ShopState` |
| `battle` | As in `CombatStart`, but once for both sides and with `events` as one list of numbers |
| `result` | The player's `RoundResult` |
| `end` | As in `MatchResult`. Always the last line |

What has the same `t` as a phase belongs to its beginning; everything players do comes at least 1 ms later.

```json
{"t": 0, "events": ["move", "leap", "attack", "cast", "damage", "heal", "ward", "status", "death", "summon", "revive", "item"], "statuses": ["haste", "might", "guard", "renew", "slow", "weaken", "sunder", "expose", "silence", "disarm", "stun", "venom"]}
{"t": 0, "seat": 0, "shop": {"msg": "ShopState", "locked": false, "free_reroll": false, "offers": [37, 48, 13, 48, 55]}}
{"t": 1, "seat": 0, "change": [39, 84, "3,\"level\":2,\"places\":2,\"xp\":0,\"xp_needed\":4,\"ready\":false,\"bench\":[{\"uid\":1,\"def\":48,\"star\":1}"]}
```

**Events of a battle** are five numbers each: ticks since the event before, twice the place of its name in `events` plus 1
if it was critical, source, target, amount. A `status` has two more: the place of its name in `statuses`, and its strength.
So `1, 0, 0, 17, 0` means that one tick later fighter 0 moves to cell 17, and `8, 4, 0, 2, 49` that 8 ticks
after the event before, fighter 0 hits fighter 2 for 49.

`read_replay` in `tests/e2e.py` reads all of this in ten lines of Python.

## When something goes wrong

| What | Then |
| --- | --- |
| Recording fails | The match goes on, and ends without a replay |
| The coordinator is away when the match ends | The match server keeps result and replay until they are acknowledged |
| The coordinator's disk is full, or the folder cannot be written | It logs a warning. Results and ratings count as always |
| The connection breaks during a download | It goes on from there after the next login |
| The file was deleted on the server | `no_such_replay` |
| The file is damaged | The checksum shows it: `replay_damaged` |
| It was made by a newer game | `replay_unknown_format`: ask the player to update |

## Changing it

- **A new kind of line** is ignored by older clients. Do not let older kinds depend on it.
- **Any other change to the format** needs `WFR2`, and `Replay.cs` has to keep reading `WFR1`: players keep their old
  replays.
- **The messages `PlayerState`, `ShopState`, `RoundResult` and `MatchResult`** are recorded as they are. When
  you change what one of their fields means, old replays still have the old meaning.
- **Sharing with friends:** allow more than the players themselves in `Coordinator::replayPart`.
- **Several coordinators, or millions of matches:** put the files into an object store. `ReplayStore` has four functions to
  replace; reading then has to be asynchronous, because the coordinator must never wait.
