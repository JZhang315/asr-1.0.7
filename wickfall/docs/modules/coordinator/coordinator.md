# Coordinator core

Takes requests from players and connects the other coordinator modules, which do not know each
other. What a coordinator is at all, is in the [glossary](../../glossary.md#coordinator).

| | |
| --- | --- |
| Files | `src/coordinator/coordinator.hpp`, `coordinator.cpp`, `main.cpp` |
| Runs on | The coordinator's only thread |
| Uses | Every other module in this folder, and the [network manager](../match-server/network-manager.md) |
| Tests | `replays`, `encryption`, `operators`, `lobby`, `party`, `session`, `weak_signal`, `recovery`, `workflow` and `hostile` in `tests/e2e.py` |

## What it does

- Accepts client connections and passes the first message to [authentication](authentication.md).
- Answers every request with exactly one `Ok` or `Error`, in `handle`, `handleParty` and
  `handleLobby`. See the [protocol](../../protocol.md#game-coordinator).
- Decides who may do what: nobody can be in a lobby, a queue and a match at once (`busy`), and a
  party acts through its leader when everyone is online and free (`gather`).
- Starts matches. Every match goes through `startMatch`, whether friends or the matchmaker filled
  its lobby.
- Reacts to what [server allocation](server-allocation.md) reports: `onRunning`, `onVoid`,
  `onResult`.
- Hands out [replays](../../replays.md), part by part, to those who played in them (`replayPart`).
- Every 200 ms (`tick`): asks the matchmaker for groups, lets server allocation check its time
  limits, and gives up queue places and sessions of players who have been offline for too long.

It contains no game rules, and is not linked with them. `CMakeLists.txt` enforces that.

## How a result is handled

`onResult` does this in order:

1. Write the [replay](../../replays.md) to its file. If that fails, the rest goes on without it.
2. Keep only placements of players the coordinator itself put in this match.
3. Work out [rating changes](ranking.md) and [rewards](progression.md).
4. Close the lobby.
5. [Save](profiles.md) all of it in one write. If this match was already closed, stop here, so a
   result delivered twice counts once.
6. Tell the players: first the changed `profile` and `party` objects, then `MatchRewards`. In case that
   gets lost, `last_match` stays among their objects for 10 minutes or until they confirm with
   `MatchEndSeen`.

## Options

| Option | Default | Meaning |
| --- | --- | --- |
| `--bind` | `127.0.0.1` | Address for clients |
| `--port` | `7000` | Port for clients; 0 picks a free one |
| `--node-bind` | `127.0.0.1` | Address for match servers. Keep it private |
| `--node-port` | `7001` | Port for match servers |
| `--monitor-bind` | `127.0.0.1` | Address of the [monitor](monitor.md) |
| `--monitor-port` | `7080` | Its port |
| `--monitor-files` | `monitor/dist` | Where its built page is |
| `--data` | `profiles.jsonl` | Where profiles are kept. Empty: in memory only |
| `--moderation` | `moderation.jsonl` | Where bans, reports, notices and the log of operators are kept. Likewise |
| `--backups` | `backups` | Folder for [copies](../../going-live.md#backups) of both. Empty: none |
| `--backup-minutes` | `360` | Time between two copies |
| `--backup-count` | `28` | How many are kept |
| `--tls-cert` | `` | Certificate with its chain, PEM. With it, players have to [encrypt](../../going-live.md#encryption) |
| `--tls-key` | `` | Its key |
| `--allow-plain` | `off` | `on`: also let in players who do not encrypt |
| `--replays` | `replays` | Folder for [recorded matches](../../replays.md). Empty: record none |
| `--replay-days` | `30` | Delete them after this many days |
| `--replay-mb` | `10000` | Or when all together take more room than this |
| `--max-clients` | `10000` | Connections at once; more are closed at once |
| `--max-unknown-per-address` | `100` | Connections from one address that have not logged in yet |
| `--auth` | `dev` | `dev` or `steam` |
| `--steam-app-id` | `0` | Your app id; needed with `--auth steam` |
| `--steam-identity` | `wickfall` | Must match what the client requests its ticket for |
| `--steam-host` | `partner.steam-api.com` | Where to ask. Only tests change this |
| `--steam-port` | `443` | Likewise |
| `--queue-wait-ms` | `20000` | After this long, start with fewer than eight people |
| `--session-grace-ms` | `90000` | How long a party and lobby wait for a disconnected player |
| `--queue-grace-ms` | `15000` | And how long their place in the queue does |
| `--node-grace-ms` | `30000` | How long matches wait for a disconnected match server |

`WICKFALL_NODE_SECRET` is required, and `WICKFALL_STEAM_KEY` with `--auth steam`. `WICKFALL_MONITOR_KEY` turns the
monitor on, `WICKFALL_ADMIN_KEY` too, with the controls for operators. Once ready, the program prints `ready clients=<port> nodes=<port>`, and `monitor=<port>` if it is on; everything else is logged to stderr. SIGINT and
SIGTERM stop it at once, which is safe: matches carry on, and everything lasting is already
written.

## Changing it

- **A new request:** add it to `handle`, and follow
  [Changing the protocol](../../protocol.md#changing-the-protocol).
- **Anything lasting that players should see** belongs in a [shared object](shared-objects.md), not
  in a message of its own. Then it also reaches players who were offline.
- **Never block.** One slow call would hold up every player. Do it asynchronously, as `login` does,
  and expect the player to be gone when the answer arrives.
