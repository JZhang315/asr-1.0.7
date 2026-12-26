# Synchronizing the clients of a match

How eight players see the same match at the same time, what the servers and the Unity package do for that, and what your
game has to do.

- [The idea](#the-idea)
- [One round](#one-round)
- [What keeps what in step](#what-keeps-what-in-step)
- [How close it is](#how-close-it-is)
- [In Unity](#in-unity)
- [In a client of your own](#in-a-client-of-your-own)
- [Mistakes that pull clients apart](#mistakes-that-pull-clients-apart)
- [When two clients differ](#when-two-clients-differ)
- [Settings](#settings)
- [Synchronizing something new](#synchronizing-something-new)

## The idea

**Clients are never synchronized with each other, only with the match server.** They do not know of each other's connections,
and none of them decides anything.

```
                    MATCH SERVER
          one state, one clock, one queue of requests
            │ state          │ state          │ state
            ▼                ▼                ▼
        Client A         Client B         Client C  ...
        only shows       only shows       only shows
```

Three things follow from that:

1. **State, not commands.** The server sends what is true now, complete. A client replaces what it had. Whoever misses something, is
   right again with the next message.
2. **One clock.** Only the server ends a phase. Clients count down for the player to see, and nothing happens when they
   reach zero.
3. **Battles are recordings.** The server [works out the whole battle](modules/match-server/combat-engine.md) before it begins, and tells
   everyone the same events with the same times. Clients play them back; they never work out a battle themselves. So
   it does not matter that devices calculate differently or drop frames.

## One round

```
 server     │ preparation     │ combat_init │ combat                                │ settlement │ preparation
            │ 30 s, or until  │ 2 s         │ as long as the longest battle         │ 4 s        │
            │ all are ready   │             │ of this round                         │            │
            ▲                 ▲             ▲         ▲         ▲         ▲         ▲            ▲
 told to    MatchState        MatchState    MatchState└─────────┴─────────┘         MatchState   MatchState
 everyone   PlayerState       with the      CombatStart    CombatEvent              RoundResult  ...
 at once    ShopState         opponent                 every 3 s, 1 s ahead
```

At every line the match tells all its players in one go, one after the other without a pause. Combat lasts as long as the
longest of the round's battles, so everyone enters the next phase together, also those whose own battle was short.

A match begins when everyone has joined, or after 15 seconds without the rest. Who comes later gets the whole state, and
the battle from where it is.

## What keeps what in step

| What | How | Where |
| --- | --- | --- |
| Round and phase | `MatchState` to all at once | `enterPhase` in the [match runner](modules/match-server/match-runner.md) |
| Countdown | `ends_in_ms`, the time left when it was sent. The client takes off how long the message was under way (half of the round trip) | `PhaseLeftMs` |
| Last moment to act | The same, less the way back to the server | `TimeToActMs` |
| A player's own crew, oil, shop | `PlayerState` and `ShopState` whenever they change. `follows` says which parts belong together, so that nobody sees a new round with the old shop | `State` |
| The other players' health, level, place | `players` in `MatchState`, at the beginning of every phase. What they do in between is not told; [scouting](protocol.md#watching) shows it | `State.Players` |
| The [heroes that all players share](modules/match-server/hero-pool-manager.md) | A hero on offer in one shop is out of the pool, so no two players can be after the same copy, and a purchase never fails because someone was faster. Shops are filled one after the other: all requests of a match wait in one queue | The match's strand |
| Requests on a bad connection | Numbered, so that each [counts once](protocol.md#actions-that-count-once) and only in the round it was meant for | `Buy` and all others |
| Battles | The same list of events for everyone, each with its tick (50 ms). Every piece says where the battle is now (`elapsed_ms`) | `BattlePlayback` |
| After a lost connection | The whole state, the round results that were missed, and the battle so far | [Unstable connections](unstable-connections.md) |
| The end | The same `MatchResult` to all; whoever is away gets it for 3 more minutes | `Finished` |

**How a battle stays in step.** `BattlePlayback` has a clock of its own. With every piece it compares it with the server's. A
little behind or ahead, it runs up to 25% faster or slower until it is right again; more than 2 seconds behind, it jumps.
It never goes past what the server has told: if news is late, it stands still for a moment instead of guessing.

## How close it is

Measured in one match at normal speed, with four clients on connections of different length, all of them watching the same
battles:

| Connection, one way | Hears of a new phase | Countdown, compared with the fastest | Battle, compared with the fastest |
| --- | --- | --- | --- |
| 10 ms | First | | |
| 60 ms | 57 ms later | Within 9 ms | 50 ms behind |
| 200 ms | 0.2 s later | Within 27 ms | 0.2 s behind |
| 450 ms, a bad 3G | 0.5 s later | Within 35 ms | 0.45 s behind |

(Countdown: for 95% of the time.) All battles were the same on all four, event for event, and none ever stood still.

So a player sees everything later by the time that messages need to reach them, no more. That is on purpose for
battles: they end just when the news of the next phase arrives. Nobody can notice it, unless two devices lie side by side,
and nobody gains by it, because nothing can be done to a battle any more.

What does matter is the end of preparation, the only moment when time runs out for someone. Show `TimeToActMs` there, and a slow
connection does not cost the player their last move.

## In Unity

With `WickfallSession`, [the package](../unity/com.wickfall.client/README.md) does all of the above. This is what is left:

```csharp
session.EnteringMatch += match =>                       // also after a lost connection
{
    match.StateChanged  += state => Redraw(state);      // round, phase, crew, shop, players: draw what it says
    match.BattleStarted += battle => playback = new BattlePlayback(battle);
    match.RoundSettled  += settlement => ShowIncome(settlement);
    match.Finished      += result => ShowStandings(result);
};
```

```csharp
void Update()                                           // every frame
{
    playback?.Advance(Time.deltaTime);
    MatchClient match = session.Match;
    if (match?.State == null) return;
    bool canAct = match.State.Phase == Phases.Preparation;
    ShowCountdown(canAct ? match.TimeToActMs : match.PhaseLeftMs);
}
```

- Change scenes, music and buttons when `StateChanged` brings a new `Phase`, never when the countdown reaches zero.
- After `Buy` and the like, wait for the answer: the new state is there when the `await` returns. Show at most that the tap was
  noticed.
- Effects and sounds of a battle belong to `playback.Happened`, which comes at the right tick.

## In a client of your own

The messages are in the [protocol](protocol.md#state). In short:

1. Keep the last `MatchState`, `PlayerState` and `ShopState`. Replace each as a whole. Wait for as many parts as `follows` says
   before you show any of them.
2. Measure the round trip with `Ping`. Set the countdown to `ends_in_ms` minus half of it, and let it run on your own clock.
   Never compare clocks: the one of a phone can be wrong by minutes.
3. On `CombatStart`, begin the playback at `elapsed_ms`, and advance it by the time between frames. Do not go past `known_ticks`.
   With each `CombatEvent`, add the events, and correct your clock gently towards its `elapsed_ms`.
4. Change nothing before the server has said so.
5. Remember the last `seq`, and send it as `last_seq` when you [reconnect](protocol.md#reconnecting).

## Mistakes that pull clients apart

| Mistake | What happens |
| --- | --- |
| Starting the next phase when your own countdown is at zero | The client is ahead of the match, by a different time on every device |
| Taking the oil before the server has answered | A refused purchase has to be undone, and looks like a bug |
| Working out hits, damage or the winner on the device | Two players see different battles |
| Applying the difference to a state instead of replacing it | One lost message, and it stays wrong |
| Sending the time of the device | Clocks of phones differ |
| Moving fighters with physics or a NavMesh | They arrive at other times than the events say. Take `X`, `Y` and `Lift` |
| Slowing the game down with `Time.timeScale` in an online match | The playback falls behind, and has to jump. `match.TimeScale` is for offline matches and [replays](replays.md) |
| Calling `Poll` or `Advance` only while a window is visible | Everything arrives at once later. `WickfallSession` polls all the time |

## When two clients differ

1. **See for yourself:** run two copies of the demo with different **Account Slot**, and let one watch the other's battles.
2. **Compare what they were told,** not what they show: log `State.Round`, `State.Phase` and `State.Seq` in `StateChanged`. `Seq` counts for each
   player separately, so only the first two have to be the same.
3. **Compare the battle:** the list `battle.Events` has to be the same for both, once `battle.Complete` is true. If it is, the difference is in
   the drawing.
4. **Watch the [replay](replays.md)** of the match, from both seats.
5. `match.Refresh()` asks for the whole state again. If that repairs something, a message was handled wrongly: please look for the cause.

The tests `state_updates`, `battle_streaming`, `reconnect` and `spectators` check the server's part of this, and `unity_client_offline`
and `e2e_unity_client_3g` the client's, see [Tools and tests](tools-and-tests.md).

## Settings

Options of the [match server](modules/match-server/match-server.md#options):

| Option | Effect |
| --- | --- |
| `--battle-lead-ms` | How long before it is needed a piece of a battle is sent. More helps players on worse connections; but a modified client knows that much earlier what happens |
| `--battle-chunk-ms` | Length of the pieces. Shorter ones correct the playback more often, and cost more messages |
| `--join-ms` | How long a match waits for everyone at the beginning |

## Synchronizing something new

For example emotes, or a crew's appearance:

- **Something that lasts,** such as a chosen banner: make it part of the state, in `writePlayers` in `game_json.cpp`. Then it reaches
  everyone with the next phase, and also those who come back later.
- **Something that passes,** such as an emote: a new request, and a new message that the match sends to all. Whoever is away misses it, and that is fine.
- **Never** from client to client, and never something that a player could gain by lying about.

The steps are in [Changing the protocol](protocol.md#changing-the-protocol).
