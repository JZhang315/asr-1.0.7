# Unstable connections

What happens when players are on 3G, in a tunnel, or walking out of their Wi-Fi, and what your game
should do about it. In short: **the package deals with the connection, your game shows that it knows.**

- [What the player gets](#what-the-player-gets)
- [What can go wrong, and who deals with it](#what-can-go-wrong-and-who-deals-with-it)
- [What your game should do](#what-your-game-should-do)
- [Errors](#errors)
- [Settings](#settings)
- [Tests](#tests)
- [Limits](#limits)

## What the player gets

- **Nothing they do is lost or done twice.** A purchase whose answer got lost is neither repeated nor
  forgotten.
- **They return by themselves**, to the same match, with everything they missed.
- **They always learn how it ended**, even if they were away when it did.
- **They keep their party, lobby and place in the queue** for a while.

Measured on an emulated 3G network at normal speed, with the default settings:

| Situation | Result |
| --- | --- |
| 200 ms there and back, 2% of packets lost | An action takes 0.2 s, 95% under 0.65 s, at worst 0.9 s |
| 400 ms there and back, 5% lost, 384 kbit/s | An action takes 0.4 s, 95% under 2.2 s, at worst 3.7 s |
| No service for 5 to 8 s | Everything arrives late; the connection survives |
| No service for 16 to 32 s | Noticed after about 11 s; back in the match 1 s after service returns |
| New address, as from Wi-Fi to mobile data | Back in the match after 4.4 s |
| Battles on either network | Did not stand still in 36 battles |

This was measured without encryption, which adds one round trip to every new connection, or two for old systems.

## What can go wrong, and who deals with it

| Problem | Noticed by | What happens |
| --- | --- | --- |
| The link dies silently | Client: nothing heard for 4 s, so it asks; nothing for 12 s, so it gives up | A new connection, at once and then with growing pauses |
| The phone changes networks or wakes up | `WickfallSession` | The same, but after 3 s instead of 12 |
| An action gets no answer | Client | It keeps the action and sends it again on the next connection. The server [carries it out once](protocol.md#actions-that-count-once) |
| An action arrives after its round | Match server | `too_late`, because the shop is a different one by then |
| Parts of a new state arrive one by one | Client | It keeps showing the old state until the new one is complete |
| A purchase meets another offer than the player saw | Match server | `offer_changed`, instead of buying that |
| An old connection comes to life after a new one was made | Both servers | `superseded`: the newer one stays |
| The match ends while the player is away | Match server keeps the result for 3 minutes, coordinator the rewards for 10 | The player gets both on their return, once. The client keeps trying to reach the match server until 4 attempts in a row have failed although the coordinator could be reached |
| Someone else answers, such as the login page of a public Wi-Fi | Client, if the game is [encrypted](going-live.md#encryption) | It says nothing to them, reports `untrusted_server`, and tries again |
| The player is offline while in the queue | Coordinator | Their place is kept for 15 s, but no match starts without them |
| The player is offline when a match starts | Match server | It waits 15 s, then starts. The seat stays theirs |
| The player is gone for long | | Their units keep fighting and they earn income, but nobody buys for them |

## What your game should do

With a `WickfallSession` in the scene there are only three things left.

**1. Show the state of the connection.** Without a sign, players think the game is broken, or tap again:

```csharp
session.LinksChanged += () =>
{
    reconnectingSign.SetActive(session.MatchLink == LinkState.Lost ||
                               session.Match == null && session.CoordinatorLink == LinkState.Lost);
};
```

`LinkState` is `Off`, `Connecting`, `Connected` or `Lost`. `session.LastProblem` says why the last attempt
failed. `match.LatencyMs` is good for a signal symbol.

**2. Leave the match on the screen.** While the connection is lost, `session.Match` stays, with its last
state, and accepts actions; `UnansweredActions` counts those that are waiting. `EnteringMatch` is raised
again on return, with a new `MatchClient`. Subscribe as usual, but do not clear the screen:

```csharp
session.EnteringMatch += match =>
{
    if (!match.IsReturning) ClearScreen();
    match.StateChanged += Redraw;
    match.BattleStarted += battle => playback = new BattlePlayback(battle);
    match.RoundSettled += ShowIncome;      // also for rounds that ended meanwhile, each once
};
```

**3. Count down with `match.TimeToActMs`** during preparation, not with `PhaseLeftMs`. It leaves out the
time a request needs to reach the server, so nobody loses their last move at "1 second left".

Do **not** build your own retries around `Buy`, `Reroll` and the others. A task that takes long is still
waiting for the connection, and will complete.

## Errors

`WickfallException.IsTemporary` separates the network's fault from the player's:

| Exception | Show |
| --- | --- |
| `IsTemporary` | "That did not get through. Try again in a moment." |
| `too_late` | "Too late: that round is over." |
| `offer_changed` | "That offer has just changed." |
| `match_over` | Nothing; the result follows |
| Everything else | What is wrong, such as `not_enough_oil` |

Requests to the **coordinator**, such as joining a party, are not repeated by themselves. If one fails with
`disconnected`, it may still have been carried out. Look at `Party`, `Lobby` and `Queue` after the next
`LoggedIn`, and ask again only if it was not.

`Session.Stopped` means that there will be no more attempts: the login was refused for good, or the
account is in use on another device. Every other problem is retried without end.

## Settings

Override `CreateNetworkSettings` in `WickfallSession`:

| `NetworkSettings` | Default | Meaning |
| --- | --- | --- |
| `AskAfterSeconds` | 4 | Nothing heard for this long: ask for a sign of life |
| `LostAfterSeconds` | 12 | Still nothing: give the connection up. Must stay below the server's 40 |
| `LostAfterChangeSeconds` | 3 | The same after the device has changed networks |
| `FirstAnswerSeconds` | 5 | For a new connection. Grows by half with each failure, up to `LostAfterSeconds` |
| `FirstRetrySeconds` | 0.5 | Pause between attempts. Doubles with each failure |
| `LongestRetrySeconds`, `LongestMatchRetrySeconds` | 10, 3 | And its limit |

Shorter times mean a quicker return after a real loss, but also more needless reconnects on a network that
is only slow. A 3G link can be silent for several seconds and then go on.

On the servers: `--session-grace-ms`, `--queue-grace-ms`
([coordinator](modules/coordinator/coordinator.md#options)), and `--join-ms`, `--battle-lead-ms`
([match server](modules/match-server/match-server.md#options)). If battles stand still for your players,
raise `--battle-lead-ms`: a battle then arrives longer before it is shown, and its end can be known that
much earlier.

## Tests

- `weak_signal` in `tests/e2e.py` plays through lost answers, repeats and stragglers one by one.
- `unity_client_3g` puts a random mix of stalls, silent cuts, resets and blackouts between the Unity package
  and the servers. It checks each round's bill to the last oil, and that every result comes once.

The tests have been tested, too: with any one of the server's ten safeguards taken out, at least one of
`weak_signal`, `reconnect` and `same_name` fails.

## Limits

- Measured with emulated networks on Linux, not with real phones or a real mobile network.
- The parts that need Unity (`internetReachability`, waking up) are compiled, but have not run on a device.
- A match does not pause for anyone.
- Spectators are not reconnected by themselves. After `Disconnected`, connect again with the same pass.
- With `--auth dev`, if the very first login is cut off before its answer arrives, the token is lost and the
  next login makes a second account. This cannot happen with Steam.
