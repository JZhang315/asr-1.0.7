# Replication manager

Keeps every connected player's view of the match current. The whole picture, with the client's part, is in
[Synchronization](../../synchronization.md).

| | |
| --- | --- |
| Files | `src/matchserver/replication_manager.hpp`, `replication_manager.cpp`, `state_feed.hpp`, `game_json.hpp`, `game_json.cpp` |
| Runs on | The match's strand |
| Used by | [Match runner](match-runner.md), [spectator manager](spectator-manager.md); `state_feed` and `game_json` also by [offline play](../client/offline-play.md) |
| Tests | `BattleMessages.*` in `tests/services_test.cpp`; `state_updates`, `reconnect` and `battle_streaming` in `tests/e2e.py` |

## Three layers

| Layer | Knows | File |
| --- | --- | --- |
| `ReplicationManager` | Which connection belongs to which seat, and what each has missed | `replication_manager` |
| `StateFeed` | What one player has already been told | `state_feed.hpp` |
| Message writers | How the game looks as JSON, and **who may see what** | `game_json` |

All secrets of the game are kept in `game_json`. `matchStateJson` writes only what everyone may see;
`playerStateJson` and `shopStateJson` are written for one seat and sent to nobody else.

## What is sent when

| Event | Messages |
| --- | --- |
| A phase begins | `MatchState`; `PlayerState` and `ShopState` if they changed; then `CombatStart` or `RoundResult` |
| A request changed something | `PlayerState` and `ShopState`, whichever changed; then `Ok` |
| A piece of the battle is due | `CombatEvent` |
| Someone joins | `Ok`, all three states, missed `RoundResult`s, and the battle so far |
| The match is over | `MatchResult`, then the connection is closed |

`StateFeed` compares each new `PlayerState` and `ShopState` with the text it sent last, and leaves out
repetitions. So nobody has to work out which action changes what, and moving a unit does not send the
shop again. `MatchState` says how many parts belong to it (`follows`), so that a client on a slow connection
never acts on half of a new state.

## Coming back

Messages to a seat are numbered. A returning player names the last one they saw. States need no
history, because the newest one is complete. Only round results are events that could be missed, so
they are kept with their numbers and the missed ones are sent again.

While a player is away, nothing is written for them except those results.

## Battles

`BattleWindow` says how much of a battle may be told: up to tick `until`. `combatStartJson` and
`combatEventJson` never go beyond it, and give length and winner only if the end lies within it. That
is what keeps the outcome secret while the shop is open.

## Speed

Writing and sending messages is most of what a match costs. The messages sent all the time are
written straight to text with `JsonWriter`; the rest use Boost.JSON. On one core, a state message
takes about 1 microsecond and a whole battle about 10. Measure changes with `wickfall_bench`.

## Changing it

- **A new field for the player:** add it in `playerStateJson` and in `OwnState` in the Unity package.
  `StateFeed` notices changes by itself.
- **A new public field:** `writePlayers`. Think about whether opponents should know it.
- **A new kind of event** that must not be missed: keep it with its number, like `results`.
