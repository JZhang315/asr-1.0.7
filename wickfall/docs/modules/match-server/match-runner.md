# Match runner

Runs one match in real time. It is the actor of the threading model: it connects the game rules, the
clock, the players and the worker pool.

| | |
| --- | --- |
| Files | `src/matchserver/match_runner.hpp`, `match_runner.cpp`, `match_timing.hpp`, `action_log.hpp` |
| Runs on | The match's strand, on any worker |
| Used by | [Match server process](match-server.md), [session manager](session-manager.md) |
| Uses | The rules in `game/match`, [replication](replication-manager.md), [spectators](spectator-manager.md), the [replay recorder](../../replays.md) |
| Tests | `MatchRunner.*` in `tests/services_test.cpp`; `many_matches` and `battle_streaming` in `tests/e2e.py` |

## The strand

Every match has a strand on the shared pool. Everything that touches the match is posted to it and
runs one after another, on whichever worker is free. So a match needs no locks, and while it waits
it uses no thread at all: 5000 waiting matches use no measurable CPU time.

Its public functions can be called from any thread. Each one only posts a task:

| Function | Purpose |
| --- | --- |
| `open()` | Start waiting for players |
| `join(who, link, id, lastSeq)` | A player or spectator showed a ticket. One that was overtaken by a later connection of the same client is refused with `superseded` |
| `leave(who, link)` | Their connection is gone. The seat stays theirs |
| `submit(who, link, command, id)` | A well-formed request |
| `expel(account)` | Hang up on someone who was banned. From then on their seat counts as ready, so that nobody waits for them |
| `cancel()` | Called off by the coordinator |

When the match is over it calls `OnFinished` with the report for the coordinator and the last message
for latecomers, or with nothing if the match broke down.

## The clock

The rules have no clock; the runner provides it, with two alarms:

| Alarm | Goes off |
| --- | --- |
| `phaseAlarm_` | When the phase is over (`phaseLength` in `match_timing.hpp`), or at once when everyone is ready |
| `battleAlarm_` | When the next piece of the battles is due |

An alarm that is reset cannot recall a wait that has already ended and is queued on the strand. So
each one carries a turn number, and an outdated one does nothing. Use `set` for every new timer.

## Battles

```
 strand:   combat_init begins ─────── answers requests ───────► results ──► combat
                │ copies of both boards, and a seed                 ▲
 pool:          ├──► battle 1 ──────────┐                           │
                ├──► battle 2 ────┐     │   the last one to finish  │
                ├──► battle 3 ────┼─────┴── posts all results ──────┘
                └──► battle 4 ────┘
```

`startCombat` posts each battle to the pool as a task of its own. The tasks share nothing but a
counter; the one that brings it to zero posts the results to the strand. Combat begins when they are
in **and** the 2 seconds of `combat_init` are over.

While combat runs, `tellMore` sends the battles piece by piece. Due times are counted from the
beginning of combat, so delays do not add up.

## When something goes wrong

Every task on the strand runs inside `guarded`. If it throws, the match is cancelled, its players are
told, the coordinator hears `failed`, and all other matches carry on.

A battle that throws on the pool is caught there and reported to the strand, with the same result.

If recording the match fails, only its replay is lost: `record` drops the recorder, and the match goes on.

## Actions that count once

A player with a bad connection sends an action again if its answer never came. Each seat has an
`ActionLog`, which remembers what became of the last 128 numbered actions: a number it knows gets the same
answer again and changes nothing. An action meant for an earlier round is refused with `too_late`. See
[Unstable connections](../../unstable-connections.md).

## Changing it

- **Another phase:** add it to `Phase` and `Match::advance`, give it a length in `phaseLength`, and a
  case in `enterPhase`. Then add its name in `game_json` and tell the [client](../client/unity-client.md).
- **Another request:** see [Command validator](command-validator.md#changing-it).
- **Something slow,** such as a database: never wait for it on the strand. Start it elsewhere and
  post the answer back with `onStrand`.
