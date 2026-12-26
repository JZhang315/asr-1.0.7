# Ranking

Rating changes after a match, and names for ratings.

| | |
| --- | --- |
| Files | `src/coordinator/ranking.hpp`, `ranking.cpp` |
| Runs on | The coordinator's thread. Two pure functions |
| Used by | [Coordinator core](coordinator.md) |
| Tests | `Rating.*` in `tests/services_test.cpp` |

## Rating

`ratingDeltas(standings)` takes everyone's rating and place, and returns their changes. It is Elo,
extended to a ranked field: every pair of players counts as one game.

```
 expected = 1 / (1 + 10 ^ ((other rating − own rating) / 400))
 score    = 1 if placed better than the other, 0 if worse, ½ if equal
 change   = 40 × average of (score − expected) over all other people
```

- With eight people of equal rating, first place earns 20, last place costs 20, and the middle is
  close to 0.
- Finishing ahead of stronger players is worth more. No match can change a rating by more than 40.
- **Bots do not count.** Someone who played only against bots keeps their rating. The only two people
  in a match are compared with each other, even in places 7 and 8.
- Everyone starts at 1000. There is no lower limit.

## Ranks

| Rating | Rank |
| --- | --- |
| below 950 | Ember |
| 950 | Candle |
| 1100 | Lantern |
| 1250 | Hearth |
| 1400 | Beacon |
| 1600 | Lighthouse |

A rank is only a name for a rating. It is not stored, so changing the table takes effect at once.

## Changing it

- **Faster or slower movement:** `kSwing`, now 40.
- **Seasons or placement matches** need more than a rating per player. Store it in the
  [profile](profiles.md), and pass it in with `Standing`.
