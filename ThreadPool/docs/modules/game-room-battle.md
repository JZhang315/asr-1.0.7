# Module: game (battle processing layer) - BattleWorker, Room, Battle

Purpose: run matches. `BattleWorker` is the pinned thread, `Room` is the networked shell (members,
ready-up, timer, broadcasting), `Battle` is the deterministic simulation that knows nothing about
sockets or time. Files: `server/src/game/BattleWorker.h/.cpp`, `Room.h/.cpp`, `Battle.h/.cpp`.

## BattleWorker and BattleWorkerPool

```cpp
class BattleWorker final : public Executor {  start(); stop(); bool submit(Task);
    int index(); size_t queued(); uint64_t executed(); int rooms(); void addRoom(); void removeRoom(); bool inWorkerThread(); };
class BattleWorkerPool { BattleWorkerPool(int count); start(); stop(); size(); BattleWorker& at(i); BattleWorker& leastLoaded(); };
```

* One thread per worker, named `battle-N`, with its own deque and condition variable. `run()` pops a
  task, executes it inside `try/catch`, counts `executed_`. `stop()` sets the stopping flag, the
  thread drains the remaining queue, then joins. `submit` returns `false` once stopped.
* `rooms_` is an atomic maintained by the `BattleCoordinator` (`addRoom` on create, `removeRoom` on
  finish). `leastLoaded()` returns the worker with the fewest rooms, lowest index on ties.
* A room's `Strand` is created on its worker, so every room task runs on that thread. The tick timer
  still comes from the `Scheduler`, which only posts to the strand.
* Dashboard: `/api/stats` `battleWorkers[] {index, rooms, queued, executed}` and one row per worker in
  the Threads table.

## Room

| Member | Thread | Behaviour |
|---|---|---|
| `Room(id, size, host, exec, sched, settings, workerIndex)` | lobby strand or battle node strand | `host` is the `RoomHost` (the `Lobby` in-process, or `BattleNodeService` on a battle node); `Strand::create(exec)`, `Battle` with `makeConfig` (`roomSize`, `dt = tick_ms/1000`, `maxDurationSec = battle_max_sec`, random seed) |
| `addMember(slot, accountId, name, isBot, session)` | room strand | `session` is a `shared_ptr<Session>` (`GameSession` or `RemoteSession`); `team = slot % 2`, `connected = bot or live session`, `ready = false`; `battle_.addHero(slot, team)` |
| `start()` | room strand | phase `Waiting`; `RoomEnter` to connected humans; `ready_timeout_sec == 0` or everyone already ready -> `beginCountdown` now, else `readyDeadline = now + ready_timeout_sec`; `scheduleRepeat(tick_ms)` -> `tick()` |
| `memberReady(id)` | room strand | human, present, not left, not already ready: `ready = true`, `RoomReady{roomId, slot, 1, readyCount, needed = size}` to all; all humans ready -> `beginCountdown` |
| `beginCountdown(now)` | room strand | once: `startAt = now + battle_countdown_sec`; `BattleStart` (with `startInMs`) to connected humans |
| `tick()` | room strand | Waiting: abandonment checks, countdown start on all-ready or deadline, transition to `Running` when `now >= startAt` (`battle_.start()`, `battlesStarted++`, `lobby.onRoomRunning`, first snapshot). Running: fixed-step catch-up (max 5), events + snapshot coalesced into one `send` per member, abandonment, stats |
| `handleInput(id, msg)` | room strand | present, not left, connected, `Running`; 20 per rolling second; `battle_.applyInput(slot, msg)` |
| `memberDisconnected(id)` | room strand | `connected=false`, hero flagged idle, `RoomPlayerStatus(slot,0)` to others |
| `memberReconnected(id, session)` | room strand | rebind, unflag, `RoomEnter` (always), `BattleStart` only if the countdown began, snapshot only if `Running`, `RoomPlayerStatus(slot,1)` to others |
| `memberLeft(id)` | room strand | `left=true`; status broadcast; all humans left -> `finish(Abandoned)` |
| `terminate(reason)` | room strand | `finish(reason)` (`ServerStop` at shutdown) |
| `summary()`, `phase()`, `workerIndex()` | any | `RoomSummary` copy (`id, size, worker, phase, tick, elapsedSec, humans, bots, connected, ready, baseHp[2], baseMaxHp[2], createdMs, names`) |

