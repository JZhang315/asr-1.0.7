# Parties and lobbies

Groups of players with a code to join them.

| | |
| --- | --- |
| Files | `src/coordinator/group_manager.hpp`, `group_manager.cpp` |
| Runs on | The coordinator's thread. Bookkeeping only, no networking |
| Used by | [Coordinator core](coordinator.md) |
| Tests | `GroupManager.*` in `tests/services_test.cpp`; `party` and `lobby` in `tests/e2e.py` |

## Two kinds of group

| | Party | Lobby |
| --- | --- | --- |
| Is | Friends who stay together | The players of one match |
| Size | Up to 4 | Up to 8 |
| Lives | Until everyone has left | Until its match is over |
| Created by | A player | A player, or the matchmaker for every group it finds |
| Has besides its members | | `region`, `state`, `matchmade` |

Both are a `GroupManager` with a different capacity. An account is in at most one group of each
kind. The first member leads; when they go, the next one takes over, and an empty group disappears.
Codes are 8 random hexadecimal digits.

## States of a lobby

```
 open ── StartLobby ──► starting ── server found ──► playing ── result, or void ──► gone
                           ▲
 matchmaker ───────────────┘
```

Players can only join or leave while it is `open`. A lobby made by the matchmaker is never open, and
its code admits nobody.

## Interface

| Function | Purpose |
| --- | --- |
| `create(members, region)` | A new group with a fresh code |
| `find(code)`, `of(account)` | Look one up, or null |
| `fits(group, more)`, `add(code, members)` | Check for room, then add |
| `remove(account)` | Returns the group as it is afterwards, perhaps without members |
| `disband(code)` | Remove it with everyone in it |
| `createMatchmade`, `setState` | Lobbies only |

The managers only keep the books. The rules around them, such as who may start or that a queued
party cannot take in anyone, are in the [coordinator core](coordinator.md).

## Good to know

- The coordinator keeps groups in memory. They are lost when it restarts; matches are not.
- Pointers from `find` and `of` are valid until the group changes. Copy the code before calling
  something that may remove the group, as `startMatch(std::string(lobby.code))` does.

## Changing it

The sizes are in the constructors of `PartyManager` and `LobbyManager`. A match has eight seats, so a
lobby cannot be larger without changing the game rules as well.
