# Economy manager

One player's oil, level, experience and streak.

| | |
| --- | --- |
| Files | `src/game/economy.hpp`, `economy.cpp`; prices of units in `src/game/player.cpp` |
| Runs on | The match's strand |
| Used by | `Player`, which joins it with [shop](hero-pool-manager.md) and [board](board-manager.md) |
| Tests | `Match.SettlementPaysWhatItSays`, `Match.RandomActionsNeverBreakInvariants` in `tests/match_test.cpp` |

## Oil

Everyone starts with 4. After every round, everyone still in the match gets:

| Part | Amount |
| --- | --- |
| Base | 4 after the first round, 5 after every later one |
| Interest | 1 for every 8 oil saved, up to 4, or 6 with a Savings Jar |
| Streak | 1 from three wins or losses in a row, 2 from five, 3 from seven |
| Victory | 1 for a win against another player |
| Items | 1 with Small Change |

A draw ends a streak. A loss also makes the next reroll free. [Loot rounds](item-system.md#loot-rounds) do
neither.

| Costs | Oil |
| --- | --- |
| A unit | Its tier, 1 to 5 |
| Reroll | 2 |
| 4 XP | 4 |

Selling returns what was paid, minus 1 for units with two or three stars.

## Levels

The level decides how many units may stand on the board and which units the shop offers. Everyone
starts at level 2; 9 is the highest. Each round gives 2 XP for free.

| From level | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| XP to the next | 4 | 8 | 14 | 22 | 34 | 50 | 68 |

## Interface

| Function | Purpose |
| --- | --- |
| `canAfford`, `spend`, `earn` | Oil |
| `payForReroll()` | Uses the free one first. False if there is not enough oil |
| `buyXp()` | The caller has checked price and level |
| `recordResult(outcome)` | 1 win, 0 draw, -1 loss |
| `collectIncome(nextRound)` | Pays out, and returns the parts for `RoundResult` |

`spend` does not check. `Player` asks first and refuses with an error code, so oil can never be
negative.

## Changing it

The constants are in `economy.hpp`, the tables in `economy.cpp`. If you change prices, look at the bots
as well: they save according to the interest rule. Then run `./build/wickfall_sim 500` to see how long
matches last.
