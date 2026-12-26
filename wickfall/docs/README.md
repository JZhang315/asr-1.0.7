# Wickfall guides

| Guide | Read it to |
| --- | --- |
| [Glossary](glossary.md) | Look up a word: coordinator, roster, crew, strand and all the others |
| [System architecture](architecture.md) | Understand which processes exist, what each one owns, and how they work together |
| [Protocol](protocol.md) | Write or debug a client, or change a message |
| [Synchronization](synchronization.md) | See how all clients of a match stay in step, and what your game has to do for it |
| [Unstable connections](unstable-connections.md) | Know what happens on 3G, in a tunnel, or when a phone changes networks, and what your game should show |
| [Going live](going-live.md) | Run the servers for real players: encryption, operators, maintenance, backups, alarms |
| [Replays](replays.md) | Let players watch their matches again, or read the recordings with a tool of your own |
| Module guides, below | Change one part without reading all the others |
| [Heroes and items](heroes-and-items.md) | Look up what they do |
| [Tools and tests](tools-and-tests.md) | Build, test, measure and balance |

To start the servers, see the [main README](../README.md#run-it). To use the Unity package in
a game, see [its own README](../unity/com.wickfall.client/README.md).

## Game coordinator

One process that players log in to. Everything around a match, and no game rules.

| Module | Responsibility |
| --- | --- |
| [Coordinator core](modules/coordinator/coordinator.md) | Takes requests and connects the modules below |
| [Authentication](modules/coordinator/authentication.md) | Proves who a player is: Steam, or development tokens |
| [Sessions](modules/coordinator/sessions.md) | Who is connected; survives short disconnects |
| [Parties and lobbies](modules/coordinator/parties-and-lobbies.md) | Players who stay together, and the players of one match |
| [Matchmaking](modules/coordinator/matchmaking.md) | Groups waiting players by region and rating |
| [Server allocation](modules/coordinator/server-allocation.md) | Places matches on match servers and recovers from failures |
| [Shared objects](modules/coordinator/shared-objects.md) | Keeps every client's view of its profile, party, lobby and queue current |
| [Profiles](modules/coordinator/profiles.md) | Stores accounts, records and the leaderboard |
| [Ranking](modules/coordinator/ranking.md) | Rating changes and rank names |
| [Rewards and progression](modules/coordinator/progression.md) | Account XP, levels and currency |
| [Replay store](replays.md#where-replays-are-kept) | Keeps recorded matches for their players |
| [Moderation](modules/coordinator/moderation.md) | Bans, reports, notices and maintenance |
| [Monitor](modules/coordinator/monitor.md) | A web page that shows how everything is doing, and metrics for alarms |

## Match server

Any number of processes, each running many matches.

| Module | Responsibility |
| --- | --- |
| [Match server process](modules/match-server/match-server.md) | Takes matches from the coordinator, reports results, shuts down cleanly |
| [Match runner](modules/match-server/match-runner.md) | One match as an actor on the worker pool; its clock |
| [Network manager](modules/match-server/network-manager.md) | Connections, framing and limits. Shared with the coordinator |
| [Session manager](modules/match-server/session-manager.md) | Tickets, joining and reconnecting |
| [Command validator](modules/match-server/command-validator.md) | Turns untrusted input into well-formed commands |
| [Replication manager](modules/match-server/replication-manager.md) | Keeps every player's view of the match current |
| [Spectator manager](modules/match-server/spectator-manager.md) | Watching battles that are not your own |
| [Replay recorder](replays.md) | Writes down each match so that it can be watched again |

### Game rules

Used by the match server and by offline play. No networking, clock or threads.

| Module | Responsibility |
| --- | --- |
| [Round manager](modules/match-server/round-manager.md) | Phases, opponents, loot rounds and the damage of a loss |
| [Economy manager](modules/match-server/economy-manager.md) | Oil, experience, income and prices |
| [Hero pool manager](modules/match-server/hero-pool-manager.md) | The shared supply of units, and shops |
| [Board manager](modules/match-server/board-manager.md) | Units owned, where they stand, and merging |
| [Combat engine](modules/match-server/combat-engine.md) | Simulates one battle from start to end |
| [AI engine](modules/match-server/ai-engine.md) | What a fighter does next; pathfinding |
| [Ability system](modules/match-server/ability-system.md) | Abilities, buffs, debuffs and cooldowns |
| [Damage system](modules/match-server/damage-system.md) | Everything that changes health |
| [Result manager](modules/match-server/result-manager.md) | Placement and records |
| [Item system](modules/match-server/item-system.md) | Items, loot rounds, and what happens by itself in battle |
| [Content](modules/match-server/content.md) | The heroes, traits and their numbers |
| [Bots](modules/match-server/bots.md) | Players for empty seats |

## Client

| Module | Responsibility |
| --- | --- |
| [Unity client](modules/client/unity-client.md) | How the Unity package works inside |
| [Offline play](modules/client/offline-play.md) | The same rules running inside the client |
| [Replays](replays.md#watching-one) | Fetching, keeping and playing recorded matches |

## Keeping the guides right

`python3 tests/docs.py` runs with the other tests. It fails if a link is broken, if a source
file is not named in any module guide, or if an option, message name or error code differs
from the source. It cannot check prose or numbers, so update those together with the code.
