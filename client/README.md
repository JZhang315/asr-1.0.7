# VirtualCity.TestClient

Console-only test client for the Virtual City game server (no GUI). It exists only to test the server:
manual REPL, automated acceptance tests (SRS §19/§25), a bot load generator and a 3G network simulator.
It follows the wire protocol in [`../docs/PROTOCOL.md`](../docs/PROTOCOL.md).

* .NET 8, C#, BCL only (no NuGet packages; builds offline)
* Runs on Windows and Linux; the solution `VirtualCity.TestClient.sln` opens in Visual Studio 2022
* TLS 1.3 through **OpenSSL 3** on every OS (TLS 1.2 only with `--tls12`); the server certificate is checked against a CA file
  (`X509ChainTrustMode.CustomRootTrust`) and the host name is validated
* HTTPS (admin API, media service) uses the same validation (`--ca`, host name = URL host, `--insecure` warns loudly);
  HTTPS also accepts TLS 1.2

## Build

```sh
cd client
dotnet build -c Release
# run
dotnet VirtualCity.TestClient/bin/Release/net8.0/VirtualCity.TestClient.dll <mode> [options]
# or
dotnet run -c Release --project VirtualCity.TestClient -- <mode> [options]
# optional self-contained single binary
dotnet publish VirtualCity.TestClient -c Release -r linux-x64 --self-contained -p:PublishSingleFile=true   # or win-x64
```

In the examples below, `vct` stands for `dotnet VirtualCity.TestClient/bin/Release/net8.0/VirtualCity.TestClient.dll`.
The dev CA is `../server/certs/ca.crt`.

## Common options

