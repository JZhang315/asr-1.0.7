# AI engine

Decides what a fighter does next, and finds its way.

| | |
| --- | --- |
| Files | `src/combat/combat_ai.hpp`, `combat_ai.cpp`; `src/combat/grid.hpp`, `grid.cpp`; `src/combat/movement.hpp`, `movement.cpp` |
| Runs on | The worker that simulates the battle |
| Used by | [Combat engine](combat-engine.md) |
| Tests | `Combat.UnitsNeverShareACellAndMoveOneStepAtATime` in `tests/combat_test.cpp` |

This is about fighters in a battle. Bots, which replace whole players, are [a module of their own](bots.md).

## A decision

`decide(battle, fighter)` never changes the battle. It returns the first of these that is possible:

1. **Cast**, if the ability is ready and has a target. The
   [ability system](ability-system.md#who-is-the-target) chooses it.
2. **Attack** the nearest enemy in range. If several are equally near, the one with the least health;
   then the first in order of deployment.
3. **Move** one step on a shortest path to any cell from which some enemy is in range.
4. **Wait**, if every way is blocked, or if it is disarmed next to an enemy. It looks again as soon as something
   changes.

There is no memory: a fighter chooses its target anew for every action.

| Action | Takes |
| --- | --- |
| Attack | The unit's `attackTicks`, changed by haste and slow |
| Cast | 10 ticks, half a second |
| Move | 8 ticks |

## The grid

8 columns and 6 rows of hexagons; odd rows are shifted right by half a cell. Side 0 starts in rows 0–2,
and side 1 in rows 3–5, turned by half a turn.

48 cells fit into one 64-bit number. A `CellSet` is such a number with one bit per cell, so "all cells
from which an enemy can be reached" is put together with a few operations. Distances and neighbours are
worked out by the compiler.

| Function | Purpose |
| --- | --- |
| `hexDistance(a, b)` | Steps between two cells |
| `cellsWithin(cell, distance)` | All cells up to that far away. At most 6 |
| `Grid::place`, `Grid::clear` | Take and free a cell. One fighter per cell |
| `Grid::firstStepTowards(from, side, goals)` | First step of a shortest free path, or -1 |
| `Grid::freeNear(cell, side)` | A free cell next to this one, as far as possible from where the side started |
| `leapTo`, `pull`, `farthestEnemy` | Getting somewhere without walking, for Prowlers, abilities and items |

`firstStepTowards` is a breadth-first search. The two sides look at neighbours in opposite order, so that
neither has an advantage when several paths are equally short.

## Changing it

- **Other targets,** such as assassins that prefer the back row: add a property to `UnitDef`, and look at
  it in `nearestEnemyInRange`.
- **Longer range than 6:** raise `kFarthest` in `grid.cpp`.
- **A larger grid:** more than 64 cells need another type for `CellSet`.
