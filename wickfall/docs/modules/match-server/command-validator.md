# Command validator

Turns what a client sends into a well-formed command, or refuses it.

| | |
| --- | --- |
| Files | `src/matchserver/command_validator.hpp`, `command_validator.cpp` |
| Runs on | The network thread, before a request costs a worker anything |
| Used by | [Session manager](session-manager.md), [offline play](../client/offline-play.md) |
| Tests | `Commands.*` in `tests/services_test.cpp`; `hostile` in `tests/e2e.py` |

## Two steps

| Step | Question | Where | Refused with |
| --- | --- | --- | --- |
| 1 | Is it well formed? | `parseCommand` | `bad_request`, `unknown_message` |
| 2 | Is it allowed right now? | `Match::act`, then `Player` | `wrong_phase`, `not_enough_oil`, `bench_full`, … |

The first step needs nothing but the message. The second needs the match, so it runs on the match's
strand. The rules can rely on the first: slots, seats and cells are always within range.

## Interface

```cpp
std::variant<Command, std::string_view> parseCommand(std::string_view type, const json::object& m);
```

It returns a `Command` or an error code. A command is one of:

| Command | From |
| --- | --- |
| `ActionRequest` | `BuyHero`, `SellHero`, `MoveHero`, `RerollShop`, `UpgradeLevel`, `ChooseItem`, `EquipItem`, `LockShop`, `SetReady` |
| `ScoutRequest` | `ScoutPlayer` |
| `WatchRequest` | `WatchPlayer`, `StopWatching` |
| `StateRequest` | `StateRequest` |

An `ActionRequest` is an `Action` with its number and round, see
[Actions that count once](../../protocol.md#actions-that-count-once).

## What may be done when

`Match::act` freezes the board outside preparation:

| Action | Preparation | Other phases |
| --- | --- | --- |
| Buy, reroll, buy XP, lock the shop, choose an item | Yes | Yes |
| Sell or move a unit on the bench, or change its item | Yes | Yes, but not onto the board |
| Sell or move a unit on the board, or change its item | Yes | No |
| Ready | Yes | No |

A player who is out can do none of these, but can still scout and watch.

## Changing it

To add an action:

1. Add the message, see [Changing the protocol](../../protocol.md#changing-the-protocol).
2. Add it to `ActionType`, with its fields in `Action`.
3. Read it in `parseCommand`. Check every field with `getInt` and the like, with limits.
4. Decide in `Match::act` when it is allowed, and carry it out in `Player`.
5. Add it to `Match.RandomActionsNeverBreakInvariants` in `tests/match_test.cpp`, which tries random
   actions by the thousand.

A rule belongs in step 4, never in step 3: bots call `Match::act` directly.
