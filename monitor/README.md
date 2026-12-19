# Virtual City – Monitoring Dashboard & Admin Console

Centralized, browser-based monitoring and administration for Virtual City game servers
(SRS §22 TECH-007, §24, acceptance tests AT-029…AT-032). It polls every configured game
server's HTTPS telemetry API (`docs/PROTOCOL.md` §7) and every media service (`virtualcity-media`, §8),
keeps bounded history, evaluates alerts, and pushes live updates to browsers through Server-Sent Events.
Moderators review player photos (§5.9, §7.4b) from the same console.

* **Node.js ≥ 18**, **zero npm dependencies**, and no CDN or external assets. It runs offline on Windows and Ubuntu.
* HTTPS only. Plain HTTP requires an explicit `--insecure-http` dev flag.
* Roles (each includes everything of the roles before it): `viewer` (read-only monitoring), `moderator`
  (+ photo moderation), and `admin` (+ admin console, session search and audit log). Optional TOTP MFA per user.

```
monitor/
  server.js              entry point + CLI (serve, hash-password, add-user, totp-setup, …)
  lib/                   config, auth (sessions/CSRF/throttling), passwords (scrypt), totp,
                         gameapi (TLS client), poller, media-poller, history, alerts, audit,
                         admin-actions, moderation (photo URL cache / proxy checks), app (HTTP)
  public/                index.html, app.js, chart.js, util.js, style.css (no frameworks)
  tools/mock-gameserver.js   TEST TOOL – fake game server implementing PROTOCOL.md §7 (incl. photos)
  tools/mock-media.js        TEST TOOL – fake media service implementing PROTOCOL.md §8 (health, metrics, JPEGs)
  config.json            development config (CHANGE-ME credentials)
  config.example.json    template for real deployments
  data/                  audit.jsonl, alerts.jsonl, history-<serverId>.jsonl, history-media.<id>.jsonl (runtime)
```

## Quick start (development)

```bash
cd monitor
# 1. Start a game server and the media service, or the mocks if the C++ servers are not running:
node tools/mock-gameserver.js                      # gs-linux-01 on https://127.0.0.1:8443
node tools/mock-media.js                           # media-01 on https://127.0.0.1:9444 (serves the mock's photos)
# 2. Start the monitor (uses config.json):
node server.js
# 3. Open https://127.0.0.1:9443/
```

The dev config uses the development certificates in `../server/certs/` (`server.crt` has SAN
`localhost` / `127.0.0.1`). The browser will warn unless you import `../server/certs/ca.crt`
as a trusted CA in your browser or OS, or accept the warning for local testing.

### Development users (CHANGE ME)

| user     | password               | role   |
|----------|------------------------|--------|
| `admin`     | `admin-dev-change-me`     | admin     |
| `moderator` | `moderator-dev-change-me` | moderator |
| `viewer`    | `viewer-dev-change-me`    | viewer    |

These passwords are public. Replace them before any non-local use (`node server.js add-user admin admin`).
The dev game-server tokens (`dev-read-token-change-me` / `dev-admin-token-change-me`) are
also placeholders and must match `server/config/server.json`; so is the media service token
`dev-media-admin-token-change-me`.

## CLI

```bash
node server.js [serve] [--config file] [--insecure-http]   # run (default)
node server.js hash-password                 # prompts twice, prints an scrypt hash
node server.js add-user <name> <viewer|moderator|admin> # prompts for a password, writes config.json (updates if exists)
node server.js remove-user <name>
node server.js totp-setup <name>             # generates a secret, saves it, prints otpauth:// URI
node server.js totp-disable <name>
node server.js check-config
```

The password prompt does not echo. When stdin is piped it reads one line per prompt, which suits
provisioning scripts. `MONITOR_CONFIG=/path/config.json` overrides the default config path.
Restart the monitor after you change users. For TOTP, add the printed `otpauth://` URI to any
RFC 6238 authenticator app (paste it, or make a QR code offline, e.g. `qrencode -t ansiutf8 '<uri>'`).

## Configuration (`config.json`)

