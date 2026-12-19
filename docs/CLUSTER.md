# Cluster mode (Phase C): gateway + many game servers + Redis

Protocol contract: `docs/PROTOCOL.md` §9. Capacity plan: `docs/SCALING_300K.md`.

```
clients ──HTTPS──► virtualcity-gateway (N, stateless, port 9445)  ── MySQL (users, resume tokens)
   │                 login / register / resume routing / city directory
   │                 → {serverId, host, port, ticket}                ── Redis (server registry, presence)
   └──TLS────────► virtualcity-server gs-01 … gs-NN (port 7777 each)
                     join {ticket}; each hosts some cities (cluster.cities)
                     heartbeat + presence + pub/sub in Redis; shared MySQL
```

## What works across servers
| Feature | How |
|---------|-----|
| Login placement | gateway picks the server: where the user still is (takeover/link-dead), otherwise **fill-first** among servers hosting the requested city (default `defaultCity`) |
| City change to a city hosted elsewhere, or local instance full | `enterCity` answers `{transfer:{host,port,ticket}}`; the source server saves the player first, the client reconnects and `join`s; the target enters the city automatically |
| Friends | requests/answers, `presence` online/offline, `friends` list (online, city, server), `searchUsers` online flag |
| Admin | `announce {scope:"cluster"}` reaches every server; `disconnect`/`suspend` are forwarded to the user's server |
| One copy per player | before a player is loaded (login, join, resume) any other server holding it is asked to save and release it (`kick` → `released`, max 3 s) |
| Resume | tokens are in MySQL, so `resume` works on every server; `/v1/resume` tells the client which one (the server the player is still on, or a new one if it died) |
| Failure of a game server | its heartbeat key expires after `serverTtlSec`; the gateway stops routing there; players resume on another server with their last saved state (write-behind ≤ 1 s; money is transactional) |
| Failure of Redis | game servers keep running; logins via the gateway get `503 CLUSTER_UNAVAILABLE`; everything reconnects and re-registers automatically |

Gameplay itself (movement, chat, shops, restaurants, matches) stays inside one server: a city instance lives on exactly
one process. Two players must be in the same instance to see each other; fill-first placement keeps instances dense.

## Configuration
Game server (`config/server.json` → `cluster`):
```json
"cluster": { "enabled": true,
  "redis":  { "host": "10.0.0.20", "port": 6379, "password": "" },   // or env VC_REDIS_PASSWORD
  "ticketKey": "<32+ random chars, same on gateway + all servers>",   // or env VC_TICKET_KEY
  "publicHost": "gs01.city.internal", "publicPort": 0,                // what clients connect to (0 = game port)
  "cities": ["city_b", "city_t"],                                    // empty = all cities in world.json
  "heartbeatSec": 2, "serverTtlSec": 10, "allowDirectLogin": false }
```
Every server needs a unique `serverId`, MySQL (`database.type = mysql`; SQLite cannot be shared) and the same
`world.json`. Gateway: `config/gateway.json` (`defaultCity`, `workers` ≈ CPU cores for PBKDF2, `adminToken`,
same `database`, `cluster.redis`, `cluster.ticketKey`). systemd: `deploy/virtualcity-gateway.service`.

Gateway endpoints for operations: `GET /v1/health` (no auth), `GET /v1/servers` and `GET /v1/metrics` (Bearer
`adminToken`). Game servers report a `cluster` section in `/api/v1/telemetry` (Redis state, registry, joins,
transfers).

## Sizing notes
* One game server process = one logic thread = one instance of each hosted city. Run several processes per host
  (e.g. 16–24 on a 32-core host), each with its own `serverId`/ports, rather than one big process.
* MySQL connections: processes × `database.poolSize`. With 400 processes use `poolSize` 2–4 and MySQL Router/ProxySQL
  (`docs/MYSQL.md`).
* Redis load is small (heartbeats, presence refresh every 60 s, friend events). One primary + replica
  (Sentinel) is enough for 300k users.
* Gateways are stateless; put 2+ behind a TCP load balancer. PBKDF2 (100k iterations ≈ 20 ms/core) dominates their CPU.

## Testing
Developer cluster used for the tests (2 servers: gs-01 = city_b + city_t, gs-02 = city_b + city_a):
`client/README.md` → "Cluster mode". Results: cluster tests CL-001…CL-008 pass; the whole acceptance suite passes in
cluster mode (37 pass / 0 fail / 5 skip, run twice); 100-bot load via the gateway with 0 errors; game-server crash
(SIGKILL) → gateway reroutes after ~4 s and resume restores the saved profile; Redis outage → 503 then automatic
recovery; RESP parser and ticket verification fuzzed (300k iterations, ASan/UBSan, no forged ticket accepted).

All of the above was run against **real Redis 7.0.15** (Ubuntu's package, bundled until 2026-12-19). The bundled Redis is
now **7.2.16** on Linux and Windows; the full cluster suite passed against 7.2.16 on Windows (see below). The Linux run
against the 7.2.16 packages is still to do.

## Redis (offline install)
Linux and Windows use the **same Redis version, 7.2.16** (BSD-3; the 7.2 line still receives security fixes).

**Linux hosts (Ubuntu 24.04):** `server/third_party/redis/` holds the official `redis-server` / `redis-tools` 7.2.16
packages from packages.redis.io together with the repository key and the signed index, so the installer re-checks the
GPG signature and all hashes offline before installing (details: `server/third_party/README.md`).
```bash
sudo server/scripts/install-redis.sh          # verify signature+hashes, dpkg -i, password, bind address, no disk persistence
```
**Windows hosts:** `server/third_party/redis/windows/` holds Redis 7.2.16 for Windows (community build of the official
source, see `server/third_party/README.md` for how it was verified). In an elevated PowerShell:
```powershell
server\scripts\install-redis-windows.ps1                 # bind 127.0.0.1, service "Redis" (automatic start), no persistence
server\scripts\install-redis-windows.ps1 -Bind 10.0.0.5  # reachable by game servers on other hosts (+ firewall rule!)
```
It prints the password for `VC_REDIS_PASSWORD`. Limits on Windows: at most ~3,168 client connections (MSYS2 runtime;
the cluster needs ~3 per game server/gateway); no Sentinel/replica testing was done on Windows – for production high
availability prefer Linux Redis hosts. Tested 2026-12-19 on Windows Server 2019: service install/uninstall, password
required, gs-01 + gs-02 + gateway on the same host, full suite in cluster mode 39 PASS / 0 FAIL (CL-001…CL-008 included).

Production: one primary + one replica with Redis Sentinel (3 sentinels) on separate hosts; the data is rebuilt by the
game servers within seconds after a restart (registry + presence), so persistence is not required.
Valkey (the open-source fork of Redis) works too – the protocol is identical; the config key `valkey` is accepted as an
alias of `redis`.
