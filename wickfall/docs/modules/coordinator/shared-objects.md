# Shared objects

Keeps clients informed about everything lasting: their profile, party, lobby and place in the queue.

| | |
| --- | --- |
| Files | `src/coordinator/shared_objects.hpp`, `shared_objects.cpp` |
| Runs on | The coordinator's thread |
| Used by | [Coordinator core](coordinator.md) |
| On the client | `SharedObjects.cs`, see [Unity client](../client/unity-client.md) |
| Tests | `SharedObjects.*` in `tests/services_test.cpp` |

## The idea

The coordinator only ever says what is true now, and for whom:

```cpp
objects_.share("party", code, data, {ann, bob});
```

The cache works out who needs to hear what:

| Account | Gets |
| --- | --- |
| New in the audience | The whole object |
| In it before and after | The object, if its data has changed; otherwise nothing |
| No longer in the audience | `SharedObjectRemoved` |

So there is no code that sends "Bob joined the party" to the right people, and none that can forget
someone. Calling `share` once too often costs nothing.

## Interface

| Function | Purpose |
| --- | --- |
| `share(type, id, data, audience)` | Create or update |
| `destroy(type, id)` | Remove it for everyone |
| `everythingFor(account)` | The `SharedObjects` message sent at login |

## Guarantees

- An object's `version` rises with every change. A client that ignores older versions can never go
  back in time.
- Changes are sent before the reply to the request that caused them.
- After a login the client has exactly the objects it should have, whatever it missed.

The `data` of each type is described in the [protocol](../../protocol.md#shared-objects).

## Good to know

- Data is always sent whole. Keep objects small; a full profile is about 2 KB.
- A profile is shared only while its owner has a session. Other players' profiles are looked up with
  `ProfileRequest`.

## Changing it

To add a type, say `inventory`: write a function that describes it, like `shareProfile` in
`coordinator.cpp`, and call it whenever the inventory changes and in `finishLogin`. On the client, add
a class for the data and read it with `Objects.Get<Inventory>("inventory")`. No new message is needed.