| option | meaning |
|---|---|
| `--host <h>` / `--port <p>` | server endpoint (default `127.0.0.1:7777`) |
| `--ca <ca.crt>` | trusted root CA (PEM). Without it the OS trust store is used. |
| `--sni <name>` | host name to send as SNI and to validate (default `--host`) |
| `--tls12` | allow TLS 1.2 fallback (default: TLS 1.3 only) |
| `--tls-backend openssl\|dotnet` | TLS implementation. Default `openssl`: OpenSSL 3 (`Net/OpenSsl.cs`; Windows: vendored `libssl-3-x64.dll`/`libcrypto-3-x64.dll` copied next to the exe, Linux: system `libssl3`) – TLS 1.3 also on Windows 10 / Server 2019. `dotnet` = .NET/OS TLS (SChannel on Windows), for comparison only |
| `--insecure` | disable certificate validation. Prints a loud warning. Debug only. |
| `--timeout <s>` | request timeout (default 15) |
| `--via-netsim normal\|poor\|severe\|none` | route all connections through an in-process netsim proxy |
| `--netsim-seed <n>`, `--netsim-interrupts`, `--netsim-drop`, `--netsim-interrupt-every <s>` | proxy tuning (see netsim) |
| `--gateway <https://host:port>` | cluster mode (PROTOCOL.md §9): register/login/resume go through the gateway; `--host/--port` is only the first hop (see [Cluster mode](#cluster-mode-gateway-phase-c)) |
| `--media-url <https://host:port>` | rewrite scheme/host/port of the media URLs handed out by the server (only needed if the server advertises a host this machine cannot reach) |
| `--verbose` | log every event / client diagnostics |

## Modes

### 1. `interactive`: REPL

```sh
vct interactive --host 127.0.0.1 --port 7777 --ca ../server/certs/ca.crt
```

```
register alice Secr3t-pass! Alice     login alice Secr3t-pass!     models     select m1
cities     enter city_b     tp 40 40     walk 60 40 [speed]     stop     whereami     players
map [cityId]     fac b_clothes     unfac     profile [userId]     inv
photo <title> <file>   photos [all|top]   getphoto <id>   download <id> <thumb|display> <outfile>
chat public hello     chat room:eat:b_rest_r1 hi     pm <userId> text
op <opName> {json}        e.g.  op catalog {"facilityId":"b_clothes"}
stats (RTT p50/p95/p99, counters)     snaps on|off     drop (simulate connection loss)     quit
```

Photo commands: `photo` sends `takePhoto` (current facility, default `b_photo`; you must be inside the studio) and then
`PUT`s the file (type sniffed from the bytes) to the signed upload URL over HTTPS. `photos` lists your own photos
(`listPhotos mine:true`); `photos all|top` lists exhibited photos in `b_photo`. `download` calls `getPhoto` and saves
the `thumbUrl`/`imageUrl` variant, then prints the JPEG size, SOF type and whether EXIF is present.

Incoming events are printed in compact form. Server corrections are printed in magenta. `drop` resets the TCP
connection, and the client then reconnects automatically and sends `resume`.

### 2. `test`: acceptance test suite

```sh
vct test --ca ../server/certs/ca.crt
vct test --ca ../server/certs/ca.crt --only AT-006,AT-010
vct test --ca ../server/certs/ca.crt --admin-url https://127.0.0.1:8443 \
         --admin-token dev-admin-token-change-me --read-token dev-read-token-change-me \
         --media-token dev-media-admin-token-change-me
vct test --ca ../server/certs/ca.crt --via-netsim poor        # whole suite over an impaired link
vct test --list
```

The admin API port is whatever the server's `admin.port` is (8443 by default; use e.g. `https://127.0.0.1:18443` if the
server was started on another port). The media service URLs come from the server (`takePhoto.upload.url`, `thumbUrl`).

Extra options: `--match-timeout <s>` (default 30), `--event-timeout <s>` (default 10), `--skip-severe`
(leave out the informational severe profile in AT-026) and `--media-token <t>` (the media service's own
`adminToken` from `media.json`, used only for `GET /v1/metrics` in AT-012b).

* Every run uses fresh random user names (`<tag>_<runid>_<n>`) and logs out at the end of each test, so city
  slots are freed.
* Output is a PASS/FAIL/SKIP table with durations, failure reasons and `WARN` notes. A `WARN` note is a soft
  check where PROTOCOL.md is not explicit. The exit code is 0 only if no test FAILed.
* Tests that need `devTeleport/devGrantExp/devSetCurrency` are SKIPPED when the server reports `devMode=false`.

| ID | what is verified |
|---|---|
| AT-001 | register; duplicate → `USERNAME_TAKEN`; wrong password → `INVALID_CREDENTIALS`; invalid username / short password rejected |
| AT-002 | login → `needCharacter`, 64-hex `resumeToken`, profile; unauthenticated op → `NOT_AUTHENTICATED`; second login kicks the first (`LOGGED_IN_ELSEWHERE`) |
| AT-003 | `listModels` = m1..m3 + f1..f3; `INVALID_MODEL`; selection persists across re-login |
| AT-004 | partial `customize`, persisted after re-login; `ITEM_NOT_OWNED`; `INVALID_APPEARANCE` |
| AT-005 | `selectCharacter` inside city_b → other player gets `appearance`; position and level preserved |
| AT-006 | `NO_CHARACTER`, `CITY_NOT_FOUND`, city_a `LEVEL_TOO_LOW` → `devGrantExp 900` → enter OK, `ALREADY_IN_CITY`; city_t filled to capacity → `CITY_FULL`; slot freed → enter OK |
| AT-007 | walk with MOVEs at 10 Hz, observer sees the end position via SNAPSHOT, no corrections; a 150 m jump → correction back, observer never sees the jump |
| AT-008 | `whereAmI` = b_plaza/interaction; public + private chat delivered |
| AT-009 | on the highway: public/private → `CHAT_DISABLED`; chatting to a user there is rejected; back in the plaza → OK |
| AT-010 | b_clothes catalog/purchase/balance; `PURCHASE_LIMIT` (top_limited); `PRODUCT_NOT_FOUND`; wear purchased item; `TOO_FAR`; `NOT_IN_FACILITY`; shoes_gold `LEVEL_TOO_LOW`; `INSUFFICIENT_FUNDS` |
| AT-011 | reserve a free room; `ROOM_UNAVAILABLE`; requestJoinRoom → owner gets `joinRequest`; `NOT_ROOM_OWNER`; accept → `joinResponse`; enterRoom; third user `NOT_AUTHORIZED`; room chat (`eat:<roomId>`); `NOT_IN_ROOM`; orderFood → `orderStatus delivered` |
| AT-012 | photo studio v2: `takePhoto` outside the studio rejected; `takePhoto` → `uploading` + `upload`; HTTPS `PUT` of a generated 1600×1200 PNG → 200 `pending` (pre-moderation) or `approved` (post); owner `getPhoto`/`listPhotos mine:true` with `thumbUrl`/`imageUrl`; both variants are `image/jpeg`, ≤320 / ≤1280 px (SOF0/SOF2 parsed), without an EXIF APP1 segment; a hand-built JPEG 480×240 with EXIF orientation 6 + GPS comes back portrait (240×480 / 160×320) and stripped; B cannot see/rate a pending or non-exhibited photo. With `--admin-url/--admin-token`: photo is in `GET /api/v1/photos?queue=pending` (read token), read token cannot `photoModerate`, admin approves → owner gets `photoStatus`; then B sees it, `setPhotoExhibit` hides/shows it, B rates 4 (re-rate 2 replaces), `CANNOT_RATE_OWN`, feedback, `reportPhoto` → `queue=reported`. `deletePhoto` (B rejected; A OK) → gone for B and from A's own list. Without an admin token in pre-moderation mode the moderation/rating/report part is not run (WARN) |
| AT-012b | media service security (no admin token needed): tampered `sig`, `exp` in the past, extended `exp`, altered `uid`, missing `sig`, another photoId → 401 (404); valid PUT → 200, second PUT → 409; downloads: wrong variant / `original` / bad sig / expired / other id → 401/404; `/v1/health`; `/v1/metrics` without token → 401/403; chunked PUT → 411 (soft); random bytes → 415; truncated PNG IHDR 20000×20000 and truncated JPEG SOF 30000×30000 → 422; complete PNG 9000×16 → 422; PNG sent as `image/jpeg` → 200 (soft); body > `maxBytes` → 413 (last). Negative PUTs use `Expect: 100-continue` |
| AT-013 | b_icerink `activityInfo`, `train basic` raises skill + EXP, `COOLDOWN`, `TRAINING_NOT_FOUND`, `skills` op |
| AT-014 | players directory, invite → accept → party, waiting-room chat, `NOT_PARTY_LEADER`, joinQueue `pair_beginner` → matchFound → ready → matchStarted → matchResult with both players |
| AT-015 | enter b_tennis (child of b_sports); b_boxing `LEVEL_TOO_LOW` → level 2 → OK; `FACILITY_NOT_FOUND` |
| AT-016 | `MODE_NOT_FOUND`, `ALREADY_IN_QUEUE`, two solo tennis players matched on opposite teams, full match |
| AT-017 | badminton match: ratings change; after re-login `profile.ranks.badminton` = 1 match and `rating = ratingAfter`; rankings |
| AT-018 | gym training: exact profile EXP increase, skill increase; level formula at 100/399/400 EXP; `profileUpdate` |
| AT-019 | buy at b_dept, inventory, equip; all persisted after re-login |
| AT-021 | mapStatus structure (zones, roads, L3 parent, restaurant sections); occupancy +1/−1 on facility enter/leave; `mapUpdate` push; other city's map when not in a city |
| AT-022 | abrupt drop (RST): observer sees link-dead bit → auto reconnect → `resume restored:true`, same city/facility/playerId, token rotated, bit cleared; old/bogus token → `RESUME_INVALID` |
| AT-025 | valid TLS (reports version/cipher); wrong host name rejected; freshly generated rogue CA rejected; TLS-1.2-only probe reported |
| AT-026 | through in-process netsim normal + poor (severe is informational): connect/register/login/select/enterCity/chat/movement timings and CPING RTT |
| AT-027 | link stall through a proxy: client detects link-dead after 10 s, reconnects, resumes; facility and reservation reconciled |
| AT-028 | duplicate purchase → `replayed:true`, same transactionId, charged once; purchase in flight during a connection drop then retried → charged once; reserveRoom/orderFood idempotency |
| AT-029* | `/api/v1/health`, `/api/v1/telemetry` sections, sessions, audit; no password/token leaks |
| AT-031* | no token / wrong token → 401/403; read token can GET but not POST admin actions |
| ADM-ANN* | `POST /api/v1/admin/announce` → clients receive `announcement`; audit entry |
| SKIP | AT-020 (map UI), AT-023/024 (portability: run the suite on both OSes / against both server builds), AT-030/032 (Monitor features) |

`*` only with `--admin-url` and `--admin-token`, otherwise SKIP.

The cluster tests `CL-001`…`CL-008` (next section) are SKIPPED without `--gateway`, so a single-server run reports
8 more SKIPs than before (e.g. `PASS 29 FAIL 0 SKIP 13`).

#### Cluster mode (gateway, Phase C)

With `--gateway <url>` the client works like a cluster client. `register` and `login` go to the gateway over HTTPS
(`POST /v1/register`, `POST /v1/login`), using the same `--ca` trust and host-name check as the game connection. The
client then connects to the `host:port` it was given (or reuses the first-hop connection if that is already the right
server), sends `hello`, then `join {ticket}`. Gateway errors (`{ok:false,error,message}` with HTTP 4xx/5xx) come back
as normal failed responses (`err` = `error`, plus `httpStatus`), so `Check.Err(..., "INVALID_CREDENTIALS")` works the
same in both modes.

* `enterCity` answered with `{transfer:{serverId,host,port,ticket,cityId}}` is followed automatically: the client
  closes the connection, connects to the target, sends `hello` and `join {ticket}`, and returns the join's `city` (or
  `cityError` as a failed response) as the enterCity result. It is the same `GameClient`, so the event log/marks,
  counters, `UserId` and resume token carry on. `LastTransfer`, `Counters.Transfers` and `PreviousConnection` show
  what happened. Set `GameClientOptions.FollowTransfers = false` to get the raw transfer response.