All relative paths are resolved against the `monitor/` directory. Keys that start with `_` are
ignored, which lets you add comments. Server or user entries with `"enabled": false` / `"disabled": true` are skipped.

| key | meaning |
|-----|---------|
| `listen.host/port` | bind address (default `127.0.0.1:9443`) |
| `tls.certFile/keyFile/minVersion` | monitor HTTPS certificate (required unless `--insecure-http`) |
| `pollIntervalMs` | telemetry poll interval (default 2000) |
| `pollTimeoutMs` | per-request timeout (default 4000) |
| `offlineAfterMs` | no fresh sample for this long ⇒ `offline` (default 30000) |
| `historyMinutes` | in-memory ring buffer per server (default 60) |
| `history.persist/dir/retentionHours` | JSONL mirror of samples, compacted hourly to the retention window |
| `sessionIdleMinutes`, `sessionMaxHours` | session idle and absolute expiry |
| `login.*` | throttling: failures per IP per window, failures per user before lockout, lockout minutes |
| `auditFile` | append-only monitor audit log (`data/audit.jsonl`) |
| `users[]` | `{username, role: viewer\|moderator\|admin, passwordHash, totpSecret?}` |
| `servers[]` | `{id, name, baseUrl: "https://host:8443", caFile, readToken, adminToken, enabled?}` |
| `media[]` | `{id, name, baseUrl: "https://host:9444", caFile, adminToken, signedUrlOrigins?: [], enabled?}`. Ids must differ from server ids |
| `moderation.imageMaxBytes/imageTimeoutMs/urlCacheMax` | photo proxy: max image size (default 4 MiB), fetch timeout (8 s), cached signed URLs (20000) |
| `alerts.*` | thresholds, see below |
| `webhook.url` | `null` = disabled. If set, each alert `fired`/`resolved` event is POSTed as JSON |

`servers[].id` must equal the `serverId` the game server reports. A mismatch is treated as a
poll error so data is never attributed to the wrong host. The TLS certificate of each game server is
verified against `caFile` (or the system trust store if omitted), including host name or IP.
`adminToken` may be omitted for monitor-only servers. Admin actions and photo moderation are then refused.

Media services are polled like game servers (`GET /v1/metrics` with the media `adminToken`, plus the
unauthenticated `GET /v1/health`) and get the same `online`/`stale`/`offline` status and history. Upload
`ok`/`failed`/`rejected` per minute are computed from counter deltas over the last ~60 s. A `serverId`
different from the configured id is shown as a warning, not treated as an error.
`signedUrlOrigins` lists extra origins the game servers may put into signed photo URLs for this media
service (for example a host name the players use). The monitor accepts them and always fetches from `baseUrl`.

### Status semantics (AT-030)

| status | rule |
|--------|------|
| `online` | last good sample ≤ 3 × poll interval old |
| `maintenance` | fresh sample, and telemetry `status` is `maintenance`/`shutting_down` or `service.maintenance` |
| `stale` | last good sample older than 3 × poll interval (timeouts, HTTP errors, invalid or frozen telemetry). The last values stay visible, dimmed and labelled with their age |
| `offline` | connection refused / unreachable / DNS failure (after the stale threshold), or nothing fresh for `offlineAfterMs`, or `service.online === false` |

A sample whose `timestampMs` does not advance counts as **frozen**, not fresh. Every card and
page shows "Updated N s ago", and charts shade periods without data rather than interpolating
across them.

### Alerts (SRS §24.3, AT-032)

| rule | default |
|------|---------|
| `cpu` | > 90 % for 300 s |
| `ram` | > 85 % |
| `disk` | any mount > 90 % (critical > 97 %) |
| `heartbeat` | server stale/offline for ≥ 10 s (critical) |
| `cityCapacity` | users/capacity > 95 % per city |
| `rttP95` | network RTT P95 > 500 ms for 60 s |
| `disconnects`, `errors` | per-minute rate > max(`minPerMin`, `factor` × average of the last `baselineMinutes`) |
| `database` | `service.database.ok === false` (critical) |
| `tlsCert` | game-server or media certificate (read from the TLS handshake while polling) expires in < 30 days (critical < 7) |
| `moderationQueue` | game telemetry `photos.pending + photos.reported` > `count` (default 50) for `forSec` |
| `mediaDown` | media service stale/offline for ≥ `timeoutSec` (default 10 s, critical) |
| `mediaStorage` | media `storage.ok === false` in metrics or health (critical) |
| `mediaFailedUploads` | failed uploads > `perMin` (default 5/min) for `forSec` (default 60 s) |

