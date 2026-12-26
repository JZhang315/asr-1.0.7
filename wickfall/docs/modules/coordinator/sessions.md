# Sessions

Knows which accounts are connected, and through which connection.

| | |
| --- | --- |
| Files | `src/coordinator/session_manager.hpp`, `session_manager.cpp` |
| Runs on | The coordinator's thread |
| Used by | [Coordinator core](coordinator.md), and through it [shared objects](shared-objects.md) |
| Tests | `session` and `weak_signal` in `tests/e2e.py` |

Not to be confused with the match server's [session manager](../match-server/session-manager.md),
which knows tickets instead of accounts.

## Interface

| Function | Purpose |
| --- | --- |
| `open(account, conn, from)` | Attach a connection after login. An older one gets `logged_in_elsewhere` and is closed; one of the same running client is just closed |
| `isOutdated(account, from)` | Whether this login was overtaken by a later one of the same client. It is then refused with `superseded` |
| `connectionLost(account, conn)` | The connection is gone. True if it was the current one |
| `offlineFor(now, time)` | Accounts that have been offline for at least this long |
| `expire(now, grace)` | The same, and end their sessions |
| `exists(account)`, `isOnline(account)` | Has a session at all; has a connection right now |
| `send(account, message)`, `sendToAll(message)` | Dropped without an error if they are offline |
| `dismiss(account, last)` | Tell them why, and hang up. They count as offline at once |

## Life of a session

```
 login ──► online ──► connection lost ──► offline ──► 90 s pass ──► ended
              ▲                             │
              └───────── login again ───────┘
```

| When | Party | Lobby | Queue | Running match |
| --- | --- | --- | --- | --- |
| Connection lost | Kept | Kept | Kept for 15 s, but passed over: seven others should not wait for someone who has left | Not affected |
| Back in time | Still there | Still there | Still there | `MatchFound` and `ServerConnectionInfo` are repeated |
| Session ended | Left | Left, if it has not started | | Not affected; they can still return to it |

The times are set with `--session-grace-ms` and `--queue-grace-ms`.

## Good to know

`send` drops messages to players who are offline. That is safe because nothing lasting travels that
way: shared objects are sent in full at the next login. Keep it so when adding messages.
