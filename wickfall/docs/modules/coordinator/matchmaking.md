# Matchmaking

Groups waiting players into matches, by region and rating.

| | |
| --- | --- |
| Files | `src/coordinator/matchmaker.hpp`, `matchmaker.cpp` |
| Runs on | The coordinator's thread, every 200 ms for each region |
| Used by | [Coordinator core](coordinator.md) |
| Tests | `Matchmaker.*` in `tests/services_test.cpp` |

## Interface

| Function | Purpose |
| --- | --- |
| `add(ticket)` | Queue a player, or a party that must stay together |
| `ticketOf(account)`, `remove(ticketId)` | Find a place in the queue, or give it up |
| `poll(region, now, maxGroups, available)` | Take out and return groups that are ready to play. Tickets that are not `available`, because someone is offline, keep their place but are passed over |

It is pure logic: time is passed in, so tests need no waiting. A `QueueTicket` has its members, their
average rating, a region and the time it was queued.

## How a group is formed

`poll` looks at the tickets of a region, the longest-waiting one first:

1. Accept everyone whose rating is close enough to this ticket's. How close widens while it waits.
2. Add them, closest rating first, skipping parties too large for the seats still open.
3. If eight people are found, the group is ready. If not, but this ticket has waited for the maximum
   time, start with those found; bots fill the rest.
4. Otherwise try the next ticket.

Each ticket looks at the 200 nearest others at most, so that many large parties cannot slow it down.

Because the longest-waiting ticket sets the range, nobody is left behind by a steady stream of
better-matched newcomers.

| Setting (`Matchmaker::Config`) | Value | Meaning |
| --- | --- | --- |
| `seats` | 8 | People in a full group |
| `baseSpread` | 100 | Rating distance accepted at once |
| `spreadPerSecond` | 25 | How fast it widens |
| `maxWait` | 20 s | Then start with whoever fits. Option `--queue-wait-ms` |

After 10 seconds, for example, a player rated 1000 is matched with anyone from 650 to 1350.

## Good to know

- `maxGroups` is the number of matches the region's servers still have room for. When they are full,
  players keep their place in the queue.
- Regions never mix.
- Waiting tickets are kept sorted by rating, so long queues are no problem. Measured on one core:
  5000 waiting tickets take 3 ms, 20,000 take 15 ms, and in the worst case, only parties of three,
  48 ms.

## Changing it

- **Stricter or looser:** the settings above. Compare with [rank sizes](ranking.md#ranks).
- **Other criteria,** such as language or avoiding recent opponents: check them in
  `gather`, where parties that are too large are passed over.
- **Never start with bots:** leave out the `maxWait` condition in `poll`, and tell players how long they may wait.
