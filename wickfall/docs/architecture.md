# System architecture guide

Wickfall is the backend of an eight-player auto-battler. This guide explains how it is divided
and why. Details are in the [module guides](README.md); messages are in the
[protocol guide](protocol.md).

- [Overview](#overview)
- [Processes](#processes)
- [Code structure](#code-structure)
- [From login to rewards](#from-login-to-rewards)
- [A round](#a-round)
- [A request](#a-request)
- [Threads](#threads)
- [Who owns which state](#who-owns-which-state)
- [Failures](#failures)
- [Security](#security)
- [Growing](#growing)
- [Design decisions](#design-decisions)
- [Known limits](#known-limits)
- [Where to change what](#where-to-change-what)

## Overview

```
                 login, party, lobby, queue
 Unity client ────────────────────────────────► GAME COORDINATOR ───► Steam (HTTPS)
      │         ◄── shared objects, tickets ──    │  one process  │
      │                                           │               ▼
      │                                           │         profiles.jsonl, replays
      │                         register, results │ ▲
      │                                 allocate  ▼ │ (internal link, port 7001)
      │   ticket, then game requests    ┌──────────────────────────┐
      └────────────────────────────────►│ MATCH SERVERS            │
          ◄── state, battles, result ── │ many processes, by region│
                                        └──────────────────────────┘
```

Three ideas shape everything else:

1. **Two kinds of server.** The coordinator knows people; match servers know the game. The
   coordinator is not even linked with the rules.
2. **The server decides, the client shows.** Clients send wishes, never outcomes. Battles are
   simulated on the server and animated by the client.
3. **Players decide, battles run by themselves.** Nobody can influence a battle once it has
   begun, so it is computed in one go and a match is idle between decisions.

## Processes

| | Game coordinator | Match server |
| --- | --- | --- |
| Program | `wickfall_coordinator` | `wickfall_matchserver` |
| How many | One | Any number, in any number of regions |
| Ports | 7000 for clients, 7001 for match servers, 7080 for the [monitor](modules/coordinator/monitor.md) | 7100 for clients |
| Threads | One | One for the network, plus a pool of workers |
| Keeps on disk | Profiles, which matches are closed, [bans and settings](modules/coordinator/moderation.md), and [replays](replays.md) | Nothing |
| Keeps in memory | Sessions, parties, lobbies, queue, running matches | Its matches |
| When it stops | Matches carry on; nobody can log in or queue | Its matches are void |

A match server dials the coordinator, not the other way round. So servers can be added while
everything runs, and the coordinator needs no list of them.

## Code structure

```
 wickfall_coordinator           wickfall_matchserver            offline plugin
          │                              │                       │        │
 src/coordinator                 src/matchserver ◄───────────────┘   src/offline
          │                       │            │       (validator,        │
          │                       │            │        messages)         │
          ▼                       ▼            ▼                          ▼
        src/net ◄─────────────────┘      src/game + src/combat ◄──────────┘
```

| Folder | Contents | May use |
| --- | --- | --- |
| `src/net` | Connections, JSON, options, message names | Boost, OpenSSL |
| `third_party/boost` | The parts of Boost that are used, [unchanged but for one fix](tools-and-tests.md#building-offline) | |
| `src/coordinator` | Accounts and everything around a match | `src/net` |
| `src/game`, `src/combat` | The rules. No networking, clock or threads | The standard library only |
| `src/matchserver` | Runs matches in real time for connected players | `src/net`, `src/game`, `src/combat` |
| `src/offline` | One match inside the client | The rules; validator and messages of `src/matchserver`; JSON |

Two of these limits matter most. The coordinator must stay free of game rules, so that rules
can change without restarting it. And the rules must depend only on a seed and the players'
actions, so that a match can be replayed, tested without a network, and run inside the client.

## From login to rewards

```
 Client                    Coordinator                      Match server
   │ LoginRequest ────────────► │                                │
   │ ◄─ SharedObjects, Ok ───── │                                │
   │ MatchmakingRequest ──────► │  queue: wait for a group       │
   │                            │  lobby: created for the group  │
   │ ◄────────── MatchFound ─── │ ── allocate ─────────────────► │
   │ ◄─ ServerConnectionInfo ── │ ◄───────────────── allocated ─ │
   │                            │                                │
   │ JoinMatch (ticket) ───────────────────────────────────────► │
   │ ◄──────────────── state, battles, round results ─────────── │  ...rounds...
   │ ◄─────────────────────────────────────────── MatchResult ── │
   │                            │ ◄──────────────────── result ─ │
   │                            │  rating, rewards, progression  │
   │ ◄──────── MatchRewards ─── │ ── result_ack ───────────────► │
```

| Step | Module |
| --- | --- |
| 1. Prove who the player is | [Authentication](modules/coordinator/authentication.md) |
| 2. Open a session and send everything the player should know | [Sessions](modules/coordinator/sessions.md), [Shared objects](modules/coordinator/shared-objects.md) |
| 3. Queue, alone or as a party | [Coordinator core](modules/coordinator/coordinator.md), [Parties](modules/coordinator/parties-and-lobbies.md) |
| 4. Find compatible players | [Matchmaking](modules/coordinator/matchmaking.md) |
| 5. Create their lobby | [Lobbies](modules/coordinator/parties-and-lobbies.md) |
| 6. Find a server in their region | [Server allocation](modules/coordinator/server-allocation.md) |
| 7. Give each player the address and a personal ticket | [Coordinator core](modules/coordinator/coordinator.md) |
| 8. Run the match | [Match runner](modules/match-server/match-runner.md) and the game rules |
| 9. Report the result until it is acknowledged | [Match server process](modules/match-server/match-server.md) |
| 10. Update rating, rewards and progression in one write | [Ranking](modules/coordinator/ranking.md), [Progression](modules/coordinator/progression.md), [Profiles](modules/coordinator/profiles.md) |

A lobby opened by friends skips steps 3 to 5 and starts at step 6. Bots fill empty seats, and
only the match server knows about them.

## A round

```
 preparation ──► combat_init ──► combat ──► settlement ──► next preparation
    30 s            2 s         as long as     4 s     └─► finished, once one is left
                                 the longest
                                 battle
```

| Phase | On the server | On the client |
| --- | --- | --- |
| `preparation` | Answers requests, otherwise asleep. Ends early once every living player is ready | Shopping and arranging |
| `combat_init` | Draws opponents, copies their boards and simulates their battles on the pool: up to four, or in a [loot round](modules/match-server/item-system.md#loot-rounds) one for each player | Shows who the opponent is |
| `combat` | Sends the battles in pieces of 3 seconds, each 1 second ahead | Plays the battle back. The shop stays open, the board is frozen |
| `settlement` | Applies damage, income and elimination | Shows the result |

A battle's outcome is known on the server before it is shown. The client learns the end only
with the last piece, because the shop is open meanwhile and the outcome would be worth
knowing. What a client can see is how long the round's longest battle lasts.

When no human is left in a match, the remaining phases take no time and the bots play on to
the final standings at once.

## A request

What happens when a player buys a unit:

```
 network thread                        a worker, on the match's strand
 ──────────────                        ───────────────────────────────
 read a line, check size and rate
 parse JSON
 find the player's match
 validate: is it well formed?  ──────► is it allowed now? (game rules)
                                       change the match
                                       write PlayerState, ShopState, Ok
 write once to the socket      ◄────── hand over all three together
```

- Malformed requests never cost a worker anything.
- The new state goes out before `Ok`. When a request completes, the client is up to date.
- Everything one request causes leaves in a single write, because system calls are the largest
  cost of a match.

## Threads

The coordinator has one thread, so its modules need no locks and none may block. The one slow
thing it does, asking Steam, is asynchronous.

A match server has one network thread and a pool of workers (`--workers`; by default one per
core, minus one).

| Runs on | What | May touch |
| --- | --- | --- |
| Network thread | Sockets, tickets, validation, the coordinator link | Everything in `MatchServer`, `MatchSessionManager` and `LineConn` |
| A match's strand | Requests, phases, writing messages | That match only |
| Any worker | One battle | Its own copies of two boards, and a seed |

A strand runs one task at a time, in order, on whichever worker is free. So each match is an
actor: no locks, and no thread while it waits. Data crosses between threads in four places,
always as a message:

| From | To | Through |
| --- | --- | --- |
| Network | Match | `MatchRunner::join`, `leave`, `submit`, `cancel` |
| Match | Network | `PlayerLink::flush`; `OnFinished` when the match is over |
| Match | Battle jobs | `CombatSetup`, a copy |
| Battle jobs | Match | An atomic counter: the last battle to finish posts all results to the strand |

Rules when changing this code:

1. Never touch a `LineConn` from a worker. Use the match's `PlayerLink`.
2. Never touch a `Match` outside its strand.
3. Never wait on a worker: no sleeping, no blocking calls, no locks held across tasks. Set a
   timer instead.
4. Run the tests with the thread checker afterwards, see [Tools and tests](tools-and-tests.md#sanitizers).

The measurements behind this model are in the
[main README](../README.md#why-this-threading-model).

## Who owns which state

Every fact has one owner. Everyone else has a copy that can be thrown away.

| State | Owner | Copies | Kept current by |
| --- | --- | --- | --- |
| Account, rating, rewards | Coordinator, on disk | Client | Versioned [shared objects](modules/coordinator/shared-objects.md), sent in full at login |
| Party, lobby, queue | Coordinator, in memory | Client | The same |
| Which server runs a match | Coordinator | Match server | Compared whenever a server registers |
| A running match | Match server, in memory | Client | [Numbered state messages](protocol.md#numbering), sent in full on joining |
| A finished match's result and [replay](replays.md) | Match server until acknowledged, then the coordinator | | Sent again after every reconnect; counted once |
| Whether a player knows how their match ended | Coordinator, for 10 minutes | Client | Shared object `last_match`, until the client confirms |

## Failures

What players notice is listed in the [main README](../README.md#when-things-fail); bad connections
between players and servers have [a guide of their own](unstable-connections.md). All of it rests on
these mechanisms:

| Mechanism | Covers |
| --- | --- |
| **Tickets stay valid** for the whole match and three minutes after | Players who lose their connection, or come back after the end |
| **Heartbeats** every 2 seconds; 10 seconds of silence end the link | Crashed or cut-off servers |
| **Numbered actions**, resent after a reconnect and carried out once | Requests whose answer was lost |
| **Signs of life**: a client asks after 4 seconds of silence and gives up after 12 | Links that die without anyone being told |
| **Grace periods**: 30 s for a server's link, 90 s for a player's session, 15 s for a place in the queue | Short network problems |
| **Registration compares both sides' matches** | Restarts of the coordinator or a server |
| **Results are sent until acknowledged**, and closed match ids are remembered | A result lost, or delivered twice |
| **Allocation tries every server in the region**, 5 seconds each | Full, stopping or silent servers |
| **Exceptions end one match**, not the process | Bugs in the rules |

When a match server registers, the coordinator goes through the matches both sides know:

| The coordinator | The server | What happens |
| --- | --- | --- |
| Knows it, on this server | Runs it | Nothing to do |
| Knows it, on another server | Runs it | The server is told to cancel it |
| Already closed it | Runs it | The server is told to cancel it |
| Never heard of it (it restarted) | Runs it | The coordinator adopts it, with its players and tickets |
| Thinks it runs there | Does not know it | The match is void, ratings stay as they are |
| Was still placing it there | Does not know it | It is offered to another server |

## Security

| Boundary | Protection |
| --- | --- |
| Client → coordinator | Steam tickets checked with Steam, or development tokens stored only as hashes. 5 failed logins end the connection |
| Client → match server | A random 128-bit ticket per seat and match |
| Match server → coordinator | A shared secret of at least 16 characters, compared in constant time |
| Any client input | Limits on size, rate, silence and backlog; every field checked for type and range |
| Game results | Decided by the match server. The coordinator only accepts them for players it placed there itself |
| Everything players send and get | TLS, with a certificate for the coordinator; match servers prove themselves by a [fingerprint](going-live.md#encryption) that it passes on |
| Browser → monitor | One key for looking, another for acting, each of at least 16 characters. It listens on this machine only, and writes down what operators do |
| Floods | [Limits per address](going-live.md#floods) for connections that do not say who they are |
| Hidden information | A client is never sent an opponent's oil, shop or bench, nor the end of a battle before it is due. [Replays](replays.md#who-may-watch) show everything, but only after the match, and only to those who played in it |

`WICKFALL_NODE_SECRET`, `WICKFALL_STEAM_KEY`, `WICKFALL_MONITOR_KEY` and `WICKFALL_ADMIN_KEY` come from the environment, because command
lines show up in process listings. None is ever logged.

**Encryption is off until the coordinator has a certificate.** Before going public, follow the
[checklist](going-live.md#checklist).

## Growing

| When this is full | Do this |
| --- | --- |
| A match server's network thread, which fills up before its workers | Start another process, on the same machine or a new one |
| A region | Start more servers with the same `--region` |
| A new part of the world | Start servers with a new `--region`; players can choose it as soon as the first one registers |
| The coordinator | It handles no game traffic, so this is far away. The first steps would be a database behind `ProfileStore`, then a coordinator per group of regions |

`--capacity` limits how many matches one process takes. Its default of 200 is cautious on
purpose: losing a process loses all of its matches.

## Design decisions

| Decision | Alternative | Why |
| --- | --- | --- |
| Battles computed at once, told in pieces | Simulating in real time | [Less than a third of the CPU and less than half the data](../README.md#how-a-battle-reaches-the-screen), and the end still stays secret |
| Worker pool and match actors | A thread per match; ECS and jobs | [Scales to thousands of idle matches](../README.md#why-this-threading-model); battles are only about 2% of the cost |
| Clients get state, not events | Events to apply in order | Nothing to repair after a lost connection: the next state is complete |
| JSON lines over TCP | Protocol Buffers, UDP | [Readable, and small enough](protocol.md#why-json). Nothing in this game is so urgent that a lost packet should be skipped |
| Coordinator on one thread | Locks or shards | Simple to reason about, and it is mostly idle |
| Replays contain what was seen | Seed and actions | [Still right after the rules change](replays.md#what-gets-recorded), and need no rules engine on the device |
| Own random generator | `<random>` | The standard's distributions differ between compilers, so the same seed would give another match on another platform |
| Profiles in an append-only file | A database | Nothing to install. `ProfileStore` is the place to exchange it |

## Known limits

- One coordinator. Matches survive its restart; parties, lobbies and the queue do not.
- A match lives in one process and cannot move. If the process dies, the match is void.
- A power cut can lose the last second of changes to profiles.
- Steam login has only been tested against a stand-in for Steam.
- The Unity scripts have been compiled and their engine-independent part is tested against
  real servers, but none of it has run in a Unity editor yet.
- Performance was measured on one machine, over loopback.

## Where to change what

| To change | Look at |
| --- | --- |
| Heroes, abilities, traits | [Content](modules/match-server/content.md) |
| Items and loot rounds | [Item system](modules/match-server/item-system.md) |
| Prices, income, levels | [Economy manager](modules/match-server/economy-manager.md) |
| Phase lengths, or how battles are told | Options of the [match server](modules/match-server/match-server.md#options) |
| Matchmaking strictness | [Matchmaking](modules/coordinator/matchmaking.md) |
| Rating or ranks | [Ranking](modules/coordinator/ranking.md) |
| Rewards | [Progression](modules/coordinator/progression.md) |
| What the monitor shows, and when it warns | [Monitor](modules/coordinator/monitor.md) |
| Bans, reports, maintenance | [Moderation](modules/coordinator/moderation.md) |
| Another login, such as Epic or your own | [Authentication](modules/coordinator/authentication.md#changing-it) |
| How long matches can be watched again, and by whom | [Replays](replays.md#changing-it) |
| A database | [Profiles](modules/coordinator/profiles.md#changing-it) |
| A new message | [Protocol: changing it](protocol.md#changing-the-protocol) |
| A completely different game | Replace `src/game` and `src/combat`; adapt `match_runner`, `command_validator`, `game_json` and the client. The coordinator only assumes up to eight seats and a final placement |
