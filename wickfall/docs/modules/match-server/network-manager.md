# Network manager

Sends and receives messages. The same code serves both kinds of server.

| | |
| --- | --- |
| Files | `src/net/line_conn.hpp`, `line_conn.cpp`; `src/matchserver/player_link.hpp`; helpers in `src/net`, listed below |
| Runs on | The network thread only |
| Used by | [Coordinator core](../coordinator/coordinator.md), [server allocation](../coordinator/server-allocation.md), [match server process](match-server.md), [session manager](session-manager.md) |
| Tests | `hostile` and `encryption` in `tests/e2e.py`; `TlsTest.*`, `AddressGuard.*` and `JsonWriter.*` in `tests/services_test.cpp` |

## LineConn: one connection

| Function | Purpose |
| --- | --- |
| `start(onMessage, onClose)` | Begin reading. `onClose` is called exactly once, always later, never from within another call |
| `send(message)`, `sendLine(line)` | Queue something to send |
| `close()` | Hang up now |
| `closeAfterFlush()` | Take no more input, deliver what is queued, then hang up |
| `setIdleLimit(seconds)` | How long the other side may be silent |
| `encrypt(tls, host)` | For the side that dials: encrypt, and check the other one's certificate |

What it takes care of:

- **Framing.** One JSON object per line.
- **Few system calls.** Everything sent in the same turn leaves in one write. Idle timers are not
  touched for every message.
- **Little memory.** Waiting connections share one read buffer.
- **Last words arrive.** Closing a socket with unread input makes the system throw away what was just
  sent. `closeAfterFlush` therefore keeps reading until the other side hangs up, for up to 5 seconds.

- **Encryption.** Given a `TlsServer`, a connection finds out by its first byte whether the other side wants to encrypt:
  TLS begins with 22, a message with `{`. OpenSSL works directly on the socket and gives its buffers back
  whenever a connection is idle, so an encrypted one costs about 11 KB.

`Origin` says which running client a connection comes from and which of its connections is the newer one, so that
a straggler can be told from a return.

`Listener` accepts connections. If that fails, usually because there are no file descriptors left, it
tries again after 200 ms.

## Limits

| `LineConn::Limits` | Clients | Between servers |
| --- | --- | --- |
| `maxLine` | 4096 bytes; 8192 at the coordinator, for Steam tickets | 1 MiB |
| `maxQueuedBytes` | 1 MiB; a client that reads more slowly than that is dropped | 16 MiB |
| `messagesPerSecond`, `burst` | 40 and 80 | No limit |
| `idle` | 40 seconds; clients ask for a sign of life far more often | 10 seconds |

`AddressGuard` limits how many connections one address may have that have not said who they are. It hands out a pass for
each, which is given back when they log in or show a ticket. A whole /64 of IPv6 addresses counts as one.

Whenever a client is dropped for breaking a limit other than silence, its address and the reason are
logged.

## PlayerLink: from a worker to a connection

Matches run on workers, connections on the network thread. A `PlayerLink` is the only way across:

1. The match writes messages into the link, on its strand.
2. `flush` hands all of them over with a single wake-up of the network thread.
3. If the connection is gone by then, nothing happens.

`MatchRunner` calls `flush` after every task, so the code in between never has to think about it.

## Helpers in `src/net`

| File | Contents |
| --- | --- |
| `messages.hpp` | All message names, and the protocol version |
| `json_fields.hpp`, `json_fields.cpp` | `getInt`, `getString`, `getBool`: read a field of an untrusted message, checking type, range and length |
| `json_writer.hpp` | Writes JSON straight into a string. For the few messages sent all the time |
| `json_impl.cpp` | Compiles Boost.JSON, which is used as headers only |
| `util.hpp`, `util.cpp` | Command line options, random tokens, SHA-256, comparing secrets, logging |
| `tls.hpp`, `tls.cpp` | `TlsServer`: a certificate from files, which can be renewed while running, or self-made. `TlsClient`: checks the other side's |
| `address_guard.hpp` | See [Limits](#limits) |
| `https_client.hpp`, `https_client.cpp` | Requests to Steam, see [Authentication](../coordinator/authentication.md) |
| `http_server.hpp`, `http_server.cpp`; `usage.hpp`, `usage.cpp` | A small web server; processor and memory in use. See [Monitor](../coordinator/monitor.md) |

Names of fields given to `JsonWriter::key` are not escaped, so never pass it text from a player there.
Values are escaped.

## Changing it

- **WebSocket,** for WebGL builds: a second class with the same functions as `LineConn`.
- **Another encoding:** see [Why JSON](../../protocol.md#why-json).