Ready-up rules: `allHumansReady()` ignores members who left; `readyCount()` counts bots as ready, so
a 2v2 with one human shows `3/4` until that human is ready. A disconnected human who never presses
Ready delays the countdown only until `ready_timeout_sec`.

Abandonment: during `Waiting` a room ends when all humans left or when no human has been connected
for `room_idle_close_sec`; during `Running` the same rule applies with `lastHumanSeenMs_` refreshed
every tick while any human is connected.

`finish(reason)`: idempotent; phase `Finished`, timer cancelled, `battle_.forceEnd` if the sim did not
end itself, `BattleEnd` (per member kills/deaths/level/won) broadcast, `BattleRecord` built
(`startedMs` = wall clock at `Running`, or creation time if it never ran; participants include bots
with `isBot`), then `host.onRoomFinished(id, end, rec)`: the `Lobby` applies it directly, a
`BattleNodeService` relays it as `RoomFinished` to the lobby node. `Running` is announced the same
way through `host.onRoomRunning`.

## Battle

### Configuration (`BattleConfig`)

| Group | Fields (defaults) |
|---|---|
| map | `mapW 120`, `mapH 60`, `roomSize 2`, `dt 0.1`, `maxDurationSec 600`, `seed` |
| hero | `heroHp 600`, `heroDmg 50`, `heroRange 6`, `heroSpeed 8`, `heroAttackCd 1.0`, `heroHpPerLevel 60`, `heroDmgPerLevel 8`, `respawnBaseSec 5`, `respawnPerLevelSec 2`, `heroKillXp 1.0`, `creepKillXp 0.34`, `maxLevel 20` |
| skill | `skillDmg 150`, `skillRange 10`, `skillCd 8`, `skillSplash 3` |
| base | `baseHpPer2Players 3000` (x roomSize/2), `baseDmg 40`, `baseRange 8`, `baseAttackCd 1.0` |
| creeps | `creepHp 200`, `creepDmg 20`, `creepRange 2`, `creepSpeed 5`, `creepAttackCd 1.0`, `creepAggroRange 8`, `creepWaveSec 20`, `firstWaveSec 10`, `maxCreepsPerTeam 12` |

Unit ids: bases 1 and 2, heroes `10 + slot`, creeps from 100. Team 0 base (10, 30), team 1 base
(110, 30); heroes spawn at x = 16 / 104 spread 4 units apart per team; creeps spawn at x = 14 / 106.

### Step order (`step()`)

1. `tick_++`, `elapsed_ += dt`.
2. Creep wave timer (`firstWaveSec`, then every `creepWaveSec`): `roomSize/2 + 1` per team up to
   `maxCreepsPerTeam`; event `CreepWave`.
3. Every unit: clear `moving/attacking`, decrement `cdLeft` and `skillCdLeft`; dead heroes count down
   and respawn (`Respawn` event, full hp, spawn point, orders cleared).
4. Behaviour per living unit:
   * Hero `Move`: walk, arrive -> `None`. Hero `Attack`: target gone -> `None` (and `pendingSkill`
     cleared); otherwise, **if `pendingSkill` and the cooldown is ready and the target is within
     `skillRange`, cast the skill first** (target dies -> orders cleared); then swing if in range or
     walk toward the target. Hero `None` (or owner disconnected): auto-attack the nearest enemy
     within range, never chase.
   * Creep: nearest enemy within `creepAggroRange` -> attack or approach; else walk to the enemy base.
   * Base: attack the nearest non-base enemy within `baseRange`.
5. Remove dead creeps. 6. Time limit -> `forceEnd(TimeLimit)`.