Alerts resolve after their condition has been clear for `clearAfterSec`. If the same alert
recurs within `suppressRepeatMinutes`, it re-opens the existing alert (`count++`) and no new
notification is sent. Data-driven alerts are neither raised nor resolved while a server
has no fresh data. Alert events are appended to `data/alerts.jsonl`.

## Security notes (SRS §24.4, AT-031)

* HTTPS only (TLS ≥ 1.2), with HSTS, a strict CSP (`script-src 'self'`, no inline script or style), `X-Frame-Options: DENY`,
  `frame-ancestors 'none'`, `Referrer-Policy: no-referrer`, `nosniff`, and COOP/CORP.
* Passwords use scrypt (N=16384, r=8, p=1, 16-byte salt) with constant-time comparison. Unknown users cost the
  same time as known users.
* Session cookie `__Host-vcmon_sid`: 256-bit random, `HttpOnly; Secure; SameSite=Strict; Path=/`.
  It has an idle timeout (default 30 min) and an absolute lifetime (12 h). The SSE stream does **not** extend the idle timer.
* CSRF protection has three layers. SameSite=Strict, a per-session `X-CSRF-Token` header required on every POST,
  and an `Origin` check. Login requires `X-Requested-With: XMLHttpRequest`, which cannot be sent cross-origin without a CORS preflight.
* Login throttling. 10 failures per IP per 15 min returns 429. 5 failures per user locks the account for 15 min.
  TOTP codes accept ±1 step, and replayed codes are rejected.
* Authorization is checked server-side on every API route. Viewers get 403 on admin and audit APIs, and those
  attempts are audited. Unauthenticated requests get 401. Static files are served only from an allow-list.
* Admin actions are allow-listed and parameter-validated before they are proxied with the game server's
  `adminToken` and `X-Admin-User`. **Destructive actions** must include `"confirm": "<serverId>"` (the UI asks you to type the
  server id). These are maintenance ON, shutdown, disconnect, suspend, city → maintenance/closed, and facility → closed. Without it the server returns HTTP 428.
* Every admin action (who, when, IP, server, action, params, result), every login, failed login, logout and
  access-denied event is appended to `data/audit.jsonl`. The game server's own audit log is shown next to it.
* Game-server tokens live only in `config.json` and are never sent to browsers. Protect the file (`chmod 600`;
  the CLI writes it with mode 600). Keep the monitor on a management network or behind a VPN. Do not expose it publicly.
* **Photo proxy.** The browser never loads images from the media service and never sees signed URLs. The moderation
  list is fetched by the monitor, and `thumbUrl`/`imageUrl` are removed from the response and kept in a bounded
  server-side cache keyed by (server, photo). The browser requests `/api/servers/<id>/photos/<photoId>/<thumb|display>`
  (moderator/admin). The monitor fetches the image only if the cached signed URL's origin is a configured media
  `baseUrl` (or a `signedUrlOrigins` alias), its path is exactly `/v1/photos/<photoId>/<variant>` and its query is plain.
  The request goes to `baseUrl` with TLS verified against that media service's `caFile`, without following redirects, with a timeout and a
  size cap. Only a real JPEG (`image/jpeg`, `FF D8` magic) is returned, with `Cache-Control: private, max-age=60`. Refused URLs
  are logged as `proxy_refused` in the audit log. If the URL is unknown or expired, or the media service answers 401/403,
  the monitor re-reads the photo from the game server once. CSP stays `img-src 'self'`.
