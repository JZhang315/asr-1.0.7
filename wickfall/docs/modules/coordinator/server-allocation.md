# Server allocation

Places each match on a match server, and recovers when either side fails.

| | |
| --- | --- |
| Files | `src/coordinator/server_allocation.hpp`, `server_allocation.cpp`, `node_registry.hpp` |
| Runs on | The coordinator's thread |
| Used by | [Coordinator core](coordinator.md) |
| Talks to | The [match server process](../match-server/match-server.md), over the [internal link](../../protocol.md#internal-link) |
| Tests | `NodeRegistry.*` in `tests/services_test.cpp`; `recovery`, `server_loss`, `drain` and `same_name` in `tests/e2e.py` |

## Interface

| Function | Purpose |
| --- | --- |
| `create(accounts, region)` | A new match record, with a random ticket for each player |
| `place(matchId)` | Find it a server. Ends in `onRunning` or `onVoid` |
| `matchOf(account)` | The match a player is in, or null |
| `admitSpectator(match, spectator, watched, done)` | Ask the server to let someone watch |
| `regions()` | Known regions and how many matches still fit |
| `cancel(match, reason)`, `expel(match, account)`, `drain(server)` | What [operators](moderation.md) ask for |
| `tick()` | Check time limits |

It reports back through `Hooks`: `onRunning`, `onVoid(reason)` and `onResult(placements)`.

## Choosing a server

`NodeRegistry::pick` takes the server in the region that uses the smallest share of its capacity.
Servers that are full, stopping or disconnected are left out, and so are those already tried for this
match.

```
 pick ──► allocate ──► allocated ──► running
   ▲          │
   └──────────┴── refused, silent for 5 seconds, or disconnected
 no server left ──► void: no_servers
```

A server that accepts after the coordinator has given up on it is told to cancel, so that no match
runs twice.

## Time limits

| Limit | Value |
| --- | --- |
| Answer to `allocate` or `admit_spectator` | 5 seconds |
| Silence before a server's link is closed | 10 seconds; a heartbeat comes every 2 |
| Before a disconnected server's matches are void | 30 seconds, `--node-grace-ms` |

When a link drops, matches that nobody has been sent to yet are offered to another server at once.
Running ones wait, because they may well still be running behind a broken link.

## After a restart

A server that registers lists the matches it is running and the results it could not deliver. The
coordinator compares this with its own records in `registerNode`; the
[architecture guide](../../architecture.md#failures) lists all cases. After a restart of the
coordinator it adopts unknown matches, together with their players and tickets, so players can still
be sent back to them.

## Two servers with one name

Each server has a name (`--node`) and, for each start, a random `instance`. While a server is connected,
another instance with the same name is `rejected`, because taking over would cost the first one its
matches. It keeps trying, so a server that was restarted gets in as soon as the old link is closed, after
10 seconds at the latest.

## When a match is void

| Reason | Cause |
| --- | --- |
| `no_servers` | Every server of the region was tried |
| `server_lost` | The server stayed away too long, or came back without the match |
| `server_error` | The match broke down on the server |
| `stopped_by_operator` | An operator stopped it |

Ratings stay as they are, and the match id is closed, so that a late result does not count.

## Changing it

- **Starting servers on demand:** `regions()` shows how much room is left. Start new processes when
  it runs low; they register themselves.
- **Another placement policy,** such as filling servers one by one to be able to stop the others:
  `NodeRegistry::pick`, which has no networking and is easy to test.
