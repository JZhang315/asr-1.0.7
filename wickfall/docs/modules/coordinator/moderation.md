# Moderation

What operators decide, and what players report about each other. How to use it is in
[Going live](../../going-live.md#operators).

| | |
| --- | --- |
| Files | `src/coordinator/moderation.hpp`, `moderation.cpp`: what is kept; `operator.cpp`: what is done; the page is `Desk.tsx` and `Confirm.tsx` in `monitor/src` |
| Runs on | The coordinator's thread |
| Used by | [Coordinator core](coordinator.md), [monitor](monitor.md) |
| Tests | `ModerationTest.*` in `tests/services_test.cpp`; `operators` and `unity_client_service` in `tests/e2e.py` |

## Interface

| Function | Purpose |
| --- | --- |
| `banOf(account, now)` | The ban that applies now, or null |
| `ban(account, ban)`, `lift(account)` | |
| `service()`, `setService(service)` | Notice, maintenance, oldest build |
| `report(report)` | False if this player reports too much. The same about the same match twice counts once |
| `suspects(most, now)` | Those reported by the most different people within 30 days |
| `settle(account)` | Someone has looked at the reports: forget them |
| `log(action)` | What an operator did |

## Where it takes effect

| What | Where |
| --- | --- |
| A ban | `finishLogin` refuses the login. `shutOut` takes someone who is online out of queue, lobby and party, closes the connection, and has the match server do the same (`expel`). Their ticket is worth nothing any more, and their seat counts as ready, so that nobody waits |
| Maintenance | `inMaintenance`: no queueing, no starting a lobby. `tick` empties the queue when it begins |
| A notice | `ServiceNotice` to everyone online, and after each login |
| The oldest build | `onMessage`, before anything else about a login is looked at |

## Orders

The page sends them to the [monitor](monitor.md)'s port, and so can you:

```sh
curl -s -H "Authorization: Bearer $WICKFALL_ADMIN_KEY" http://127.0.0.1:7080/api/act \
  -d '{"do": "notice", "text": "Servers restart at 18:00", "by": "Ann"}'
```

| `do` | Other fields |
| --- | --- |
| `find` | `text`: an account number, a Steam ID or part of a name. Up to 20 players |
| `ban` | `account`, `hours` (0: for good), `reason`: up to 200 characters, for the player to read |
| `unban`, `settle` | `account` |
| `rename` | `account`, `name` |
| `notice` | `text`, up to 500 characters; empty to take it down |
| `maintenance` | `on`, and with `true` also `in_minutes` |
| `min_build` | `build`; 0 lets everyone in |
| `cancel_match` | `match` |
| `drain` | `server` |

All but `find` need `by`, the name of whoever does it. The answer has `error`, a sentence, if it was not done.

## The file

`--moderation` is a [journal](profiles.md#the-file) like the one for profiles, with these kinds of line: `ban`, `lift`, `service`,
`report`, `settled` and `action`. At startup, bans that have ended and reports older than 30 days are dropped, and all but the last 1000
actions. It contains names and accusations, so treat it as personal data.

## Changing it

- **Another reason for reports:** `kReasons` in `moderation.cpp`, and `ReportReasons` in the Unity package.
- **Another order:** `Coordinator::act`, then a button in `Desk.tsx`. Use `Confirm` for what cannot be taken back.
- **Different rights for different operators:** one key per person, and a list of who may do what, checked in `Monitor::answer`.
- **Automatic bans:** better not from reports alone; people report whoever has beaten them.
