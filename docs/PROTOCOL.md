# Virtual City – Wire Protocol & Telemetry API (v1)

This document is the contract between the **Game Server** (C++), the **Test Client** (C#) and the
**Monitor** (Node.js + web page). Requirement IDs refer to `virtual_city_srs_v1.3.md`.

Ports (defaults):

| Port | Service | Transport |
|-----:|---------|-----------|
| 7777 | Game server (gameplay, chat, everything client-facing) | TCP + TLS 1.3 (TLS 1.2 optional by config) |
| 8443 | Game server telemetry / admin API (used only by the Monitor) | HTTPS (TLS) |
| 9443 | Monitor web dashboard | HTTPS (TLS) |
| 9444 | Media service (photo upload/download) | HTTPS (TLS) |
| 9445 | Gateway (cluster mode: register/login/resume) | HTTPS (TLS) |

Development certificates are produced by `server/scripts/gen-dev-certs.sh` into `server/certs/`:
`ca.crt` (dev root CA), `server.crt` / `server.key` (SAN: `localhost`, `127.0.0.1`).
Clients MUST validate the chain against a trusted CA (`ca.crt` for dev) and the host name.

---------------------------------------------------------------------------------------------------

## 1. Framing

Everything on the game TLS stream is a sequence of frames. All integers are **little-endian**.

```
+----------------+----------------+-----------------------+
| u32 length     | u16 type       | payload (length-2 B)  |
+----------------+----------------+-----------------------+
```

* `length` = number of bytes after the length field (= 2 + payload size). Max 262 144. A larger
  value is a protocol error and the server closes the connection.
* `type` selects the payload encoding:

| type | Name        | Dir  | Payload |
|-----:|-------------|------|---------|
| 1    | PING        | S→C  | binary: `u32 seq, u64 serverTimeUs` |
| 2    | PONG        | C→S  | binary: echo of the PING payload (12 bytes) |
| 3    | CPING       | C→S  | binary: `u32 seq, u64 clientTimeUs` |
| 4    | CPONG       | S→C  | binary: echo of CPING payload + `u64 serverTimeUs` (20 bytes) |
| 10   | REQUEST     | C→S  | UTF-8 JSON request (§2) |
| 11   | RESPONSE    | S→C  | UTF-8 JSON response (§2) |
| 12   | EVENT       | S→C  | UTF-8 JSON event (§2) |
| 20   | MOVE        | C→S  | binary movement input (§3) |
| 21   | SNAPSHOT    | S→C  | binary world snapshot (§3) |

Heartbeat: the server sends PING every `pingIntervalMs` (default 2000). The client MUST answer
with PONG immediately. The server measures RTT/jitter/loss from that. Any frame resets the idle
timer; a connection silent for `idleTimeoutSec` (default 45 s) is closed. Clients should send CPING
every 2 s to measure RTT from their side and to detect a dead link (recommended: consider link dead
after 10 s without any frame from the server and start reconnecting).

## 2. JSON messages

### 2.1 Request / response

Request (type 10):
```json
{ "rid": 17, "op": "enterCity", "cityId": "city_b" }
```
`rid` is a client-chosen positive integer echoed in the response. All other fields are op-specific
and are placed at the top level beside `rid` and `op`.

Success response (type 11):
```json
{ "rid": 17, "ok": true, "...": "op-specific fields" }
```
Failure response:
```json
{ "rid": 17, "ok": false, "err": "CITY_FULL", "msg": "human readable text" }
```

### 2.2 Events (type 12)
```json
{ "ev": "chat", "...": "event-specific fields" }
```

### 2.3 Idempotency (SRS 18.3, 23.3, AT-028)
Ops that change money, inventory, reservations or orders (`purchase`, `orderFood`, `reserveRoom`)
REQUIRE `"idempotencyKey": "<client generated unique string, 8..64 chars>"`. If the same user
repeats a request with the same key, the server returns the **stored original response** (same
`orderId`, same balance etc.) and does not perform the action twice. The repeated response has
`"replayed": true`.

### 2.4 Error codes

`BAD_REQUEST, UNKNOWN_OP, INTERNAL, RATE_LIMITED, MAINTENANCE, SERVER_FULL,
NOT_AUTHENTICATED, ALREADY_AUTHENTICATED, INVALID_CREDENTIALS, USERNAME_TAKEN, ACCOUNT_BANNED,
RESUME_INVALID, DEV_DISABLED,
NO_CHARACTER, INVALID_MODEL, INVALID_APPEARANCE, ITEM_NOT_OWNED,
CITY_NOT_FOUND, CITY_CLOSED, CITY_FULL, LEVEL_TOO_LOW, NOT_IN_CITY, ALREADY_IN_CITY, TOO_FAR,
OUT_OF_BOUNDS, FACILITY_NOT_FOUND, FACILITY_CLOSED, FACILITY_FULL, NOT_IN_FACILITY, WRONG_FACILITY_TYPE,
CHAT_DISABLED, TARGET_NOT_FOUND, TARGET_UNAVAILABLE, BLOCKED, NOT_IN_ROOM, CONV_EXPIRED, FORBIDDEN,
PRODUCT_NOT_FOUND, OUT_OF_STOCK, PURCHASE_LIMIT, INSUFFICIENT_FUNDS,
ROOM_NOT_FOUND, ROOM_UNAVAILABLE, ROOM_FULL, NOT_ROOM_OWNER, NOT_AUTHORIZED, ORDER_NOT_FOUND,
INVALID_STATE, PHOTO_NOT_FOUND, CANNOT_RATE_OWN,
MODE_NOT_FOUND, TRAINING_NOT_FOUND, COOLDOWN, ALREADY_IN_QUEUE, ALREADY_IN_MATCH, NOT_IN_QUEUE,
PARTY_FULL, PARTY_TOO_LARGE, NOT_PARTY_LEADER, INVITE_NOT_FOUND, MATCH_NOT_FOUND,
VEHICLE_NOT_FOUND, VEHICLE_FULL, NOT_IN_VEHICLE,
USE_GATEWAY, TICKET_INVALID, CLUSTER_UNAVAILABLE` (cluster mode, §9)

---------------------------------------------------------------------------------------------------

## 3. Binary movement

Coordinate system: metres, X/Z ground plane, Y up. `yaw` in degrees [0,360).

### 3.1 MOVE (type 20, C→S) – 22 bytes
```
u32 inputSeq      // increasing per connection
f32 x, f32 y, f32 z
f32 yaw
u8  anim          // 0 idle,1 walk,2 run,3 jump,4 sit,5 stand,6 greet,7 wave,8 laugh,9 dance,10 sport
u8  flags         // bit0 running (informational only)
```
Send rate: at most 10 Hz, and only when something changed (coalesce: if the network is slow send
only the newest input, SRS 23.3). Only valid while in a city.

The server is authoritative (SRS 4.3): it keeps a movement budget (`maxSpeed * elapsed`, capped at
`maxSpeed * 5 s`). Walking/running max speed 6 m/s (`world.json: movement.runSpeed`), driving a car
20 m/s. A move exceeding the budget, or outside city bounds, is rejected and the server sends a
*correction* in the next SNAPSHOT. Passengers' positions follow the vehicle (their MOVE is ignored).

### 3.2 SNAPSHOT (type 21, S→C)
```
u32 serverTick
u32 ackInputSeq          // last MOVE inputSeq processed for this client
u8  flags                // bit0: correction present
[if bit0] f32 x, f32 y, f32 z, f32 yaw     // authoritative own position, client must snap to it
u16 count
count × entry (20 bytes):
    u32 playerId
    f32 x, f32 y, f32 z
    u16 yawQ            // yaw = yawQ * 360 / 65536
    u8  anim
    u8  state           // bit0 in vehicle, bit1 link-dead (disconnected, in grace period), bit2 driver
```
Snapshots are **delta-compressed** (an entry is sent only if it changed since the last snapshot
sent to this client) and **interest-managed** (SRS 23.4): players within `nearRadius` (60 m) are
updated at 10 Hz, other players inside the interest set at 2 Hz. If the client's TLS write queue
still holds an unsent snapshot, the server skips building a new one (adaptive rate / coalescing).
The client's own player is never included (except as a correction).

Players entering/leaving the interest set are announced with the JSON events `spawn` / `despawn`.

---------------------------------------------------------------------------------------------------

## 4. Session lifecycle

```
connect TLS ─► hello ─► register / login ─► listModels ─► selectCharacter ─► (customize)
             ─► listCities ─► enterCity ─► MOVE / chat / facilities / activities ...
disconnect ─► reconnect TLS ─► resume(resumeToken) ─► full resync (state + spawns)
```

* `login` returns a `resumeToken` (opaque, 64 hex chars, expires after `resumeTokenTtlSec`,
  rotated on every `resume`). Keep it in memory only.
* When a connection drops, the player becomes **link-dead** for `linkdeadGraceSec` (60 s):
  city slot, facility membership, rooms, parties and queue entries are kept; other players see
  state bit1. Matches in progress keep the player for `matchGraceSec`.
* `resume` within the grace period re-attaches to the same in-world state (`"restored": true`).
  After the grace period the token is still valid until its TTL but the player is out of the city
  (`"restored": false`); the client must `enterCity` again (admission is re-validated).
* A second login of the same account takes over the session (the old connection receives
  `kicked {reason:"LOGGED_IN_ELSEWHERE"}`).

---------------------------------------------------------------------------------------------------

## 5. Operations (C→S requests)

Notation: `field?` optional. Response fields listed are in addition to `rid`, `ok`.
Unless stated otherwise every op except `hello, register, login, resume` requires authentication.

### 5.1 Connection / account (SRS 2)

| op | request | response |
|----|---------|----------|
| `hello` | `protocol:1, client:string` | `protocol:1, serverId, serverTimeMs, devMode:bool, pingIntervalMs` |
| `register` | `username` (3–24 `[A-Za-z0-9_]`), `password` (8–128), `nickname` (1–24) | `userId` |
| `login` | `username, password` | `userId, resumeToken, profile:Profile, needCharacter:bool` |
| `resume` | `resumeToken` | `userId, resumeToken (new), profile, restored:bool, state:State` |
| `logout` | – | – (connection stays open, session ends, city slot released) |
| `getProfile` | `userId?` (default self) | `profile:Profile` (public subset for other users) |

`Profile`:
```json
{ "userId": 12, "username": "alice", "nickname": "Alice", "level": 0, "exp": 0, "currency": 1000,
  "modelId": "m1" | null, "appearance": Appearance,
  "skills": { "basketball": { "shooting": 1.5, ... }, ... },
  "ranks":  { "basketball": { "rating": 1000, "wins": 0, "losses": 0, "matches": 0 } },
  "achievements": ["first_purchase", ...], "friends": [ { "userId", "nickname", "online" } ],
  "inventory": [ InventoryItem ] }
```
For other users only `userId, nickname, level, modelId, appearance, achievements, ranks` are present.

Level formula (configurable, SRS 2.3 TBD): `level = floor(sqrt(exp / 100))`, i.e. level 3 needs 900 EXP.

`Appearance` (all strings; ids from `world.json: appearanceOptions` or owned inventory items):
```json
{ "face": "face1", "hair": "hair1", "hairColor": "black", "body": "body1",
  "top": "top_default", "bottom": "bottom_default", "shoes": "shoes_default",
  "accessories": ["acc_glasses"] }
```

`State` (used by `resume`):
```json
{ "cityId": "city_b" | null, "playerId": 5 | null, "pos": {"x","y","z","yaw"} | null,
  "facilityId": "b_shop1" | null, "vehicleId": "b_car1" | null, "roomIds": ["eat:b_rest_r1", "party:3"],
  "partyId": 3 | null, "queue": {"facilityId","mode"} | null, "matchId": 9 | null,
  "players": [ SpawnInfo ], "pendingOrders": [ Order ], "reservations": [ Reservation ] }
```

### 5.2 Character (SRS 3)

| op | request | response / notes |
|----|---------|------------------|
| `listModels` | – | `models: [{id, gender, name}]` – exactly 6 (3 male `m1..m3`, 3 female `f1..f3`) |
| `selectCharacter` | `modelId` | `profile`. Allowed any time, also inside a city (SRS 3.3 switching): level/EXP/inventory are kept, position preserved, broadcast `appearance` event to nearby players. If the player is in a match/sport activity the activity is NOT interrupted (visual change only). |
| `customize` | `appearance: Appearance` (partial allowed – only given keys change) | `appearance` (full). Clothing slots (`top,bottom,shoes,accessories`) must be `*_default` or an owned inventory product id. Persisted. Broadcast `appearance`. |
| `equip` | `itemId` (inventory product id) | `appearance` – puts the item into its slot |
| `unequip` | `slot` | `appearance` – slot reset to its default |
| `inventory` | – | `items: [InventoryItem]` with `InventoryItem = {productId, name, slot, qty}` |

### 5.3 Cities and movement (SRS 4)

| op | request | response |
|----|---------|----------|
| `listCities` | – | `cities: [{id, name, status, users, capacity, minLevel}]` (`status`: `online`/`maintenance`/`closed`) |
| `enterCity` | `cityId` | `cityId, playerId, spawn:{x,y,z,yaw}, bounds:{minX,minZ,maxX,maxZ}, players:[SpawnInfo], vehicles:[Vehicle], tickRate` |
| `leaveCity` | – | – |
| `enterVehicle` | `vehicleId` | `vehicleId, seat, driver:bool` – must be within 6 m of the car; first occupant drives |
| `exitVehicle` | – | `pos` |
| `devTeleport` | `x, z` (y=0) | `pos` – only when server `devMode` is true (else `DEV_DISABLED`). Used by tests to reach facilities quickly |
| `devGrantExp` | `exp` | `profile` – devMode only |
| `devSetCurrency` | `amount` | `profile` – devMode only |

Admission order (SRS 4.2): authenticated → character selected (`NO_CHARACTER`) → city open
(`CITY_CLOSED`, `MAINTENANCE`) → level (`LEVEL_TOO_LOW`) → capacity (`CITY_FULL`) → slot reserved.
A user already in a city must `leaveCity` first (`ALREADY_IN_CITY`).

`SpawnInfo`: `{playerId, userId, nickname, level, modelId, appearance, x, y, z, yaw, anim, vehicleId|null}`
`Vehicle`: `{id, x, z, yaw, seats, occupants:[playerId], driver: playerId|null}`

### 5.4 Chat (SRS 4.5, 5)

Design and data flow: [ARCHITECTURE.md §6](ARCHITECTURE.md#6-chat).

**Conversations.** Every message belongs to a conversation `convId` and has a per-conversation sequence
number `seq` (1, 2, 3 …, assigned by the server). Clients order by `seq`, detect gaps with it and use it in
receipts and history paging.

| convId | Kind | Stored |
|---|---|---|
| `dm:<smallerUserId>:<largerUserId>` | private 1:1 | database, `chat.dmRetentionDays` (default 90) |
| `room:<roomId>~<tag>` (`roomId` = `eat:<room>`, `party:<id>`, `match:<id>`) | room | memory, last `chat.roomHistory` (100), while the room exists |
| `pub:<cityId>:<scope>~<tag>` | public area | memory, last `chat.publicHistory` (20) |

`~<tag>` identifies one *stream* of a room or area: a new reservation of the same eating room, a server
restart or another city instance gives a new tag = a new conversation (the previous group's messages are
never shown). A request with an old tag fails with `CONV_EXPIRED`.

Ops that take a conversation accept either `convId` or the same addressing as `chat`
(`channel` + `to` / `roomId`; `channel:"public"` = the caller's current area).

**`chat`**: `channel: "public" | "private" | "room"`, `text` (1–500 chars), `to?` (userId, for private),
`roomId?` (for room), `clientMsgId?` (≤ 64 chars `[A-Za-z0-9._:-]`, recommended: random per message).
Response: `{convId, seq, ts, duplicate?}`. A resend with the same `clientMsgId` returns the original
`seq`/`ts` with `duplicate:true` and is not delivered again.

* **public** – delivered to all players in the same *chat scope*: inside a facility = everyone in
  that facility; outside = everyone in the same city zone. Fails with `CHAT_DISABLED` if the
  sender's current area is a non-interaction area.
* **private** – 1:1; both users must be in the same city and both in interaction areas
  (`CHAT_DISABLED` / `TARGET_UNAVAILABLE`). `BLOCKED` if the target blocked the sender. A target whose
  connection is down (link-dead, within the resume grace period) is accepted: the message is stored and
  reaches them with `chatSync` after resume. A logged-out target → `TARGET_UNAVAILABLE`.
* **room** – only members of `roomId` (eating room `eat:<roomId>`, party/waiting room `party:<id>`,
  match room `match:<id>`). `NOT_IN_ROOM` otherwise.
* Rate limit: `chat.burst` messages per `chat.windowSec` (default 5 per 5 s) → `RATE_LIMITED`.

Event `chat`: `{channel, convId, seq, fromUserId, fromNickname, text, toUserId?, roomId?, scope?, ts}`.

**`chatHistory`** `{convId | channel…, beforeSeq? | afterSeq?, limit? (1–50, default 30)}` →
`{convId, messages:[{seq, fromUserId, fromNickname, text, ts}], lastSeq, hasMore, receipts:[{userId, delivered, read}]}`.
Without `beforeSeq`/`afterSeq` returns the newest page; messages are always in ascending `seq`.
Public: only the area the caller is in now (`FORBIDDEN` otherwise). Room: members only (`NOT_IN_ROOM`).
Private: participants only (`FORBIDDEN`). Messages from users the caller blocked are left out (room/public).

**`chatSync`** `{since?: [{convId, seq}] (≤ 50)}` → `{conversations:[{convId, messages, lastSeq, hasMore}]}`
(≤ 100 messages per conversation). Without `since`, returns every private conversation with messages after
what the caller has acknowledged as delivered. Call it after login/resume. Entries in `since` override the
starting point (and are the way to catch up on rooms); an unusable entry comes back as `{convId, error}`.

**`chatAck`** `{convId | channel…, delivered?: seq, read?: seq}` → `{}`. Delivered/read receipts for
private and room conversations (`BAD_REQUEST` for public). `read` implies `delivered`. One ack covers all
messages up to `seq`. Values never decrease.

Event **`chatReceipt`** `{convId, userId, delivered, read}`: sent to the other participant(s), coalesced,
at most once per second per conversation. Private receipts reach the sender on whatever server they are on.
For private chat `delivered`/`read` in one event may be 0 = unchanged; clients keep the maximum.

**`typing`** `{convId | channel…, on? (default true)}` → `{}`. Private and room only. Send when the user
starts typing and then at most every 3 s while typing; `on:false` when they stop / clear the input.
Calls closer than `chat.typingMinIntervalMs` (1500) are dropped silently. Never stored.
Event **`typing`** `{convId, userId, nickname, on}`. Clients hide the indicator after 5 s without a
refresh or when a `chat` from that user arrives.

**`conversations`** `{}` → `{conversations:[{convId, type:"dm", peer:{userId, nickname}, lastSeq, lastTs,
lastMessage:{seq, fromUserId, text, ts}|null, delivered, read, unread}], rooms:[{convId, type:"room", roomId,
lastSeq, lastMessage|null, read, unread}]}`. Up to 50 private conversations, most recent first. `unread` counts
the peer's messages after the caller's `read`.

`whereAmI` → `{cityId, zoneId, zoneName, interaction:bool, facilityId|null, pos}`.

### 5.5 Map (SRS 16)

`mapStatus` request: `cityId?` (default current city; any city if not in a city).
Response `map`:
```json
{ "city": {"id","name","status","users","capacity","minLevel","width","depth"},
  "zones": [ {"id","name","interaction", "rect":{"x0","z0","x1","z1"}} ],
  "roads": [ {"id","name","kind":"road|walkway|bridge","width","points":[[x,z],...]} ],
  "facilities": [ {
      "id","name","type","category","parent": null|"b_sports","rect":{...},"entrance":{"x","z"},
      "status":"available|full|closed","occupancy","capacity","minLevel","interaction":bool,
      "services":["browse","purchase","chat"],
      "sections": [ {"id","name","kind":"room|court|lane|table|pool|rink|area","status":"free|reserved|occupied","occupancy","capacity"} ],
      "activities": [ {"matchId","mode","state":"waiting|running","participants"} ] } ],
  "vehicles": [Vehicle],
  "self": {"x","z","facilityId"} | null,
  "updatedAtMs": 0 }
```
Hierarchy: L1 = city/zones/roads, L2 = facilities with `parent == null`, L3 = facilities whose
`parent` is set (e.g. sports-center sections) and `sections` of restaurants (eating rooms),
L4 = `sections`/`activities` of sport facilities (courts, lanes, tables, running matches).

`mapSubscribe` `{on:bool}` – while on, the server pushes event `mapUpdate` at most every 5 s
(default `mapUpdateSec`) and only if something changed:
`{cityId, city:{users,status}, facilities:[{id,status,occupancy,capacity}], updatedAtMs}`.

`navigate` `{facilityId}` → `{target:{x,z}, distance, accessible:bool, reason?}` (route = straight line; route guidance TBD).

### 5.6 Facilities (common, SRS 4.4 / 6–10)

| op | request | response |
|----|---------|----------|
| `enterFacility` | `facilityId` | `facility: FacilityInfo`. Player must be in the facility's city and within the facility rect (+5 m) – else `TOO_FAR`. Checks `FACILITY_CLOSED`, `LEVEL_TOO_LOW`, `FACILITY_FULL`. Leaves any previous facility automatically. |
| `leaveFacility` | – | – |
| `facilityInfo` | `facilityId` | `facility: FacilityInfo` |

`FacilityInfo`: `{id, name, type, category, cityId, parent, occupancy, capacity, minLevel, status, interaction, services, sections}`.
Facility `type` values: `shop` (category `clothes`/`shoes`), `department_store`, `restaurant`,
`photo_studio`, `sport` (with `sport` field, incl. `ice_skating`), `sports_center` (container only).

Leaving the city or moving > 10 m outside the facility rect automatically leaves the facility
(event `facilityLeft {facilityId, reason}`).

### 5.7 Shops & department stores (SRS 6, 13)

| op | request | response |
|----|---------|----------|
| `catalog` | `facilityId, category?, search?, department?` | `products: [Product], departments: [string]` |
| `purchase` | `facilityId, productId, qty (1..10), idempotencyKey` | `balance, item: InventoryItem, transactionId, replayed?` |

Must be inside the facility. `Product`: `{id, name, category, department, slot, price, stock, purchaseLimit, purchased, minLevel, offer:bool}`.
Errors: `PRODUCT_NOT_FOUND, OUT_OF_STOCK, PURCHASE_LIMIT, INSUFFICIENT_FUNDS, LEVEL_TOO_LOW`.

### 5.8 Restaurant (SRS 7)

| op | request | response |
|----|---------|----------|
| `menu` | `facilityId` | `items:[{id,name,price,minLevel}]` |
| `orderFood` | `facilityId, itemId, qty, roomId?, idempotencyKey` | `order: Order, balance` |
| `cancelOrder` | `orderId` | `order` (only while `preparing`; refunds) |
| `listRooms` | `facilityId` | `rooms: [Reservation-ish {roomId, capacity, status:"free|reserved", ownerUserId?, ownerNickname?, members, expiresAtMs?, minLevel}]` |
| `reserveRoom` | `facilityId, roomId, durationMin (1..120), idempotencyKey` | `reservation: Reservation` |
| `requestJoinRoom` | `roomId` | `status:"pending"` – owner receives event `joinRequest {roomId, userId, nickname, level}` |
| `respondJoin` | `roomId, userId, accept:bool` | – (owner only, `NOT_ROOM_OWNER`); requester gets event `joinResponse {roomId, accepted}` |
| `enterRoom` | `roomId` | `reservation` – owner or accepted users only (`NOT_AUTHORIZED`), capacity `ROOM_FULL` |
| `leaveRoom` | `roomId` | – |
| `releaseRoom` | `roomId` | – (owner) |

`Order`: `{orderId, itemId, name, qty, roomId|null, status:"preparing|delivered|cancelled", total}`.
Orders are delivered after `orderPrepareSec` (event `orderStatus {order}`). If `roomId` is given the
user must be a member of the room. `Reservation`: `{roomId, facilityId, ownerUserId, capacity,
members:[userId], pending:[userId], startedAtMs, expiresAtMs}`. On expiry all members get
`roomExpired {roomId}` and are removed.

### 5.9 Photo studio (SRS 8) – v2: images go over HTTPS to the media service, never over the game connection

| op | request | response |
|----|---------|----------|
| `takePhoto` | `facilityId, title (1..60), category (1..30, default "general"), exhibit:bool` | `photo: Photo` (status `uploading`), `upload: Upload` |
| `listPhotos` | `facilityId?, category?, sort:"new|top", limit? (≤50), mine?:bool` | `photos: [Photo]` |
| `getPhoto` | `photoId` | `photo: Photo`, `feedback:[{userId,nickname,text,ts}]` |
| `ratePhoto` | `photoId, stars (1..5)` | `photoId, avgRating, ratingCount` – one rating per user (re-rating replaces), `CANNOT_RATE_OWN` |
| `photoFeedback` | `photoId, text (1..300)` | `feedbackId` |
| `deletePhoto` | `photoId` | – (owner only; status → `deleted`, file purged after the retention period) |
| `setPhotoExhibit` | `photoId, exhibit:bool` | `photo` (owner only) |
| `reportPhoto` | `photoId, reason (1..300)` | `reportId` – puts the photo into the moderation queue |

`Upload`: `{ url, method:"PUT", maxBytes, contentTypes:["image/jpeg","image/png","image/webp"], expiresAtMs }`
→ the client sends the raw image bytes with `PUT <url>` (HTTPS, `Content-Type` = image type) to the media service (§8).

`Photo`:
```json
{ "photoId": 12, "userId": 3, "nickname": "Alice", "title": "Sunset", "category": "portrait",
  "status": "uploading|processing|pending|approved|rejected|deleted|failed", "exhibited": true,
  "width": 1280, "height": 960, "avgRating": 4.5, "ratingCount": 2, "feedbackCount": 1, "ts": 1766140000000,
  "thumbUrl": "https://media:9444/v1/photos/12/thumb?exp=…&sig=…" | null,
  "imageUrl": "https://media:9444/v1/photos/12/display?exp=…&sig=…" | null,
  "rejectReason": null }
```
Visibility: other users only see `approved` + `exhibited` photos. The owner sees all own photos except `deleted`.
`thumbUrl`/`imageUrl` are short-lived signed download URLs (default 10 min), present when the image is visible to the caller
and processed. Rating and feedback are only possible on `approved` photos (`PHOTO_NOT_FOUND` otherwise).

Limits: `photos.maxPhotosPerUser` (default 50, not counting deleted/rejected/failed or not-yet-uploaded photos) → `PHOTO_QUOTA`;
`photos.uploadsPerHour` (default 20) → `RATE_LIMITED`. Must be inside a photo studio facility for `takePhoto`.

Moderation (`photos.moderationMode` in the media config): `pre` (production default) – processed photos are `pending` and
become visible only after a moderator approves them; `post` – processed photos are `approved` immediately and are reviewed
afterwards. Reported photos always enter the moderation queue.
Event to the owner: `photoStatus {photoId, status, reason?}` when a moderator approves/rejects/deletes a photo.
New error code: `PHOTO_QUOTA`.

### 5.10 Activities: ice rink + sports centre (SRS 9, 10, 11, 12)

All `sport` facilities (incl. the ice rink with sport `ice_skating`) use the same ops.
Must be inside the facility unless noted.

| op | request | response |
|----|---------|----------|
| `activityInfo` | `facilityId` | `sport, name, skills:[..], trainings:{name:[skills]}, modes:{id:{teamSize,teams,minTeams}}, instances:[{id,kind,state:"free|occupied",matchId?}]` |
| `train` | `facilityId, training` | `skills:{skill:value}, gains:{skill:delta}, expGained, level, achievements:[new]` (cooldown `training.cooldownSec`, else `COOLDOWN`) |
| `players` | `facilityId, minLevel?, maxLevel?` | `players:[{userId, nickname, level, rating, status:"available|in_party|queued|in_match"}]` (directory of users inside the facility) |
| `invite` | `facilityId, userId, mode?` | `inviteId` – target receives `invite {inviteId, fromUserId, fromNickname, fromLevel, facilityId, mode}` |
| `respondInvite` | `inviteId, accept` | `party?: Party` – on accept both are in a party (waiting room); inviter gets `inviteResponse {inviteId, accepted, party?}` |
| `leaveParty` | – | – |
| `joinQueue` | `facilityId, mode` | `queued:true` – solo or whole party (leader only, `NOT_PARTY_LEADER`, `PARTY_TOO_LARGE`) |
| `leaveQueue` | – | – |
| `ready` | `matchId` | – |
| `leaveMatch` | `matchId` | – (forfeit if running) |
| `spectate` | `matchId` | `match: Match` – receives match events while spectating (any facility member) |
| `rankings` | `sport, limit?` | `rankings:[{userId, nickname, rating, wins, losses}]` (no facility membership needed) |
| `skills` | – | `skills: {sport:{skill:value}}` |

`Party`: `{partyId, facilityId, leaderUserId, members:[{userId,nickname,level}], roomId:"party:<id>", capacity}`.
Event `partyUpdate {party | null}` to members on any change.

Matchmaking: players/parties queued for the same facility+mode are grouped into
`teams × teamSize` slots (parties stay together; ratings within ±`ratingWindow`, which widens over
time). After `minTeams` teams are complete and `queueFillSec` has passed (or all `teams` are full),
a match is formed:

1. Event `matchFound {match: Match}` to participants; a match room `match:<id>` exists (chat).
2. Each participant sends `ready {matchId}` within `readyTimeoutSec` (else match cancelled, event
   `matchCancelled {matchId, reason}`, ready players re-queued).
3. When all are ready and a free instance (court/lane/table/rink area) exists:
   `matchStarted {matchId, instanceId, durationSec}`.
4. After `durationSec` the server computes the result (server-authoritative, simulation TBD →
   skill + randomness), stores it and sends `matchResult`:
```json
{ "ev":"matchResult", "matchId":9, "sport":"tennis", "mode":"singles", "winnerTeam":0,
  "teams":[ {"team":0,"score":6,"players":[{"userId":1,"ratingBefore":1000,"ratingAfter":1016,"expGained":50}]}, ...],
  "self": {"expGained":50, "level":1, "skillGains":{"accuracy":0.4}, "currencyReward":40, "achievements":["first_match","first_win"]} }
```
For single-team modes (e.g. ice-skating pairs, group workouts) the result contains judge scores
`judges:[...]` and `score`, and rating changes against `expectedScore`.

`Match`: `{matchId, facilityId, sport, mode, state:"waiting|running|finished|cancelled",
teams:[[{userId,nickname,level,ready}]], instanceId|null, roomId, spectators:int, startedAtMs?, durationSec}`.

Disconnect during a running match: the player stays in the match for `matchGraceSec`; if not back,
their team forfeits (others still receive the normal result).

### 5.11 Social (SRS 5.4, 14)

| op | request | response |
|----|---------|----------|
| `friendRequest` | `userId` | – (target gets `friendRequest {fromUserId, nickname}`) |
| `friendRespond` | `userId, accept` | – (requester gets `friendResponse {userId, accepted}`) |
| `friends` | – | `friends:[{userId,nickname,level,online,cityId|null}], incoming:[{userId,nickname}]` |
| `removeFriend` | `userId` | – |
| `block` / `unblock` | `userId` | – |
| `report` | `userId, reason (1..300)` | `reportId` |
| `searchUsers` | `q` (prefix of nickname, ≥2 chars) | `users:[{userId,nickname,level,online}]` (max 20) |

Events `presence {userId, online}` are sent to friends on login/logout.

---------------------------------------------------------------------------------------------------

## 6. Events (S→C) summary

`spawn {player: SpawnInfo}`, `despawn {playerId, reason}`, `appearance {playerId, modelId, appearance}`,
`vehicle {vehicle: Vehicle}`, `chat`, `chatReceipt`, `typing`, `mapUpdate`, `facilityLeft`, `joinRequest`, `joinResponse`,
`roomExpired`, `orderStatus`, `invite`, `inviteResponse`, `partyUpdate`, `matchFound`,
`matchReady {matchId, userId}`, `matchStarted`, `matchResult`, `matchCancelled`, `presence`,
`friendRequest`, `friendResponse`, `profileUpdate {profile}` (level/exp/currency changed),
`announcement {text, ts}`, `kicked {reason}` (then the server closes the connection),
`serverShutdown {inSec}`, `maintenance {on}`.

---------------------------------------------------------------------------------------------------

## 7. Telemetry & admin HTTPS API (game server port 8443, consumed by the Monitor)

Authentication: header `Authorization: Bearer <token>`.
`readToken` grants `GET` endpoints; `adminToken` grants everything. Admin calls should include
`X-Admin-User: <monitor user name>` which is recorded in the server's audit log.
Responses are JSON. Errors: HTTP 401/403/404/400 with `{"error":"..."}`.

### 7.1 `GET /api/v1/health`
`{"ok":true,"serverId":"gs-linux-01","timestampMs":...}`

### 7.2 `GET /api/v1/telemetry`
Values that are not available on the platform are `null` (never invented, SRS 24.1).
```json
{
  "serverId": "gs-linux-01", "version": "1.0.0", "timestampMs": 1766140000000,
  "status": "online|maintenance|shutting_down",
  "host": {
    "hostname": "game01", "os": "Ubuntu 24.04.5 LTS", "osFamily": "linux|windows", "kernel": "6.8.0-149-generic",
    "uptimeSec": 123456, "processUptimeSec": 3600,
    "cpu": { "cores": 16, "threads": 32, "usagePercent": 12.5, "perCorePercent": [..], "processPercent": 3.1 },
    "memory": { "totalBytes": 0, "usedBytes": 0, "usagePercent": 0.0, "processRssBytes": 0 },
    "disks": [ { "mount": "/", "totalBytes": 0, "usedBytes": 0, "usagePercent": 0.0,
                 "readBytesPerSec": 0|null, "writeBytesPerSec": 0|null } ],
    "network": [ { "name": "eth0", "up": true, "rxBytesPerSec": 0, "txBytesPerSec": 0 } ],
    "process": { "threads": 12, "handles": 40|null, "sockets": 30|null },
    "gpu": null, "temperatureC": 45.0|null
  },
  "service": {
    "online": true, "version": "1.0.0", "maintenance": false,
    "connections": 10, "maxConnections": 2000, "authenticatedSessions": 8, "linkdeadSessions": 1,
    "connectsPerMin": 3, "disconnectsPerMin": 1,
    "reconnects": { "attempts": 5, "succeeded": 4, "restored": 3, "successRate": 0.8, "avgDurationMs": 4200 },
    "tick": { "targetHz": 20, "actualHz": 19.9, "avgMs": 0.4, "maxMs": 2.1 },
    "workers": { "ioThreads": 4, "logicThreads": 1, "logicUtilization": 0.05, "logicQueueLength": 0 },
    "database": { "ok": true, "lastLatencyMs": 0.2, "errors": 0 },
    "errors": { "total": 0, "perMin": 0 }, "tlsHandshakeFailures": 0, "protocolErrors": 0,
    "processMemoryBytes": 52000000,
    "messages": { "inPerSec": 120, "outPerSec": 300 }
  },
  "network": {
    "rttMs": { "samples": 100, "min": 1, "mean": 5, "max": 30, "p50": 4, "p95": 10, "p99": 25 } | null,
    "jitterMs": 2.0 | null, "estimatedLossPercent": 0.0 | null, "tcpRetransmissions": 0 | null,
    "rxBytesPerSec": 0, "txBytesPerSec": 0, "pendingOutgoingBytes": 0,
    "timeouts": 0, "disconnectsPerMin": 0, "failedRecoveries": 0,
    "quality": { "good": 5, "fair": 2, "poor": 1, "bad": 0 },
    "clients": [ { "sessionId": 3, "userId": 12, "nickname": "Alice", "cityId": "city_b",
                   "rttMs": 4, "jitterMs": 1, "lossPercent": 0, "rxBytesPerSec": 100, "txBytesPerSec": 900,
                   "pendingBytes": 0, "quality": "good", "connectedSec": 120 } ]
  },
  "photos": { "pending": 3, "reported": 1, "unreviewed": 0, "approved": 120, "total": 130 },
  "cities": [ {
    "id": "city_b", "name": "City B", "status": "online|maintenance|closed",
    "users": 10, "capacity": 500, "minLevel": 0,
    "vehicles": { "total": 10, "inUse": 1 },
    "activeActivities": 2, "activeCompetitions": 1, "waitingRooms": 1,
    "chat": { "messagesPerMin": 5, "blockedPerMin": 0 },
    "admissionFailures": { "LEVEL_TOO_LOW": 0, "CITY_FULL": 0, "CITY_CLOSED": 0, "NO_CHARACTER": 0 },
    "simTimeMsAvg": 0.1
  } ],
  "facilities": [ {
    "id": "b_shop1", "cityId": "city_b", "name": "Clothes Shop", "type": "shop", "sport": null,
    "status": "available|full|closed", "occupancy": 2, "capacity": 40, "minLevel": 0,
    "stats": { "purchases": 3, "reservationsActive": 0, "ordersPending": 0, "ordersTotal": 0,
               "photos": 0, "photoUploads": 0, "exhibitions": 0,
               "pairsActive": 0, "matchesRunning": 0, "matchesWaiting": 0, "waitingRooms": 0,
               "queueLength": 0, "instancesOccupied": 0, "instancesTotal": 0, "trainingsPerMin": 0 }
  } ]
}
```
Rates (`*PerSec`, `*PerMin`) are computed by the server over the last sampling window.
Private chat text, passwords, tokens and e-mail are never included.
Network quality classification per client: `good` RTT<150 ms & loss<2%, `fair` <400 ms & <5%,
`poor` <1000 ms & <10%, else `bad` (matches the SRS 23.2 profiles).

### 7.3 `GET /api/v1/sessions?q=<nickname prefix>`
`{"sessions":[{"sessionId","userId","nickname","level","cityId","facilityId","connected":bool,"remote":"1.2.3.4","connectedSec"}]}`

### 7.4 `GET /api/v1/audit?limit=100`
`{"entries":[{"ts","actor","action","params"}]}`

### 7.4b `GET /api/v1/photos?queue=moderation|pending|reported|approved|rejected|all&limit=50&before=<photoId>` (readToken)
Moderation list (newest first). `queue=moderation` (default) = pending + reported + unreviewed approved (post-moderation).
```json
{ "photos": [ { "photoId", "userId", "nickname", "title", "category", "status", "exhibited", "reviewed": false,
                "reportCount": 2, "reports": [ {"reporterId", "reason", "ts"} ], "width", "height", "bytes", "ts",
                "thumbUrl": "<signed media URL>", "imageUrl": "<signed media URL>", "moderatedBy": null, "rejectReason": null } ],
  "counts": { "pending": 3, "reported": 1, "unreviewed": 0 } }
```
The signed URLs point to the media service (§8) and are valid for `photos.downloadUrlTtlSec`.

### 7.5 `POST /api/v1/admin/<action>` (adminToken only, JSON body)

| action | body | effect |
|--------|------|--------|
| `announce` | `{text}` | broadcast `announcement` |
| `city` | `{cityId, status?:"online"|"maintenance"|"closed", capacity?, minLevel?}` | update city (runtime) |
| `facility` | `{facilityId, open?:bool, capacity?, minLevel?}` | update facility (runtime) |
| `disconnect` | `{userId, reason?}` | kick session |
| `suspend` | `{userId, minutes, reason?}` | ban until now+minutes and kick |
| `unsuspend` | `{userId}` | lift ban |
| `maintenance` | `{on:bool}` | server maintenance mode: new logins/city entries refused with `MAINTENANCE`, event `maintenance` |
| `shutdown` | `{graceSec}` | graceful shutdown: `serverShutdown` event, stop accepting, persist, exit |
| `photoModerate` | `{photoId, decision:"approve"|"reject"|"delete", reason?}` | sets status (`approved`/`rejected`/`deleted`), `reviewed=1`, clears reports; owner gets `photoStatus` |

Response `{"ok":true}` or `{"ok":false,"error":"..."}`. Every admin action is written to the audit log.

---------------------------------------------------------------------------------------------------

## 8. Media service (`virtualcity-media`, HTTPS port 9444)

Separate process. Receives photo uploads, validates and re-encodes them, stores them in SeaweedFS (S3 API) or a
filesystem directory, and serves them. It shares the database and a `signingKey` (HMAC-SHA256) with the game servers;
clients never get storage credentials.

Signatures (hex HMAC-SHA256 with `signingKey`):
* upload:   `sig = HMAC("up|" + photoId + "|" + userId + "|" + exp)`
* download: `sig = HMAC("get|" + photoId + "|" + variant + "|" + exp)`  (`variant` = `thumb` | `display`)
`exp` = expiry, Unix epoch **seconds**. Expired or wrong signatures → `401`.

| Endpoint | Auth | Description |
|----------|------|-------------|
| `PUT /v1/photos/{photoId}?uid=&exp=&sig=` | signed URL from `takePhoto` | supports `Expect: 100-continue` (errors are sent before the body); body = image bytes (≤ `maxUploadBytes`, default 2 MiB). JPEG, PNG or WebP (detected from the bytes, not the header). Max 8000 px per side, max 24 MP. The image is decoded, EXIF orientation applied, **re-encoded** (all metadata incl. GPS removed) as JPEG: display ≤1280 px, thumbnail ≤320 px. Response `200 {"photoId","status":"pending|approved","width","height","bytes"}` (`width`/`height` = stored display size). Errors: `400` bad request, `401` signature, `404` unknown photo, `409` already uploaded, `411` length required, `413` too large, `415` unsupported type, `422` undecodable / too many pixels, `503` storage unavailable |
| `GET /v1/photos/{photoId}/{thumb|display}?exp=&sig=` | signed URL | `image/jpeg`, `Cache-Control: private, max-age=300`, `ETag` |
| `GET /v1/health` | none | `{"ok":true,"serverId","storage":{"type","ok"}}` |
| `GET /v1/metrics` | `Authorization: Bearer <media adminToken>` (the media service's own `adminToken` from `media.json`, not the game server's) | `{"serverId","timestampMs","uploads":{"ok","failed","rejected","bytesIn","perMin"},"downloads":{"count","bytesOut","perMin"},"processing":{"avgMs","maxMs","queue","workers"},"storage":{"type","ok","lastLatencyMs","errors","objects":null},"purge":{"lastRunMs","purged","stalled"}}` |

Downloads re-check the photo status (cached ≤ 5 s): deleted photos stop being served within 5 seconds.
Background jobs: photos stuck in `uploading` for more than 1 h become `failed`; files of `deleted`/`rejected`/`failed` photos
are purged from storage after `retentionDays` (default 30).

---------------------------------------------------------------------------------------------------

## 9. Cluster mode: gateway, join tickets, transfers (Phase C)

Single-server mode (`cluster.enabled=false`, the default/dev setup) is unchanged: clients `register`/`login` on the
game server as in §5.1. In **cluster mode** many game servers share one MySQL database and one Redis; clients log in
at the **gateway** and are sent to a game server with a short-lived **join ticket**.

```
client ──HTTPS──► gateway  POST /v1/login ─► {serverId, host, port, ticket}
client ──TLS────► game server  hello ─► join {ticket} ─► (same as login response) ─► selectCharacter / enterCity ...
enterCity <city on another server or local instance full> ─► response {transfer:{...ticket}} ─► client reconnects there ─► join
```

### 9.1 Gateway HTTPS API (`virtualcity-gateway`, default port 9445)
JSON bodies, `Content-Type: application/json`, max body 8 KB. Errors: HTTP 4xx/5xx with `{"ok":false,"error":CODE,"message":...}`
(`CODE` from §2.4). Success: HTTP 200 `{"ok":true, ...}`.

| method + path | request | response |
|---------------|---------|----------|
| `POST /v1/register` | `{username, password, nickname?}` (same rules as §5.1) | `{userId}` · `USERNAME_TAKEN`(409), `BAD_REQUEST`(400), `RATE_LIMITED`(429) |
| `POST /v1/login` | `{username, password, cityId?}` | `{userId, serverId, host, port, ticket, expiresAtMs}` · `INVALID_CREDENTIALS`(401), `ACCOUNT_BANNED`(403), `RATE_LIMITED`(429), `SERVER_FULL`/`MAINTENANCE`(503) |
| `POST /v1/resume` | `{resumeToken}` | `{userId, serverId, host, port}` – where to send the normal `resume` op (the server the user is still on if it is alive, otherwise a new one). The token is not consumed here. `RESUME_INVALID`(401) |
| `GET /v1/cities` | – | `{cities:[{id, name, minLevel, users, capacity, instances:[{serverId, users, capacity, status}]}]}` |
| `GET /v1/health` | – | `{ok, gatewayId, redis:bool, db:bool, servers:n}` (no auth) |
| `GET /v1/servers` | header `Authorization: Bearer <adminToken>` | `{servers:[ServerInfo]}` (for the Monitor) |

Login placement: if the user is still present on a live game server (link-dead or connected elsewhere) the ticket is for
**that** server (takeover keeps one copy of the player). Otherwise the gateway picks a server hosting `cityId`
(default: the gateway's `defaultCity`) using **fill-first** (the fullest instance that still has room, so friends meet
each other) among servers with `status:"online"`. With `cityId` in the request the ticket also carries the city and the
game server enters it automatically after `join`.

### 9.2 Join ticket
Opaque string for clients. Format (for implementers): `vt1.<base64url(JSON)>.<hex HMAC-SHA256(ticketKey, "vt1."+base64url)>`,
JSON `{"uid":12,"sid":"gs-02","city":"city_a"|"","exp":<epoch ms>,"n":"<nonce 16 hex>","r":"login"|"transfer"}`.
Valid for `ticketTtlSec` (30 s), only on server `sid`, only once (nonce), only with the shared `ticketKey`.

### 9.3 Game server ops in cluster mode

| op | request | response |
|----|---------|----------|
| `join` | `{ticket}` (after `hello`, unauthenticated connection) | same as `login`: `userId, resumeToken, profile, needCharacter` + `serverId`, and if the ticket names a city and the user has a character: `city` = the `enterCity` response (§5.3) or `cityError:{code,message}` if admission failed. Errors: `TICKET_INVALID` (bad signature/format, wrong server, expired, already used), `MAINTENANCE` |
| `register`, `login` | – | `USE_GATEWAY` (unless the server sets `cluster.allowDirectLogin`) |
| `resume` | unchanged | works on **any** server of the cluster (tokens are in the shared DB); use the gateway's `/v1/resume` to find the right one |
| `enterCity` | `cityId` | as §5.3 **or**, if this server does not host the city or its instance here is full: `{transfer:{serverId, host, port, ticket, cityId}}`. The server has already saved the player and logged it out of this server; the client closes this connection, connects to `host:port`, sends `hello` then `join {ticket}` within 30 s. Errors as §5.3; `CITY_FULL` if no instance in the cluster has room, `CITY_CLOSED` if no server hosts the city |
| `listCities` | – | in cluster mode `users`/`capacity` are **cluster totals** and each city has `instances:[{serverId, users, capacity, status}]`, `local:bool` (hosted on this server) |
| `friends` | – | entries also contain `serverId` (null if offline); `online`/`cityId` are cluster-wide |
| `searchUsers` | – | `online` is cluster-wide |

New error codes: `USE_GATEWAY`, `TICKET_INVALID`, `CLUSTER_UNAVAILABLE` (Redis unreachable – transfers/joins not possible right now).

Cross-server behaviour (via Redis pub/sub): `friendRequest`, `friendResponse`, `presence {userId, nickname, online}`
events reach friends on other servers; admin `announce` with `{"scope":"cluster"}` reaches every server;
admin `disconnect`/`suspend` kick the user wherever they are; a login/join/resume of a user who is still on another
server first makes that server save and release the player (`kicked {reason:"LOGGED_IN_ELSEWHERE"}` there).

### 9.4 Redis keys (implementation reference)
| key / channel | value |
|---------------|-------|
| `vc:servers` (set) | ids of registered game servers |
| `vc:server:<id>` (string, TTL `serverTtlSec`) | `ServerInfo` JSON `{id, host, port, status:"online"|"maintenance"|"draining", players, maxPlayers, ts, cities:{<cityId>:{users, capacity, minLevel, status}}}`, refreshed every `heartbeatSec` |
| `vc:presence:<userId>` (string, TTL 180 s, refreshed every 60 s) | `"<serverId>|<cityId or ->"` |
| channel `vc:srv:<serverId>` | messages to one server: `{"t":"event","to":[uid..],"ev":..,"data":{..}}`, `{"t":"kick","uid","reason","replyTo"?}`, `{"t":"released","uid"}`, `{"t":"friend","uid","op":"request"|"accepted"|"declined"|"removed","from","nickname","level"}` |
| channel `vc:all` | `{"t":"announce","text":..}` |
