# Latency: designing for 100 to 150 ms round trips

The target network is mobile (3G class): 100 to 150 ms RTT, jitter of tens of milliseconds,
occasional multi-second stalls and outright drops. This page lists what the server does about it,
what the client should do, and how to test it.

## Where the time goes

Server simulation runs at 10 Hz (`tick_ms = 100`), full snapshots go out at 5 Hz
(`snapshot_every_ticks = 2`), battle events go out on the tick they happen.

| Stage | Min | Mean | Max | Notes |
|---|---|---|---|---|
| client -> server | RTT/2 | | | 50 to 75 ms |
| wait for the next tick | 0 | 50 ms | 100 ms | inputs are applied at the start of `Battle::step()` |
| effect published: events (kill, skill, level) | 0 | 0 | 0 | sent on the same tick |
| effect published: positions / hp (snapshot) | 0 | 100 ms | 200 ms | next snapshot boundary |
| server -> client | RTT/2 | | | |
| client interpolation buffer | 200 ms | | | recommended, see below |

So a move command issued at RTT 150 ms is reflected in a snapshot on the client's screen after
roughly 150 + 150 (mean server) + 200 (interpolation) = 500 ms, a kill event after about
150 + 50 = 200 ms before interpolation. This is acceptable for click-to-move, auto-attack
gameplay; it would not be for twitch aiming, which the game does not have.

## Server-side measures

* **RTT reporting.** `C2S_Ping` carries `u16 lastRttMs` (optional on the wire; old 4-byte pings
  still decode). `GameSession` stores it, the lobby aggregates it every second, and the dashboard
  shows "Client RTT" (average and maximum over connected players) plus an RTT column per player.
  Use it to see what players actually experience, not what the data centre link says.
* **Skill queueing.** With 150 ms of latency the target the player clicked is often just out of
  range when the command arrives. Instead of discarding the cast, `Battle::applyInput` sets
  `Unit::pendingSkill`, orders the hero to chase the target, and `updateHero` casts as soon as the
  target is within `skillRange` and the cooldown is ready. `Move`, `Attack`, `Stop`, death and a new
  target clear the pending cast. A skill on a target that is in range still fires immediately.
* **Inputs are idempotent orders, not deltas.** `Move(x, y)` and `Attack(target)` describe a goal;
  a lost or duplicated input does not corrupt state. Late inputs are simply applied late.
* **Full snapshots.** Every snapshot is complete, so a client can skip or lose any number of them
  and resynchronise from the next one, and a reconnecting client is current after the first one.
* **Coalesced sends.** Per tick a room builds one byte buffer with all events and (every second
  tick) the snapshot and does one `send` per member: one TLS record, one TCP segment burst.
* **Rate limit instead of rejection.** Up to 20 inputs per second per player are accepted; more are
  dropped silently. The client should send at most about 10 per second and only when the order
  changed.
* **Heartbeat tuned for stalls.** The client pings every 5 s; the server closes after 30 s without
  any frame (`heartbeat_timeout_sec`). A 10 to 20 s radio stall survives; a dead socket is detected
  within half a minute. `handshake_timeout_sec = 10` covers slow TLS handshakes.
* **Reconnection keeps the seat.** The room holds the slot and the hero for the whole battle; the
  hero stands still and auto-defends while its owner is offline. `ReconnectReq` with the session
  token restores `RoomEnter`, `BattleStart` (if the countdown began) and a snapshot.
* **Ready-up with a timeout.** `ready_timeout_sec = 15` lets slow clients load without letting one
  absent player block the room.

## Through a gateway

In a cluster the client's TLS connection ends at a gateway. `Ping` is answered by the gateway, so the
RTT the client measures is the access network only; the gateway forwards the reported value to the
lobby (`ClientRtt`, at most every 10 s) for the dashboard. Inputs travel gateway -> battle node in
one mesh hop and snapshots battle node -> gateway -> client; lobby messages take gateway -> lobby.
On a LAN each hop adds well under a millisecond plus one frame serialisation, so the budget above is
unchanged; on a geographically split deployment add the gateway-to-battle-node network RTT once per
direction. Reconnects through a different gateway are handled by the lobby and cost the same as a
reconnect to the same server.

## Client-side recommendations

1. **Interpolate, do not extrapolate.** Keep a 200 ms buffer (one snapshot interval plus jitter) and
   render each unit between the last two snapshots. Extrapolation looks worse when a 3G stall ends
   with a burst of late snapshots.
2. **Local feedback immediately.** On `Move` show the destination marker and start the walk
   animation locally; snap to the server position when the next snapshot disagrees by more than a
   small threshold. On `Attack`/`Skill` play the wind-up locally; the server's `BattleEvent` confirms
   the hit.
3. **Resend orders only when they change.** Holding a destination does not require repeating `Move`.
4. **Measure RTT from Ping/Pong and report it** in the next `Ping.lastRttMs` (the C# client does
   this). Show it to the player.
5. **Treat 15 s without a Pong as a dead link** and reconnect with back-off 1, 2, 4, 8, 15 s using
   `ReconnectReq`; fall back to `LoginReq` on `InvalidToken`/`TokenExpired`.
6. **During a stall keep the last snapshot on screen** with a "reconnecting" indicator; do not
   drop to the lobby until `Kick` or a failed reconnect.

## Tuning knobs

| Key | Default | Effect on latency |
|---|---|---|
| `tick_ms` | 100 | lower = inputs applied sooner, more CPU; 50 ms halves the mean apply delay |
| `snapshot_every_ticks` | 2 | 1 = 10 Hz snapshots (double bandwidth, 50 ms less mean publish delay); 3 to 4 for very weak links |
| `heartbeat_timeout_sec` | 30 | how long a stalled client keeps its socket |
| `handshake_timeout_sec` | 10 | TLS on slow links |
| `ready_timeout_sec` | 15 | how long a room waits for slow loaders |
| `reconnect_grace_sec` | 120 | how long a lobby player keeps their token after a drop |
| `max_send_buffer_bytes` | 1 MiB | how much a stalled client may fall behind before being dropped (about 5 minutes of snapshots) |

## Testing with real delay

Linux `netem` on the loopback device (needs root). Each direction crosses the qdisc once, so a
75 ms delay gives a 150 ms RTT:

```bash
sudo tc qdisc add dev lo root netem delay 75ms            # 150 ms RTT
sudo tc qdisc change dev lo root netem delay 75ms 15ms    # add +-15 ms jitter
sudo tc qdisc change dev lo root netem delay 75ms 15ms loss 1%
ping -c 3 127.0.0.1                                        # verify
# ... run the server and the C# client/bots/scenario ...
sudo tc qdisc del dev lo root                              # remove
```

Without root, the C# client can simulate it: `--latency 150` delays every outbound frame by 75 ms
before writing it and every inbound frame by 75 ms before dispatching it (connection setup and TLS
are not delayed). Works for `play`, `scenario` and `bots`:

```bash
dotnet run --project ArenaTestClient -c Release -- play --user me --pass pw --latency 150
dotnet run --project ArenaTestClient -c Release -- scenario --latency 150
dotnet run --project ArenaTestClient -c Release -- bots --count 200 --room 4 --latency 150 --chaos 0.02 --duration 120
```

What to look at: the dashboard "Client RTT" tile should read about 150 ms; `scenario` must still
pass (`input_moves_hero` and `reconnect_restores_battle` are the latency-sensitive cases); in `play`
a `skill <id>` on a distant enemy should show the hero walking in and `SkillCast` arriving once in
range rather than nothing happening.
