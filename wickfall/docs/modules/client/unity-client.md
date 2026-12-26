# Unity client

How the Unity package works inside. To use it in a game, read
[its README](../../../unity/com.wickfall.client/README.md) instead.

| | |
| --- | --- |
| Files | `unity/com.wickfall.client`, version 0.10.0, for Unity 2021.3 or newer |
| Runs on | Unity's main thread, from `Update`. Each connection has two background threads for reading and writing |
| Needs | Newtonsoft.Json, installed with it |
| Tests | `unity_client_build`, `e2e_unity_client`, `e2e_unity_client_service`, `e2e_unity_client_3g`, `unity_client_offline`, see [Tools and tests](../../tools-and-tests.md) |

## Layers

```
 WickfallSession          the component you add to a scene
      │ Poll, every frame
 Session                  stays logged in, joins matches, reconnects
      ├── CoordinatorClient ── SharedObjects
      └── MatchClient                             SpectatorClient
               │ IChannel                              │
   Connection, OfflineChannel or ReplayChannel    Connection
   (a server)  (the native plugin) (a recording)

 Battle ──► BattlePlayback          what to draw in this frame
```

| File in `Runtime/Core` | Purpose |
| --- | --- |
| `Session.cs` | Everything about staying connected |
| `Login.cs` | `ILogin`, with saved tokens or Steam |
| `CoordinatorClient.cs` | Requests to the coordinator, and what it sends |
| `SharedObjects.cs` | A copy of the player's [shared objects](../coordinator/shared-objects.md) |
| `MatchClient.cs` | One seat in one match |
| `SpectatorClient.cs` | Watching someone else's match |
| `IChannel.cs` | What `MatchClient` needs from a connection |
| `Connection.cs` | TCP with or without encryption, one JSON object per line, replies paired by `id`; notices when a link is dead |
| `NetworkSettings.cs` | How patient to be, and when to try again |
| `OfflineChannel.cs` | The same for [offline play](offline-play.md) |
| `Replay.cs`, `ReplayChannel.cs` | A recorded match, and the same for [replays](../../replays.md): it plays the part of the server |
| `ReplayLibrary.cs`, `ReplayDownload.cs` | Replays on the device, and fetching them from the coordinator |
| `BattlePlayback.cs` | Turns events into smooth movement |
| `Messages.cs` | All message names, the same as on the server |
| `CoordinatorMessages.cs`, `MatchMessages.cs`, `BattleEventConverter.cs` | What messages contain, as classes |

| Elsewhere | Purpose |
| --- | --- |
| `Runtime/Unity/WickfallSession.cs` | The only file that needs Unity in the package's own code |
| `Runtime/Plugins/x86_64` | The offline plugin for Windows and Linux |
| `Samples~/Demo`, `Samples~/Steam` | A playable match with a plain interface; login with Steam |

`Runtime/Core` contains no Unity types, so that it can be tested outside of Unity.

## Threads

Background threads only move bytes and parse JSON. Everything else happens inside `Poll`: events are raised
and awaited requests continue on the thread that calls it. So game code never needs locks, but nothing
arrives if `Poll` is not called.

Questions asked before the seat is taken, for example `GetCatalog` in `EnteringMatch`, wait until it is: the
server hangs up on anyone who says something before showing a ticket.

## State

`MatchClient` keeps the latest `MatchState`, `PlayerState` and `ShopState` and puts them together into one
`Snapshot`. `StateChanged` is raised once when all parts of a change are in, not once per message, and
always before the battle or result that belongs to it. If parts of it are still on their way, the old state stays
until all are here.

## Reconnecting

A `Connection` asks for a sign of life after 4 seconds of silence and gives up after 12. `Session` then makes
a new one:

| Lost | What it does |
| --- | --- |
| Coordinator | Logs in again, with pauses from 0.5 to 10 seconds between attempts |
| Match | Connects again, with pauses up to 3 seconds, and sends `ReconnectRequest` with the last `seq`; even if the coordinator says the match is over, because its result may still be waiting |

`Session.Match` stays until the new `MatchClient` takes over its unanswered actions (`TakeOver`). Those are
numbered, so the server carries out each one once. `Session.NetworkChanged` shortens all waiting; the
`WickfallSession` component calls it when the device changes networks or wakes up.

It gives up, with `Stopped`, if the login is refused for good (`update_required`, `banned`, `encryption_required`), or with
`logged_in_elsewhere`: otherwise two devices would push each other out forever. What a game should show meanwhile is in
[Unstable connections](../../unstable-connections.md).

## Playback

`BattlePlayback` has a clock of its own, which follows the server's:

- It glides fighters from cell to cell over `move_ticks`.
- If it is behind or ahead, it runs up to 25% faster or slower. More than 2 seconds behind, it jumps.
- It never goes past what the server has told. If news is late, it stands still (`Waiting`).
- Leaps cross the grid in the same time as a step; `Lift` says how high the fighter is. Creatures are in
  `Fighters` from the start, but not `Alive` until they are summoned.
- It turns the grid so that every player sees their own crew at the near edge. `FromBoard` does the same for
  the preparation phase.

## Errors

A refused request throws a `WickfallException` with the [server's code](../../protocol.md#error-codes). These
come from the client itself:

| Code | Meaning |
| --- | --- |
| `connect_failed`, `connect_timeout` | The server cannot be reached, or takes too long |
| `untrusted_server` | The server's certificate is not the right one. Perhaps the login page of a public Wi-Fi; it is tried again |
| `disconnected` | The connection was lost before the reply came. The request may or may not have been carried out. Actions in a match are not affected: they wait for the next connection |
| `match_over` | The match ended before the action could be sent again |
| `login_failed`, `login_timeout` | Logging in broke down for an unexpected reason, or took more than 45 seconds |
| `offline_plugin_missing` | No plugin for this platform |
| `offline_plugin_outdated` | The plugin has another interface version |
| `offline_start_failed` | The plugin could not start a match |
| `replay` | It has all happened already: actions are not possible in a replay |
| `replay_damaged`, `replay_unknown_format` | The file is broken, or from a newer version of the game |
| `steam_not_running`, `steam_ticket_failed` | From the Steam sample |

## Not verified yet

The scripts have been compiled against stand-ins for Unity's classes, and `Runtime/Core` is tested against
real servers with .NET, encrypted and not. Unity's own implementation of TLS is another one. **Nothing has run in a Unity editor or on a device yet.** Start with the demo and
**Play offline against bots**, which needs no server.

## Changing it

- Use only C# 9 and .NET Standard 2.1 in `Runtime/Core`; the test project checks that.
- **A new message:** see [Changing the protocol](../../protocol.md#changing-the-protocol).
- **Consoles and mobile:** `Connection` uses plain TCP sockets. WebGL has none, and would need another
  `IChannel` as well as WebSocket support on the server.
- **IL2CPP:** if fields arrive empty in a release build, Unity has removed code it thought unused. Keep the
  `Wickfall.Client` assembly with a `link.xml`.
