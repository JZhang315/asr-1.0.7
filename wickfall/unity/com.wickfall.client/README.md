# Wickfall Client for Unity

For Unity 2021.3 or newer. Desktop and mobile; not WebGL, which has no TCP sockets.

## Try it

1. Start the servers as described in the main README.
2. In Unity: Window > Package Manager > + > Add package from disk, and pick this
   folder's `package.json`.
3. On the package's page, import the **Playable demo** sample.
4. In an empty scene, add `WickfallDemo` to an empty GameObject and press Play.

To play against yourself, run a second copy with a different **Account Slot** on the
`WickfallSession` component; otherwise both use the same account.

## Use it

Add a `WickfallSession` component to your first scene. It logs in, takes the
player's seat whenever they get a match, and reconnects when a link drops.

```csharp
Session session = GetComponent<WickfallSession>().Session;

session.EnteringMatch += match =>   // also after a reconnect
{
    match.StateChanged  += state => Redraw(state);
    match.BattleStarted += battle => playback = new BattlePlayback(battle);
    match.RoundSettled  += settlement => ShowIncome(settlement);
    match.Finished      += result => ShowStandings(result);
};
session.Start("Ann");               // the name is only used for a new account

await session.Coordinator.EnterQueue("local");   // once logged in
await session.Match.Buy(0);
```

- **The server decides.** A request changes the state or throws a
  `WickfallException` with a `Code` such as `not_enough_oil`. When it completes, the
  new state is already there.
- **All clients of a match stay in step** by themselves, if you follow the next two points. The guide
  *Synchronization* in the servers' `docs` folder explains how.
- **Draw from state, not from events.** `match.State` and `session.Coordinator.Party`,
  `.Lobby`, `.Queue`, `.Match` and `.Profile` are always current.
- **Battles** arrive a few seconds at a time, and the `Battle` you were given grows by
  itself. Call `playback.Advance(Time.deltaTime)` every frame and draw each fighter at
  its `X` and `Y`, which move smoothly from cell to cell, with a health bar at
  `ShownHp`. Playback keeps in step with the server: it plays up to 25% faster or
  slower to make up for delays, and stands still rather than guess if news is late.
- **Attacks that land on time:** `playback.Upcoming(0.2f)` lists what is about to
  happen and how far along it is, so a swing or a shot can start before the hit.
  `playback.Happened` is for effects and sounds at the moment itself.
- Use `BattlePlayback.FromBoard` to draw the preparation phase the same way round.
- **Dropped connections** repair themselves, on mobile networks down to 3G. `EnteringMatch`
  is raised again with the new connection (`match.IsReturning`), and `RoundSettled` also
  for rounds that ended meanwhile, so nothing is missed; if the match is over by then,
  `Finished` follows. What the player did in between is carried out then, exactly once.
- **Show that you know:** `session.LinksChanged`, `MatchLink` and `CoordinatorLink` are for
  a "reconnecting" sign. During preparation, count down with `match.TimeToActMs`, which
  allows for a slow connection. `WickfallException.IsTemporary` tells the network's fault
  from the player's. More in the guide *Unstable connections* in the servers' `docs` folder.
- **Buffs and debuffs** are in `playback.StatusesOf(fighter)`.
- **Items:** after a loot round `state.You.Choices` is not empty: show them and call
  `match.ChooseItem(slot)`. `match.EquipItem(item.Id, hero.Uid)` hands an item from
  `state.You.Items` to a hero.
- **Texts:** `match.GetCatalog()` has all heroes, traits and items. It is downloaded only if it
  has changed. `ability.Describe(star, catalog)` puts an ability into words.
- Everything runs on the main thread, from `Update`.

To watch battles that are not the player's own:

```csharp
match.WatchedBattleStarted += battle => playback = new BattlePlayback(battle);
await match.Watch(seat);                                    // another player in this match

SpectatorPass pass = await session.Coordinator.Spectate(account);   // someone else's match
// If `Disconnected` is raised before `Finished`, connect again with the same pass.
SpectatorClient spectator = await SpectatorClient.Connect(pass);
spectator.BattleStarted += battle => playback = new BattlePlayback(battle);
Task joined = spectator.Join(pass.Ticket);                  // and call spectator.Poll() in Update
```

## Offline play

```csharp
MatchClient match = MatchClient.StartOffline("Ann");   // against seven bots
match.StateChanged += state => Redraw(state);          // events and requests as usual
Task joined = match.Join();                            // and call match.Poll() in Update
match.TimeScale = 0;                                   // pause; 2 is double speed
```

No server or account is involved, and there are no rewards. The rules come from a
native plugin in `Runtime/Plugins`, included for 64-bit Windows and Linux. For macOS,
iOS and Android it has to be built first, see the main README; until then
`StartOffline` throws `offline_plugin_missing` and online play is unaffected. When you
change the rules on the server, rebuild the plugin too.

## In a published game

- Tick **Encrypted** on `WickfallSession`, and give the coordinator a certificate for your host. Nobody can then listen,
  or pose as your server.
- Raise **Build** with every release. `Stopped` with `update_required` means that this one is too old.
- `session.Coordinator.Service` has the notice of your operators and the time until maintenance;
  `ServiceChanged` tells when that changes. Queueing then fails with `maintenance`.
- `Stopped` with `banned`: `session.Ban` has the reason and until when.
- `session.Coordinator.Report(account, match, ReportReasons.Cheating, "Look at round 7")` tells your operators about
  someone from the same match.

## Replays

```csharp
Replay replay = await session.GetReplay(session.Coordinator.Profile.Recent[0].Match);
MatchClient match = MatchClient.StartReplay(replay, replay.Info.SeatOf(session.Coordinator.Account));
```

From here it is like an offline match: subscribe, `Join`, `Poll`, and set `TimeScale`. On top of that,
`match.Replay` jumps to any moment or round and changes seats, and `match.Jumped` tells you
to clear the screen. Every match is saved on the device when it is over, about 150 KB, and
`session.Replays.List()` shows what is there, also without a connection. To save mobile data,
untick **Save Replays** on the `WickfallSession` component. More in the guide *Replays* in the servers'
`docs` folder.

## Steam login

1. Add [Steamworks.NET](https://steamworks.github.io/) and its `SteamManager` script to
   the project, with your app id.
2. Import this package's **Steam login** sample and use `SteamWickfallSession` in place
   of `WickfallSession`.
3. Start the coordinator with `--auth steam` as described in the main README.

A new ticket is requested for every login, including automatic reconnects, and nothing
is stored on the device. The publisher key belongs on the server only.

For any other kind of login, implement `ILogin` and override
`WickfallSession.CreateLogin`.

## Layout

| Folder | Contents |
| --- | --- |
| `Runtime/Core` | Networking, state and playback. No Unity types, so it can be tested outside Unity |
| `Runtime/Plugins` | The rules engine for offline play |
| `Runtime/Unity` | The `WickfallSession` component |
| `Samples~/Demo` | A playable match with a plain interface |
| `Samples~/Steam` | Login with Steam |

Without Steam, the login token is kept in PlayerPrefs, which is not encrypted. That is
meant for development.
