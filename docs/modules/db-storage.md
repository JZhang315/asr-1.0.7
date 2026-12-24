# Module: db - data storage layer

Purpose: persistent accounts, lifetime statistics and battle history behind one asynchronous
interface, so the game management layer never blocks on storage. Directory: `server/src/db/`.

| File | Class | Responsibility |
|---|---|---|
| `AccountRepository.h` | `AccountRepository`, `AccountRecord`, `BattleRecord`, `BattleStatsDelta` | the interface and the plain records that cross the layer boundary |
| `FileAccountRepository.h/.cpp` | `FileAccountRepository` | TSV file backend over `game/AccountStore`; inline, for development and offline use |
| `MySqlAccountRepository.h/.cpp` | `MySqlAccountRepository`, `MySqlConfig` | MySQL / MariaDB backend with a small thread pool; stub when `ARENA_HAS_MYSQL=0` |
| `MySqlConn.h` | `MySqlConn` | one connection: escaping, timing, reconnect rule; shared with `portal/MySqlPortalStore` |
| `RepositoryFactory.h/.cpp` | `createAccountRepository(settings, err)`, `mysqlConfig(settings)` | picks the backend from `db_type` |
| `tools/schema.sql` | | DDL for manual setup; the same statements run at startup with `mysql_auto_schema=true` |

## Interface

```cpp
class AccountRepository {
    bool start(std::string* err);      // validate configuration, open files/connections; false = fail fast
    void stop();                       // finish queued jobs, close
    void findByName(username, Executor& replyTo, FindCallback cb);  // cb(ok, optional<AccountRecord>)
    void create(const AccountRecord&, Executor& replyTo, FindCallback cb);   // duplicate -> ok=true, nullopt
    void findById(accountId, Executor& replyTo, FindCallback cb);            // portal
    void list(const AccountQuery&, Executor& replyTo, ListCallback cb);      // portal: name search, id filter, paging; cb(ok, rows, total)
    void updatePassword(accountId, salt, passHash, Executor& replyTo, DoneCallback cb);   // portal
    void touchLogin(accountId, whenMs);                                      // fire-and-forget
    void applyBattleResult(const std::vector<BattleStatsDelta>&);            // fire-and-forget
    void recordBattle(const BattleRecord&);                                  // fire-and-forget
    std::string describe(); size_t accountCount(); size_t pendingJobs(); uint64_t errorCount();
    // session registry mirror (defaults are no-ops; MySQL implements them)
    void upsertSession(const SessionRow&);                                   // fire-and-forget, idempotent
    void removeSession(uint64_t accountId);                                  // fire-and-forget
    void loadSessions(lobbyNode, sinceMs, Executor& replyTo, SessionsCallback cb);  // cb(ok, rows)
};
```

`SessionRow`: `accountId, username, lobbyNode, ownerNode (gateway id, empty = lobby itself), connId,
token, state, roomId, battleNode, connected, updatedMs`.

Rules:

* `ok == false` means a storage error; "not found" is `ok == true` with an empty optional.
* `replyTo` is always the lobby strand. Backends never call the callback on their own thread; they
  `replyTo.submit(...)` so the `LoginManager` continues single-threaded.
* Records are copies. The storage layer never sees `Player`, `GameSession` or `Room`.
* `accountCount()` may be cached (MySQL caches the startup `COUNT(*)` and increments on create).

## FileAccountRepository

* `start` loads `<data_dir>/accounts.tsv` through `AccountStore::load`; `stop` saves if dirty.
* `findByName`/`create` run inline on the lobby strand and post the callback back.
  `create` uses `AccountStore::createWithHash(username, salt, passHash, createdMs)` because the
  hash was already computed on the pool.
* `touchLogin`, `applyBattleResult` mutate the in-memory accounts and mark the store dirty;
  `recordBattle` is a no-op (no battle history in the file backend).
* The session methods keep the base-class defaults (no-ops; `loadSessions` answers an empty list), so
  with the file backend the session registry lives only in lobby memory and does not survive a restart.
* `saveIfDirty()` is called by a lobby timer every `account_save_interval_sec` and at shutdown;
  a failed save increments `errorCount()`.

## MySqlAccountRepository

Configuration (`MySqlConfig`, filled from `mysql_*` keys): host, port, user, password, database,
`poolSize` (threads = connections), `connectTimeoutSec` (also read/write timeout), `autoSchema`.

Startup (`start`): `mysql_library_init` once; a probe connection validates host, credentials and
database synchronously; with `autoSchema` the `CREATE TABLE IF NOT EXISTS` statements run;
`SELECT COUNT(*) FROM accounts` seeds the cached account count; then `poolSize` threads named
`db-N` start. Any failure returns `false` with the `mysql_error` text and `GameServer::start` aborts.

Runtime:

* Jobs (`std::function<void(Conn&)>`) go into one deque; `pendingJobs()` reports its length.
* Each thread owns one `Conn`. Before a job it connects if needed; a failed connect counts an error
  and sleeps one second so a down database does not spin the CPU. The job then runs and fails,
  which for `findByName`/`create` means `cb(false, nullopt)` and a `LoginRes(InternalError)`.
* `Conn::query` wraps `mysql_real_query`, counts `Stats.dbQueries` and `dbTimeUsTotal`, and on
  `CR_SERVER_GONE_ERROR` (2006) or `CR_SERVER_LOST` (2013) reconnects and retries once
  (`Stats.dbReconnects`). Other errors are returned; `Stats.dbErrors` and `errorCount()` count them.
