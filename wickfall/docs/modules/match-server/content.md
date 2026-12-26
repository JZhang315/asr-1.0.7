# Content

The heroes, creatures and traits. All of it is original and meant to be replaced. What there is in
detail: [Heroes and items](../../heroes-and-items.md).

| | |
| --- | --- |
| Files | `src/game/content.hpp`, `content.cpp`; items are in a [module of their own](item-system.md) |
| Used by | All game rules; clients get it with `CatalogRequest` |
| Tests | `Content.*`, `Traits.*` in `tests/combat_test.cpp` |

## How it is laid out

- **60 heroes**, twelve in each of five tiers. The tier is the price.
- **22 traits**: ten kins, which say what a hero is, and twelve trades, which say what it does. Every hero
  has one of each, and some have a second trade.
- **Every kin has a hero in every tier**, so no kin is early or late by nature.
- **12 creatures**, with tier 0. Five are called by heroes, seven wait in loot rounds.

Heroes come first in the table and creatures after them; an id is a position in it.

## A line in the table

```cpp
{16, "Undertow Cantor", {Tide, Kindler, Breaker}, 4, 680, 60, 17, 10, 24, 3, 55,
 {AbilityKind::Burst, "Ninth Wave", {210, 365, 645}, {.radius = 2, .cooldown = 4}, SideEffect{StatusKind::Slow, 30, 3}}},
```

| Part | Here |
| --- | --- |
| Id, name, traits, tier | 16, Undertow Cantor, Tide and Kindler and Breaker, 4 |
| Health, attack, armor, resistance | 680, 60, 17, 10% |
| Ticks per attack, range, full mana | 24 (1.2 seconds), 3, 55 |
| Ability: kind, name, strength with 1, 2 and 3 stars | Burst, Ninth Wave, 210 / 365 / 645 |
| Shape: `radius`, `count`, `seconds`, `cooldown`, `creature` | Whatever this kind uses |
| Side effect: kind, strength, seconds | Slow, 30, 3 |

(The numbers are an example; the table changes with balancing.) What the kinds do is in the
[ability system guide](ability-system.md#who-is-the-target).

## Traits

A `TraitDef` has a text, the number of heroes needed for up to three levels, and a value for each. Where the
value goes depends on what the trait is for:

| Works for | Traits | Applied in `combat_instance.cpp` |
| --- | --- | --- |
| Those who have it | Most | `ownBonus`, as [stats](item-system.md#stats) |
| Those who have it, when they hit | Glimmer, Storm, Hexer | `ownProc`, as a [trigger](item-system.md#triggers) |
| The whole crew | Stone, Mender, Caller | `muster` |
| Against the enemy | Bone, Breaker | `intimidate` |

## Balancing

```sh
./build/wickfall_sim heroes     # how often each hero wins in fair random battles
./build/wickfall_sim items      # each item, against others of its tier
./build/wickfall_sim 500        # whole matches between bots
```

"Fair" means that both sides have equally many heroes of the same tiers and stars. The heroes were tuned until
each was within about one point of 50% in such battles. Items win between 45% and 55% against others of their tier. In
bot matches, every trait wins between 53% and 65% of its battles at its first level; more than half is normal
there, because a crew with an active trait is usually a better one.

Bots are not people. Expect players to find combinations that random crews never show, and watch what they
do.

## Changing it

- **Numbers:** edit the table and run the three commands above.
- **A new hero:** add a line at the end of the heroes, raise `kHeroes`, and move the ids of the creatures along,
  also in `loot.cpp` and wherever an ability names a `creature`. There can be up to 64 heroes. Shops then offer
  each one a little less often.
- **A new trait:** add it to `Trait`, describe it in `kTraitDefs`, and apply it as above.
- **Replacing everything:** keep the types, exchange the tables. The tests check that every trait can be
  completed and every kind of ability is used.
- Then rebuild the plugin for [offline play](../client/offline-play.md). Clients get names, numbers and texts from
  the server; pictures and sounds are up to you.
