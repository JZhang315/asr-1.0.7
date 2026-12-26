# Profiles

Stores accounts, their record, and which matches are over.

| | |
| --- | --- |
| Files | `src/coordinator/profile_store.hpp`, `profile_store.cpp`; `journal.hpp`, `journal.cpp`: the file; `backup.hpp`, `backup.cpp`: copies of it |
| Runs on | The coordinator's thread |
| Used by | [Coordinator core](coordinator.md) |
| Tests | `StoreTest.*`, `BackupTest.*` in `tests/services_test.cpp`; `backups` and `recovery` in `tests/e2e.py` |

## Interface

| Function | Purpose |
| --- | --- |
| `create(name, identity)` | A new account: rating 1000, level 1 |
| `find(id)`, `findByIdentity(identity)` | Look one up, or null |
| `closeMatch(matchId, changes, endedAt)` | Record the end of a match and all its changes in one write. False, changing nothing, if it was already closed |
| `isClosed(matchId)` | Whether its result has been counted, or it was void |
| `rename(id, name)` | |
| `search(text, most)` | For operators: by account number, Steam ID or part of the name. Looks through everyone |
| `leaders(count)` | The leaderboard, best first. Only people who have played |

## The file

Profiles are kept in memory and written to a file of JSON lines (`--data`). There are two kinds of
line:

| `t` | Contents |
| --- | --- |
| `profile` | An account: `id`, `name`, `identity`, `rating`, `peak`, `games`, `wins`, `top4`, `xp`, `wax`, `recent` (the last 20 matches) |
| `closed` | A match: `id`, `at` (Unix seconds), and `changes`: `[account, rating change, place, xp, wax]` for each player |

A `profile` line for an account that is there already replaces it; `rename` writes one. `Journal` is the class behind it,
and also behind [moderation](moderation.md). New lines are only ever added at the end. At startup the file is read, and rewritten in short form: a
new file is written next to it and then takes its place. Only the owner of the process may read it.

## What survives what

| Event | Result |
| --- | --- |
| The coordinator crashes | Nothing is lost: every write is flushed before anyone hears of it |
| It crashes in the middle of a write | The incomplete last line is dropped at startup, and the match server sends the result again |
| Power failure | At most the last second is lost: `Backup` forces new lines onto the disk once a second, on a thread of its own |
| The file is damaged anywhere else, or gone | The coordinator refuses to start rather than lose accounts silently; if it is gone, it starts empty. [Go back to a copy](../../going-live.md#backups) |
| The disk is full | The coordinator stops, rather than hand out ratings that vanish at the next start |

Match results count once even if they are delivered several times, because the ids of the last 20,000
closed matches are remembered.

## Good to know

- The file contains no login tokens, only their hashes. It does contain names and SteamIDs, so treat
  it as personal data.
- Never let two coordinators use the same file.
- Files from before Steam login and progression are still read.

## Changing it

This class is the place for a database. Keep the four functions that write or decide
(`create`, `findByIdentity`, `closeMatch`, `isClosed`) with the same promises; `closeMatch` in
particular must be one transaction. Two things to watch out for:

- Everything runs on one thread, so database calls have to be asynchronous. That means changing the
  interface to report back later, as [authentication](authentication.md) does.
- The leaderboard is a sorted set in memory; a database needs an index on the rating.
