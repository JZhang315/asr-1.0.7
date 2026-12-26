# Combat engine

Simulates one battle, from two boards and a seed to a list of everything that happened.

| | |
| --- | --- |
| Files | `src/combat/combat_instance.hpp`, `combat_instance.cpp`, `battle_state.hpp`; `src/game/rng.hpp` |
| Runs on | Any worker. Up to four battles of a round at the same time |
| Used by | [Match runner](match-runner.md), [round manager](round-manager.md) |
| Uses | [AI engine](ai-engine.md), [ability system](ability-system.md), [damage system](damage-system.md), [items and triggers](item-system.md) |
| Tests | `Combat.*` and `Traits.*` in `tests/combat_test.cpp` |

## Interface

```cpp
CombatResult simulateCombat(std::span<const Deployed> side0, std::span<const Deployed> side1, std::uint64_t seed,
                            const Stats& extra0 = {}, const Stats& extra1 = {});  // from crew items
```

A battle depends on nothing but these, and shares nothing. So any number can run at once, on any
thread. The result has the winner, the length, the fighters as they started, the survivors, and every
event in order. The events alone are enough to show the battle.

## How the parts fit together

`BattleState` is the data; the systems are functions that work on it:

```
 before the first turn: Prowlers leap, triggers for the start of the battle
 for each tick on which something can happen:
   once per second: venom, regrowth, mana, the dark  damage system
   every fighter whose turn it is:
     what should it do?                              AI engine
     do it: attack, cast, move, or wait              damage and ability system
   remove those who fell                             damage system
```

## Jumping instead of stepping

A second has 20 ticks, but on most of them nothing happens. `nextTick` works out the next one that
matters: someone's next action, the next full second, the end of a cooldown. The rest is skipped. A
battle of 13 seconds takes about 17 microseconds.

Nothing may therefore count down tick by tick. Durations are kept as the tick, or the fighter's turn, on
which they end. If you add something that can wake a waiting fighter, `nextTick` has to know it.

## Creatures

Some heroes call creatures. Every one that could appear has its place in the list of fighters from the beginning,
behind the heroes of its side, but sleeps: it is not on the grid and cannot be hit. `Summon` wakes it up at a cell,
and when it has fallen it can be called again. So fighters never change their number, and each side's stay
together.

Creatures have the star of their caller. They count as fighters, so a side with only creatures left has not lost
yet, but they are not counted when a defeat costs health.

## Fairness

- Sides take turns in acting first, starting with one drawn by lot.
- The fallen are removed only at the end of a tick, so two fighters can defeat each other.
- Paths are searched in mirrored order for the two sides.

`Combat.NeitherSideHasAnAdvantage` checks this with many battles.

## How a battle ends

When one side has nobody left. Both falling in the same tick is a draw, which happens in less than 1% of
battles. After 30 seconds the lanterns gutter: everyone loses 8% of their maximum health, a second
later 16%, then 24%, and so on, whatever wards they have. So every battle ends, after 42 seconds at the
latest.

## Rules for changing it

1. **Same input, same result.** Whole numbers only, no clock, no `<random>`, no order that depends on
   addresses. Use the battle's `rng`, which gives the same numbers with every compiler.
2. **Everything visible is an event.** A client only knows what it is told. A new effect needs an
   event, or needs to be expressed with existing ones. `Combat.EventsAreEnoughToReplayTheBattle`
   checks this for health and wards.
3. **No exceptions.** One would cancel the match, see [Match runner](match-runner.md#when-something-goes-wrong).
4. Rebuild the plugin for [offline play](../client/offline-play.md).
5. Compare speed before and after with `./build/wickfall_bench`, and balance with
   `./build/wickfall_sim 500`.
