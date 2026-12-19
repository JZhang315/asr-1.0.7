# Virtual City – Game Server, Monitor & Test Client

Implementation of `virtual_city_srs_v1.3.md` (server side).

| Part | Path | Tech |
|------|------|------|
| Media service (photos) | `server/` (`virtualcity-media`) | C++20: HTTPS upload/download, image validation + re-encode (libjpeg-turbo, libpng, libwebp), SeaweedFS via S3 API – see `docs/PHOTOS.md` |
| Game server | `server/` | C++20, CMake (VS2022 CMake project, Linux + Windows), Boost.Asio/Beast/JSON + SQLite + OpenSSL 3.5 + MySQL 8.4 client (all bundled in `server/third_party/`), TLS 1.3 |
| Monitor web dashboard + admin console | `monitor/` | Node.js ≥ 18 (no npm dependencies), plain HTML/JS |
| Test client (console, no GUI) | `client/` | C# / .NET 8 |
| Login gateway (cluster mode) | `server/` (`virtualcity-gateway`) | C++20: HTTPS login/register/resume routing, join tickets, Redis registry – see `docs/CLUSTER.md` |
| Protocol contract | `docs/PROTOCOL.md` | wire protocol, events, telemetry & admin API |

```
 C# test client ──TLS 1.3 :7777──►  virtualcity-server  ◄──HTTPS :8443── Monitor (node) ◄──HTTPS :9443── browser
 (tests / bots / 3G netsim)          (Linux or Windows)     telemetry+admin                 dashboard/admin
```

## Quick start (Ubuntu)

```bash
sudo apt install build-essential cmake ninja-build libjpeg-turbo8-dev libpng-dev libwebp-dev nodejs dotnet-sdk-8.0   # Boost, SQLite, OpenSSL, MySQL client are bundled

# 1. server
cd server
scripts/gen-dev-certs.sh certs            # dev CA + server cert (add extra host names/IPs as args)
cmake --preset linux-release && cmake --build out/build/linux-release
out/build/linux-release/virtualcity-server --config config/server.json

# 2. monitor (another terminal)
cd monitor && node server.js              # https://127.0.0.1:9443  (admin / admin-dev-change-me)

# 3. test client (another terminal)
cd client && dotnet run -c Release -- test --host 127.0.0.1 --port 7777 --ca ../server/certs/ca.crt \
     --admin-url https://127.0.0.1:8443 --admin-token dev-admin-token-change-me
```

A Python smoke test also exists: `cd server && python3 scripts/smoke_test.py`.

## Visual Studio 2022

* **Server**: *File → Open → Folder* → `server/`. VS detects `CMakePresets.json`:
  * `linux-debug` / `linux-release` – build on a Linux machine over SSH (*Tools → Options → Cross Platform → Connection Manager*) or WSL. Only compiler, cmake, ninja and the image libraries (`libjpeg-turbo8-dev libpng-dev libwebp-dev`) are needed on the Linux side.
  * `windows-debug` / `windows-release` – native Windows build. OpenSSL and libmysql come from `third_party/prebuilt/windows-x64` (DLLs are copied next to the .exe); only the image libraries (libjpeg-turbo, libpng, libwebp) come from vcpkg (`vcpkg.json`; set `VCPKG_ROOT` or use the vcpkg bundled with VS). Running the .exe needs the VC++ 2015-2022 x64 redistributable (already present with VS2022).
  * Third-party code: `server/third_party/` (Boost 1.83 header-only subset, SQLite 3.55 amalgamation, prebuilt OpenSSL 3.5.10 + MySQL 8.4.11 client for linux-x64/windows-x64, SeaweedFS 4.58 server; checksums + licenses in `third_party/README.md`). `-DVC_BUNDLED_DEPS=OFF` / `-DVC_PREBUILT_DEPS=OFF` switch to system packages.
  * Debug targets are in `server/.vs/launch.vs.json` (working directory = `server/`, args `--config config/server.json`).
* **Client**: open `client/VirtualCity.TestClient.sln`.

## Server configuration

* `server/config/server.json` – ports, TLS, tokens, database (`sqlite` for dev, `mysql` for production – see `docs/MYSQL.md`), timeouts, rate limits, `devMode`.
* `server/config/world.json` – cities, zones (interaction / non-interaction), roads/bridges, vehicles, facilities, eating rooms, products, menus, 6 actor models, sports (skills, trainings, modes), progression constants.

