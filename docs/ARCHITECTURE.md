# Virtual City – Program Architecture (by module)

This document explains **how the programs work inside**, one module at a time: what each part does, how the
parts talk to each other, and the exact step-by-step flows (login, reconnection, chat, server transfer, …).

| Document | Contents |
|---|---|
| this file | architecture and flows of every module |
| [PROTOCOL.md](PROTOCOL.md) | exact message formats (the contract between server, client and Monitor) |
| [CLUSTER.md](CLUSTER.md) | cluster configuration, sizing, Redis install |
| [SCALING_300K.md](SCALING_300K.md) | 300k concurrent users plan and phases |
| [MYSQL.md](MYSQL.md), [PHOTOS.md](PHOTOS.md) | database setup, photo/media service setup |
| `virtual_city_srs_v1.3.md` | requirements (SRS); section numbers below refer to it |

Contents

1. [System overview](#1-system-overview)
2. [Source code layout](#2-source-code-layout)
3. [Game server core (threads, tick, requests)](#3-game-server-core)
4. [Network layer and wire protocol](#4-network-layer-and-wire-protocol)
5. [Login and accounts](#5-login-and-accounts)
6. [Chat](#6-chat)
7. [Reconnection and session recovery](#7-reconnection-and-session-recovery)
8. [World: cities, movement, interest management](#8-world-cities-movement-interest-management)
9. [Gateway and cluster](#9-gateway-and-cluster)
10. [Load balancing and capacity](#10-load-balancing-and-capacity)
11. [Database layer](#11-database-layer)
12. [Facilities, commerce, activities, social](#12-facilities-commerce-activities-social)
13. [Photos and media service](#13-photos-and-media-service)
14. [Security](#14-security)
15. [Monitoring and administration](#15-monitoring-and-administration)
16. [Deployment (offline)](#16-deployment-offline)
17. [Test client and testing](#17-test-client-and-testing)
18. [Known limits and open items](#18-known-limits-and-open-items)

---

## 1. System overview

```
                         ┌──────────────────────────── server network (no internet) ─────────────────────────────┐
                         │                                                                                        │
 game client ──HTTPS:9445──► virtualcity-gateway (N, stateless)  ──► MySQL (users, resume tokens)                 │
 (test client)│          │     login / register / resume, picks a server, signs a join ticket                    │
              │          │            │ reads registry/presence                                                   │
              │          │            ▼                                                                           │
              │          │        Redis  ◄── heartbeat, presence, pub/sub ──┐                                      │
              │          │                                                   │                                     │
              └─TLS1.3:7777──► virtualcity-server (game server, N)  ─────────┘── MySQL (all game data, chat)       │
              │          │     cities, movement, chat, shops, sports ...                                          │
              │          │            │ admin/telemetry HTTPS :8443                                               │
              │          │            ▼                                                                           │
              │          │     Monitor (Node.js) :9443  ◄── browser (operators, moderators)                       │
              │          │                                                                                        │
              └─HTTPS:9444───► virtualcity-media (N) ──S3──► SeaweedFS (photo files)                              │
                         └────────────────────────────────────────────────────────────────────────────────────────┘
```

| Program | Language | Port | Role |
|---|---|---|---|
| `virtualcity-server` | C++20 | 7777 (game, TLS), 8443 (admin HTTPS, internal) | all gameplay; hosts city instances |
| `virtualcity-gateway` | C++20 | 9445 (HTTPS) | cluster mode only: login/register/resume, server selection |
| `virtualcity-media` | C++20 | 9444 (HTTPS) | photo upload, re-encode, thumbnails, download |
| Monitor | Node.js (no npm deps) | 9443 (HTTPS) | dashboards, alerts, admin console, photo moderation |
| Test client | C# .NET 8 (console) | – | acceptance tests, load bots, interactive shell |
| MySQL 8.4 | – | 3306 | persistent data (SQLite for development) |
| Redis 7.2 | – | 6379 | cluster registry, presence, cross-server messages (Linux or Windows host) |
| SeaweedFS 4.58 | Go binary (vendored) | 8333 (S3) | photo object storage |

**Two deployment modes**

* **Single server** (`cluster.enabled=false`): the client connects to one game server and logs in there.
  No gateway, no Redis. Good for development and small installations.
* **Cluster** (`cluster.enabled=true`): clients log in at the gateway, which sends them to a game server with a
  signed *join ticket*. Many game servers share MySQL and Redis. Target: 300,000 concurrent users.

**Main design rule: gameplay never crosses servers.** One city instance lives in exactly one game server process.
Everything a player sees and does in the city (movement, public/room/private chat, shops, matches) is handled
by that process in memory. Only login, friends/presence, private-chat receipts, announcements and admin kicks
cross servers (through Redis).

---

## 2. Source code layout

```
server/src/
  main.cpp                 game server entry: config, threads, listeners, Redis clients, signals
  common/                  Config (server.json/world.json), Json helpers, Crypto (PBKDF2, HMAC, SHA-256), Log, Stats, Time
  net/                     TLS listener, Session (framing, send queues, ping), Frame, NetMetrics
  db/                      Db.h interface, Sqlite.cpp, Mysql.cpp, Schema.cpp (migration), Db.cpp (worker pool)
  game/                    GameServer.h (all game state) + one .cpp per feature:
    GameServer.cpp           construction, request dispatch, tick, DB helpers, write-behind
    Auth.cpp                 hello/register/login/resume/logout/profile
    Character.cpp            models, appearance, equipment, inventory
    World.cpp                cities, admission, movement validation, vehicles, interest/snapshots, map
    Chat.cpp                 chat, history, receipts, typing, friends, block, report, search
    Commerce.cpp             facilities, shops, restaurant (rooms, reservations, orders)
    Photo.cpp                photo studio (metadata; files go to the media service)
    Activity.cpp             training, parties, invites, matchmaking, matches, rankings
    Progress.cpp             EXP, levels, achievements, currency
    Cluster.cpp              cluster mode: registry, presence, pub/sub, join, transfer
    Telemetry.cpp            telemetry JSON, sessions, audit, admin actions
  cluster/                 Redis.cpp (async RESP2 client), Ticket.cpp (join ticket sign/verify)
  gateway/Gateway.cpp      virtualcity-gateway
  media/                   virtualcity-media
  admin/                   AdminHttpServer (HTTPS admin/telemetry API)
  telemetry/               HostMetrics (CPU, memory, network of the host)
server/config/             server.json, world.json, gateway.json, media.json
server/deploy/             systemd units;   server/scripts/  install scripts, dev certificates
server/third_party/        vendored: Boost, SQLite, prebuilt OpenSSL + MySQL client, SeaweedFS, Redis .debs
client/VirtualCity.TestClient/   Net/ (TLS, framing, gateway), Client/GameClient.cs, Tests/, Load/, NetSim/, Cli/
monitor/                   server.js, lib/, public/ (browser UI)
```

---

## 3. Game server core

### 3.1 Threads

```
 IO threads (cfg.ioThreads, default 4)        logic thread (1)                     DB workers (database.poolSize)
 ────────────────────────────────────        ────────────────────────             ──────────────────────────────
 TLS handshakes, read frames, write  ──post──►  ALL game state lives here   ──job──►  SQL on own connection
 frames, ping/pong, idle timeout     ◄─send──   (players, cities, chat ...)  ◄─done──  result posted back
                                                     │
                                         crypto pool (2 threads) ── PBKDF2 password hashing
```

* **One logic thread owns all game state.** No locks are needed in game code; every IO event is *posted* to the
  logic thread as a small job (`GameServer::post`). This makes the game rules simple and deterministic.
* **Nothing slow runs on the logic thread.** Database queries run on DB workers, password hashing runs on the
  crypto pool. Their results come back to the logic thread as new jobs.
* **DB workers route by key.** `pool.submit(key, job)` always sends the same key to the same worker, in FIFO order.
  The key is the userId for user data (so all writes of one user stay in order), or the conversation id for
  private chat (so chat messages of one conversation get their `seq` in order).

### 3.2 Ticks

| Timer | Rate | Work |
|---|---|---|
| tick | `tickRateHz` (20 Hz) | interest management + SNAPSHOT building |
| second tick | 1 Hz | link-dead expiry, invites, matchmaking, matches, restaurant orders, chat receipts/GC/retention, map updates (every `mapUpdateSec`), metrics, write-behind flush, cluster heartbeat/registry |

### 3.3 Request processing

```
frame REQUEST {op, rid, ...} ─► JSON parse ─► per-session rate limit (40/s, burst 80)
   ─► find handler by op ─► login required? ─► handler(Ctx, request)
        ├─ returns object      → RESPONSE {rid, ok:true, ...}
        ├─ throws ApiError     → RESPONSE {rid, ok:false, err:CODE, msg}
        └─ sets c.deferred     → response is sent later (after a DB job, Redis lookup ...)
```

* Every op is a method `GameServer::opXxx` registered in `registerHandlers()`.
* Async ops use `dbRespond(c, key, job, after)`: the job runs on a DB worker, then `after` runs on the logic thread
  and its return value becomes the response. If the session is gone by then, the result is dropped.
* Ops that change money or items require an `idempotencyKey`; a retry returns the stored first result (§11.4).

---

## 4. Network layer and wire protocol

* **Transport:** TCP + TLS 1.3 (TLS 1.2 only if configured). Certificates are checked by the client (CA + host name).
* **Framing:** `u32 length | u16 type | payload` (little-endian, max 256 KB). Types: PING/PONG (1/2), client
  ping (3/4), JSON REQUEST/RESPONSE/EVENT (10/11/12), binary MOVE (20) and SNAPSHOT (21). Details: PROTOCOL.md §1–3.
* **Why JSON + binary:** rare messages (login, chat, shop) are JSON (easy to debug and extend); the frequent ones
  (movement 10 Hz up, snapshots 2–10 Hz down) are compact binary for 3G.
* **Send queues per session** (`net/Session.cpp`):
  * *reliable queue* for responses and events, in order. If it grows past `maxReliableQueueBytes` (1 MB) the
    client is too slow; the connection is closed (`send queue overflow`) and the client must resume.
  * *snapshot slot* holds only the **newest** snapshot. An old snapshot not yet sent is replaced, never queued.
    On a slow 3G link the player gets fewer but always current positions instead of a growing delay.
* **Heartbeat:** the server sends PING every 2 s and measures RTT/jitter/loss from PONG. A connection with no
  frame for `idleTimeoutSec` (45 s) is closed. The client sends its own CPING every 2 s and treats 10 s of silence
  as a dead link (§7).

---

## 5. Login and accounts

### 5.1 Registration

```
client                          game server (or gateway)                         DB
 register{username,password,nickname} ─► validate (username 3–24 [A-Za-z0-9_], password 8–128)
                                         per-IP limit (registerPerIpPerMin)
                                         crypto pool: salt(16 B random) + PBKDF2-SHA256(100,000 it.)
                                                                     ─► INSERT users ─► USERNAME_TAKEN if exists
 ◄─ {userId}
```

### 5.2 Login – single server mode

```
client ─TLS─► game server
 hello{protocol:1}            ◄─ {serverId, serverTimeMs, devMode, pingIntervalMs}
 login{username,password}       1. per-IP rate limit; account lockout check (10 failures → 300 s)
                                2. DB worker: SELECT hash, salt, iterations, banned_until
                                3. crypto pool: PBKDF2 + constant-time compare (also when the user does not exist)
                                4. failed → count failure, INVALID_CREDENTIALS / ACCOUNT_BANNED
                                5. ok → completeLogin():
                                   - same account already online here → old session gets kicked{LOGGED_IN_ELSEWHERE}
                                   - load player data (profile, inventory, skills, ranks, friends, blocks)
                                   - new resume token: 32 random bytes → 64 hex; DB stores only SHA-256(token)
                                   - install Player, notify friends (presence online)
 ◄─ {userId, resumeToken, profile, needCharacter}
 listModels / selectCharacter / customize (if needCharacter)
 listCities ─► enterCity{cityId}   admission: city open, level ≥ minLevel, not full
 ◄─ {city, players:[spawn ...]}    then MOVE / SNAPSHOT start
```

### 5.3 Login – cluster mode (through the gateway)

```
client ─HTTPS─► gateway POST /v1/login {username, password, cityId?}
                  1. rate limits, lockout, PBKDF2 check (gateway worker threads, thread-local DB connection)
                  2. Redis: is the user already online? (vc:presence:<uid>) → send to THAT server
                     (so the old session is taken over on the right server)
                  3. otherwise pick a server for the city (fill-first, §10)
                  4. sign join ticket  vt1.<base64url(JSON)>.<hex HMAC-SHA256>
                     JSON = {uid, sid:serverId, city, exp:now+30 s, n:random nonce, r:"login"}
               ◄─ {userId, serverId, host, port, ticket, cityId}
client ─TLS──► game server  join{ticket}
                  1. verify HMAC (constant time), expiry, sid == my serverId
                  2. nonce not used before (single use; remembered until expiry)
                  3. DB: not banned
                  4. releaseElsewhere(uid): if Redis presence says another server has the user,
                     ask it to save + drop the user and wait for "released" (max 3 s)
                  5. completeLogin() (same as single mode) + enter the ticket's city
               ◄─ {userId, resumeToken, profile, serverId, city | cityError}
```

* In cluster mode direct `login`/`register` on a game server fail with `USE_GATEWAY` (unless
  `cluster.allowDirectLogin` for testing).
* The ticket key (`cluster.ticketKey`, ≥ 32 chars, env `VC_TICKET_KEY`) is shared only by gateways and game servers.
  A game server verifies a ticket **without** a DB or network call.

### 5.4 Logout and session takeover

* `logout`: write-behind state is flushed, the player leaves city/rooms/queues, friends get `presence offline`,
  presence is removed from Redis.
* A second login of the same account (same or other device) takes over: the old connection gets
  `kicked {reason:"LOGGED_IN_ELSEWHERE"}` and is closed. In cluster mode the takeover is coordinated across servers
  with the `kick` / `released` messages on Redis (step 4 above).

---

## 6. Chat

### 6.1 Requirements (SRS 5)

* **Public chat** (1:N): everyone in the same area – a facility, or a city zone. Only in *interaction areas*.
* **Private chat** (1:1): both users in the same city and both in interaction areas (SRS 5.2; cross-area messaging
  is an optional future decision).
* **Room chat**: restaurant eating rooms, waiting rooms (parties), competitions (matches) – members only.
* Blocking, reporting, rate limits; monitoring must not expose private chat contents (SRS 15).

### 6.2 Conversation model

Every message belongs to a **conversation** and gets a **sequence number** `seq` (1, 2, 3 …) from the server.

| Conversation | `convId` | Where it lives | Kept |
|---|---|---|---|
| Private 1:1 | `dm:<smallerUserId>:<largerUserId>` | MySQL (`chat_messages`) | `chat.dmRetentionDays` (90) |
| Room | `room:eat:<room>~<tag>`, `room:party:<id>~<tag>`, `room:match:<id>~<tag>` | memory of the hosting server | last 100 messages, while the room exists |
| Public area | `pub:<cityId>:<f:facility or z:zone>~<tag>` | memory of the hosting server | last 20 messages, 10 min idle |

Why `seq`:
* clients **order** by `seq` (not by clock – phone clocks are wrong),
* clients **detect gaps** (got 5, then 7 → fetch 6),
* receipts say "everything **up to** seq N" – one small message confirms many,
* history paging uses `beforeSeq` / `afterSeq`.

Why `~<tag>`: a room or area conversation is a *stream* in one server's memory. When the stream is new – the
eating room is reserved by a new group, the server restarted, or the player is in another instance of the same
city on another server – the tag is new, so the client sees a **new conversation** and never mixes old and new
`seq` numbers. It also guarantees privacy: the next group in an eating room cannot read the previous group's chat.

Why private chat is in the database and room/public is not: private conversations are personal and must survive
disconnects, logouts and server changes (the two users may meet again on another server tomorrow). Room and public
chat is local and short-lived; keeping it in memory costs nothing and needs no DB writes.

### 6.3 Sending a message

```
 Sender app                            Game server (logic thread)                      DB worker (key = convId)
 ──────────                            ──────────────────────────                      ────────────────────────
 show bubble "sending…"
 clientMsgId = random id
 chat{channel:"private", to, text,
      clientMsgId} ───────────────────► checks: in city, interaction area (both),
                                        target in same city, not blocked, rate limit
                                        (5 per 5 s), text ≤ 500, control chars removed
                                        ──────────────────────────────────────────────► BEGIN
                                                                                          same clientMsgId stored? → return it
                                                                                          last_seq = last_seq + 1
                                                                                          INSERT chat_messages
                                                                                        COMMIT
                                        ◄────────────────────────────────────────────── {seq, ts}
                                        event chat{convId, seq, ...} ──► recipient app
 ◄── response {convId, seq, ts}
 bubble "sent ✓"
```

* **Public/room**: the same, but the seq comes from the in-memory stream and there is no DB step – the event goes to
  everyone in the scope / room except users who blocked the sender, and the response returns immediately.
* **Ordering**: all messages of one private conversation go to the same DB worker, so seq order = commit order =
  delivery order.
* **Idempotency** (`clientMsgId`): on 3G a response is often lost. The app resends with the **same** `clientMsgId`;
  the server finds the stored message and answers `{seq, duplicate:true}` without storing or delivering it again.
* **Recipient's connection is down** (link-dead within the 60 s grace): the message is accepted and stored; the
  live event is not possible, the recipient gets it with `chatSync` after resume (§6.6). Recipient logged out or in
  another city → `TARGET_UNAVAILABLE` (SRS 5.2 scope).

### 6.4 Delivered / read receipts (✓✓)

```
 Recipient app                        Game server                                       Sender app
 got chat seq 7 ──chatAck{convId, delivered:7}──►  remember highest values (memory)
 opened the chat ─chatAck{convId, read:7}───────►  queue receipt for the sender
                                                   every second (coalesced):
                                                   chatReceipt{convId, userId, delivered:7, read:7} ──► ✓✓ (blue)
                                                   write-behind to chat_state (≤ 1 s, values only grow)
```

* One ack covers **all** messages up to that seq. `read` implies `delivered`.
* Receipts are **coalesced**: at most one `chatReceipt` per conversation and second, however many acks arrive.
* Private receipts reach the sender wherever they are: same server directly, other server through Redis
  (`sendEventCluster` → presence lookup → `PUBLISH vc:srv:<serverId>`).
* Stored in `chat_state(user_id, conv_id, peer_id, delivered_seq, read_seq)`; `chatHistory` and `conversations`
  return them, so a sender who was offline sees ✓✓ when opening the chat later.
* **Room** receipts are kept in memory per member and sent to the other members. **Public** chat has no receipts
  (100 listeners × receipts would multiply traffic).

### 6.5 Typing indicator ("typing…")

```
 app: user starts typing ─► typing{convId}        (then again at most every 3 s while typing)
 app: input cleared/sent ─► typing{convId, on:false}
 server: drop if < 1.5 s since the last one from this user (typingMinIntervalMs)
         forward event typing{convId, userId, nickname, on} to the peer / room members (not to blockers)
         NEVER stored
 other app: show "Alice is typing…"; hide after 5 s without refresh, on on:false, or when Alice's message arrives
```

Private and room chat only. Typing events are ephemeral: if the peer is offline the event is simply dropped.

### 6.6 History and synchronization

| Situation | What the app does | Server |
|---|---|---|
| Opens a conversation | `chatHistory{convId, limit:30}` | newest page, ascending seq, `hasMore`, receipts |
| Scrolls up | `chatHistory{convId, beforeSeq:<oldest shown>}` | older page |
| Sees a gap (seq 5 then 7) | `chatHistory{convId, afterSeq:5}` | missing messages |
| After login / resume / reconnect | `chatSync{}` | every private conversation with messages after the user's *delivered* mark (≤ 100 each) |
| Catch up rooms after reconnect | `chatSync{since:[{convId, seq}]}` | messages after seq from memory; `CONV_EXPIRED` if the room stream ended |
| Conversation list with badges | `conversations{}` | 50 newest private conversations (last message, unread count) + current rooms |
| Arrives in an area / room | `chatHistory{channel:"public"}` or `{channel:"room", roomId}` | recent context (last 20 / 100) |

After the app has stored synced messages it sends `chatAck{delivered}` – the next `chatSync` then returns nothing
for that conversation. This makes the catch-up **automatic and loss-free**: the server knows what each user
confirmed, so the app needs no local bookkeeping beyond the last seq per conversation.

Access rules: private – participants only (`FORBIDDEN`); room – current members only (`NOT_IN_ROOM`); public – only
the area the user is in now. Messages from users the reader blocked are left out of room/public history.

### 6.7 Recommended client algorithm

```
on chat event:      if seq == last[conv]+1 → show; last[conv] = seq
                    elif seq > last[conv]+1 → show; chatHistory(afterSeq = last[conv]) to fill the gap
                    elif known seq → ignore (duplicate)
                    send chatAck{delivered: seq}   (batch: at most every 1–2 s)
on conversation visible: chatAck{read: newest seq}
on send:            clientMsgId = uuid; show "sending"; request chat; on timeout resend SAME clientMsgId
on resume/login:    chatSync{} (+ since for open rooms) → merge by seq → chatAck{delivered}
on typing:          typing{} at start, then ≤ every 3 s; typing{on:false} on clear/send
```

### 6.8 Storage (MySQL)

```sql
chat_conversations (conv_id PK, last_seq, last_ts)                 -- seq counter per private conversation
chat_messages      (conv_id, seq, from_id, from_nick, text, client_msg_id, created_at,
                    PRIMARY KEY (conv_id, seq), INDEX (created_at), INDEX (conv_id, from_id, client_msg_id))
chat_state         (user_id, conv_id, peer_id, delivered_seq, read_seq, PRIMARY KEY (user_id, conv_id))
```

* **seq assignment in the DB** (`UPDATE … last_seq = last_seq + 1` inside the insert transaction) is correct even when
  the same two users chat on different servers on different days – no server ever caches the counter.
* **Retention:** once per hour (one server per cluster, Redis lock `vc:lock:chatpurge`) messages older than
  `dmRetentionDays` are deleted in batches of 5,000. Conversation rows and receipts are kept so seq never restarts.
  `0` = keep forever.
* **Load estimate** (300k online, 10 % chatting privately, one message per 10 s): ≈ 3,000 inserts/s spread over all
  DB workers of ~60–100 servers; each is one small transaction. Room/public chat costs no DB at all.

### 6.9 Bandwidth (3G)

| Item | Size (JSON, before TLS) | Rate |
|---|---|---|
| chat event | ~150–250 B | per message |
| chatAck | ~60 B | batched, ≤ 1 per 1–2 s per open conversation |
| chatReceipt | ~80 B | ≤ 1 per second per conversation |
| typing | ~80 B | ≤ 1 per 1.5 s per typing user |

A busy conversation costs well under 1 kbps – far inside the SRS chat budget (15 kbps).

### 6.10 Moderation and privacy

* Rate limit 5 messages / 5 s per user (`rateLimits.chatBurst/chatWindowSec`), max 500 characters, control characters
  replaced, `block` stops messages/typing from that user, `report` stores a report for operators.
* Telemetry contains only **counters** (`chatService`: stored, duplicates, history/sync requests, typing, receipts,
  purged, per-city messages/min) – never message text (SRS 15).
* Private messages are stored for `dmRetentionDays`. Operators with database access can read them; restrict MySQL
  access accordingly and state the retention period in the privacy policy.

### 6.11 Chat in cluster mode

* Public and room chat: always on the one server that hosts the city instance → no Redis traffic.
* Private chat: the two users are in the same city instance (SRS 5.2), so sending is local; the message is stored in
  the shared MySQL, so history and `chatSync` work on whatever server the user is on later.
* Receipts to a sender who moved to another server go through Redis pub/sub.
* Friend online/offline (`presence`), friend requests, announcements: Redis pub/sub (§9.4).

---

## 7. Reconnection and session recovery

Mobile 3G links drop often. The design goal: **a drop of up to 60 s is invisible to other players and loses nothing.**

### 7.1 Detecting a dead link

| Side | How | Time |
|---|---|---|
| client | no frame from the server (PING every 2 s) for `LinkDeadTimeout` | 10 s |
| client | TCP/TLS error | immediate |
| server | TCP/TLS error, or no frame for `idleTimeoutSec` | immediate / 45 s |
| server | send queue overflow (client too slow) | when > 1 MB queued |

### 7.2 Server side: link-dead state

```
connection lost ─► Player.linkdead = true (session detached, player object KEPT)
                   - stays in the city at its position; others see state bit1 ("link-dead" icon)
                   - keeps facility, eating rooms, party, queue entry, reservations, orders
                   - in a running match: kept for matchGraceSec (30 s), then forfeits
                   - private messages to this user are stored (chatSync later)
after linkdeadGraceSec (60 s) without resume ─► removePlayer(): leaves everything, friends get offline
```

### 7.3 Client side: reconnect loop (test client `GameClient.cs` = reference behaviour)

```
attempt 1: wait 200 ms; then backoff doubling up to a maximum, with jitter (d/2 + random(d/2))
  ├─ single mode:  TLS connect to the same server ─► hello ─► resume{resumeToken}
  └─ cluster mode: gateway POST /v1/resume{resumeToken} ─► {host, port, ticket} ─► join{ticket}
resume response:
  restored:true  → same playerId, city, facility, rooms; full state + spawns resent; token ROTATED
  restored:false → grace expired: logged in but outside the city → enterCity again
afterwards: chatSync{} → missed private messages (§6.6)
RESUME_INVALID → token expired/used → normal login
```

* The resume token is **rotated on every resume** (old one stops working) and stored only as SHA-256 in the DB.
* Jitter prevents a "thundering herd": after a network outage 300k clients do not reconnect in the same millisecond.
* Resume avoids PBKDF2 (expensive) – important after a full outage (see SCALING_300K.md §1 login storm).
* Cluster: if the user's previous server is down, the gateway picks another server; the profile comes from MySQL
  (write-behind data is at most ~1 s old). Measured failover: ≈ 4.4 s.

### 7.4 What is resent after resume

`resume` returns the full `State` (city, position, facility, vehicle, rooms, party, queue, match, nearby players,
pending orders, reservations). The client rebuilds its world from it – no incremental replay is needed. Chat is the
exception (it has history), therefore `chatSync`.

---

## 8. World: cities, movement, interest management

### 8.1 Cities and areas

* `world.json` defines cities (capacity, minimum level, status), zones (rectangles; *interaction* or not),
  facilities (shops, restaurant with eating rooms, photo studio, ice rink, sports centre with children), vehicles.
* Admission (`enterCity`): `CITY_NOT_FOUND`, `CITY_CLOSED`, `LEVEL_TOO_LOW`, `CITY_FULL`. In cluster mode a full city
  instance → the player is **transferred** to another instance (§9.5).
* The zone/facility determines chat permission (`inInteractionArea`).

### 8.2 Movement (client → server)

* The client sends `MOVE` (22 bytes: seq, x, y, z, yaw, anim) up to 10 Hz.
* **Server-authoritative validation:** each player has a *movement budget* that grows with the maximum speed
  (walk/run/vehicle) × time, capped. A move longer than the budget is rejected and the client gets a **correction**
  (snap back). Out-of-bounds positions are rejected. Teleports only through dev ops.
* The server echoes the last accepted input seq (`ackInputSeq`) for client-side prediction.

### 8.3 Interest management and snapshots (server → client)

Sending every player to everybody is impossible (300 players × 300 viewers). Each player only gets the others
that matter:

| Ring | Distance | Update rate |
|---|---|---|
| near | ≤ `nearRadius` (60 m) | `nearHz` (10 Hz) |
| far | ≤ `interestRadius` (250 m) | `farHz` (2 Hz) |
| max count | nearest `maxInterest` (100) | – |

* Entities entering the interest set → `spawn` event (appearance etc.); leaving → `despawn`.
* SNAPSHOT is binary, **delta-filtered** (only entities that moved/changed since the last snapshot to that viewer)
  with quantized yaw; only the newest snapshot is queued (§4).
* Map status (`mapStatus`, `mapSubscribe`): facility occupancy and city totals, pushed every `mapUpdateSec` (5 s) only
  when changed.

---

## 9. Gateway and cluster

### 9.1 Roles

| Component | Count | State | Job |
|---|---|---|---|
| gateway | N (stateless, behind DNS / L4 balancer) | none (reads Redis + MySQL) | register, login, resume, server choice, tickets |
| game server | 60–100 processes for 300k | city instances in memory | gameplay |
| Redis | 1 primary + replica (Sentinel) | registry, presence, pub/sub (no persistence needed) | cluster coordination |
| MySQL | InnoDB Cluster (3 nodes) | all persistent data | source of truth |

Redis data is **soft state**: if Redis restarts empty, every server re-registers within one heartbeat and re-writes
presence within 60 s (tested).

### 9.2 Server registry (heartbeat)

Every `heartbeatSec` (2 s) each game server writes:

```
SET  vc:server:<serverId>  {"id","host","port","status","ts","cities":{cityId:{users,capacity,status,minLevel}}}  EX serverTtlSec(10)
SADD vc:servers <serverId>
```

Gateways and servers read `SMEMBERS vc:servers` + `MGET` every second. A server whose key expired (crash) disappears
after ≤ 10 s; expired members are removed from the set.

### 9.3 Presence

`vc:presence:<userId> = "<serverId>|<cityId or ->"` (EX 180 s, refreshed every 60 s, deleted on logout).
Used for: "where is this user?" (login routing, friend list online/city, cross-server events). Stale entries of dead
servers are ignored (server not in the registry).

### 9.4 Cross-server messages (pub/sub)

| Channel | Message `t` | Meaning |
|---|---|---|
| `vc:srv:<serverId>` | `event` | deliver an event (presence, chatReceipt, …) to listed users on that server |
| | `kick` | drop user (login elsewhere / admin suspend) → saves, then replies `released` |
| | `released` | the user is saved and gone; the waiting join may continue |
| | `friend` | friend request / accepted / declined / removed |
| `vc:all` | `announce` | announcement to everyone (admin, scope `cluster`) |

Each server keeps **two** Redis connections: one for commands, one subscriber.

### 9.5 Transfer between servers

```
player on gs-01 ─ enterCity{city_a} ─► gs-01 does not host city_a (or its instance is full)
   gs-01: pick server (fill-first) → removePlayer("transfer") (flush to DB) → presence = target
          → wait for the DB queue of that user to drain → sign ticket(r:"transfer")
   ◄─ {transfer:{serverId, host, port, ticket, cityId}}  and the connection is closed after the response
client: connect target ─► join{ticket} ─► arrives in city_a with all data (loaded from MySQL)
```

The test client does this transparently (CL-002). Errors: `CITY_CLOSED`, `CITY_FULL`, `CLUSTER_UNAVAILABLE`,
`LEVEL_TOO_LOW`.

### 9.6 Gateway internals

* HTTPS (Boost.Beast), worker pool (8 threads, queue ≤ 2000 → 503), each worker its own MySQL connection.
* Endpoints: `POST /v1/register`, `/v1/login`, `/v1/resume`; `GET /v1/health`, `/v1/cities`;
  `GET /v1/servers`, `/v1/metrics` (Bearer admin token).
* Registry thread refreshes the server list every second; Redis down → `503 CLUSTER_UNAVAILABLE`, clients retry.

---

## 10. Load balancing and capacity

### 10.1 Placement: fill-first

When the gateway (login) or a game server (transfer) needs a server for city X:

1. candidates = alive servers hosting X with status open and `users < capacity`;
2. pick the **fullest** one that still has room (fill-first) – players meet other players instead of being spread
   thinly over 100 empty instances (a social game needs crowds; SRS 4.2: 300–500 per instance);
3. the gateway counts its own placements since the last registry refresh (`placements_`) so a burst of logins does
   not overfill one server between two heartbeats; if no candidate has room by that count, it falls back to the
   reported counts;
4. none → `SERVER_FULL` / `CITY_FULL` (the client retries with backoff).

A user who is already online is always routed to **the server that has them** (takeover there).

### 10.2 Capacity numbers

| Limit | Default | Where |
|---|---|---|
| connections per game server | `maxConnections` 5000 | server.json |
| players per city instance | `capacity` per city | world.json |
| interest set | 100 nearest | world.json |
| requests per session | 40/s, burst 80 | server.json `rateLimits` |
| logins per IP | `loginPerIpPerMin` | server.json / gateway.json |

Sizing for 300k: ≈ 3–5k players per process, 60–100 processes on 12–20 hosts (SCALING_300K.md §1, CLUSTER.md).

### 10.3 Load inside one server

* Logic thread utilisation, tick time and queue length are in telemetry; the Monitor alerts on them.
* DB work is spread over workers by key; money operations stay transactional, progress is written behind (~1 s).
* Snapshots adapt to slow clients automatically (only newest kept).

### 10.4 Failover

| Failure | Effect | Recovery |
|---|---|---|
| game server crash | its players disconnect | clients resume via the gateway → another server; data ≤ 1 s old lost from write-behind (money is never write-behind) |
| gateway crash | logins on that instance fail | DNS/L4 balancer sends to the others (stateless) |
| Redis down | new logins/transfers `CLUSTER_UNAVAILABLE`; running gameplay continues | automatic reconnect (250 ms → 5 s backoff), re-register |
| MySQL down | DB ops fail with errors, gameplay in memory continues; health shows DB down | MySQL InnoDB Cluster failover |

---

## 11. Database layer

### 11.1 One interface, two engines

`db::Connection` with `query(sql, params)`, transactions (`db::Tx`) and dialect helpers (`upsert`, `insertIgnore`).
SQLite (development, one worker) and MySQL 8.x (production, `poolSize` workers). The schema is written once with
placeholders and created/migrated at start (`db/Schema.cpp`).

### 11.2 Main tables

| Group | Tables |
|---|---|
| accounts | `users`, `resume_tokens` (hashes), `blocks`, `friends`, `reports` |
| economy | `inventory`, `purchase_counts`, `product_stock`, `transactions`, `idempotency` |
| progress | `skills`, `ranks`, `achievements`, `matches`, `match_participants` |
| restaurant | `reservations`, `orders` |
| photos | `photos`, `photo_ratings`, `photo_feedback`, `photo_reports` |
| chat | `chat_conversations`, `chat_messages`, `chat_state` |
| admin | `admin_audit` |

### 11.3 Write strategies

| Data | Strategy |
|---|---|
| money, items, stock, reservations, match results | immediate transaction, relative updates (`currency = currency + ?`), checked |
| EXP, level, skills, ranks, appearance | **write-behind**: marked dirty, flushed once per second and on logout/transfer/shutdown |
| chat messages | immediate (before the sender gets ✓) |
| chat receipts | write-behind (~1 s) |

### 11.4 Idempotency

Ops that spend money (`purchase`, `orderFood`, `reserveRoom` …) require `idempotencyKey`. The first result is stored
in `idempotency(user_id, idem_key, op, response)` in the **same transaction** as the change; a retry after a lost
response returns the stored result (AT-028). Chat uses the lighter `clientMsgId` (§6.3).

---

## 12. Facilities, commerce, activities, social

| Module | File | Summary |
|---|---|---|
| Facilities | Commerce.cpp | enter/leave (distance to entrance, capacity, level, open), facility info |
| Shops / department store | Commerce.cpp | catalog, purchase (level, stock, per-user limits, funds; idempotent) |
| Restaurant | Commerce.cpp | menu, orders (preparing → delivered), eating rooms: reserve (owner), join request → owner approves, room chat, expiry |
| Photo studio | Photo.cpp | metadata, ratings, feedback, exhibition, reports; files via media service (§13) |
| Ice rink / sports | Activity.cpp | training (skills), invites → party (waiting room), queues, matchmaking by rating, matches, results, rankings, spectators |
| Progress | Progress.cpp | EXP → level (`floor(sqrt(exp/100))`), achievements, currency rewards |
| Social | Chat.cpp | friends (request/accept, presence), block, report, user search |

---

## 13. Photos and media service

* The game connection never carries images. `takePhoto` → game server creates a record (`uploading`) and returns a
  **signed upload URL** (HMAC with `photos.signingKey`, short TTL) for the media service.
* Client `PUT`s the image over HTTPS to `virtualcity-media`: size/type checks, **decode + re-encode** (strips EXIF/GPS,
  fixes orientation), JPEG full size + thumbnail, stored in SeaweedFS (S3 API, offline).
* Moderation: pre- or post-moderation; moderators approve/reject in the Monitor; reports raise a photo into the queue.
* Downloads use signed, expiring URLs. Details: PHOTOS.md, PROTOCOL.md §5.9 and §8.

---

## 14. Security

| Threat | Measure |
|---|---|
| eavesdropping / MITM | TLS 1.3 for game, gateway, media, admin, Monitor; one TLS library everywhere: OpenSSL 3.5 (servers, test client via `Net/OpenSsl.cs`; Node bundles OpenSSL) – the OS TLS (SChannel) is not used; clients validate chain + host name; no plain ports |
| password theft from DB | PBKDF2-HMAC-SHA256, 100,000 iterations, random 16-byte salt per user; constant-time compare |
| brute force | per-IP limits (login/register per minute), per-account lockout (10 failures → 300 s), PBKDF2 also for unknown users (no username probing by timing) |
| session theft | resume token 256-bit random, stored as SHA-256 only, rotated on every resume, TTL 24 h, memory only in the app |
| forged / replayed join | HMAC-SHA256 ticket, 30 s expiry, bound to one server id, single-use nonce, constant-time check (fuzzed: 0 forgeries in 300k attempts) |
| cheating | server-authoritative movement (budget, corrections), all rules checked on the server, client values never trusted |
| duplicate spending | transactions + idempotency keys, relative balance updates |
| flooding / DoS | request rate limit per session, chat limit, typing throttle, frame size limit (256 KB), send-queue limit, gateway queue limit (503) |
| bad input | strict JSON validation per op (types, lengths, ranges), control characters removed from text, parameterized SQL only (no string-built SQL with user data) |
| chat access | conversation ids are checked against membership/participation on every op; old room streams are unreadable |
| images | re-encode (no malicious payloads pass through), EXIF/GPS removed, size/type limits, signed URLs |
| admin abuse | admin API on internal port, two tokens (read vs admin), Monitor with roles + optional TOTP MFA + CSRF protection, audit log of every admin action |
| secrets | given by environment variables (`VC_DB_PASSWORD`, `VC_TICKET_KEY`, `VC_MEDIA_SIGNING_KEY`, `VC_REDIS_PASSWORD`, `VC_GATEWAY_ADMIN_TOKEN`); config values marked *change-me* are for development only |
| Redis | bound to the server network, `requirepass`, protected mode, no persistence of sensitive data |
| supply chain (offline) | all third-party code vendored with GPG/checksum verification records (`server/third_party/README.md`); OpenSSL/MySQL client are compiled in → security updates are our responsibility |
| privacy | monitoring shows counters only (no chat text); private chat retention configurable; dev ops (`devTeleport` …) disabled unless `devMode` |

---

## 15. Monitoring and administration

* Each game server exposes `https://<host>:8443/api/v1/` (PROTOCOL.md §7): `health`, `telemetry` (host CPU/memory/net,
  sessions, RTT, tick, logic load, DB, per-city users/chat/facilities, matches, photos, cluster, chatService),
  `sessions`, `audit`, `photos`, and `POST admin/<action>` (`announce`, `maintenance`, `disconnect`, `suspend`/`unsuspend`,
  `city` and `facility` settings such as open/close and capacity, `shutdown`, `photoModerate`).
* The Monitor polls all servers and media services, keeps history, evaluates alerts, pushes live updates to
  browsers (SSE), and offers the admin console and photo moderation (monitor/README.md).

---

## 16. Deployment (offline)

* Everything needed is in the repository (no internet at install time): Boost, SQLite, prebuilt OpenSSL 3.5 LTS and
  MySQL 8.4 client (Linux + Windows), SeaweedFS binary, Redis .deb packages – each with verification records.
* Linux: build with CMake + Ninja; systemd units in `server/deploy/` (game server, gateway, media, SeaweedFS);
  install scripts in `server/scripts/` (Redis, SeaweedFS). Windows: Visual Studio 2022 (CMake presets).
* Configuration: `server.json` (game server), `world.json` (cities, shared by all), `gateway.json`, `media.json`,
  secrets by environment variables.

---

## 17. Test client and testing

* C# .NET 8 console application, no GUI: `test` (acceptance suite AT-xxx, chat CH-xxx, cluster CL-xxx), `load`
  (bots), `interactive`, `netsim` (3G simulation proxy: latency, jitter, loss, bandwidth, interruptions).
* `GameClient` implements the reference client behaviour: TLS validation, ping, link-dead detection, reconnect with
  backoff + jitter, resume, cluster transfer, idempotent retries.
* Chat tests: CH-001 (seq, idempotent resend, history paging, unread), CH-002 (receipts, typing throttle), CH-003
  (messages sent during a connection drop arrive by `chatSync`), CH-004 (public context, room receipts/typing,
  access control, room stream ends with the reservation).

---

## 18. Known limits and open items

| Item | Status |
|---|---|
| Windows build | verified on Windows Server 2019 + VS2022 (0 warnings, 33/33 tests pass, TLS 1.3 via OpenSSL) |
| bandwidth in very dense crowds | ≈ 75–80 kbps measured vs 50 kbps budget → tune `maxInterest` / rates |
| cross-area / offline private messages | not enabled (SRS 5.2 "optional future decision"); the storage design already supports it |
| chat moderation tools (mute, word filter, report review page) | not yet built |
| Monitor cluster view (gateway, Redis, instance fill) | not yet built |
| multi-host load test (300k) | pending (needs 10–20 load generator machines) |
