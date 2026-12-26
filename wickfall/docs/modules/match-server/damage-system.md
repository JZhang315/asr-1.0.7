# Damage system

Damage, armor, wards, healing and death. The only code that changes health.

| | |
| --- | --- |
| Files | `src/combat/damage_system.hpp`, `damage_system.cpp` |
| Runs on | The worker that simulates the battle |
| Used by | [Combat engine](combat-engine.md), [ability system](ability-system.md) |
| Tests | `Combat.EventsAreEnoughToReplayTheBattle`, `Combat.HigherStarsWin` in `tests/combat_test.cpp` |

## Interface

| Function | Purpose |
| --- | --- |
| `strike(battle, attacker, target)` | One attack with the weapon |
| `scorch(battle, source, target, power)` | Damage by an ability or item, reduced by resistance |
| `hurt(battle, source, target, amount, type, crit)` | Any damage. Ward first, then health |
| `heal(battle, source, target, amount)` | Never above the maximum, never for the fallen |
| `addWard(battle, source, target, amount)` | Wards add up |
| `applyOngoingEffects(battle)` | Venom, regrowth, mana, triggers and the dark, once per second |
| `removeFallen(battle)` | At the end of a tick |

## An attack

1. The attacker gains 10 mana, even if it misses.
2. The target may dodge (Dusk). Then the attack does 0.
3. A critical hit (Cutter) doubles the swing.
4. Below half health, the target takes more from Prowlers.
5. Damage = swing × 100 ÷ (100 + armor), plus burn (Cinder), which ignores armor. At least 1.
6. The ward absorbs what it can, the rest is taken from health.
7. The target gains mana, up to 10.
8. Leeches heal for a share of the damage.
9. [Triggers](item-system.md#triggers) of both sides work.

Longshots may do all of it twice.

Attack and armor include buffs and debuffs. Armor cannot fall below 0; 100 armor halves the damage.

Example: an attack of 80 on 28 armor does 80 × 100 ÷ 128 = 62.

**Abilities ignore armor** and are reduced by resistance instead, at most by 80%. Venom counts resistance once,
when it takes hold. So armor helps against weapons, resistance against abilities, and wards against everything
except the dark.

## Falling

A fighter whose health reaches 0 is only marked. It can still act if its turn comes in the same tick, and
is removed at the end of it. Therefore two fighters can defeat each other, and it makes no difference who
was simulated first.

A Spare Life works at that moment: its bearer stands up again and needs a second to do so. When a hero falls, all
Avengers on its side hit harder from then on; creatures are not mourned.

## The dark

After 30 seconds everyone loses a growing share of maximum health each second, 8% more each time. It
ignores wards, and in the events its `source` is -1. It guarantees that every battle ends.

## Changing it

- Change health only through `hurt` and `heal`. Otherwise a client's health bars drift away from the
  truth, and a fighter might not fall.
- `hurt` works with whole numbers and rounds down. Multiply before dividing, as the formulas here do.
