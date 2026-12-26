# Session manager

Decides who gets into which match, and passes their requests on.

| | |
| --- | --- |
| Files | `src/matchserver/session_manager.hpp`, `session_manager.cpp` (class `MatchSessionManager`) |
| Runs on | The network thread |
| Used by | [Match server process](match-server.md) |
| Uses | [Command validator](command-validator.md), [match runner](match-runner.md) |
| Tests | `reconnect`, `hostile` and `spectators` in `tests/e2e.py` |

## Tickets

The match server knows no accounts and no logins. A ticket, 128 random bits made by the coordinator,
stands for one place in one match, as a player or as a spectator, for as long as the match lasts.
Whoever presents it takes that place.

| Function | Purpose |
| --- | --- |
| `accept(socket, tls, encryptedOnly)` | A new connection. It has to show a ticket within 20 seconds |
| `addMatch(match)`, `removeMatch(match)` | Make its tickets valid, or invalid |
| `addSpectator(match, account, seat, ticket, limit)` | Admit a spectator. A second ticket for the same account replaces the first |
| `expel(match, account)` | Banned: hang up, and forget their ticket |
| `keepResult(match, outcome)` | Keep the final result, and how the rounds went, for players who are away |

## What happens to a message

1. **First message:** must be `JoinMatch` or `ReconnectRequest` with the right version and a known
   ticket. Anything else is refused and the connection closed.
2. **`Ping` and `CatalogRequest`:** answered here, without troubling a worker.
3. **Everything else** goes through the [command validator](command-validator.md). Malformed requests
   are answered here; good ones are queued on the match.

## Reconnecting

Losing the connection changes nothing for the seat: its units stay, they fight, and it earns income.
When the player comes back with the same ticket, the [replication manager](replication-manager.md) brings
them up to date.

If the old connection is still there, for instance because a phone changed networks, the new one
replaces it, and the old one is told `joined_elsewhere`. Requests that were still on their way from
the old connection are ignored.

After the match, `farewells_` keeps the last message and all round results for 3 minutes. A ticket then gets
`{"over": true}`, the round results it has missed, and that message.

## Changing it

- **How long results are kept:** `kKeepResults`.
- **Permissions for spectators** belong in `Coordinator::spectate`, before a ticket is made.
