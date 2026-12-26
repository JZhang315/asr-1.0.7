# Spectator manager

Lets people watch battles that are not their own.

| | |
| --- | --- |
| Files | `src/matchserver/spectator_manager.hpp`, `spectator_manager.cpp` |
| Runs on | The match's strand |
| Used by | [Match runner](match-runner.md) |
| Tests | `spectators` in `tests/e2e.py` |

## Two kinds of viewer

| | A player of this match | A spectator from outside |
| --- | --- | --- |
| Gets in with | Their own seat | A ticket from `SpectateRequest` |
| Sees | Their own game, and one other seat's battles | `SpectatorState` and the battles of one seat |
| May do | Everything a player may | Scout, change the seat, ask for state and catalog |
| Limit | | `--max-spectators` per match |

## What they can learn

Boards, health, level, streak and battles: what an opponent can find out by scouting. Never oil, shops
or benches. Battles are told to viewers piece by piece, at the same moment as to the players, so a
spectator cannot tip off a friend about how a battle ends.

They do see everyone's current board during preparation, like any player who scouts. If that is too
much for ranked matches, send spectators the previous round instead.

## Following

A viewer keeps watching the same seat from round to round. If that player is out,
`Match::nextToWatch` picks whoever has the most health. The view moves at the start of the next
preparation, so that the final blow can still be seen.

## Interface

| Function | Purpose |
| --- | --- |
| `watch(seat, other)` | A player starts or stops watching |
| `join`, `leave`, `turnTo` | An outside spectator comes, goes, or changes the seat |
| `update(...)` | A new phase: show everyone what they are watching |
| `continueBattles(...)` | The next piece of the battles |
| `showPlayer`, `showSpectator` | Right now, to one of them |

A spectator who loses the connection can return with the same ticket; their numbering continues.

## Changing it

- **Who may watch whom,** such as friends only: check it in `Coordinator::spectate`, before a ticket is
  made.
- **A delay:** keep the lines for outside spectators and send them later. Do not simply start later:
  their battles have to stay as complete as the players'.
