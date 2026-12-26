# Ability system

Abilities, and the buffs and debuffs they leave behind.

| | |
| --- | --- |
| Files | `src/combat/ability_system.hpp`, `ability_system.cpp`; `src/combat/status_effects.hpp`, `status_effects.cpp` |
| Runs on | The worker that simulates the battle |
| Used by | [Combat engine](combat-engine.md), [AI engine](ai-engine.md) |
| Uses | [Damage system](damage-system.md) |
| Tests | `Statuses.*`, `Abilities.*` in `tests/combat_test.cpp` |

## When an ability is ready

`canCast` needs all three:

- **Full mana.** A fighter gains 10 for each of its attacks, and up to 10 for each hit it takes, more
  for harder ones. Casting uses all of it.
- **The cooldown is over.** So that a fighter that is hit a lot cannot cast without end.
- **Not silenced.**

## Who is the target

| Kind | Target | Effect |
| --- | --- | --- |
| `Strike` | The enemy it would attack | Damage |
| `Burst` | The same | Damage to every enemy within `radius` of it |
| `Chain` | The same | Damage, then 85% of it to the nearest other enemy within 3 cells, and so on, up to `count` times |
| `Barrage` | The same | Damage to `count` different enemies, picked at random wherever they are |
| `Drain` | The same | Damage, and healing for as much |
| `Execute` | The same | Damage; whoever then has less than `count` percent of its health left falls |
| `Daze` | The same | Stuns for `seconds`, and damage |
| `Venom` | The same | Damage every second for `seconds` |
| `Quake` | Itself, once an enemy is within `radius` | Damage to every enemy within `radius` |
| `Leap` | The enemy with the smallest share of health left, anywhere | Jumps next to it, and damage |
| `Hook` | The farthest enemy | Pulls it close, stuns it for `seconds`, and damage |
| `Mend` | The ally with the smallest share of health left, anywhere; possibly itself | Healing |
| `Ward` | Itself, once an enemy is in range | A ward for every ally within `radius` |
| `Rally` | Itself, once an enemy is in range | Only the side effect, for every ally within `radius` |
| `Summon` | Itself, if there is a free cell nearby | Calls one [creature](combat-engine.md#creatures); it can have `count` at a time |

`abilityTarget` returns -1 if there is none, and the ability is held. Its strength depends on the hero's star;
Kindlers and some items add to it. Damage goes through `scorch`, where the target's resistance reduces it.

## Statuses

Any ability can also leave a status on everyone it touches (`SideEffect`). So can traits and items.

| Status | While it lasts | `strength` |
| --- | --- | --- |
| `haste`, `slow` | Attacks faster, slower | Percent |
| `might`, `weaken` | Attacks harder, softer | Percent |
| `guard`, `sunder` | More, less armor | Points of armor |
| `expose` | Less resistance to abilities | Percentage points |
| `renew`, `venom` | Heals, or loses health, every second | Health per second |
| `silence` | Cannot cast | |
| `disarm` | Cannot attack | |
| `stun` | Cannot do anything | |

`haste`, `might`, `guard` and `renew` are buffs; all others are debuffs.

**Equal kinds do not add up.** The stronger one stays; if they are equally strong, the one that lasts
longer. For venom, the one with more damage still to come. Different kinds do: `haste` 30 and `slow` 20
make 10% faster. A client is only told when a status takes hold, so each one it hears of replaces the
last of that kind.

A status is stored as the turn it ends on, and nothing counts down, see
[Combat engine](combat-engine.md#jumping-instead-of-stepping). A stun puts off the fighter's next action
by the turns it loses.

## Changing it

- **A new ability with existing kinds:** only a line in [Content](content.md).
- **A new kind of ability:** add it to `AbilityKind`; choose its target in `abilityTarget` and its effect
  in `castAbility`. The compiler warns about places you forget.
- **A new status:** add it to `StatusKind` and raise `kStatusKinds`; name it in `statusName`; use it where it
  matters, like `attackNow` in `battle_state.hpp`. Add it to `StatusKind` in the Unity package's
  `MatchMessages.cs`, which until then shows it as `Unknown`.
