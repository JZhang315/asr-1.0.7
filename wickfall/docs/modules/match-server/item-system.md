# Item system

Items, how players come by them, and what they do in battle.

| | |
| --- | --- |
| Files | `src/game/items.hpp`, `items.cpp` (what there is); `src/game/inventory.hpp` (who owns and wears what); `src/game/loot.hpp`, `loot.cpp` (loot rounds); `src/game/stats.hpp` and `src/combat/triggers.hpp`, `triggers.cpp` (what they do) |
| Runs on | The match's strand; in battle, the worker that simulates it |
| Used by | [Round manager](round-manager.md), [board manager](board-manager.md), [combat engine](combat-engine.md) |
| Tests | `Items.*`, `Inventory.*`, `Loot.*` in `tests/items_test.cpp`; `items` in `tests/e2e.py` |

All 50 items are listed in [Heroes and items](../../heroes-and-items.md#items).

## The rules

- A hero wears **one** item. Giving it another puts the first one away.
- Items change hands freely, but on the board only during preparation, like the heroes themselves.
- They cannot be bought, sold or combined.
- When a hero is sold, or merges into another, its item is there to be worn again.
- **Crew** items are worn by nobody. They work by being owned: more oil, more choice, one more hero, or health for
  everyone.

## Loot rounds

In rounds 1, 2, 3, 5, 10, 15 and every fifth after that, everyone fights the same creatures instead of each other.

| | Loot round |
| --- | --- |
| Won | Choose one of three items |
| Lost | Choose one of three from the tiers of the loot round before. In round 1, one of two |
| Health | Never costs any |
| Streaks | Go on afterwards as if it had not been |
| Income | As always, without the bonus for a victory |

| Round | 1 | 2 | 3 | 5 | 10 | 15 | 20 | 25 | 30 on |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Tier 1 | 100% | 65% | 30% | 10% | | | | | |
| Tier 2 | | 35% | 60% | 50% | 25% | | | | |
| Tier 3 | | | 10% | 40% | 55% | 45% | 15% | | |
| Tier 4 | | | | | 20% | 45% | 55% | 45% | 20% |
| Tier 5 | | | | | | 10% | 30% | 55% | 80% |

An offer never contains an item twice, nor one the player already owns. Whoever has not chosen when preparation
ends gets the first one, so nobody goes without because of a bad connection.

Bots win practically all of the first three, and between 65% and 91% of the later ones.

## Stats

`Stats` is a list of numbers that add up: health, attack, attack speed, armor, resistance, chances to dodge or hit
for double, and so on. Traits and items both use it. An item has two: `wearer`, and `crew` for everyone in the
battle.

| Limit | |
| --- | --- |
| Dodging | At most 60% |
| Resistance | At most 80%. It can be negative |
| Armor | Never below 0 |
| Range | Only grows for those who already have more than 1 |

## Triggers

Whatever is not just a number is a `Proc`: *when* something happens, then with some *chance*, an *effect*.

| `When` | |
| --- | --- |
| `BattleStarts` | Before anyone acts |
| `Hits`, `Struck` | An attack of the bearer lands; one lands on the bearer |
| `Casts` | After using its ability |
| `Wounded` | Falls below half of its health. Once per battle |
| `EverySecond` | |
| `Falls` | Instead of falling. Once per battle |

| `Effect` | |
| --- | --- |
| `Inflict`, `Gift` | A status on the other one, or on enemies around; on allies around |
| `Harm`, `Arc`, `Splash` | Damage to the other one or to enemies around; to a few near the target; to everyone next to it |
| `Mend`, `Shield` | Healing or a ward for allies around |
| `Refill` | Mana, and no waiting for the ability |
| `Leap`, `Revive` | |

What a trigger does triggers nothing further, so two items can never set each other off without end. The one
exception is `Wounded`, which works only once.

Effects that come with every attack show up as their damage or status. For the rarer ones there is also an `item`
event, so that the client can show which item has just worked.

## Changing it

- **A new item:** a line at the end of `kItems`, with the next id. Repeat all numbers in its text:
  `Items.TextsSayWhatTheNumbersDo` compares them. Then compare it with others of its tier using
  `./build/wickfall_sim items`.
- **A new effect:** add it to `Effect` and carry it out in `triggers.cpp`. If a client has to show it, it needs an
  event.
- **Selling or combining items,** or more than one per hero: `Inventory` holds all rules about owning and wearing.
- **When loot rounds are:** `isLootRound`. **Who waits there:** `waves` in `loot.cpp`.
