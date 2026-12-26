# Offline play

A match against seven bots inside the client, with the same rules as on the server.

| | |
| --- | --- |
| Files | `src/offline/offline_match.hpp`, `offline_match.cpp`, `plugin.cpp`, `exports.map`; `OfflineChannel.cs` in the Unity package |
| Runs on | The thread that calls it |
| Uses | The game rules, [command validator](../match-server/command-validator.md), and the messages of the [replication manager](../match-server/replication-manager.md) |
| Tests | `Offline.*` in `tests/offline_test.cpp`; `unity_client_offline` |

## The idea

`OfflineMatch` takes the same requests and gives the same messages as a match server. So the client uses
the same `MatchClient` for both, and the rules exist only once.

| Different from a server | |
| --- | --- |
| Joining | `JoinMatch` needs no ticket; the match is called `offline` |
| Time | Stands still unless `advance` is called. That makes pausing and double speed simple |
| Phases | One call goes at most into the next phase, so none is skipped on a slow device |
| Battles | Told all at once. There is nobody to keep the end secret from |
| Not there | Accounts, rewards, reconnecting, spectators |

## The native interface

Seven C functions, in `plugin.cpp`:

| Function | Purpose |
| --- | --- |
| `wickfall_offline_version()` | Version of this interface, now 5 |
| `wickfall_offline_start(name, seed)` | A new match. The same seed and the same play give the same match; 0 picks one. Null on failure |
| `wickfall_offline_send(match, json)` | One request |
| `wickfall_offline_advance(match, ms)` | Let time pass |
| `wickfall_offline_receive(match)` | The next message, or null. Valid until the next call for this match |
| `wickfall_offline_replay(match, &size)` | The [recording](../../replays.md) as a file, once the match is over; null before. Valid until `stop` |
| `wickfall_offline_stop(match)` | End it and free its memory |

One match may only be used by one thread at a time; several matches are independent. Texts are UTF-8. No
exception ever leaves the plugin.

## Building it

The package contains the plugin for 64-bit Windows and Linux. **After every change to the rules, build it
again**, or offline matches keep playing by the old ones. It needs only CMake and a compiler.

On the platform it is for:

```sh
cmake -S . -B build-plugin -DWICKFALL_PLUGIN_ONLY=ON
cmake --build build-plugin --target unity_plugin      # builds it and copies it into the package
```

For Windows, on Linux, with the MinGW-w64 compiler:

```sh
cmake -S . -B build-windows -DWICKFALL_PLUGIN_ONLY=ON -DCMAKE_SYSTEM_NAME=Windows \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix
cmake --build build-windows --target unity_plugin
```

| Platform | State |
| --- | --- |
| Linux, 64-bit | Included and tested |
| Windows, 64-bit | Included. Tested under Wine only |
| macOS, Android | Not built yet. The library has to go into a folder for that platform, instead of `x86_64` |
| iOS | Not built yet. Needs a static library; `OfflineChannel.cs` is prepared for it |
| WebGL | Not planned |

## Changing it

Raise the version in `plugin.cpp` **and** in `OfflineChannel.cs` when you change these functions, or change
messages in a way older clients cannot cope with. Otherwise an outdated plugin fails in confusing ways,
instead of with `offline_plugin_outdated`.
