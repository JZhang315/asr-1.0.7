# Going live

How to run the servers for real players: safely, and so that you notice when something is wrong.

- [Checklist](#checklist)
- [Encryption](#encryption)
- [Keys and secrets](#keys-and-secrets)
- [Operators](#operators)
- [Maintenance and updates](#maintenance-and-updates)
- [Backups](#backups)
- [Alarms](#alarms)
- [Floods](#floods)
- [Starting everything](#starting-everything)
- [What is not there](#what-is-not-there)

## Checklist

1. `--auth steam`: development logins let anyone create accounts without limit.
2. `--tls-cert` and `--tls-key` on the coordinator, and **Encrypted** ticked on the client's `WickfallSession`.
3. The node port (7001) on a private network only, or `--coordinator-tls on` for every match server.
4. The [monitor](modules/coordinator/monitor.md) on its own machine's address, reached through a tunnel.
5. `--data`, `--moderation`, `--replays` and `--backups` as full paths, the backups on another disk. Then copy them to
   another machine from time to time, and try once to [go back to one](#backups).
6. An [alarm](#alarms) that reaches you.
7. **Build** on `WickfallSession` raised with every release, so that you can ask old games to update.

## Encryption

The coordinator needs a certificate for the host name that is in the game, in PEM format with its chain, for example
from Let's Encrypt:

```sh
./build/wickfall_coordinator --bind 0.0.0.0 --auth steam --steam-app-id <your app id> \
  --tls-cert /etc/letsencrypt/live/play.example.com/fullchain.pem \
  --tls-key /etc/letsencrypt/live/play.example.com/privkey.pem
```

| Connection | How the server proves who it is |
| --- | --- |
| Player → coordinator | With this certificate, which the system of the player has to trust |
| Player → match server | With a certificate the match server makes for itself when it starts. The player hears its fingerprint from the coordinator, and accepts no other. **Nothing to set up** |
| Match server → coordinator | With the coordinator's certificate, if the match server runs with `--coordinator-tls on`. `--coordinator-host` must be a name in it. For a certificate of your own making, give its file as `--coordinator-ca` |

- With a certificate, whoever does not encrypt is refused with `encryption_required`, also by all match servers. While
  players still have an older game that cannot, use `--allow-plain on`.
- **Renewing:** the coordinator looks once a minute whether the files have changed, and takes the new ones without
  disturbing anyone. If they are no good, it logs an error and stays with the old ones. The monitor warns 14 days before the
  certificate expires.
- TLS 1.2 or newer. It adds about 18 ms of CPU to a match (14%) and 11 KB of memory per connection, and one round trip
  to connecting, or two for old systems.

To try it without a real certificate:

```sh
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 30 -subj /CN=localhost \
  -addext subjectAltName=DNS:localhost -keyout tls.key -out tls.pem
openssl x509 -in tls.pem -noout -fingerprint -sha256      # without the colons: Trusted Certificate on WickfallSession
```

## Keys and secrets

From the environment only, because command lines show up in process listings. None is ever logged.

| Variable | For | Who needs it |
| --- | --- | --- |
| `WICKFALL_NODE_SECRET` | Match servers prove that they are yours | Coordinator, match servers |
| `WICKFALL_STEAM_KEY` | Your publisher key | Coordinator |
| `WICKFALL_MONITOR_KEY` | Looking at the monitor and collecting metrics | Coordinator, whoever looks |
| `WICKFALL_ADMIN_KEY` | Also banning, stopping and announcing | Coordinator, operators |

`openssl rand -hex 16` makes a good one. All need at least 16 characters.

## Operators

Whoever opens the monitor with `WICKFALL_ADMIN_KEY` finds a part named **Operators**, and buttons to stop a match or a server:

| To | What happens |
| --- | --- |
| Ban a player | They have to leave at once, also a running match, and read your reason and until when. The others play on without waiting for them |
| Rename a player | At once, for everyone who sees the name |
| Look at reports | Players can report others from the same match, for `cheating`, `teaming`, `name` or `other`. Those reported by the most people are on top. The match has a [replay](replays.md) |
| Show a notice | To everyone online, and to everyone who logs in later |
| Stop a match | It ends without a result; ratings stay as they are |
| Stop a server | It takes no new matches, finishes those it has, and exits |

Every action is written down with the name of the operator. How it works, and how to do the same from a script, is in
[Moderation](modules/coordinator/moderation.md).

## Maintenance and updates

**New match servers,** without anyone noticing:

1. Start the new ones next to the old ones, under other names.
2. Let the old ones finish: **Let it finish and stop** in the monitor, or SIGTERM. They exit after their last match.

**A new coordinator:** just restart it. Matches go on, and players come back by themselves within seconds. Parties, lobbies
and the queue are lost, so do it at a quiet time.

**Everything at once,** for example a new protocol version:

1. Announce maintenance, say in 30 minutes. Players see the countdown.
2. From then on no new matches start. The last ones take about half an hour; the monitor shows them.
3. Update and restart. Maintenance outlasts the restart, so you can look around first.
4. **End it.**

If old games cannot cope with the new servers, set **Oldest game that may log in** to the new build. Older ones are refused with
`update_required`. They are not thrown out of a session that is already open.

## Backups

The coordinator keeps two files: `--data` with all profiles, and `--moderation` with bans, reports and settings.

- Every change is written at once, and forced onto the disk within a second. So a crash of the program loses
  nothing, and a power cut at most the last second.
- Every 6 hours (`--backup-minutes`) both are copied to `--backups`, and the latest 28 copies are kept (`--backup-count`).
- If saving or copying fails, the monitor shows it as critical, and it is in the log.

**To go back to a copy,** stop the coordinator, put the copy in the place of the file, and start it again:

```sh
cp backups/profiles-20261226T060000Z.jsonl profiles.jsonl
```

Whatever happened after the copy is gone: accounts made since then can no longer log in with a development token, and with Steam
start anew.

## Alarms

`/metrics` on the monitor's port gives everything as numbers for [Prometheus](https://prometheus.io) and
programs that understand its format, and `/healthz` answers `ok` without a key as long as the coordinator works.

```yaml
scrape_configs:
  - job_name: wickfall
    authorization: { credentials_file: /etc/prometheus/wickfall-monitor-key }
    static_configs: [{ targets: ["127.0.0.1:7080"] }]
```

| Worth an alarm | Because |
| --- | --- |
| `up{job="wickfall"} == 0` | Nobody can log in |
| `wickfall_server_up == 0` | A match server is gone, and its matches soon will be |
| `wickfall_server_network_share > 0.7` | Time to start another server |
| `wickfall_queue_longest_wait_seconds > 120` | No room, or something is stuck |
| `rate(wickfall_matches_cancelled_total[10m]) > 0` | Matches break down |
| `time() - wickfall_backup_timestamp_seconds > 86400` | No backup since yesterday |
| `wickfall_certificate_expires_timestamp_seconds - time() < 604800` | The certificate was not renewed |

The [monitor](modules/coordinator/monitor.md) shows the same problems in words.

## Floods

| Attack | Protection |
| --- | --- |
| Many connections that never say who they are | At most 100 per address (`--max-unknown-per-address`, on both kinds of server), and 20 seconds each. Whoever is logged in does not count, because on mobile networks hundreds of players share an address |
| Too many or too long messages, reading too slowly | [Limits](protocol.md#limits); the connection is closed |
| Guessing keys and logins | A wrong monitor key costs a second, five wrong logins the connection |
| Reports to annoy someone | 20 a day per player, one per match and person. Different people count, not reports |
| Sheer bandwidth | Not something a program can stop: ask your hosting provider |

Behind a proxy or load balancer, all players seem to come from its address. Raise `--max-unknown-per-address` then.

## Starting everything

Something has to start the servers after a reboot or a crash. With systemd, for example:

```ini
[Unit]
Description=Wickfall match server %i
After=network-online.target

[Service]
EnvironmentFile=/etc/wickfall/secrets
ExecStart=/opt/wickfall/wickfall_matchserver --node %H-%i --region eu --bind 0.0.0.0 --port %i --public-host play.example.com
User=wickfall
Restart=on-failure
TimeoutStopSec=1h
LimitNOFILE=65536

[Install]
WantedBy=multi-user.target
```

Saved as `wickfall-match@.service`, `systemctl enable --now wickfall-match@7100` starts one on port 7100.
`TimeoutStopSec` gives running matches the time to end. The coordinator needs none of that: it can stop at any time.

## What is not there

- **A second coordinator** that takes over. It is back within seconds, and matches do not need it meanwhile, but it is
  one process on one machine.
- **Moving a match** to another server. When a server dies, its matches are void.
- **Friends, chat and purchases.** Steam has the first two.
- **Penalties for leaving a match.** On a mobile network nobody can tell bad luck from bad manners, and in a game of eight
  for themselves, those who leave harm mostly themselves.
