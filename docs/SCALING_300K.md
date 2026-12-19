# Scaling plan: 300,000 concurrent users, offline (air-gapped) deployment

Status: **proposal for review**. Figures marked *(est.)* are engineering estimates and must be confirmed with the load
test client (`client/ load`) on the real hardware (SRS §25: "final performance and capacity targets require benchmarking").

Decisions given: 300k **concurrent** players · **MySQL** (team expertise) · no internet (no S3/Azure/cloud, no online package repositories).

---------------------------------------------------------------------------------------------------

## 1. Load figures

| Item | Value |
|------|-------|
| Concurrent players | 300,000 |
| City instances needed (300–500 players each, SRS 4.2) | ≈ 700–1,000 |
| Downstream traffic (SRS 23.4 budget 50 kbps navigation, 120 kbps sports) | ≈ 15 Gbps average, 25–35 Gbps peak |
| TLS connections | 300k long-lived game connections (+ short HTTPS for login/photos) |
| Game server processes *(est. 3–5k players each)* | ≈ 60–100, on ≈ 12–20 hosts (32 cores, 64 GB, 10/25 GbE) + 30 % spare |
| Login storm after a full outage | 300k PBKDF2 hashes ≈ 15,000 CPU-seconds → ~4 min on 64 dedicated cores; resume tokens avoid hashing |
| Database writes *(est. 1 write / player / 10 s)* | ≈ 30k writes/s → needs batching and async writes (see §4) |

## 2. Target architecture

```
                 ┌──────────────── internal network / DMZ ────────────────┐
 clients ──HTTPS──► Gateway / Login service (N, stateless)                 │
   │               - register/login (PBKDF2 pool), resume tokens          │
   │               - city & instance directory, picks game server         │
   │               - returns {host, port, joinTicket}                     │
   │                                                                       │
   └──TLS 1.3────► Game servers (60–100 processes, this C++ server)        │
                   - each owns a set of city instances (City B-1, B-7 …)   │
                   - all gameplay for its cities stays local              │
   ┌──HTTPS──────► Media service (N) ──► photo storage cluster            │
   │               upload/download/thumbnail/moderation                    │
   │                                                                       │
 Redis (primary + replica, Sentinel): sessions, presence, instance load,   │
        pub/sub for cross-server events (friends, announcements, kicks)   │
 MySQL InnoDB Cluster (3 nodes) + MySQL Router on each game host         │
 Monitor (existing) + optional Prometheus/Grafana (installed offline)      │
                 └────────────────────────────────────────────────────────┘
```

