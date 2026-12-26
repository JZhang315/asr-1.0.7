# Hero pool manager

The supply of units all players of a match share, and the shops that draw from it.

| | |
| --- | --- |
| Files | `src/game/pool.hpp`, `pool.cpp`, `shop.hpp` |
| Runs on | The match's strand |
| Used by | `Match`, `Player` |
| Tests | `Match.RandomActionsNeverBreakInvariants` checks after every step that no copy is lost or made up |

## The pool

There is a limited number of copies of each of the 60 heroes:

| Tier | 1 | 2 | 3 | 4 | 5 |
| --- | --- | --- | --- | --- | --- |
| Copies of each unit | 24 | 20 | 16 | 12 | 9 |

A copy is always in exactly one place: in the pool, in somebody's shop, or owned. So a unit that many
players collect becomes rare. Copies return to the pool when:

- a shop is rerolled or renewed,
- a unit is sold; two stars return 3 copies, three stars 9,
- a player is out: everything they had.

## Drawing

`draw(level, rng)` first rolls a tier, using the player's level, then a unit of that tier. Units with
more copies left are more likely. If a tier is empty, the next cheaper one is tried, then dearer ones.

| Level | Tier 1 | Tier 2 | Tier 3 | Tier 4 | Tier 5 |
| --- | --- | --- | --- | --- | --- |
| 2 | 80% | 20% | | | |
| 3 | 68% | 27% | 5% | | |
| 4 | 52% | 34% | 13% | 1% | |
| 5 | 38% | 36% | 21% | 5% | |
| 6 | 26% | 33% | 28% | 12% | 1% |
| 7 | 18% | 26% | 32% | 20% | 4% |
| 8 | 13% | 20% | 30% | 27% | 10% |
| 9 | 9% | 14% | 26% | 32% | 19% |

## The shop

Each player sees 5 offers, renewed every round. `locked` keeps them for one more round; a reroll
unlocks. Offered copies are out of the pool, so nobody else can be offered the same ones.

## Good to know

Shops are dealt one player after the other from the same pool, always in the order of the seats. Bots
play only after every shop is dealt.

## Changing it

The numbers are `kPoolCopies` in `pool.hpp` and `kOdds` in `pool.cpp`. The code does not compile if a
row of the odds does not add up to 100. Keep at least 9 copies of everything, or nobody can reach
three stars.
