# Module: proto

Purpose: the wire format shared with the C# client. Pure functions over byte vectors; no I/O.
Directory: `server/src/proto/`. The authoritative description of each message is
[protocol.md](../protocol.md).

| File | Content |
|---|---|
| `ByteStream.h` | `ByteWriter` (`u8/u16/u32/u64/i32/f32/str/bytes/patchU16`), `ByteReader` (same getters, `ok()`, `remaining()`) |
| `MsgId.h` | `MsgId` (incl. `C2S_ReadyReq = 33`, `S2C_RoomReady = 34`), `Result`, `PlayerState`, `KickReason`, `RoomPhase`, `InputCmd`, `UnitType`, unit flag bits, `BattleEventType`, `BattleEndReason`, constants, `toString` |
| `Messages.h/.cpp` | one struct per message, `encode`/`decode` pairs, `makeFrame`, `pack`, `idOf`, `FrameParser` |

## Conventions

* Little-endian everywhere; strings are `u16` length + UTF-8.
* Decoding never throws: `ByteReader` flips `ok_` on the first over-read; `decode` returns `r.ok()`.
* **Optional trailing fields** are read with `r.remaining() >= n` before the getter. `PingMsg`
  does this for `lastRttMs`: a 4-byte legacy body decodes with `lastRttMs = 0`, a 6-byte body carries
  the client's measured RTT. Use the same pattern when appending a field to an existing message so
  old clients keep working; never insert fields in the middle.
* Vectors are prefixed by `u8` (players) or `u16` (units) counts; `RoomPlayerInfo` ends with the
  `u8 ready` flag added for the ready-up phase.
* `pack(m)` returns a complete frame for `Connection::send`. Bodies are capped at `kMaxBodySize`
  (65535); the largest real message is a snapshot of about 700 bytes.

## FrameParser

`consume(buf, fn, err)` loops while 4 header bytes are available, rejects `id == 0`, stops on an
incomplete body, calls `fn(id, body, len)` for complete frames, erases consumed bytes once at the end.

## Threading contract

Value-based and reentrant; `pack` runs concurrently on battle workers, the lobby strand and I/O threads.

## Adding a message

1. Add the id to `MsgId` (and `client/ArenaClient/Protocol/MsgId.cs`).
2. Add the struct, `encode`/`decode`/`idOf`, and a `toString(MsgId)` case in `Messages.h/.cpp`.
3. Route it in `GameSession::handleFrame` (C2S) or send it with `session->sendMsg(m)` (S2C).
4. Mirror it in `Messages.cs`, add a row to `protocol.md`, a round-trip in `server/tests/ProtoTests.cpp`
   and in the C# `selftest`.

## Versioning

`LoginReq.clientVersion` must equal 1 (`VersionMismatch` otherwise). Appending optional trailing
fields (as with `Ping`) is backward compatible; anything else needs a new message id or a version bump.
