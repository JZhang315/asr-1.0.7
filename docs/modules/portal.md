# Module: portal - accounts, content and rewards

Purpose: the server side of the [player portal](../portal.md). Directory: `server/src/portal/`, plus
`web/HttpServer`, `core/Json` and `core/Calendar`. It runs in the process that owns the accounts (roles
`all` and `lobby`) and is the only place that grants rewards.

| File | Class | Responsibility |
|---|---|---|
| `game/PlayerServices.h` | `PlayerServices` | what the lobby tells the portal: login allowed?, player online, battle finished. The lobby works without one |
| `PortalService` | `PortalService`, `RateLimiter` | accounts, bans, web sessions, check-in, reward rules, first administrator |
| `LobbyLink` | `GameLink` -> `LobbyLink` | what the portal asks of the lobby: reward notice, kick, presence |
| `PortalApi` | `PortalApi` | routes, access rules, validation, JSON, static files |
| `PortalStore.h` | `PortalStore`, `Commit` | storage interface (synchronous, thread-safe) |
| `FilePortalStore`, `MySqlPortalStore` | | the two backends, chosen by `db_type` |
| `web/HttpServer` | `HttpServerConnection`, `HttpApp` | HTTP/1.1: keep-alive, bodies, uploads to disk, files with ranges and back-pressure |

## Threads

```
portal IoLoop (1 thread)   parse, collect bodies, write uploads, stream files
        | HttpApp::handle                         ^ done(reply) -> IoLoop::post
portal ThreadPool          PortalApi::process -> PortalService -> PortalStore (may block)
        | accounts: post to the lobby strand and wait for the answer
lobby strand               AccountRepository, LoginManager; calls PlayerServices, never waits for the portal
```

The portal has its own loop, acceptor and pool, so a large download or a slow query cannot delay a game
frame. At shutdown the portal pool is drained before the worker pool, because its jobs wait for the lobby
strand.

## Rules worth knowing

* `PortalStore::commit` applies a login, a battle and their rewards completely or not at all: one MySQL
  transaction, or one line in `journal.jsonl`. A torn last line after a crash is skipped.
* `(account, kind, ref)` is unique in both backends; `RewardRow::granted` says whether this call paid it.
* `PortalService::lockOf(account)` serialises check-ins and battles of one account in the process; MySQL adds
  the row lock on `portal_profiles`.
* `loginAllowed` runs on the lobby strand and uses an in-memory set of banned ids.
* `HttpApp::admit` runs before the body is read: uploads are authorised before a byte is stored. A refused
  body is still read (up to 64 MB) so the browser receives the answer.
* `ConnectionHandler::onDrained` (new in `net/Connection`) drives file streaming in 64 KB steps. Game sessions
  do not use it, and sending never counts as client activity unless a handler calls `noteActivity`.

## Adding things

* A reward: `RewardKind`, `toString`, `kRewardKinds`, `RewardSettings`, the rule in `checkIn` or
  `recordBattle`, `rewardTitle`; web `types.ts` and `format.ts`; C# `RewardKind`.
* A table: `PortalStore`, both backends, `tools/schema.sql`, a test in `PortalTests.cpp` (run it with
  `ARENA_TEST_MYSQL` too).