* **Photo moderation** (`approve`/`reject`/`delete`) is CSRF-protected and validated. `reject` needs a reason (≤ 300 chars), and `delete`
  must carry `"confirm": <photoId>` (otherwise 428). The action is proxied as `POST /api/v1/admin/photoModerate` with the server's
  `adminToken` and `X-Admin-User`, and recorded in `data/audit.jsonl` as `admin_action` / `photoModerate` (with role).
* Session searches (which include client IPs) are admin-only. Telemetry never contains chat text, passwords, tokens or e-mail.

## Photo moderation and media services

**Moderation** (`#/moderation`, moderator and admin only, hidden for viewers) shows one game server at a time. You can switch servers.
The tabs are **Queue** (pending + reported + unreviewed post-moderation photos), Pending, Reported, Approved and Rejected,
with counts from the game server. Each card shows the thumbnail, title, nickname, category, size, upload time, status badges,
report count and reasons. Click a thumbnail to open the display-size image with all details. Each photo has three actions:
**Approve**, **Reject** (choose a preset reason or write your own; a reason is required, and the owner sees it) and **Delete**
(type the photo id to confirm). A card is marked busy right away and then shows the server's answer. A failure is shown on the card, and
handled photos are dimmed until the next refresh. **Load more** pages with `before=<last photoId>`. The nav badge counts
pending + reported photos across servers. Each server's drill-down has a *Photos* section with the telemetry `photos` counts.

**Media services** appear as cards below the game servers on the overview. `#/media/<id>` shows uploads ok/failed/rejected
per minute, downloads, processing avg/max and queue, storage type/OK/latency/errors, the purge job, health and certificate,
plus history charts.

## Mock game server (test tool)

`tools/mock-gameserver.js` implements PROTOCOL.md §7 with simulated, changing data based on
`server/config/world.json`. Every document carries `"mock": true`, OS strings contain `[MOCK]`,
and the dashboard shows a "SIMULATED" banner. **Never use it as a source of real metrics.**

```bash
# Ubuntu-like and Windows-like instances side by side:
node tools/mock-gameserver.js --port 8443 --server-id gs-linux-01 --os linux
node tools/mock-gameserver.js --port 8444 --server-id gs-win-01 --os windows \
     --read-token win-read --admin-token win-admin --users 60
```

Options: `--port --bind --server-id --os linux|windows --cert --key --read-token --admin-token
--world --users --max-connections --mode --scenario normal|stress --seed`. Defaults come from
`../server/config/server.json` and `../server/certs/`.

Fault injection, either over HTTP (admin token) or by typing the command on stdin when run in a terminal:

```bash
curl --cacert ../server/certs/ca.crt -H "Authorization: Bearer dev-admin-token-change-me" \
     -H "Content-Type: application/json" -d '{"mode":"hang","forSec":30}' \
     https://127.0.0.1:8443/mock/control
```

| control | effect in the monitor |
|---------|-----------------------|
| `{"mode":"hang"}` | requests never answered ⇒ `stale`, then `offline` after 30 s, heartbeat alert |
| `{"mode":"down","forSec":20}` | listener closed ⇒ connection refused ⇒ `offline` |
| `{"mode":"frozen"}` | same telemetry document repeated ⇒ `stale` (frozen) |
| `{"mode":"error"}` | HTTP 500 ⇒ `stale` |
| `{"mode":"normal"}` | recover |
| `{"scenario":"stress"}` | CPU ≈95 %, RAM ≈89 %, disk growth, RTT spikes, disconnect and error storms |
| `{"dbOk":false}` | database alert |

Admin actions on the mock really change its state. For example, closing a city kicks users, maintenance
changes `status`, and `shutdown` exits after `graceSec`.

To try two servers, add a second `servers[]` entry pointing at `https://127.0.0.1:8444` with
id `gs-win-01` and the tokens above. `config.json` contains a disabled Windows example entry.

### Photos and the mock media service

