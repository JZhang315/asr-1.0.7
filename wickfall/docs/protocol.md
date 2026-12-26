# Protocol guide

How clients talk to the Wickfall servers, and how the servers talk to each other. The examples
are recorded from real servers; long lists are shortened, and newer fields filled in. Message names are defined in
`src/net/messages.hpp` and repeated in the Unity package's `Messages.cs`.

**Basics:** [Format](#format) · [Requests and replies](#requests-and-replies) · [Limits](#limits) · [Version](#version)<br>
**Coordinator:** [Login](#login) · [Shared objects](#shared-objects) · [Queue](#queue) · [Parties](#parties) · [Lobbies](#lobbies) · [Getting into a match](#getting-into-a-match) · [Rewards](#rewards) · [Looking things up](#looking-things-up) · [News and reports](#news-and-reports)<br>
**Match server:** [Joining](#joining) · [State](#state) · [Numbering](#numbering) · [Playing](#playing) · [Battles](#battles) · [Results](#results) · [Reconnecting](#reconnecting) · [Watching](#watching)<br>
**Reference:** [Error codes](#error-codes) · [When a connection closes](#when-a-connection-closes) · [Try it by hand](#try-it-by-hand) · [Internal link](#internal-link) · [Changing the protocol](#changing-the-protocol) · [Why JSON](#why-json)

A player uses two connections: one to the game coordinator (GC) for as long as the game runs,
and one to a dedicated match server (DS) for each match.

## Format

- TCP. One JSON object per line, UTF-8, ending in `\n`. No line breaks inside an object.
- The name of the message is under `msg`.
- The order of fields means nothing. Ignore fields and messages you do not know: they may come
  from a newer server.
- Names ending in `_ms` are milliseconds. Accounts, seats, units and rounds are integers.
- `null` stands for "empty" or "none".

## Requests and replies

Everything a client sends is a request. It may carry an integer `id`, and gets exactly one
reply with the same `id`:

```json
{"msg": "BuyHero", "id": 3, "slot": 0}
{"msg": "Ok", "id": 3}
```
```json
{"msg": "RerollShop", "id": 7}
{"msg": "Error", "code": "not_enough_oil", "id": 7}
```

- **`Ok`** may carry the answer, for example a profile.
- **`Error`** carries a `code` from the [list below](#error-codes). Nothing has changed.
- **State first, then `Ok`.** Whatever a request changed is sent before its reply. The one
  exception is joining a match, where the reply comes first and the state follows.
- Pair replies with requests by `id`, not by order. Most come in order, but a match server
  answers `Ping`, `CatalogRequest` and malformed requests ahead of others, and the coordinator
  answers `SpectateRequest` only after asking the match server.
- Messages without a request also arrive at any time. Tell them apart by `msg`: only `Ok` and
  `Error` are replies. An `Error` without `id` concerns the connection, see
  [When a connection closes](#when-a-connection-closes).

`Ping` is a request that does nothing. Send it when you have said nothing for 10 seconds, and
whenever you have heard nothing for 4: a link can be dead without either side being told, and only
silence gives it away. See [Unstable connections](unstable-connections.md).

## Limits

| Limit | Value | Beyond it |
| --- | --- | --- |
| Length of a line to the GC | under 8192 bytes | `line_too_long`, connection closed |
| Length of a line to a DS | under 4096 bytes | `line_too_long`, connection closed |
| Requests | 40 per second, 80 in a burst | `rate_limited`, connection closed |
| Silence | 40 seconds; 20 seconds before login or joining | Connection closed without a word |
| Data the client has not read yet | 1 MiB | Connection closed without a word |
| Failed logins on one connection | 5 | Connection closed after the reply |

## Version

`LoginRequest`, `JoinMatch` and `ReconnectRequest` carry `version`, now `2`. Any other value, or
none, is refused with `wrong_version`: the player needs an update. The number goes up only when
older clients can no longer cope.

That is about the protocol. Besides, a `LoginRequest` can carry `build`, a number that rises with every release of your
game. Operators can set the oldest one that may log in; others get `update_required`.

## Encryption

A coordinator with a certificate, and all its match servers, speak TLS 1.2 or newer on the same ports. Begin with the TLS handshake
instead of the first line; everything else stays the same. Whoever does not is refused with `encryption_required`,
unless the coordinator runs with `--allow-plain on`.

- **Coordinator:** check the certificate against the host name, as in a browser.
- **Match server:** its certificate is of its own making. `ServerConnectionInfo` and the reply to `SpectateRequest` have its
  `fingerprint`: the SHA-256 of the certificate (DER) in lower-case hexadecimal. Accept that one and no other. Without
  `fingerprint`, connect without encryption.

---

# Game coordinator

## Login

The first message must be `LoginRequest`.

| Direction | Message | Fields |
| --- | --- | --- |
| Client → GC | `LoginRequest` | `version`, optionally `client`, `attempt` and `build`, and the credentials: |
| | with `--auth steam` | `steam_ticket`: from `GetAuthTicketForWebApi`, hexadecimal. `name`: used for a new account |
| | with `--auth dev`, new account | `name`: up to 20 letters, digits, spaces, `-` and `_` |
| | with `--auth dev`, known account | `token` |

```json
{"msg": "LoginRequest", "id": 1, "version": 2, "name": "Ann"}
{"msg": "SharedObjects", "objects": [{"type": "profile", "id": "1", "version": 1, "data": {"account": 1, "name": "Ann", "rating": 1000, "rank": "Candle", "peak": 1000, "games": 0, "wins": 0, "top_fours": 0, "level": 1, "xp": 0, "xp_needed": 100, "wax": 0, "recent": []}}]}
{"account": 1, "name": "Ann", "token": "f795d3229449e0c6c7f5f21272e2d35e", "msg": "Ok", "id": 1}
```

- `token` is in the reply only for a new development account, and only this once. The server
  keeps just a hash of it.
- If the player belongs in a running match, `MatchFound` and `ServerConnectionInfo` come before
  the `Ok`, too.
- If there is something to tell everyone, a [`ServiceNotice`](#news-and-reports) follows the shared objects.
- Logging in ends an older connection of the same account with `logged_in_elsewhere`.

After a lost connection, log in again. Within 90 seconds the party and lobby are still there, and
within 15 seconds the place in the queue; no match starts with someone who is offline.

**Stragglers.** On a bad network a client may give up on a connection whose login is still under
way. If that login arrives after the next one, it must not push the newer connection out. So a
client should send `client`, a random text it makes up when it starts, and `attempt`, a number that
rises with each connection. A login that is older than the current one is then refused with
`superseded`, and a client that replaces its own connection is not told `logged_in_elsewhere`.
`JoinMatch` and `ReconnectRequest` take the same two fields.

## Shared objects

Everything lasting that a player should know is an object the server keeps current on the
client. Keep a copy, draw from it, and never work out changes yourself.

| Direction | Message | Fields |
| --- | --- | --- |
| GC → Client | `SharedObjects` | `objects`: all of them. Replace what you have. Once, at login |
| GC → Client | `SharedObjectChanged` | `type`, `id`, `version`, `data`: new, or replaces the old one entirely |
| GC → Client | `SharedObjectRemoved` | `type`, `id` |

`id` is a text here, and `version` rises with every change. There is at most one object of each
type:

| `type` | Exists | `data` |
| --- | --- | --- |
| `profile` | Always | `account`, `name`, `rating`, `rank`, `peak`, `games`, `wins`, `top_fours`, `level`, `xp`, `xp_needed`, `wax`, `recent`: up to 20 of `match`, `place`, `delta`, `ended_at` (Unix seconds), `replay` (whether it can be [watched again](replays.md)) |
| `party` | While in a party | `code`, `leader`, `members`: each with `account`, `name`, `rating`, `rank` |
| `lobby` | From opening a lobby, or finding a match, until the match is over | The same, plus `region`, `matchmade`, and `state`: `open`, `starting` or `playing` |
| `queue` | While waiting for a match | `region`, `members`: account numbers |
| `last_match` | From the end of a match until confirmed, at most 10 minutes | The fields of `MatchRewards`, or `match` and `reason` if it was cancelled |

```json
{"type": "party", "id": "c4182d9f", "version": 1, "data": {"code": "c4182d9f", "leader": 1, "members": [{"account": 1, "name": "Ann", "rating": 1000, "rank": "Candle"}]}, "msg": "SharedObjectChanged"}
{"msg": "SharedObjectRemoved", "type": "queue", "id": "2e032c59561dd9cf"}
```

## Queue

| Direction | Message | Fields |
| --- | --- | --- |
| Client → GC | `MatchmakingRequest` | `region`. In a party only its leader may ask, and everyone is queued |
| Client → GC | `CancelMatchmaking` | Any member takes the whole party out |

The `queue` object appears and disappears accordingly. Nobody can queue while in a lobby or a
match.

## Parties

Up to 4 players who queue and enter lobbies together.

| Direction | Message | Fields |
| --- | --- | --- |
| Client → GC | `CreateParty` | |
| Client → GC | `JoinParty` | `code`, from the `party` object of a member |
| Client → GC | `LeaveParty` | If the leader leaves, the next member leads |
| Client → GC | `KickFromParty` | `account`. Leader only |

## Lobbies

Up to 8 players who start a match among themselves; bots fill empty seats. These matches count
for rating and rewards like any other.

| Direction | Message | Fields |
| --- | --- | --- |
| Client → GC | `CreateLobby` | `region`. A party leader brings the whole party |
| Client → GC | `JoinLobby` | `code`, from the `lobby` object of a member. Likewise |
| Client → GC | `LeaveLobby` | Only while it is `open` |
| Client → GC | `StartLobby` | Leader only |

A lobby put together by the matchmaker has `matchmade: true`, starts by itself, and cannot be
joined with its code.

## Getting into a match

| Direction | Message | Fields |
| --- | --- | --- |
| GC → Client | `MatchFound` | `match`, `region`, `players`: people only, like party members. A server is being prepared |
| GC → Client | `ServerConnectionInfo` | `match`, `host`, `port`, `ticket`, and with [encryption](#encryption) `fingerprint`. Connect there and [join](#joining) |
| GC → Client | `MatchCancelled` | `match`, `reason`: `no_servers`, `server_lost`, `server_error` or `stopped_by_operator`. Ratings stay as they are |

```json
{"msg": "MatchFound", "match": "05cff7172e405076", "region": "eu-west", "players": [{"account": 1, "name": "Ann", "rating": 1000, "rank": "Candle"}, {"account": 2, "name": "Bob", "rating": 1000, "rank": "Candle"}]}
{"msg": "ServerConnectionInfo", "match": "05cff7172e405076", "host": "127.0.0.1", "port": 46415, "ticket": "53c47effe3b2f9da78389a5eb02599af"}
```

The `ticket` is personal and secret: whoever has it can take the seat. Normally the second
message follows within milliseconds. It takes longer if a server does not answer and another
one has to be asked.

## Rewards

After the match, first the `profile` object changes, then:

| Direction | Message | Fields |
| --- | --- | --- |
| GC → Client | `MatchRewards` | `match`, `place`, `rating` (new), `delta`, `rewards`: `xp`, `wax`, `levels_gained` |

```json
{"msg": "MatchRewards", "match": "05cff7172e405076", "place": 7, "rating": 1020, "delta": 20, "rewards": {"xp": 25, "wax": 5, "levels_gained": 0}}
```

`rewards` are already part of the profile; do not add them again.

The message can get lost with the connection. So the same is also in the shared object `last_match`,
which a returning player finds at login. Tell the player once, by whichever comes first, and confirm:

| Direction | Message | Fields |
| --- | --- | --- |
| Client → GC | `MatchEndSeen` | `match`. The player knows how it ended; `last_match` goes away |

In the example, seventh place *gains* rating: the only other person came eighth, and bots do not
count.

## Looking things up

| Request | Fields | In the `Ok` |
| --- | --- | --- |
| `RegionsRequest` | | `regions`: each with `region` and `available`, false if all its servers are full or away |
| `ProfileRequest` | `account`, optional: without it, your own | `profile`, as in the shared object |
| `LeaderboardRequest` | `count`, optional: 1 to 100, normally 20 | `entries`: each with `account`, `name`, `rating`, `rank`, `games`; best first, only people who have played |
| `SpectateRequest` | `account` of someone in a match | `match`, `host`, `port`, `ticket`, perhaps `fingerprint`, see [Watching](#watching) |
| `ReplayRequest` | `match`, one of your last 20 that has `replay`; `from`, optional: skip this many bytes | `match`, `size` of the whole file, `from`, `data`: the next part in Base64, 24 KB at most. Ask again until you have `size` bytes, see [Replays](replays.md) |
| `Ping` | | |

## News and reports

| Direction | Message | Fields |
| --- | --- | --- |
| GC → Client | `ServiceNotice` | `text` for everyone to read, or empty. `maintenance_in_s`: seconds until no new matches can start, 0 if that is so now, `null` if nothing is planned. After login, and at every change; it replaces the one before |
| Client → GC | `ReportPlayer` | `account`, `match`: one in which both played, or are playing. `reason`: `cheating`, `teaming`, `name` or `other`. `text`: up to 300 characters, optional |

```json
{"msg": "ServiceNotice", "text": "New heroes at 18:00", "maintenance_in_s": 600}
{"msg": "ReportPlayer", "id": 7, "account": 2, "match": "05cff7172e405076", "reason": "cheating", "text": "Look at round 7"}
```

Reporting the same player for the same match twice is no error, and counts once.

---

# Match server

## Joining

The first message must be `JoinMatch` or `ReconnectRequest`.

| Direction | Message | Fields |
| --- | --- | --- |
| Client → DS | `JoinMatch` | `version`, `ticket`, optionally `client` and `attempt`, see [Login](#login) |
| Client → DS | `ReconnectRequest` | The same, and `last_seq`, see [Reconnecting](#reconnecting) |

```json
{"msg": "JoinMatch", "id": 1, "version": 2, "ticket": "53c47effe3b2f9da78389a5eb02599af"}
{"match": "05cff7172e405076", "seat": 0, "last_n": 0, "msg": "Ok", "id": 1}
```

`seat` is this player's place, 0 to 7, and `last_n` the last [action](#actions-that-count-once) the server knows of. The match begins once everyone has joined, or after 15
seconds without the rest; they can still join later. Until then requests are refused with
`not_started`. Joining again with the same ticket ends the older connection with
`joined_elsewhere`.

## State

Three messages together are everything a player can see. Each replaces the previous one of its
kind entirely.

| Direction | Message | Sent | Fields |
| --- | --- | --- | --- |
| DS → Client | `MatchState` | At every new phase | `round`, `phase`, `ends_in_ms`, `loot`, `follows`, `seat`, `opponent`, `players` |
| DS → Client | `PlayerState` | When any of it changes | `health`, `oil`, `level`, `places`, `xp`, `xp_needed`, `ready`, `bench`, `board`, `traits`, `items`, `choices` |
| DS → Client | `ShopState` | When any of it changes | `offers`, `locked`, `free_reroll` |

```json
{"msg": "MatchState", "round": 1, "phase": "preparation", "ends_in_ms": 899, "loot": true, "follows": 2, "seat": 0, "opponent": null, "players": [{"seat": 0, "name": "Ann", "bot": false, "health": 80, "level": 2, "streak": 0, "place": 0}, {"seat": 2, "name": "Bot 1", "bot": true, "health": 80, "level": 2, "streak": 0, "place": 0}], "seq": 1}
{"msg": "PlayerState", "health": 80, "oil": 6, "level": 3, "places": 3, "xp": 0, "xp_needed": 8, "ready": false, "bench": [{"uid": 3, "def": 19, "star": 1}, {"uid": 4, "def": 3, "star": 1}, null, null, null, null, null, null], "board": [{"uid": 1, "def": 48, "star": 1, "col": 0, "row": 0}, {"uid": 2, "def": 54, "star": 1, "col": 7, "row": 2}], "traits": {}, "items": [{"id": 1, "def": 7, "on": 1}, {"id": 2, "def": 2, "on": null}], "choices": [], "seq": 33}
{"msg": "ShopState", "locked": false, "free_reroll": false, "offers": [12, 55, 19, 31, 37], "seq": 3}
```

| Field | Meaning |
| --- | --- |
| `phase` | `preparation`, `combat_init`, `combat`, `settlement`, and finally `finished` |
| `ends_in_ms` | Time left when this was sent. Count down on your own clock |
| `loot` | A [loot round](modules/match-server/item-system.md#loot-rounds): everyone fights creatures |
| `follows` | How many of the other two messages belong to this one and come right after it. **Wait for them** before showing or using any of it: on a slow connection they can be late, and a new round with the old shop is wrong |
| `opponent` | Seat fought this round, from `combat_init` to `settlement`; otherwise, and in loot rounds, `null` |
| `players` | Everyone, as all may see them: `seat`, `name`, `bot`, `health`, `level`, `streak` (positive for wins, negative for losses) and `place` (0 until they are out) |
| `places` | How many heroes may stand on the board |
| `xp_needed` | For the next level; 0 at the highest |
| `bench` | 8 slots, `null` where empty |
| `board` | Units with `col` 0–7 and `row` 0–2. Row 0 is the front line |
| `uid`, `def`, `star` | This unit, what kind it is (see `CatalogRequest`), and its star, 1 to 3 |
| `traits` | Active ones by name, with their level, 1 to 3 |
| `items` | Everything owned: `id` of this one, `def` what it is, `on` the `uid` of the hero who wears it, or `null` |
| `choices` | Items (`def`) to choose one from with `ChooseItem`; usually empty |
| `offers` | 5 slots with a `def`, `null` where bought |
| `free_reroll` | The next `RerollShop` costs nothing |

`CatalogRequest` returns what never changes during a match. It is about 29 KB, so a client should keep it and
say which one it has with `known`; if that is still right, the answer is only `"same": true`.

| Field | Contents |
| --- | --- |
| `version` | For `known` next time |
| `units` | Index equals `def`; heroes first, then creatures. Each with `name`, `traits`, `tier` (also the price; 0 for creatures), `hp`, `attack`, `armor`, `resist`, `attack_ticks`, `range`, `mana`, and `ability`: `name`, `kind`, `power` with one, two and three stars, `radius`, `count`, `seconds`, `cooldown`, `creature`, `side_effect`. What the kinds do is in the [ability system guide](modules/match-server/ability-system.md#who-is-the-target) |
| `traits` | `name`, `effect` (`{}` stands for the value), `units` needed and `values`, both for each level |
| `items` | Index equals `def`. Each with `name`, `kind` (`offense`, `defense`, `support` or `crew`), `tier`, `text` |

`side_effect` is `null` or has `kind`, `buff` (false for a debuff), `strength` and `seconds`.

`StateRequest` sends all three messages again. A client should never need it.

## Numbering

State, battles and results carry `seq`, which rises by one from message to message for each
player. Replies have none. Remember the last one: after a lost connection it tells the server
what you have seen. Numbers continue across connections, and a gap is normal after a time away.

## Playing

| Direction | Message | Fields | Allowed |
| --- | --- | --- | --- |
| Client → DS | `BuyHero` | `slot` 0–4; `def`: the hero you expect there | Always |
| Client → DS | `SellHero` | `uid` | From the bench always, from the board in preparation |
| Client → DS | `MoveHero` | `uid`, and either `bench` 0–7, or `col` 0–7 and `row` 0–2 | Within the bench always, otherwise in preparation |
| Client → DS | `RerollShop` | | Always. Costs 2 oil unless `free_reroll` |
| Client → DS | `UpgradeLevel` | | Always. 4 oil for 4 XP |
| Client → DS | `ChooseItem` | `slot` of `choices`; `def`: the item you expect there | Always, while there is a choice. Whoever has not chosen when preparation ends gets the first |
| Client → DS | `EquipItem` | `item`: its `id`. `uid` of a hero, or left out to take it off | On the bench always, on the board in preparation |
| Client → DS | `LockShop` | `on`, normally true | Always. Keeps the offers for one more round |
| Client → DS | `SetReady` | `on`, normally true | In preparation. It ends once everyone still in the match is ready |

"Always" means in any phase, until the player is out. After that every one of them is refused with
`eliminated`.

- `def` is optional, but always send it: if something else is in the slot by now, the request fails with
  `offer_changed` instead of getting the player what they did not ask for.
- `MoveHero` onto another unit swaps the two.
- Three equal units merge into one with a higher star by themselves. The result keeps the `uid`
  and place of one of them, on the board if possible.
- `places` is the number of units allowed on the board. Empty ones are filled from the bench when a
  battle starts.
- A hero wears one item. What it has worn before is put away.

A request is answered with what it changed and nothing else. Buying changes both the bench and
the shop, moving only the board:

```json
{"msg": "MoveHero", "id": 4, "uid": 1, "col": 3, "row": 0}
{"msg": "PlayerState", "health": 80, "oil": 7, "level": 2, "places": 2, "xp": 2, "xp_needed": 4, "ready": false, "bench": [null, null, null, null, null, null, null, null], "board": [{"uid": 1, "def": 48, "star": 1, "col": 3, "row": 0}], "traits": {}, "items": [], "choices": [7, 2], "seq": 14}
{"msg": "Ok", "id": 4}
```

### Actions that count once

When a connection breaks, a client cannot know whether an action without an answer was carried out.
Sending it again might reroll the shop twice. So the nine requests above can carry two more fields:

| Field | Meaning |
| --- | --- |
| `n` | Number of the action: 1 for the first in this match, and rising, across all connections |
| `round` | The round it is meant for |

```json
{"msg": "BuyHero", "id": 3, "slot": 0, "n": 1, "round": 1}
```

After reconnecting, send every action without an answer again, in order, with the same `n` and
`round`. The server carries out each number once; a repetition gets the same answer again. An action
that arrives after its round is over is refused with `too_late`, because slot 2 of the shop is
something else by then. Continue counting from `last_n` if the client has forgotten its own count.

## Battles

A battle is decided on the server and told in pieces: `CombatStart` when it begins, then
`CombatEvent` every 3 seconds, each about 1 second before it is needed.

| Direction | Message | Fields |
| --- | --- | --- |
| DS → Client | `CombatStart` | `round`, `seat`, `side`, `loot`, `opponent`, `echo`, `tick_ms`, `move_ticks`, `elapsed_ms`, `fighters`, and the fields of a piece |
| DS → Client | `CombatEvent` | `round`, `seat`, `elapsed_ms`, and the fields of a piece |
| | *a piece* | `events`, `known_ticks`, `complete`; with the last piece also `ticks` and `winner` |

```json
{"msg": "CombatStart", "round": 4, "seat": 0, "side": 1, "loot": false, "echo": false, "tick_ms": 50, "move_ticks": 8, "elapsed_ms": 0, "opponent": 5, "fighters": [{"item": 21, "side": 0, "def": 36, "star": 1, "col": 3, "row": 2, "hp": 620, "ward": 0, "creature": false}, {"item": 10, "side": 0, "def": 36, "star": 1, "col": 4, "row": 2, "hp": 620, "ward": 0, "creature": false}, {"item": 1, "side": 0, "def": 30, "star": 1, "col": 3, "row": 0, "hp": 350, "ward": 0, "creature": false}, {"item": 7, "side": 1, "def": 48, "star": 1, "col": 7, "row": 3, "hp": 430, "ward": 0, "creature": false}, {"item": 10, "side": 1, "def": 19, "star": 1, "col": 1, "row": 5, "hp": 790, "ward": 0, "creature": false}, {"item": 2, "side": 1, "def": 54, "star": 1, "col": 0, "row": 5, "hp": 450, "ward": 0, "creature": false}, {"item": null, "side": 1, "def": 64, "star": 1, "col": 0, "row": 0, "hp": 313, "ward": 0, "creature": true}], "events": [[1, "move", 0, 26, 0, false], [1, "move", 1, 21, 0, false], [1, "move", 2, 10, 0, false], [1, "move", 3, 30, 0, false], [1, "attack", 4, 0, 57, false]], "known_ticks": 80, "complete": false, "seq": 54}
{"msg": "CombatEvent", "round": 4, "seat": 0, "elapsed_ms": 5990, "events": [[141, "attack", 5, 2, 32, false], [143, "move", 4, 34, 0, false], [147, "attack", 6, 2, 33, false], [177, "death", -1, 2, 0, false]], "known_ticks": 177, "complete": true, "ticks": 177, "winner": 1, "seq": 56}
```

| Field | Meaning |
| --- | --- |
| `seat`, `side` | Whose battle this is, and which side of the grid that player has. Not always your own, see [Watching](#watching) |
| `loot` | Against creatures; `opponent` is `null` |
| `opponent`, `echo` | The other player. With `echo`, only a copy of their crew, because the number of players is odd |
| `fighters` | In the order that `events` refer to them, from 0. `col` 0–7 and `row` 0–5 on the whole grid: side 0 starts in rows 0–2, side 1 in rows 3–5. `item` is what it wears, or `null`. One with `creature: true` is not there until it is summoned; ignore its place |
| `tick_ms` | Length of a tick: 50 |
| `move_ticks` | How long to show a step from cell to cell: 8 ticks |
| `elapsed_ms` | How far the battle is on the server right now. Play it back from there |
| `known_ticks` | Nothing is known after this tick yet. Do not play past it |
| `ticks`, `winner` | How long it lasts, and the winning side, or -1 for a draw |

The grid is made of hexagons; odd rows are shifted right by half a cell. Each event is
`[tick, type, source, target, amount, crit]`, where `source` and `target` are fighters:

| `type` | Meaning | `amount` |
| --- | --- | --- |
| `move` | `source` steps to the cell `target` = row × 8 + column | 0 |
| `leap` | `source` lands at the cell `target`, from anywhere. It jumped, or was pulled | 0 |
| `attack` | `source` hits `target` with its weapon | Damage; 0 if dodged |
| `cast` | `source` uses its ability on `target`. The effects follow as events of their own | 0 |
| `damage` | Any other damage. Late in a battle `source` is -1: everyone loses health | Damage |
| `heal` | `target` is healed | Health gained |
| `ward` | `target` gets a ward, which absorbs damage before health does | Added strength |
| `status` | A buff or debuff takes hold, replacing one of its kind. Two more fields: `kind`, `strength` | How many ticks it lasts |
| `death` | `target` falls. `source` is -1 | 0 |
| `summon` | `source` calls the creature `target`, with the health and ward from `fighters`. It can fall and be called again | The cell where it appears |
| `revive` | `target` stands up again after losing all health, without ward or statuses. `source` is -1 | Its health |
| `item` | An item of `source` has just worked, for example at the start or below half health. What it does follows as events of its own | Which item (`def`) |

To keep track of health: subtract damage from the ward first and the rest from health. Damage
with `source` -1 ignores wards. Kinds of status are in the
[ability system guide](modules/match-server/ability-system.md#statuses).

## Results

| Direction | Message | Fields |
| --- | --- | --- |
| DS → Client | `RoundResult` | `round`, `opponent`, `loot`, `echo`, `outcome` (`win`, `loss`, `draw`), `damage`, `income`, `place` |
| DS → Client | `MatchResult` | `match`, `rounds`, `standings`: `seat`, `name`, `place`, `won`, `lost`, `drawn`, `last_round`, `level`, `crew`, and for people `account` |
| DS → Client | `MatchCancelled` | `match`. The match cannot go on; ratings stay as they are |

```json
{"msg": "RoundResult", "round": 4, "opponent": 5, "loot": false, "echo": false, "outcome": "win", "damage": 0, "income": {"base": 5, "interest": 1, "streak": 0, "victory": 1, "items": 0, "total": 7}, "place": 0, "seq": 59}
{"msg": "MatchResult", "match": "05cff7172e405076", "rounds": 23, "standings": [{"seat": 0, "name": "Ann", "place": 7, "won": 6, "lost": 10, "drawn": 0, "last_round": 16, "level": 5, "crew": [{"def": 48, "star": 1, "col": 0, "row": 0, "item": 7}, {"def": 31, "star": 1, "col": 4, "row": 2, "item": 21}, {"def": 12, "star": 1, "col": 5, "row": 2, "item": 12}, {"def": 19, "star": 1, "col": 6, "row": 2, "item": 10}, {"def": 54, "star": 1, "col": 7, "row": 2, "item": 2}], "account": 1}], "seq": 229}
```

`income` has the parts `base`, `interest`, `streak`, `victory`, `items` and their `total`; all are 0 for someone who
is out. It is already in the `PlayerState` sent just before, and so is `damage`. A `place` other than 0
means the player is out; they can stay and watch. `MatchResult` and `MatchCancelled` are the last
message; the server then closes the connection.

## Reconnecting

After losing the connection, connect again and send `ReconnectRequest` with the same ticket and
the last `seq` you have seen.

```json
{"msg": "ReconnectRequest", "id": 1, "version": 2, "ticket": "53c47effe3b2f9da78389a5eb02599af", "last_seq": 37}
{"match": "05cff7172e405076", "seat": 0, "last_n": 11, "msg": "Ok", "id": 1}
```

Then follow, in this order: all three state messages, every `RoundResult` after `last_seq`, and
the battle in progress as a new `CombatStart` with everything told so far. Nothing else is
missing, because everything else is state.

`JoinMatch` works, too, for a client that has forgotten everything. It gets only the round
result currently on display.

For three minutes after the end, the ticket still gets the final result. The reply has `over`:

```json
{"match": "05cff7172e405076", "over": true, "msg": "Ok", "id": 1}
```

Then follow every `RoundResult` after `last_seq`, and the `MatchResult`, which has no `seq` here. Later
than that, the answer is `bad_ticket`.

## Watching

| Direction | Message | Fields |
| --- | --- | --- |
| Client → DS | `ScoutPlayer` | `seat`. The `Ok` has `seat` and `crew`: `def`, `star`, `col`, `row`, `item` |
| Client → DS | `WatchPlayer` | `seat`. From now on, also get that player's battles |
| Client → DS | `StopWatching` | |
| DS → Client | `SpectatorState` | `round`, `phase`, `ends_in_ms`, `loot`, `watching`, `opponent`, `crew`, `players` |

**Players** can watch another seat at any time. Its battles come as `CombatStart` and
`CombatEvent` with that `seat`, besides their own.

**Spectators** from outside get a ticket with `SpectateRequest` and use it with `JoinMatch`; the
`Ok` has `watching` instead of `seat`. They get a `SpectatorState` at every phase in place of the
three state messages, and may send `ScoutPlayer`, `WatchPlayer`, `StateRequest`,
`CatalogRequest` and `Ping`. Everything else is refused with `spectating`.

When the watched player is out, the view moves to whoever has the most health, at the start of
the next round.

---

# Reference

## Error codes

What a client should do: **tell** the player, **retry** a little later, or **fix** the client,
because a correct one does not cause it.

### Any connection

| Code | Meaning | Do |
| --- | --- | --- |
| `bad_json` | The line is not a JSON object. The connection stays open | Fix |
| `line_too_long` | See [Limits](#limits) | Fix |
| `rate_limited` | See [Limits](#limits) | Fix |
| `unknown_message` | No such request here | Fix |
| `wrong_version` | See [Version](#version) | Tell: update needed |
| `encryption_required` | Without `id`, and the connection ends: see [Encryption](#encryption) | Fix; perhaps an update is needed |
| `superseded` | A login or join that is older than the current connection, see [Login](#login) | Nothing: there is a newer one |

### Coordinator: login

| Code | Meaning | Do |
| --- | --- | --- |
| `login_first` | Something else was sent before `LoginRequest` | Fix |
| `login_pending` | A second login before the first was answered | Fix |
| `missing_msg` | No `msg`, or not a short text | Fix |
| `bad_name` | The name is missing or not allowed | Tell |
| `bad_token` | No account has this token | Tell |
| `steam_ticket_required` | `steam_ticket` is missing or not hexadecimal | Fix |
| `steam_ticket_rejected` | Steam does not accept the ticket | Get a new one |
| `banned` | By an operator, with `until` (Unix seconds, `null`: for good) and `reason`; or Steam reports a ban by the publisher, without them. Also without `id`, from both servers, if it happens while someone plays; the connection ends | Tell, with the reason; do not reconnect |
| `update_required` | The `build` is too old | Tell: update needed |
| `auth_busy` | Too many logins at once | Retry |
| `auth_unavailable` | Steam cannot be reached | Retry |
| `logged_in_elsewhere` | Without `id`: another device took over, the connection ends | Tell; do not reconnect, or both would push each other out forever |

### Coordinator: groups and matches

| Code | Meaning | Do |
| --- | --- | --- |
| `already_queued`, `in_lobby`, `in_match` | Not possible while queued, in a lobby, in a match | Tell |
| `not_queued`, `not_in_party`, `not_in_lobby`, `in_party` | The opposite of what the request needs | Fix |
| `not_leader` | Only the party's or lobby's leader may do this | Tell |
| `party_not_ready` | A member is offline, queued, in a lobby or in a match | Tell |
| `no_such_party`, `no_such_lobby` | Wrong code | Tell |
| `party_full`, `lobby_full` | No room, perhaps only for the whole party | Tell |
| `party_queued`, `lobby_started` | Too late to join | Tell |
| `not_a_member` | Nobody to remove, or yourself; or someone reported who was not in that match | Fix |
| `maintenance` | No new matches at the moment, see [`ServiceNotice`](#news-and-reports) | Tell |
| `too_many_reports` | More than 20 in a day | Tell |
| `unknown_region` | No server has registered for it | Refresh the regions |
| `no_servers` | All servers of the lobby's region are full or away | Retry |
| `no_such_account` | | Tell |
| `no_such_replay` | Not a match of this player, or its replay is not kept any more | Tell |
| `not_in_match` | The player to spectate is not in a match | Tell |
| `not_running` | Their match has no server yet, or its server is out of reach | Retry |
| `no_such_match` | Their match has just ended | Tell |
| `spectators_full` | See `--max-spectators` | Tell |
| `no_answer` | The match server took more than 5 seconds | Retry |

### Match server

| Code | Meaning | Do |
| --- | --- | --- |
| `join_first` | Something else was sent before joining; the connection ends | Fix |
| `bad_ticket` | Not a ticket for a running match here; the connection ends | Ask the coordinator again |
| `joined_elsewhere` | Without `id`: the same ticket was used again, the connection ends | Do not reconnect |
| `not_started` | The match has not begun yet | Wait for `MatchState` |
| `match_over` | It has just ended | Reconnect for the result |
| `bad_request` | A field is missing or out of range | Fix |
| `spectating` | Spectators cannot act | Fix |
| `eliminated` | This player is out, or the one to watch is | Tell |
| `wrong_phase` | The board is frozen outside preparation | Tell |
| `too_late` | It was meant for a round that is over, see [Actions that count once](#actions-that-count-once) | Tell |
| `not_enough_oil` | | Tell |
| `bench_full` | No room, and the unit would not complete a merge | Tell |
| `board_full` | As many units as the level allows | Tell |
| `empty_slot` | Nothing on offer there | Fix |
| `offer_changed` | Something else is on offer there by now than the `def` in the request | Tell |
| `no_such_unit` | No unit with this `uid`; it may just have been merged | Tell |
| `max_level` | | Tell |
| `nothing_to_choose` | No items on offer; perhaps the time was up and the first one is yours | Tell |
| `no_such_item` | Not on offer, or not owned | Fix |
| `not_wearable` | It is for the whole crew | Tell |
| `bad_position` | Reserved: such positions are already refused as `bad_request` | Fix |

The Unity client adds some codes of its own for problems on its side, see the
[Unity client guide](modules/client/unity-client.md#errors).

## When a connection closes

| Last message | Reason | Then |
| --- | --- | --- |
| `MatchResult` | The match is over | Nothing to do |
| `MatchCancelled` | The match is void | Nothing to do |
| `Error` without `id`, or as the reply to joining | The code says why | See above |
| None of these | Network problem, silence, or the server is gone | GC: log in again, waiting longer after each failure. DS: reconnect with the ticket |

## Try it by hand

With the servers running in development mode, as in the [main README](../README.md#run-it):

```sh
nc 127.0.0.1 7000
```

Paste the first line within 20 seconds, or the server hangs up:

```json
{"msg":"LoginRequest","id":1,"version":2,"name":"Ann"}
{"msg":"CreateLobby","id":2,"region":"local"}
{"msg":"StartLobby","id":3}
```

Then connect to the `host` and `port` of the `ServerConnectionInfo` with a second `nc`, and join
with your ticket, again within 20 seconds of connecting. The match starts without you after 15
seconds, but your seat stays yours.

```json
{"msg":"JoinMatch","id":1,"version":2,"ticket":"..."}
{"msg":"BuyHero","id":2,"slot":0}
{"msg":"SetReady","id":3}
```

## Internal link

Match servers connect to the coordinator's node port. The format is the same, but the name is
under `op` and there are no numbered requests. Lines may be up to 1 MiB, and 10 seconds of
silence end the link. Keep this port on a private network, or have match servers encrypt it with `--coordinator-tls on`.

| Direction | `op` | Fields | Meaning |
| --- | --- | --- | --- |
| DS → GC | `register` | `secret`, `node`, `instance` (random, new at each start), `region`, `host`, `port`, `fingerprint` of its certificate, `capacity`, `draining`, `matches`: each with `match` and `seats` (`account`, `ticket`) | First message. A wrong secret closes the link |
| GC → DS | `registered` | `replays`: whether to record matches. `encrypted_only`: whether to refuse players who do not encrypt | Accepted. Unacknowledged results are sent again now |
| GC → DS | `rejected` | `reason`: `name_taken` | Another server with this name is connected. Try again later |
| DS → GC | `heartbeat` | `load`: `players`, `spectators`, `network`, `workers`, `threads`, `memory_mb`, `requests`, `sent_kb`, `dropped`, `wait_ms`, `uptime_s`. `matches`: `match`, `round`, `phase`, `connected`, `alive`, `spectators` | Every 2 seconds. The contents are only for the [monitor](modules/coordinator/monitor.md) |
| GC → DS | `heartbeat_ack` | | |
| GC → DS | `allocate` | `match`, `seats`: `account`, `name`, `ticket` | Run this match |
| DS → GC | `allocated` | `match` | Yes; players can come |
| DS → GC | `refused` | `match`, `reason`: `full`, `draining` or `bad_request` | No; ask another server |
| GC → DS | `cancel` | `match` | Stop it, if it runs |
| GC → DS | `expel` | `match`, `account` | They were banned: hang up, and do not let them back in |
| GC → DS | `drain` | | Take no new matches, and exit after the last one |
| GC → DS | `admit_spectator` | `match`, `account`, `watch` (an account), `ticket` | Let this ticket in |
| DS → GC | `spectator` | `ticket`, and `error` if refused | |
| DS → GC | `result` | `match`, `rounds`, `standings`: `seat`, `name`, `place`, and for people `account`. `replay`: the [file](replays.md#the-file) in Base64, if there is one | Repeated after every reconnect until acknowledged |
| DS → GC | `failed` | `match` | It broke down; also repeated until acknowledged |
| GC → DS | `result_ack` | `match` | Received; forget it |
| DS → GC | `draining` | | Send no more matches; this server is about to stop |

```json
{"op": "register", "secret": "example-secret-0123456789", "node": "node-1", "instance": "9d1c55e0a7b3f642", "region": "eu-west", "host": "127.0.0.1", "port": 46415, "fingerprint": "5a915d1de8c31c7cd80793116010df758c7a3ecd726a1bbdcb667c6a42c973db", "capacity": 200, "draining": false, "matches": []}
{"op": "registered", "replays": true, "encrypted_only": false}
{"op": "allocate", "match": "05cff7172e405076", "seats": [{"account": 1, "name": "Ann", "ticket": "53c47effe3b2f9da78389a5eb02599af"}, {"account": 2, "name": "Bob", "ticket": "ffefdd88d2d997ea636bcaac33dfd52b"}]}
{"op": "allocated", "match": "05cff7172e405076"}
{"op": "result", "match": "05cff7172e405076", "rounds": 21, "standings": [{"seat": 0, "name": "Ann", "place": 7, "account": 1}, {"seat": 2, "name": "Bot 1", "place": 5}]}
{"op": "result_ack", "match": "05cff7172e405076"}
```

## Changing the protocol

To add a message:

1. Add its name to `src/net/messages.hpp` and to `Messages.cs` in the Unity package.
2. Handle it: requests to the coordinator in `Coordinator::handle`, requests to a match server
   in `parseCommand` and `MatchRunner`.
3. Describe it here. `tests/protocol_names.py` fails until all three places agree.
4. If offline play uses it, rebuild the plugin, see [Offline play](modules/client/offline-play.md).

New messages and new fields do not break older clients, so `version` stays as it is. Raise it, in
`messages.hpp` and `Messages.cs`, when you remove or rename something, or change what a field
means. Every client then has to update, and offline plugins need a new interface version.

## Why JSON

It can be read, logged and typed by hand, and Unity needs no extra tools for it. A binary format
such as Protocol Buffers would make messages smaller, but a player only receives a few hundred
kilobytes in a whole match, and most of the CPU cost is in network calls, whose number would stay
the same. If that changes, the encoding is confined to `json_writer`, `game_json` and `line_conn`.
