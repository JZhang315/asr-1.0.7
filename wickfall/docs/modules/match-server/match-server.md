# Match server process

Hosts matches for the coordinator, lets their players in, and reports results.

| | |
| --- | --- |
| Files | `src/matchserver/match_server.hpp`, `match_server.cpp`, `main.cpp` |
| Runs on | The network thread. It also owns the worker pool |
| Uses | [Match runner](match-runner.md), [session manager](session-manager.md), [network manager](network-manager.md) |
| Talks to | [Server allocation](../coordinator/server-allocation.md), over the [internal link](../../protocol.md#internal-link) |
| Tests | `recovery`, `server_loss`, `drain`, `same_name` and `many_matches` in `tests/e2e.py` |

## What it does

- Connects to the coordinator and registers with its region, address, capacity and the matches it is
  running. After a failure it tries again, waiting between 0.5 and 8 seconds.
- Accepts a match (`onAllocate`) if there is room, creates its runner and tells the session manager
  its tickets. Otherwise it refuses, and the coordinator asks another server.
- Keeps every result, with the [replay](../../replays.md) of the match, until the coordinator acknowledges it, and
  sends it again after each reconnect. At most 8 are under way at once, so that a long absence does not end in
  a flood.
- Records matches if the coordinator wants it (`replays` in `registered`).
- Makes a certificate for itself at every start, and tells the coordinator its fingerprint, see
  [Encryption](../../going-live.md#encryption).
- Sends a heartbeat every 2 seconds.

If the coordinator is gone, matches carry on as if nothing had happened.

## Stopping

The first SIGINT or SIGTERM starts `drain`, and so does an operator with **Let it finish and stop**:

1. Tell the coordinator to send no more matches.
2. Let the running matches finish. Players can still reconnect.
3. Wait until all results are acknowledged and the last player has disconnected.
4. Exit.

That can take as long as a whole match. A second signal quits at once and voids what is left. With a
process manager, allow for that: systemd, for example, kills after 90 seconds unless
`TimeoutStopSec` says otherwise.

## Options

| Option | Default | Meaning |
| --- | --- | --- |
| `--node` | `node-1` | Name of this server. **Must be unique**, see [below](#good-to-know) |
| `--region` | `local` | Players choose by this name |
| `--bind` | `127.0.0.1` | Address to listen on |
| `--port` | `7100` | Port for players; 0 picks a free one |
| `--public-host` | `127.0.0.1` | The address players are told to connect to |
| `--capacity` | `200` | Matches at once |
| `--workers` | `0` | Threads that run matches. 0: one per core, minus one |
| `--max-spectators` | `32` | Outside spectators per match; 0 turns spectating off |
| `--coordinator-host` | `127.0.0.1` | Where the coordinator is |
| `--coordinator-port` | `7001` | Its port for match servers |
| `--coordinator-tls` | `off` | `on`: encrypt the link to the coordinator, and check its certificate |
| `--coordinator-ca` | `` | Who has signed that certificate, PEM, if it is not someone the system trusts |
| `--max-unknown-per-address` | `100` | Connections from one address that have not shown a ticket yet |
| `--join-ms` | `15000` | Wait this long for everyone before starting |
| `--prep-ms` | `30000` | Length of `preparation` |
| `--combat-init-ms` | `2000` | Length of `combat_init` |
| `--settlement-ms` | `4000` | Length of `settlement` |
| `--battle-chunk-ms` | `3000` | Length of the pieces battles are told in; 0 tells everything at the start |
| `--battle-lead-ms` | `1000` | How long before it is needed a piece is sent |
| `--playback-percent` | `100` | Length of `combat`: 50 is twice as fast, 0 skips it. For tests |

`WICKFALL_NODE_SECRET` is required, with the same value as for the coordinator. Once ready, the
program prints `ready clients=<port> workers=<number>`; everything else is logged to stderr.

## Good to know

- **Give each server its own `--node`.** A second one with the same name is turned away while the first
  is connected: it logs "another match server named …" and tries again every 8 seconds.
- `--public-host` must be reachable from outside. The default only works on one machine.
- Connections are limited to 16 per match plus its spectators, times the capacity. That leaves room
  for reconnects and strangers without a ticket.
- The process keeps nothing on disk.

## Changing it

- **Capacity:** measure with `tests/load.py` on your machine first, see
  [Tools and tests](../../tools-and-tests.md).
- **Different games on one coordinator:** give the servers different regions, or add a field to
  `register` and choose by it in `NodeRegistry::pick`.