* Auto-reconnect first asks `POST /v1/resume` where the session lives, then sends the normal `resume` there. If the
  token is rejected, it falls back to a gateway login with `cityId` = the previous city.
* `--via-netsim` / AT-026 / AT-027: the proxy targets `--host/--port`, so it only applies to users the gateway places
  on that server. Others connect to their server directly.
* The existing AT tests run unchanged through the gateway. AT-029 and ADM-ANN use the admin API of the server the
  test user is on (`--server-admin`). Tests whose users must meet in `city_b` depend on the gateway's fill-first
  placement putting them on the same instance.

```sh
# dev cluster: gateway :9445, gs-01 127.0.0.1:7777 (admin :18443, cities b+t), gs-02 127.0.0.1:7778 (admin :18444, cities b+a)
vct test --ca ../server/certs/ca.crt --gateway https://localhost:9445 --only CL \
         --server-admin gs-01=https://127.0.0.1:18443 --server-admin gs-02=https://127.0.0.1:18444 \
         --admin-token dev-admin-token-change-me --read-token dev-read-token-change-me \
         --gateway-admin-token dev-gateway-admin-token-change-me
# whole suite (AT-* + CL-*) in cluster mode; --admin-url defaults to the --server-admin entry of the first-hop server
vct test --ca ../server/certs/ca.crt --gateway https://localhost:9445 \
         --server-admin gs-01=https://127.0.0.1:18443,gs-02=https://127.0.0.1:18444 \
         --admin-token dev-admin-token-change-me --read-token dev-read-token-change-me \
         --gateway-admin-token dev-gateway-admin-token-change-me
vct interactive --ca ../server/certs/ca.crt --gateway https://localhost:9445   # login <user> <pass> [cityId]
vct load --ca ../server/certs/ca.crt --gateway https://localhost:9445 --bots 50 --duration 60 --city city_b
```

