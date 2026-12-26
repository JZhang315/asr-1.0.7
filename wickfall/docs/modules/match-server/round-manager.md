# Round manager

The course of a match: its phases, who fights whom, and what a loss costs.

| | |
| --- | --- |
| Files | `src/game/match.hpp`, `match.cpp` (phases); `src/game/round_manager.hpp`, `round_manager.cpp` (opponents, damage); [loot rounds](item-system.md#loot-rounds) are in `loot.cpp` |
| Runs on | The match's strand. No clock and no threads of its own |
| Used by | [Match runner](match-runner.md), which adds the clock; [offline play](../client/offline-play.md); `wickfall_sim` |
| Tests | `Match.*` in `tests/match_test.cpp` |

## The state machine

`Match` holds everything about one match. Whoever uses it says when a phase is over:

```
 Preparation ──► CombatInit ──► Combat ──► Settlement ──► Preparation …
                                               └────────► Finished, once one player is left
```

| Phase | On entering it |
| --- | --- |
| Preparation | New shops for everyone, unless locked. Then the bots play their turn |
| CombatInit | Whoever has not chosen an item gets one. Empty board places are filled from the bench. Opponents are drawn, or creatures in a loot round, and their boards copied into `combatSetups()` |
| Combat | The results have been handed in with `completeCombat`. If not, `advance` simulates the battles on the spot |
| Settlement | Damage, places and income are worked out, and described in `settlements()`. After a loot round, everyone gets items to choose from |

`act(seat, action)` carries out a player's action or says why not. What is allowed when is in the
[command validator guide](command-validator.md#what-may-be-done-when).

A match depends only on its seed and the actions. The same of both gives the same match, on every
platform.

## Opponents

`drawOrder` shuffles the players left and pairs them up. It tries up to 12 times to find an order in
which nobody meets the same opponent twice in a row; with two players left that is unavoidable.

If the number of players is odd, one of them fights an **echo**: a copy of another player's crew. For
that other player nothing happens; they have a battle of their own.

## Damage

A loss costs 3, plus a third of the round number (rounded down), plus the stars of all surviving
enemies, not counting creatures. A lost loot round costs nothing. In a draw nobody survives, so both sides lose just the first two parts. Everyone starts with
80 health.

Example: losing in round 7 against two surviving units with one and two stars costs
3 + 2 + 3 = 8.

## Changing it

- **More or fewer players:** `kSeats`. The coordinator, the matchmaker and the client assume eight,
  too.
- Afterwards, `./build/wickfall_sim 500` shows how long matches last. Between bots it is about 24
  rounds now.
