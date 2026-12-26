# Board manager

The units a player owns, where they stand, and how they merge. In the code this is the
[roster](../../glossary.md#roster).

| | |
| --- | --- |
| Files | `src/game/roster.hpp`, `roster.cpp`; `src/game/player.hpp`, `player.cpp` |
| Runs on | The match's strand |
| Used by | `Match`, [bots](bots.md) |
| Tests | `Match.RandomActionsNeverBreakInvariants` and `Match.BoardIsFrozenDuringCombatButShopIsNot` in `tests/match_test.cpp` |

## Places

| | Size | Position |
| --- | --- | --- |
| Bench | 8 slots | `index` 0–7 |
| Board | 8 columns, 3 rows | `index` = row × 8 + column. Row 0 is the front line |

As many units may stand on the board as the player's level, and one more with a City Charter
(`Player::places`). Every unit has a `uid`, unique for that
player during the match.

## Merging

Three equal units with the same star become one with the next star, up to three. It happens by itself
when a unit is bought, and again if that completes another three.

- The survivor keeps its `uid` and place. One on the board is preferred.
- A purchase that completes a merge works even with a full bench.
- The survivor keeps its [item](item-system.md); those of the other two are there to be worn again.
- Health and attack rise to 180% with two stars, and 320% with three.

## Interface

`Roster` knows places, `Player` knows rules:

| `Roster` | Purpose |
| --- | --- |
| `hasRoomFor(def)`, `add(def)` | Check, then add and merge |
| `find(uid)`, `at(position)` | Look one up |
| `swap(a, b)`, `remove(position)`, `removeAll()` | Move and take away |
| `deployFromBench(limit)` | Fill empty places before a battle |

| `Player` | Refuses with |
| --- | --- |
| `buy(slot, meant)` | `empty_slot`, `offer_changed`, `not_enough_oil`, `bench_full` |
| `sell(uid)` | `no_such_unit` |
| `reroll()` | `not_enough_oil` |
| `buyXp()` | `max_level`, `not_enough_oil` |
| `move(uid, position)` | `no_such_unit`, `board_full`, `bad_position` |
| `choose(slot, meant)` | `nothing_to_choose`, `no_such_item`, `offer_changed` |
| `equip(item, uid)` | `no_such_item`, `not_wearable`, `no_such_unit` |

`crew()` lists the units on the board with what they wear, for the [combat engine](combat-engine.md).

Moving onto another unit swaps them, which is always allowed, because the number on the board stays the
same.

## Idle players still fight

When preparation ends, empty places are filled from the bench in order: units that fight at arm's
length to the front, others to the back. So someone who has only bought, or lost the connection, does
not face the enemy with an empty board.

## Changing it

- **Size of the bench:** `kBenchSlots`. The client shows as many as it is sent.
- **Size of the board:** `kCols` and `kHalfRows` in `src/combat/grid.hpp`. Both halves together may have
  at most 64 cells. The client has the same numbers in `BattlePlayback.cs`.