`--server-admin <serverId>=<https url>` can be repeated or comma-separated. `--gateway-admin-token` is used only for
`GET /v1/servers` (CL-001). The tests read the topology (which server hosts which city) from `GET /v1/cities` and use
`cityId` on the gateway login to put users on a particular server (`city_t` → gs-01, `city_a` → gs-02).

| ID | what is verified |
|---|---|
| CL-001 | `GET /v1/health` ok; `GET /v1/cities` with `instances[]`; `/v1/servers` 401/403 without or with a wrong token, 200 with the gateway admin token; register, duplicate → 409 `USERNAME_TAKEN`, bad name → 400; wrong password → 401 `INVALID_CREDENTIALS`; login → ticket/host/port/expiresAtMs; join → `serverId` = gateway `serverId` = `hello.serverId`, `needCharacter`, 64-hex token; direct `login`/`register` on a game server → `USE_GATEWAY` |
| CL-002 | user pinned to the server without city_a (gs-01), level 3 via `devGrantExp 900`, buys `acc_glasses` in city_b, `leaveCity`, `enterCity city_a` → transfer to a city_a host, old connection closed, lands in city_a (`playerId`, `whereAmI`), currency/exp/level/model/inventory unchanged, chat works |
| CL-003 | A on gs-01, B in city_a on gs-02: `friendRequest` / `friendResponse` events cross servers; A's `friends` shows B online with B's `serverId` and `cityId` city_a; B logs out → A gets `presence {online:false}` |
| CL-004* | `POST /api/v1/admin/announce {text, scope:"cluster"}` on A's server → users on both servers receive `announcement` |
| CL-005 | user present on gs-02; a second gateway login (asking for a gs-01 city) is routed to gs-02, the first connection gets `kicked LOGGED_IN_ELSEWHERE` |
| CL-006 | tampered payload / modified signature / garbage → `TICKET_INVALID`; genuine ticket works once, reuse → `TICKET_INVALID`; ticket for server X presented to Y → `TICKET_INVALID` (and still usable on X, soft check) |
| CL-007 | `/v1/resume` while connected → own server; bogus token → 401 `RESUME_INVALID`; abrupt drop → reconnect asks `/v1/resume` → same server → `resume restored:true`, same `playerId`, token rotated |
| CL-008 | game-server `listCities`: every city has `instances[]` and `local`; `local` matches the instances and the gateway topology (city_a not local on gs-01); `capacity` = Σ instance capacities (users: soft) |