### Why this shape
* **Gameplay never crosses servers.** The SRS scopes movement, public chat, private chat ("same permitted interaction
  area"), rooms, shops, matches to one city → one city instance lives on one process. Only friends/presence,
  announcements, admin actions and login need cluster-wide services.
* **City instances** (SRS 18.2 "allow additional city instances"): City B is configured once in `world.json`;
  the gateway starts as many instances as needed (`city_b#1 … city_b#600`) and fills them; friends/parties can request the
  same instance ("join friend").
* **Gateway redirects instead of proxying**: clients connect directly to the game server (no 15 Gbps proxy tier).
  The gateway signs a short-lived `joinTicket` (HMAC, 30 s) that the game server verifies without a DB round-trip.
* **Redis** (decided): Redis 7.2.16 (BSD license) on Linux (official packages.redis.io .debs, signature re-checked offline) and
  Windows (community build of the official source), bundled for offline install. Redis, the
  protocol-compatible open-source fork, can replace it without code changes.

## 3. Changes to the existing code

| Area | Change |
|------|--------|
| Protocol | new `login → {gameHost, gamePort, joinTicket}` on the gateway; game server op `join {joinTicket}` replaces login there; `resume` routes through the gateway if the old server is gone |
| Game server | host N city instances from config/gateway; heartbeat its load to Redis; subscribe to pub/sub for presence/announce/kick |
| Database layer | **Done (Phase A)**: SQLite (dev) + MySQL (prod) behind one interface; all DB work on a worker pool with async callbacks — see `docs/MYSQL.md` |
| Write strategy | money/inventory/reservations/results: transactional and immediate (idempotency keys stay). Skills/EXP/ranks: batched write-behind every 1–2 s and on logout |
| Login | PBKDF2 moves to the gateway; crypto pool size configurable |
| Monitor | already multi-server; add cluster overview (totals, per-host grouping, instance fill), MySQL/Redis/media health, aggregated RTT percentiles |
| Test client | `load` gains multi-process/multi-host mode (one machine cannot simulate 300k TLS clients — use 10–20 load generator machines) |

## 4. MySQL

See `docs/MYSQL.md`. Summary: MySQL 8.4 LTS, InnoDB Cluster (3 nodes, single primary) with MySQL Router on every game
host, `max_connections`/`max_prepared_stmt_count` sized for 100 servers × 8 workers (or ProxySQL in front), monthly
partitions for large append-only tables (`transactions`, `match_participants`, `orders`, `photo_feedback`, `admin_audit`),
rankings from a replica, backups with MySQL Shell dump utilities or XtraBackup + binlogs. Shard user-owned tables by
`user_id` only if benchmarking shows one primary is insufficient.

## 5. Photo management (offline)

### Storage
| Option | License | Verdict |
|--------|---------|---------|
| **SeaweedFS** | Apache-2.0 | **Recommended.** Designed for billions of small files, replication, S3-compatible API, single static binary → easy offline install |
| Ceph (RGW) | LGPL | Very robust but heavy to operate; choose if you already run Ceph |
| MinIO | AGPL-3.0 | Community edition reduced features and moved to source-only distribution in 2025 → not recommended for a new offline deployment |
| Plain filesystem / NAS | – | Fine for a pilot; you must handle replication and backup yourself |

The media service talks the **S3 API**, so the storage can be swapped without code changes.

### Flow
```
1. client → game server  op takePhoto {facilityId, title, category}        (metadata only, tiny)
2. game server → client   {photoId, uploadUrl, uploadToken (HMAC, 5 min)}
3. client → media service HTTPS PUT /photos/{photoId} (JPEG/WebP ≤ 2 MB)   (separate connection: no 3G head-of-line blocking)
4. media service: check magic bytes & size → decode + re-encode in a sandboxed worker (strips EXIF/GPS and hidden payloads)
                  → thumbnail 320 px + display 1280 px → store in SeaweedFS → status = pending
5. moderators approve/reject in the Monitor admin console → status = approved → visible in exhibitions
6. clients download thumbnails via HTTPS GET with signed URL (cacheable, resumable)
```

### Rules
* Status lifecycle `uploading → pending → approved | rejected → deleted`; only `approved` photos are listed to others.
* Per-user quota (e.g. 50 photos, 2 MB each); upload rate limit.
* Owner can delete / un-exhibit; `report` on a photo puts it back into the moderation queue.
* Retention: rejected/deleted files are purged after N days (configurable); audit log of every moderation action.
* Storage estimate *(est.)*: 2–3 M registered users × 10 photos × ~300 KB (display + thumbnail) ≈ **6–10 TB**, ×2–3 replication.
* Image library: libvips (fast, memory-safe streaming, LGPL) in the media worker, run with low privileges.

## 6. Offline (air-gapped) requirements

| Need | Offline solution |
|------|------------------|
| Ubuntu packages (compiler, cmake, image libs, MySQL 8.4 server, MySQL Router) | local APT mirror (`apt-mirror`/`aptly`) or a bundle of `.deb` files built on a connected staging machine |
| OpenSSL / MySQL client library | **done**: bundled in `server/third_party/prebuilt/` (linux-x64 static, windows-x64 DLL) |
| Redis server | **done**: Redis 7.2.16 bundled in `server/third_party/redis/` – Linux .debs + `server/scripts/install-redis.sh`, Windows zip + `server/scripts/install-redis-windows.ps1` |
| SeaweedFS server | **done**: bundled in `server/third_party/seaweedfs/` + `server/scripts/install-seaweedfs.sh` |
| Windows image libraries (libjpeg-turbo, libpng, libwebp) | `vcpkg export` (or a vcpkg binary cache) prepared on a connected machine and copied in; presets use it via `VCPKG_ROOT` |
| Boost, SQLite | already bundled in `server/third_party/` |
| .NET 8 SDK / runtime | offline installers; the test client has no NuGet dependencies |
| Node.js | offline installer; monitor has no npm dependencies |
| Certificates | **internal CA** (offline root, online intermediate) for game, gateway, media, monitor; distribute the root CA to clients; renew automatically from the intermediate. `scripts/gen-dev-certs.sh` is dev-only |
| Time sync | internal NTP server (TLS, tokens and logs need correct clocks) |
| Alerts | webhook to an internal chat system or internal SMTP (Telegram etc. unavailable) |
| Updates / security patches | scheduled import of patched packages through the staging machine |

## 7. Implementation phases

| Phase | Work | Exit criteria |
|-------|------|---------------|
| A ✅ | MySQL layer with async DB worker pool, write-behind for progression; SQLite kept for dev | **done**: 28/28 acceptance tests on MySQL (also under ASan/UBSan), ledger consistent, 100-bot load: tick 20 Hz / 0.9 ms, 0 DB errors |
| B ✅ | Media service + photo lifecycle + moderation UI in Monitor + SeaweedFS | **done**: upload, re-encode, moderation, quotas, purge; 29/29 acceptance tests, fuzzed decoder (docs/PHOTOS.md) |
| C ✅ | Gateway/login service, join tickets, Redis presence & pub/sub, city instances | **done** (`docs/CLUSTER.md`): gateway login → correct server, transfers between servers, friends/presence/admin across servers, failover; tested with real Redis 7.0.15 |
| D | Multi-machine load generation; benchmark 1 server → 1 host → 10 % of target | measured players/process, CPU, bandwidth; sizing table replaces the estimates above |
| E | Monitor cluster view, MySQL/Redis/media health, alerts to internal systems; offline install packages & runbooks | full-scale test, failover drills (game server kill, DB failover) |