**Before production**: set `devMode: false` (disables `devTeleport`/`devGrantExp`/`devSetCurrency`), replace the admin tokens, use real certificates, and lower `loginPerIpPerMin` / `registerPerIpPerMin` (currently high for load testing from one IP). systemd unit: `server/deploy/virtualcity-server.service`.

## SRS coverage (server)

| SRS | Implemented |
|-----|-------------|
| 2 Users | register/login/logout, PBKDF2-SHA256 hashing (100k iter, off the game thread), per-IP + per-account rate limiting/lockout, expiring rotating resume tokens, profile, level = ⌊√(EXP/100)⌋ |
| 3 Characters | 6 models (3 m / 3 f), appearance customization validated against options + owned items, switching in-city (broadcast, position kept), persistent appearance separated from realtime state |
| 4 Cities | multiple cities with capacity / min level / status, admission order per SRS, server-authoritative movement (speed budget, bounds, corrections), cars with driver/passengers, interaction vs non-interaction zones |
| 5 Chat | public (zone- or facility-scoped), private 1:1, room chat (eating rooms, parties/waiting rooms, matches), rate-limited, block/report |
| 6/13 Shops | catalog with search/department filters, stock, per-user purchase limits, level restriction, currency, transactional + idempotent purchases, inventory, equip/unequip |
| 7 Restaurant | menu, ordering (prep → delivered events), cancel/refund, eating-room reservation with owner approval, room capacity/level, expiry, restart recovery |
| 8 Photo studio | HTTPS upload to the media service (signed URLs), re-encoding (metadata/GPS removed), thumbnails, SeaweedFS storage, pre/post moderation in the Monitor, report/delete/exhibit, quotas, retention purge, ratings, feedback |
| 9–11 Ice rink & 9 sports | generic Activity Management System: training with diminishing returns + cooldown, player directory with level filter, invites → parties (waiting rooms), rating-window matchmaking, ready check, court/lane/table instances, judged (pair skating, group workout) and competitive modes, spectating, forfeits |
| 12 Progression | EXP, per-sport skills, Elo ranks, achievements, currency rewards, rankings |
| 16 Map | hierarchical map (city → facilities → sections → instances) with occupancy/status/level/interaction info, subscriptions with change-only `mapUpdate`, navigation targets |
| 18/23 Network | TLS 1.3, heartbeats + RTT/jitter/loss per client, binary delta-compressed snapshots, interest management (10 Hz near / 2 Hz far, adaptive on poor links), snapshot coalescing under backpressure, bounded queues, link-dead grace + resume with full resync, idempotent transactions |
| 24 Monitoring | HTTPS telemetry (host / service / network / city / facility), admin actions + audit log, central dashboard with history, stale/offline detection, alerts, RBAC, MFA |

## Known limitations / TBD items

* Sport outcomes are simulated server-side from skills + randomness: the SRS leaves "arcade vs realistic" TBD and there is no game client.
* Route guidance is a straight line (TBD in the SRS); there is no building collision (no geometry yet).
* Windows build verified (2026-12-19, Windows Server 2019, VS2022 Community 17.14, MSVC 19.44, preset `windows-release`):
  server, gateway and media service build with **0 errors, 0 warnings**; the test client builds with .NET 8; the
  acceptance suite against the Windows server + media service: 33 PASS, 0 FAIL (same as Linux; cluster tests skipped).
* **TLS everywhere is OpenSSL 3.5** (server, gateway, media service, and the C# test client through `Net/OpenSsl.cs`;
  Windows uses the vendored DLLs, Linux the system libssl3). The Windows OS TLS stack (SChannel) is not used: on Windows 10 /
  Server 2019 it has no TLS 1.3. With OpenSSL the test client gets TLS 1.3 on Windows Server 2019 (verified).
  `--tls-backend dotnet` switches the test client back to the .NET/OS TLS for comparison only.
  A real game client should do the same (bundle OpenSSL or another TLS 1.3 library) instead of relying on the OS.
* Database: SQLite (dev) or MySQL (production, `docs/MYSQL.md`). Multi-server cluster mode (gateway, Redis, cities spread over servers, transfers): `docs/CLUSTER.md`; capacity plan: `docs/SCALING_300K.md`.