### 3. `load`: bot load generator

```sh
vct load --ca ../server/certs/ca.crt --bots 50 --duration 60 --city city_b --ramp 5/s
vct load --ca ../server/certs/ca.crt --bots 50 --duration 120 --via-netsim poor --netsim-drop --netsim-interrupt-every 30
```

Each bot registers, logs in, selects a model and enters the city. With `--gateway` this goes through the gateway and
follows transfers (see the cluster section above). It then random-walks within ±60 m of the spawn at
2.5–5.5 m/s, sending MOVEs at 5–10 Hz (`--min-hz/--max-hz`), and chats publicly about every 20 s (`--chat-every`).
Bots reconnect and resume automatically.

`--photos-per-min N` adds photo uploads: some bots go to `b_photo` (devTeleport, or walking if devMode is off), stay
there and periodically run `takePhoto` + HTTPS `PUT` of a generated 640×480 PNG (~200 KB). Each photo bot uploads at
most every 200 s (below the server default `photos.uploadsPerHour` = 20), so `ceil(N·200/60)` bots (at most `--bots`)
become photo bots. Uploaded photos are deleted again unless you pass `--keep-photos`. Media uploads go directly to the
media service, not through netsim, and are not included in the wire byte counters. The final report adds photo
ok/failed counts and `takePhoto` / `PUT` latency p50/p95/p99. Example:
`vct load --ca ../server/certs/ca.crt --bots 100 --duration 300 --photos-per-min 20`.

Every 5 s (`--report-every`) the generator prints: connected/ready bots, errors, CPING RTT p50/p95/p99/max for the
window, messages/s and wire kB/s in each direction, reconnects (restored) and corrections. At the end it prints a
report with connect/login/enterCity latency percentiles, overall RTT, frame/request counters, average per-client
kbps (compared with the SRS 23.4 budget), reconnect statistics and an error breakdown. Use `--no-logout` to leave
sessions link-dead at the end.

### 4. `netsim`: 3G network simulator proxy

```sh
vct netsim --listen 17777 --target 127.0.0.1:7777 --profile poor [--seed 1] [--drop] [--interrupt-every 60] [--no-interrupts]
vct interactive --port 17777 --sni 127.0.0.1 --ca ../server/certs/ca.crt   # connect a client through it
```

A TCP proxy that works on the raw TLS bytes and never decrypts. Each direction is impaired independently, using the
SRS §23.2 profiles:

| profile | down | up | RTT | jitter | loss | interruption |
|---|---|---|---|---|---|---|
| normal | 2 Mbps | 512 Kbps | 150 ms | 30 ms | 1 % | 1–3 s |
| poor | 512 Kbps | 128 Kbps | 400 ms | 100 ms | 5 % | 5–15 s |
| severe | 128 Kbps | 64 Kbps | 1000 ms | 300 ms | 10 % | 30–60 s |

* Delay: each 1460-byte segment is delayed by RTT/2 ± jitter/2 per direction, so the round trip is RTT ± jitter.
  Delivery stays in order, which preserves byte order.
* Bandwidth: serialization delay for each direction's rate (token-bucket-like link-free time).
* Loss: TCP is reliable, so loss is emulated as a retransmission stall. A "lost" segment and everything behind it
  are held for an RTO of max(200 ms, RTT + 4·jitter), i.e. head-of-line blocking.
* Interruptions: every `--interrupt-every` seconds (0.5×–1.5× randomised), all traffic stalls for the profile's
  interruption duration. With `--drop`, all connections are reset (RST) instead, and new connections are refused for
  that duration.
