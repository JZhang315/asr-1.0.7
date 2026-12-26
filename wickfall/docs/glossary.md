# Glossary

What the words in the code and in these guides mean. The two that are asked about most come first.

- [Coordinator](#coordinator)
- [Roster](#roster)
- [Servers and players](#servers-and-players)
- [The game](#the-game)
- [Inside the code](#inside-the-code)

## Coordinator

**The server that players log in to.** Its full name is *game coordinator*, in the protocol GC. Think of the front desk of a sports hall:
it knows everyone, brings players together and sends them to a court. The game itself is played somewhere else, on
a [match server](#servers-and-players).

```
 Player ── logs in, joins a queue ──► COORDINATOR ── "run this match" ──► MATCH SERVER
   │   ◄── "your match is there" ───      │      ◄── "this is who won" ──      ▲
   └──────────────────────── plays the match ─────────────────────────────────┘
```

| The coordinator | The match server |
| --- | --- |
| Accounts, ratings, rewards, bans | Oil, heroes, shops, battles |
| Parties, lobbies, the queue | Rounds and phases |
| Chooses a match server for every match | Runs the matches it is given |
| Knows no rules of the game | Knows no accounts, only tickets |
| There is one, and players stay connected to it all the time | There are many, and players connect for one match |
| If it stops, matches go on, but nobody can log in or queue | If it stops, its matches are lost |

| | |
| --- | --- |
| Program | `wickfall_coordinator`, port 7000 for players and 7001 for match servers |
| Code | `src/coordinator` |
| In Unity | `CoordinatorClient`; with a session, `session.Coordinator` |
| More | [Coordinator core](modules/coordinator/coordinator.md), [System architecture](architecture.md) |

## Roster

**All the heroes that one player owns in a match, and where they stand.** Like the squad of a football team: those on the field, and those
on the substitutes' bench.

```
              front line, towards the enemy
          ┌───┬───┬───┬───┬───┬───┬───┬───┐
   row 0  │   │   │ A │   │ B │   │   │   │
          ├───┼───┼───┼───┼───┼───┼───┼───┤      BOARD: they fight.
   row 1  │   │   │   │   │   │   │   │   │      8 × 3 cells, but only as many
          ├───┼───┼───┼───┼───┼───┼───┼───┤      heroes as the player's level
   row 2  │   │   │   │ C │   │   │   │   │
          └───┴───┴───┴───┴───┴───┴───┴───┘
          ┌───┬───┬───┬───┬───┬───┬───┬───┐
          │ D │ D │   │ E │   │   │   │   │      BENCH: they wait. 8 slots
          └───┴───┴───┴───┴───┴───┴───┴───┘
```

What the roster does:

- **Keeps places.** Every hero has a number (`uid`) and is either on the board or on the bench.
- **Merges.** Three equal heroes become one with a higher star. With a third D, the two on the bench would become one D with
  two stars.
- **Fills up.** Before a battle, empty places on the board are filled from the bench.

What it does not do: prices and oil belong to the *economy*, offers to the *shop*, items to the *inventory*. `Player` joins the four,
and checks whether a move is allowed.

| Easily confused | |
| --- | --- |
| Roster | Everyone a player owns: board and bench |
| Crew | Only those on the board, with what they wear. That is what fights, and what others can scout |
| Pool | The heroes nobody owns yet. All players draw from it |

| | |
| --- | --- |
| Code | `Roster` in `src/game/roster.hpp` |
| In Unity | There is no class of that name: `match.State.You.Bench` and `match.State.You.Board` |
| More | [Board manager](modules/match-server/board-manager.md) |

## Servers and players

| Word | Meaning |
| --- | --- |
| Match server | Runs matches. In the protocol DS, for dedicated server; to the coordinator, a *node*. [More](modules/match-server/match-server.md) |
| Region | Where a match server stands, such as `eu`. Players choose one |
| Account | One player, for good: name, rating, level, wax |
| Session | An account that is connected, or was a moment ago |
| Party | Up to 4 friends who stay together and queue as one |
| Queue | Where players wait for others to play against |
| Lobby | The people of one match, from before it has a server until it is over. Friends open one with a code; the queue makes one by itself |
| Match | One whole game of eight players, over many rounds |
| Seat | A place in a match, 0 to 7. Bots take those that are empty |
| Ticket | A secret text that lets one player into one match |
| Spectator | Someone who watches a match without playing in it |
| Shared object | Something the coordinator keeps up to date on a player's device, such as their profile or party. [More](modules/coordinator/shared-objects.md) |
| Rating, rank | How well someone plays, as a number and as a name. [More](modules/coordinator/ranking.md) |
| Wax | The currency of an account. Not to be confused with oil |
| Operator | Whoever runs the servers, and bans players or announces maintenance |

## The game

| Word | Meaning |
| --- | --- |
| Hero, unit, creature | A hero can be bought. Creatures appear in loot rounds, or are called by a hero. Unit means any of them |
| Tier | How rare and how expensive a hero is, 1 to 5 |
| Star | A hero's strength, 1 to 3. It rises by merging three equal ones |
| Trait | What heroes have in common, such as Cinder. Several different ones together have an effect. [All of them](heroes-and-items.md#traits) |
| Oil | The money within one match. [More](modules/match-server/economy-manager.md) |
| Shop, reroll | Five heroes on offer; new offers for 2 oil |
| Round | From one preparation to the next |
| Phase | A part of a round: `preparation`, `combat_init`, `combat`, `settlement` |
| Settlement | The end of a round: damage, income, and who is out |
| Loot round | Everyone fights creatures, and then chooses an item; whoever has won gets the better ones to choose from |
| Scouting | Looking at another player's crew |
| Echo | A copy of a player's crew, for the one left over when the number of players is odd. Its owner loses nothing by it |
| Battle | One fight between two crews, or with creatures. A round has up to four; a loot round has one for each player |
| Tick | The smallest step of time in a battle: 50 ms |
| Ward | Absorbs damage before health does |

## Inside the code

| Word | Meaning |
| --- | --- |
| Match runner | Runs one match in real time: its clock, its players. [More](modules/match-server/match-runner.md) |
| Strand | One queue of tasks for each match. They run one after the other, so nothing has to be locked |
| Worker | One of the threads that all matches share |
| Replication | Telling every client what is true now. [More](synchronization.md) |
| `seq` | The number of a message to a player, so that a returning one can say what they saw last |
| `def` | Which kind of hero or item something is: its place in the catalog |
| `uid` | Which one of a player's heroes it is |
| Catalog | The list of all heroes, traits and items, with their numbers |
| Allocation | Finding a match server for a match |
| Drain | A match server finishes its matches, takes no new ones, and stops |
| Void | A match that ended without a result. Ratings stay as they are |
| Journal | A file in which every change is a new line at the end. Profiles and bans are kept that way. [More](modules/coordinator/profiles.md#the-file) |
| Offline plugin | The rules of the game as a library inside the client, to play without a server. [More](modules/client/offline-play.md) |
