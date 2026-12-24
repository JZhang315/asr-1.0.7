# Player Portal

Accounts, advertisements, news, rewards, statistics, downloads and feedback for the players, and the
administration of all of it. The server side is part of `gameserver` (roles `all` and `lobby`), the web
page is a React application, and the C# client uses the same HTTP API.

| | |
|---|---|
| ![Main page](images/portal-home.png) | ![Statistics](images/portal-admin.png) |

## Start

```bash
cd build/linux-release/bin && ./gameserver
# log: portal: created administrator 'admin', password in data/portal/initial-admin-password.txt
# log: portal: https://localhost:8090/
```

1. Open `https://<server>:8090/`. With the development certificate the browser warns once, because the
   certificate is self-signed; use a real one (`tls_cert`, `tls_key`) for players.
2. Sign in as `admin` with the password from that file, change it under **Player pages > Account**, and
   delete the file.
3. Upload pictures under **Advertisements**, write **News**, set the amounts under **Rewards**.

The port must be reachable for players (`portal_port`, TCP). Nothing has to be installed for the web page:
the built files are in `web/portal/dist` and are copied to `bin/portal` by the build.

## What players see

After signing in, on the web page and in the C# client, in this order:

1. every active **image advertisement**, one after the other (web: 5 seconds each, can be skipped),
2. the five newest **news** articles, pinned ones first,
3. the **main page** with the text advertisements, the days in a row, coins and an update notice.

On the web page the sequence runs once per visit (browser tab). Without advertisements it starts with the
news; without news it goes to the main page. If the portal cannot be reached, the game client continues.

| Page | Content |
|---|---|
| News, Rewards, Statistics | articles; coins per kind and every single reward; battles, win rate, sign-ins with address |
| Downloads | newest published app version per platform, files the administrator shared |
| Feedback | send a message (bug, suggestion, account, other), read the answers |
| Account | nickname, email, birthday (can be set once), password |

Downloads need a signed-in player.

## Rewards

| Reward | When | Default | Paid once per |
|---|---|---|---|
| Daily login | first sign-in of the day, random amount between two limits | 10 to 100 | account and day |
| Days in a row | every time the player reaches n days without a gap (30, 60, 90 ...) | 30 days, 1000 | account and day |
| Birthday | sign-in on the birthday; 29 February counts on the 28th in other years | 500 | account and year |
| Victory | battle won | 50 | account and battle |

* The administrator sets all amounts, the number of days, and can switch each reward off. A change applies
  from the next reward on. **Also against bots only** decides whether beating a team of bots pays.
* A sign-in in the game and on the web page count the same. A client that reconnects, or a browser that is
  still signed in, counts for the day as well, but not as a sign-in in the statistics. A player who stays
  connected past midnight gets the new day at the next sign-in or reconnect.
* A day starts at midnight in the server's time zone, or at the offset set with `portal_utc_offset_min`.
* A victory is rewarded when it counts in the win/loss statistics: players who left the battle get nothing.
* Coins are only collected so far. There is nothing to spend them on yet.

Every reward names its occasion (`2026-12-24`, `2026`, `<room>-<start>`), and storage keeps
account + kind + occasion unique. That is why a repeated login, a battle reported twice after a lobby
restart, or two simultaneous sign-ins never pay twice. An account's coins always equal the sum of its
rewards.

## Administration

| Page | What it does |
|---|---|
| Statistics | sign-ins, victories and coins per day (7, 30, 90 days), most victories |
| Accounts | search, create, edit, set a password, ban with a reason, give or take the administrator role |
| Advertisements | images (shown after sign-in) and texts (main page); order, period, on/off, preview |
| News | articles with optional picture; draft, scheduled, pinned |
| Files and images | upload; a file is visible to players only when it is shared |
| App versions | one package per platform and version; a *required* version makes the client say so |
| Rewards | amounts and switches, list of all paid rewards |
| Feedback | read, answer, set the state |

* A **ban** removes the player from the game at once and blocks password, reconnect token and web page.
* Accounts cannot be deleted, because battles and rewards refer to them; ban them instead.
* An administrator cannot ban themselves or drop their own role, so one always remains.
* An image or package in use cannot be deleted; the message names what uses it.

## Configuration (`config/server.conf`)