* stdin commands: `stall <sec>`, `stall on|off`, `drop`, `stats`, `quit`. Statistics are printed every 5 s.

When connecting through the proxy, pass `--sni <real server name>` so the certificate is still validated against
the real name. `--via-netsim` does this automatically.

### 5. `selfcheck`: offline unit checks

```sh
vct selfcheck            # ~10 s, no game server needed
vct selfcheck --dump-images /tmp/vc-img      # also write the generated test images (inspect with identify/exiftool)
vct selfcheck --parse-image file.jpg         # only print the JPEG marker parse (size, SOF, EXIF orientation/GPS, EOI)
```

Checks framing round-trip, 1-byte trickle reads, invalid length/EOF handling, request JSON building, the MOVE byte
layout, SNAPSHOT parsing against hand-built bytes (correction, state bits, truncation), PING/CPONG, and RTT
percentiles. It also runs TLS validation (generated CA and leaf: IP and SNI accepted; wrong name, rogue CA and the
OS store rejected) and GameClient checks against an in-process fake TLS server: request correlation (50 concurrent),
errors, timeouts, PONG echo, CPING RTT, MOVE coalescing ≤10 Hz with the newest input winning, correction and spawn
tracking, drop → reconnect → resume, and link-dead detection. Cluster checks cover the pure parsers (gateway
error mapping, endpoints, `transfer`, join `city`/`cityError`, `vt1` ticket decode/tamper, `ForServer` with and
without a proxy), a transfer between two fake servers (state, event log, reconnect target), and the gateway HTTPS
client against a fake gateway (register, login error, login → join on another server, reconnect via `/v1/resume`). Finally it measures netsim latency, bandwidth, byte
integrity under loss and jitter, stall/drop, and TLS through the proxy.

Image/HTTPS checks: CRC-32 test vector; the PNG generator (chunk order, CRCs, IDAT inflates to h×(1+3w), 1600×1200
stays < 2 MiB); the JPEG generator and SOF/APP1 parser (dimensions, EXIF orientation 6 + GPS, byte stuffing, EOI,
truncated/huge headers, a hand-built SOF2 with big-endian EXIF); and the media HTTPS client against an in-process fake
HTTPS server (PUT/GET byte-exact, 413 with `Expect: 100-continue`, `--media-url` override, query helpers, rogue CA /
OS store / wrong host name rejected).

## Code layout

```
VirtualCity.TestClient/
  Program.cs                 mode dispatch
  Net/      Framing.cs       u32 len + u16 type framing (LE), max 262144
            BinaryMessages.cs MOVE (22 B), PING/CPONG, SNAPSHOT parser/encoder
            Json.cs          request building, dotted-path JSON accessors
            Tls.cs           TlsSettings, validator (CustomRootTrust + host name), connector, CertUtil
            Https.cs         HttpClient factory with the same validation, media client (signed-URL PUT/GET)
            Gateway.cs       cluster gateway HTTPS client, ClusterProtocol (endpoint/transfer/ticket parsing)
            Images.cs        PNG/JPEG(+EXIF) generators, broken images, CRC-32, JPEG marker parser
            GameConnection.cs read loop, write queue, rid correlation, events, PONG, CPING, MOVE coalescing, link-dead
            Stats.cs         RTT stats (p50/p95/p99/jitter), counters, counting stream
  Client/   GameClient.cs    session state, players, auto-reconnect (backoff + jitter) + resume, wait helpers,
                             cluster: gateway login → join, transfers, server switch, resume via gateway
  Tests/    TestRunner.cs, TestFramework.cs, *Tests.cs (acceptance suite), AdminTests.cs (HTTPS API),
            PhotoTests.cs (AT-012/012b), ClusterTests.cs (CL-*), SelfCheck.cs + FakeGameServer.cs + FakeMediaServer.cs (offline checks)
  Load/     LoadRunner.cs    bots + live/final report
  NetSim/   NetProfile.cs, NetSimProxy.cs, NetSimCommand.cs
  Cli/      Args.cs, Out.cs, InteractiveMode.cs
```

Threading: every server event and snapshot is processed on the connection's reader task. `GameClient` state is
updated under a lock, and test code waits with `WaitForAsync` / `WaitEventAsync`, using event marks so that events
which arrive before the wait starts are not missed. All writes go through one writer task: reliable frames are FIFO,
and only the newest pending MOVE is kept.