* Strings are escaped with `mysql_real_escape_string`; `create` treats `ER_DUP_ENTRY` (1062) as
  "already exists" and returns `ok=true, nullopt`, which `LoginManager` resolves by looking the name up again.
* SQL used: `SELECT <cols> FROM accounts WHERE username=...`; `INSERT INTO accounts (username, salt,
  pass_hash, created_ms, last_login_ms)`; `UPDATE accounts SET last_login_ms=...`; `UPDATE accounts
  SET battles=battles+1, wins=wins+?, losses=losses+?, kills=kills+?, deaths=deaths+? WHERE id=...`;
  `INSERT INTO battles (...)` then `INSERT INTO battle_players (...) VALUES (...), (...)` using the
  new battle id; sessions: `INSERT INTO sessions (...) VALUES (...) ON DUPLICATE KEY UPDATE ...`
  (idempotent, so a retry after a reconnect is safe), `DELETE FROM sessions WHERE account_id=...`,
  `SELECT ... FROM sessions WHERE lobby_node=? AND updated_ms >= ?` for the restart reload.
* `stop()` sets the stopping flag, lets each thread drain the remaining queue, joins, and calls
  `mysql_thread_end` per thread. `GameServer::teardown` stops the repository last so the final
  battle results queued by the drained strands are written.

Schema (`tools/schema.sql`):

| Table | Columns |
|---|---|
| `accounts` | `id` (PK, auto increment), `username` (unique, 24), `salt` (16), `pass_hash` (64 hex), `wins`, `losses`, `kills`, `deaths`, `battles`, `created_ms`, `last_login_ms` |
| `battles` | `id`, `room_id`, `room_size`, `winner_team` (255 = draw), `reason` (`BattleEndReason`), `duration_sec`, `started_ms`, `ended_ms` (indexed) |
| `battle_players` | `battle_id` + `slot` (PK), `account_id` (indexed; bots use ids >= 0xB000000000000000), `team`, `kills`, `deaths`, `level`, `won`, `is_bot` |
| `sessions` | `account_id` (PK), `username`, `lobby_node` (lobby that owns the row), `owner_node` (gateway holding the socket, empty = lobby), `conn_id`, `token` (32), `state` (`PlayerState`), `room_id`, `battle_node`, `connected`, `updated_ms`; key `(lobby_node, updated_ms)` |

`password` hashing is identical for both backends: `hashPassword(pw, salt, 2000)` from
`core/Sha256`, 16-hex salt, 64-hex digest, computed on the general pool by `LoginManager`.

## Behaviour when the database is unavailable

| Moment | Behaviour |
|---|---|
| at startup | `start()` fails; the server logs `startup failed: mysql connect: ...` and exits with code 1 |
| connection lost while running | the next query gets 2006/2013, reconnects and retries once; if the server is still down the job fails, `dbErrors` increments, the thread pauses 1 s before the next connect |
| logins during an outage | `LoginRes(InternalError)` (`loginsFailed` increments); clients may retry |
| battle results during an outage | the `UPDATE`/`INSERT` jobs fail and are **not** retried (they are fire-and-forget); the error count on the dashboard "Storage" tile shows it |
| session registry during an outage | upserts/removes fail the same way; the in-memory registry stays correct, but a lobby restart during or right after the outage reloads stale or missing rows (affected clients fall back to `LoginReq`) |
| queue growth | unbounded by design; `dbPending` on the dashboard; a long outage with many battles ending means lost statistics, not memory exhaustion in practice (a few hundred bytes per job) |

## Threading contract

| Thread | Touches |
|---|---|
| lobby strand | all `AccountRepository` calls; `FileAccountRepository` internals |
| `db-N` | its own `Conn`, the shared job deque under `mu_` |
| any | `describe`, `accountCount`, `pendingJobs`, `errorCount` (atomics or constant strings) |

Only lobby roles (`all`, `lobby`) create a repository; gateway and battle nodes never touch storage.

## Config keys read

`db_type`, `data_dir`, `account_save_interval_sec` (file); `mysql_host`, `mysql_port`, `mysql_user`,
`mysql_password`, `mysql_database`, `mysql_pool_size`, `mysql_connect_timeout_sec`, `mysql_auto_schema`;
`node_id` ends up in `sessions.lobby_node`.

## Stats updated

`dbQueries`, `dbTimeUsTotal`, `dbReconnects`, `dbErrors` (MySQL); `accountsTotal` is refreshed by the
lobby from `accountCount()`.

## Extension points

* **Another database** (PostgreSQL, SQLite, Redis): implement the six virtual methods plus the four
  read-only ones, add a branch to `RepositoryFactory`, add the config keys to `ServerSettings`.
  Reuse the job-queue/thread pattern from the MySQL `Impl`.
* **Prepared statements**: `Conn::query` takes a string; switch to `mysql_stmt_*` inside the same
  class, keeping the retry-on-2006/2013 loop.
* **Retry queue for fire-and-forget jobs**: wrap `applyBattleResult`/`recordBattle` jobs in a
  retry-with-backoff loop inside the thread, bounded by a maximum age.
* **Bounded queue / shedding**: cap `jobs_` and drop `touchLogin` first when full.
* **Read replicas**: route `findByName` to a second pool with its own `MySqlConfig`.
* **Leaderboards**: `battle_players` and `accounts` already hold what is needed; add a `topPlayers`
  query returning through the same callback pattern and a `/api/leaderboard` dashboard route.
