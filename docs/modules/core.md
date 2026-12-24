# Module: core

Purpose: platform abstraction and the building blocks every other module uses. No game knowledge.
Directory: `server/src/core/`.

| File | Class / functions | Responsibility |
|---|---|---|
| `Platform.h/.cpp` | namespace `arena::platform` | socket type, `init()`/`shutdown()` (WSAStartup, `SIGPIPE`), error helpers, socket options, `recvBytes`/`sendBytes`, `listenTcp`, `peerAddress`, clocks, `setThreadName` |
| `Logger.h/.cpp` | `Logger`, `LogLine`, `LOG_*` macros | thread-safe stream logger with level filter before formatting, console + optional file |
| `Config.h/.cpp` | `Config`, `ServerSettings` | `key = value` parser, `--key=value` overrides, typed getters, `fromConfig` with clamps (`io_threads`, `worker_threads`, `battle_workers`, `mysql_pool_size` >= 1; `ready_timeout_sec` >= 0; `tick_ms` >= 20; `snapshot_every_ticks` >= 1) |
| `Executor.h` | `Executor` | the one-method interface `bool submit(Task)` that `ThreadPool`, `BattleWorker` and `Strand` implement |
| `ThreadPool.h/.cpp` | `ThreadPool : Executor` | fixed-size worker pool: `start`, `stop(drain)`, `submit`, `queued`, `active`, `completed`, exception isolation |
| `Strand.h/.cpp` | `Strand : Executor` | serial executor on top of any `Executor`: `create(exec)`, `post`, `submit`, `pending`, `kBatch = 32`, `drainInline` fallback |
| `Scheduler.h/.cpp` | `Scheduler`, `TimerId` | timer thread: `scheduleOnce`, `scheduleRepeat`, `cancel`, drift-free re-arm |
| `Random.h/.cpp` | `Rng`, `randomToken`, `randomSeed` | xorshift64* for deterministic battles; `std::random_device` for 32-hex tokens and seeds |
| `Sha256.h/.cpp` | `sha256`, `sha256Hex`, `hashPassword` | standalone SHA-256; `hashPassword(pw, salt, 2000)` re-mixes the salt each round |
| `Stats.h` | `Stats`, `statMax` | process-wide `std::atomic<int64_t>` counters (network, lobby, rooms, db, http) |

## Executor and its implementations

```
Executor::submit(Task) -> bool          false = executor stopped, task dropped
   ThreadPool     shared queue, worker_threads threads             hosts: lobby strand, password hashing
   BattleWorker   own queue, one pinned thread (game/BattleWorker)  hosts: room strands
   Strand         serial queue; forwards drain() to the executor it was created on
```

`Room` receives an `Executor&` and never knows whether it runs on a pool or a pinned thread; the
`BattleCoordinator` decides. `AccountRepository` callbacks take an `Executor&` to reply on (the
lobby strand).

## Threading contract

| Component | Thread safety |
|---|---|
| `platform::*` | stateless; `init()` uses `std::call_once` |
| `Logger` | fully thread-safe |
| `Config` | populated in `main` before threads start, read-only afterwards |
| `ThreadPool` | `submit` from any thread; `start`/`stop` from the owner |
| `Strand` | `post`/`submit` from any thread; tasks run one at a time, in order |
| `Scheduler` | all public methods from any thread; callbacks run on the scheduler thread |
| `Rng` | one instance per `Battle`, used only on that room's worker |
| `Stats` | lock-free |

## Key behaviours

**ThreadPool::workerLoop** waits on the condition variable for `stopping_ || !queue_.empty()`, pops
under the lock, runs outside it, counts `active_` and `completed_`, logs and swallows exceptions.
`stop(drain=true)` lets workers finish the queue; `stop(false)` clears it first. `submit` returns
`false` once stopping.

**Strand::post** pushes the task and, if `scheduled_` was false, submits `drain()` to the executor.
`drain()` runs up to 32 tasks then re-submits itself. If the executor refuses the submit (it is
stopping), `drainInline()` runs the whole queue on the calling thread; `scheduled_` stays set during
that, so serialisation still holds. This is what lets a room's final `onRoomFinished` and the
lobby's final storage writes complete during shutdown.

**Scheduler::run** sleeps until the earliest deadline; a repeating entry is re-armed at
`deadline + interval`, or `now + interval` when it fell behind, so a paused process does not fire a burst.

**Logger**: `ARENA_LOG(lvl)` short-circuits before building the stream when the level is disabled.

## Config keys read here

All keys are read in `ServerSettings::fromConfig`; the table is in [operations.md](../operations.md).
`main.cpp` additionally reads `config` (path of the config file).

## Extension points

* **Dynamic pool sizing**: add `resize(n)` to `ThreadPool`; strands do not care about pool size.
* **Another executor** (for example an I/O loop as executor, or a remote node proxy): implement
  `Executor::submit`; `Strand::create` accepts it unchanged.
* **Structured logging**: `Logger::write` is the single sink.
* **Config formats**: `Config` is a `map<string,string>`; a JSON or env loader only needs `set(key, value)`.
* **Metrics export**: `Stats` fields are plain atomics; a Prometheus text endpoint is a loop over them.