Damage and kills: base hp crossing each 10 percent boundary emits `BaseDamaged`; `onKill` gives hero
killers xp (`1.0` per hero, `0.34` per creep), level `1 + floor(xp)` capped at 20, `+60` max hp (and
heal) and `+8` damage per level with `LevelUp`, and emits `Kill(killer, victim, killerLevel)`. Hero
victims respawn after `5 + 2 x (level - 1)` s; creeps are removed; a base victim ends the battle.

Inputs (`applyInput(slot, msg)`), ignored for dead heroes or finished battles:

| Command | Effect |
|---|---|
| `Move(x, y)` | clamp to map, reject NaN/Inf; order `Move`; clears `pendingSkill` |
| `Attack(target)` | alive enemy required; order `Attack`; clears `pendingSkill` |
| `Skill(target)` | cooldown must be ready and target an alive enemy. In range -> cast now. **Out of range -> order `Attack` on the target with `pendingSkill = true`**: the hero chases and casts as soon as it is within `skillRange` (latency compensation for 100-150 ms RTT) |
| `Skill(x, y)` (target 0) | point within `skillRange`: hit the closest enemy within `skillSplash`; starts the cooldown even on a miss (`SkillCast` with `unitB = 0`) |
| `Stop` | clear orders and `pendingSkill` |

`forceEnd(reason)`: winner = team with more base hp, `kNoTeam` on a tie.

### Bot AI (`runBotAi(slot)`, every 5th tick)

Retreat to the own base below 25 percent hp when an enemy is within 12; else attack the nearest enemy
within 12 (skill first if ready and within 10); else walk to a point beside the enemy base with a
small random offset and attack the base once in range. Uses the battle's `Rng`, so bot games replay
per seed (unit-tested).

### Snapshot (`fillSnapshot`)

One `UnitSnapshot` per unit that is not removed: id, type, team, owner slot, position, hp/maxHp,
level, flags (`dead`, `moving`, `attacking`, `disconnected`, `skillReady`), target id when attacking,
`respawnMs` for dead heroes. Dead heroes stay in the snapshot; dead creeps do not.

## Threading contract

`Battle` has no threads or clocks; the owning `Room` drives it on its worker. The only cross-thread
members of `Room` are `summary()`, `phase()` and `workerIndex()`. Sessions are used only through the
thread-safe `Session::send/sendMsg` (a `RemoteSession` turns that into a mesh frame). The
`BattleCoordinator` or `BattleNodeService` touches `BattleWorker::rooms_` (atomic) from its strand.
`RoomHost` callbacks are invoked on the room strand and must post to their own strand (both do).

## Config keys read

`tick_ms`, `snapshot_every_ticks`, `battle_max_sec`, `battle_countdown_sec`, `ready_timeout_sec`,
`room_idle_close_sec`, `battle_workers` (pool size, via `GameServer`). Battle tunables are code
constants in `BattleConfig`; expose them through `Room::makeConfig` to make them configurable.

## Stats updated

`battlesStarted`, `ticksTotal`, `tickTimeUsTotal`, `tickTimeUsMax`, `messagesOut`.

## Extension points

* **New unit type** (tower, jungle creep): add a `UnitType` value (both code bases), spawn it, add an
  `updateXxx` branch in `step`, decide whether `nearestEnemy` sees it.
* **More skills**: add `InputCmd` values and a per-hero skill table; `castSkill` and the
  `pendingSkill` chase are the template.
* **Items / gold**: fields on `Unit`, awarded in `onKill`, exposed through new snapshot fields (new
  message id) or `BattleEvent` types.
* **Delta snapshots**: keep the previous snapshot per member, send changed units under a new id; the
  full snapshot stays for reconnects.
* **Replays**: deterministic given `seed` and ordered inputs; log `(tick, slot, BattleInputMsg)` in
  `handleInput` and replay through `applyInput`/`step`.
* **Spectators**: members with no hero, skipped in `handleInput`, counted as ready.
* **Remote battle nodes** are implemented: `cluster/BattleNodeService` hosts rooms with
  `RemoteSession` members; see [mesh-cluster.md](mesh-cluster.md).
