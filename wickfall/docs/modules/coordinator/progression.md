# Rewards and progression

What a finished match is worth for the account. Rating measures skill and can fall; this only rises.

| | |
| --- | --- |
| Files | `src/coordinator/progression.hpp`, `progression.cpp` |
| Runs on | The coordinator's thread. Two pure functions |
| Used by | [Coordinator core](coordinator.md) |
| Tests | `Progression.*` in `tests/services_test.cpp`; `workflow` in `tests/e2e.py` |

## Rewards

`rewardFor(place, people, totalXpBefore)`:

| Place | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| XP | 100 | 80 | 70 | 60 | 45 | 35 | 25 | 20 |
| Wax | 30 | 20 | 15 | 10 | 5 | 5 | 5 | 5 |

- The only person in a match gets half, rounded down.
- Every new level adds 50 wax.
- Void matches pay nothing.

Wax is the account's currency. **There is nothing to spend it on yet.**

## Levels

Everyone starts at level 1. Going from level *n* to the next takes 100 + 25 × (*n* − 1) XP: 100, 125,
150, and so on, without a highest level.

Only the lifetime total is stored. `accountLevel(totalXp)` works out the level, the XP into it and
the XP needed for the next. If you change the formula, everyone's level changes at once.

## Changing it

The tables are at the top of `progression.cpp`. When wax can be spent:

- Take it away in one write together with what was bought, like `ProfileStore::closeMatch` does, and
  check the balance on the coordinator.
- Purchases need an id of their own, so that a repeated request does not buy twice.
