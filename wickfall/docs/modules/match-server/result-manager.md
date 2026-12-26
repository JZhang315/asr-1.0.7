# Result manager

Who placed where, and how the match went for everyone.

| | |
| --- | --- |
| Files | `src/game/result_manager.hpp`, `result_manager.cpp` |
| Runs on | The match's strand |
| Used by | `Match::settleRound` |
| Tests | `ResultManager.PlacesTheFallenFromTheBottom`, `Match.ResultsAddUp` in `tests/match_test.cpp` |

## Placement

Whoever falls first is last. If several fall in the same round, `placeFallen` compares:

1. Health after the round: the lowest does worst. It can be below zero.
2. Health before the round: again, the lowest does worst.
3. If even that is equal, the higher seat number does worse, so that there is always an answer.

Example: with 5 players left, two fall, one to -4 and one to -9. The one with -9 is fifth, the other
fourth.

The match is over when one player is left. If the last two fall in the same round, the same comparison
decides who wins.

## Records

| Function | Purpose |
| --- | --- |
| `recordOutcome(seat, outcome)` | Counts wins, losses and draws, loot rounds included |
| `recordExit(seat, round, level, crew)` | The last round, level and board of someone who is out, or has won |
| `of(seat)` | All of it, for the final screen |

These go to the players in `MatchResult`. The coordinator only gets places in its `result`, because
that is all it needs for [rating](../coordinator/ranking.md) and [rewards](../coordinator/progression.md).

## Changing it

More statistics, such as damage dealt: add them to `PlayerResult`, collect them in `settleRound` from the
events of the battle, and write them in `standingsJson`. If they should last beyond the match, add them to
`resultMessage` in the [match runner](match-runner.md) and to the [profile](../coordinator/profiles.md).