| Key | Default | Meaning |
|---|---|---|
| `portal_port` | `8090` | HTTP(S) port; `0` switches off the portal **and all rewards** |
| `portal_tls` | like `tls_enabled` | set `false` only behind a reverse proxy that adds TLS |
| `portal_public_url` | empty | address given to game clients, e.g. `https://play.example.com`; empty = host of the game connection + `portal_port` |
| `portal_web_root` | `portal` | directory with the built web page |
| `portal_threads` | `4` | worker threads (storage, password hashing) |
| `portal_max_connections` | `2000` | HTTP connections, separate from `max_connections` |
| `portal_max_upload_mb` | `1024` | largest file or app package (images: 10 MB) |
| `portal_allow_register` | `true` | "Create account" on the web page. The game has its own switch, `auto_register` |
| `portal_admin_user` | `admin` | account created on the first start when there is no administrator |
| `portal_admin_password` | empty | password for it (no `#` or `;`); empty = generated |
| `portal_utc_offset_min` | `local` | when a reward day starts: server time zone, or minutes east of UTC (`540`, `-300`) |

If the name in `portal_admin_user` already belongs to a player, the server does **not** promote that
account (its owner knows the password). It logs an error; choose an unused name.

**Cluster:** only the lobby runs the portal. When clients connect through gateways on other machines, set
`portal_public_url` on the lobby, otherwise clients look for the portal on the gateway's address.

**Reverse proxy:** set `portal_tls=false`, bind to an internal address and set `portal_public_url`. The
limits for failed sign-ins and new accounts are per client address; behind a proxy all players share the
proxy's address, so add rate limits there. The proxy must allow large request bodies for uploads.

## Data

| Storage | Where |
|---|---|
| `db_type=mysql` | tables `portal_*` ([tools/schema.sql](../tools/schema.sql)), created at start with `mysql_auto_schema` |
| `db_type=file` | `<data_dir>/portal/state.json` (settings, profiles, content, feedback) and `journal.jsonl` (sign-ins, battles, rewards) |
| uploads, both | `<data_dir>/portal/files` |

Back up the database **and** the uploads. The file storage is for development and small servers: it keeps
the whole history in memory. History starts with the first sign-in after the portal was installed;
earlier battles count in the win/loss totals but not in the charts.

## Security

* Passwords are stored salted and hashed like before (`core/Sha256.h`). Eight wrong passwords for a name
  from one address lock that combination for five minutes.
* Browser sessions are random tokens in `HttpOnly`, `SameSite=Strict` cookies (`Secure` with TLS). They end
  after 24 hours without use, on a ban, a role or password change, and when the server restarts.
* Requests that change something need the `X-Arena-Portal` header, which other web sites cannot send.
* The token a game client receives works for the player functions only, also for an administrator's account.
* Uploaded images are recognised by content (PNG, JPEG, GIF, WebP; no SVG). Everything else is delivered as
  a download, never displayed. News and advertisement texts are plain text.
* The sign-in history stores IP addresses. Mention it in your privacy notice.

## Working on the web page

```bash
cd web/portal
npm run dev               # http://localhost:5173, forwards /api to https://127.0.0.1:8090 (ARENA_PORTAL=<url> to change)
npm run build             # type check + build into dist/, then build the server again to copy it
```

`node_modules` is part of the project and holds the build tools for **Windows x64 and Linux x64**, so this works
without a network. Only Node.js (20.19+, 22.12+ or newer) has to be installed; for Windows the
installer is in `tools/windows/`. There are no command shortcuts
(`node_modules/.bin`), because npm creates them differently per system; the scripts call the tools through `node`.
Do not run a plain `npm install` or `npm ci` offline: it removes the packages of the other system. To update the
packages on a machine with a network:

```bash
npm ci --os=win32 --cpu=x64 --no-bin-links     # Windows build tools
# for Linux: run "npm ci --no-bin-links" in a copy and add its node_modules/@rolldown/binding-linux-x64-gnu,
# node_modules/@typescript/typescript-linux-x64 and node_modules/lightningcss-linux-x64-gnu
```

React 19 + TypeScript + Vite; the only other runtime packages are the Barlow fonts. `dist/` belongs to the
source tree so that the server builds offline. Code: `src/App.tsx` (session, start sequence),
`src/pages/*` (players), `src/pages/admin/*`, `src/ui.tsx` (forms, dialogs, loading), `src/charts.tsx`.

See also: [HTTP API](portal-api.md), [server module](modules/portal.md).