The mock game server keeps a fake photo store (pending, reported, unreviewed, approved, rejected and deleted photos,
plus two `monitor-test …` photos) and implements `GET /api/v1/photos` (§7.4b) and `photoModerate` (§7.5). New photos
and reports keep arriving. Its signed URLs point to `--media-url` (default `https://localhost:9444`) and are signed with
`--signing-key` (default `dev-media-signing-key-change-me`, the same as `mock-media.js`). The mock media service checks
the signature and generates a JPEG per photo (160×120 thumb, 640×480 display).

```bash
node tools/mock-media.js [--port 9444] [--media-id media-01] [--admin-token …] [--signing-key …]
curl --cacert ../server/certs/ca.crt -H "Authorization: Bearer dev-media-admin-token-change-me" \
     -H "Content-Type: application/json" -d '{"storageOk":false}' https://localhost:9444/mock/control
```

| control | effect in the monitor |
|---------|-----------------------|
| `{"storageOk":false}` | `mediaStorage` alert (critical), storage NOT OK on card and detail page |
| `{"failRate":30}` | ~30 failed uploads/min ⇒ `mediaFailedUploads` alert |
| `{"mode":"hang"\|"down"\|"error","forSec":30}` | media `stale`/`offline` ⇒ `mediaDown` alert |
| `{"image":"huge"\|"html"}` | 5 MiB / `text/html` image responses ⇒ the photo proxy refuses them (502) |
| game mock `{"photoBurst":60}` | 60 new pending photos ⇒ `moderationQueue` alert |

## Running as a service

**Ubuntu (systemd)**: `/etc/systemd/system/vcity-monitor.service`

```ini
[Unit]
Description=Virtual City monitor
After=network-online.target
Wants=network-online.target

[Service]
User=vcmonitor
WorkingDirectory=/opt/virtualcity/monitor
ExecStart=/usr/bin/node server.js
Environment=MONITOR_CONFIG=/etc/virtualcity/monitor.json
Restart=on-failure
NoNewPrivileges=true
ProtectSystem=strict
ReadWritePaths=/opt/virtualcity/monitor/data
PrivateTmp=true

[Install]
WantedBy=multi-user.target
```

`systemctl daemon-reload && systemctl enable --now vcity-monitor`. Logs are on stdout (`journalctl -u vcity-monitor`).
Ports below 1024 need `AmbientCapabilities=CAP_NET_BIND_SERVICE` or a reverse proxy.

**Windows**: use a service wrapper such as NSSM, `nssm install VCityMonitor "C:\Program Files\nodejs\node.exe" server.js`, with
*AppDirectory* set to the monitor folder and stdout/stderr redirected to log files. Alternatively, use Task Scheduler
"At startup" with a dedicated low-privilege account. Allow inbound TCP 9443 only from the admin network in Windows Defender Firewall.

SIGINT/SIGTERM (Ctrl+C) shut down cleanly. All file paths use `path` APIs and work on both OSs.

## HTTP API (used by the UI)

| method & path | role |
|---------------|------|
| `POST /api/login` `{username,password,totp?}` | public (`X-Requested-With` required) |
| `POST /api/logout` | viewer |
| `GET /api/me` | viewer |
| `GET /api/stream` (SSE: `state`, `alerts`, `logout`) | viewer |
| `GET /api/servers`, `/api/servers/:id`, `/api/servers/:id/history?minutes=` | viewer |
| `GET /api/alerts` | viewer |
| `GET /api/media`, `/api/media/:id`, `/api/media/:id/history?minutes=` | viewer |
| `GET /api/servers/:id/photos?queue=moderation\|pending\|reported\|approved\|rejected\|all&limit=&before=` (no signed URLs; `nextBefore` for paging) | moderator |
| `GET /api/servers/:id/photos/:photoId/<thumb\|display>` (image proxy, `image/jpeg`) | moderator |
| `POST /api/servers/:id/photos/:photoId/moderate` `{decision, reason?, confirm?}` | moderator + CSRF |
| `GET /api/servers/:id/sessions?q=`, `/api/servers/:id/audit?limit=`, `/api/audit?limit=&kind=` | admin |
| `POST /api/servers/:id/admin/<announce\|city\|facility\|disconnect\|suspend\|unsuspend\|maintenance\|shutdown>` | admin + CSRF |
