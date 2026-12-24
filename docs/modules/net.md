# Module: net

Purpose: the event-driven networking layer: listening, accepting, polling, TLS, buffering,
timeouts. It knows nothing about the game protocol; `ConnectionHandler` is the plug-in point.
Directory: `server/src/net/`.

| File | Class | Responsibility |
|---|---|---|
| `Poller.h/.cpp` | `Poller`, `PollEvent`, `PollFlag` | readiness notification: `epoll` (Linux) or `WSAPoll` (Windows), level-triggered |
| `Wakeup.h/.cpp` | `Wakeup` | wake a blocked `Poller::wait` from another thread: `eventfd` or UDP self-socket |
| `TlsContext.h/.cpp` | `TlsContext` | OpenSSL `SSL_CTX` for the server; stub when `ARENA_HAS_TLS=0` |
| `Connection.h/.cpp` | `Connection`, `ConnectionHandler`, `Connection::Limits` | one socket: handshake, read, write, buffers, timeouts, close |
| `IoLoop.h/.cpp` | `IoLoop` | one thread + one `Poller`: event dispatch, posted tasks, timeout sweep, connection ownership |
| `Acceptor.h/.cpp` | `Acceptor`, `ListenerConfig` | listening sockets, accept loop, connection cap, round-robin hand-off |

## ConnectionHandler interface

```cpp
class ConnectionHandler {
    virtual void onConnected(Connection& c);                           // after TLS handshake (at once for plain TCP)
    virtual void onData(Connection& c, std::vector<uint8_t>& in) = 0;  // consume from the front of `in`
    virtual void onClosed(Connection& c, const std::string& reason);   // exactly once; may come without onConnected
};
```

Implementations: `GameSession` (app) and `web::HttpHandler`.

## Connection

State machine: `Handshaking` (TLS only) -> `Connected` -> `Closed`.

| Method | Thread | Behaviour |
|---|---|---|
| `send(vector<uint8_t>)` | any | `pendingOutBytes_.fetch_add(size)` under `outMu_`; over `maxOutBuffer` -> undo with `fetch_sub`, `abort("send buffer overflow")`; otherwise append to `pending_` and schedule one `flushQueued` post per burst |
| `close(reason)` | any | posted: `closing_`, flush, close when `outBuf_` is empty or after `closeFlushTimeoutMs` (2 s); during the handshake closes at once |
| `abort(reason)` | any | posted `doClose` |
| `start()` | loop | `poller.add(fd, PollIn, this)`; handshake or `onConnected` |
| `handleEvents(ev)` | loop | see below |
| `checkTimeouts(now)` | loop | handshake timeout, close-flush deadline, idle timeout (`idleTimeoutMs`, 0 disables) |
| `setIdleTimeoutMs` | loop | handlers may shorten it (HTTP uses 10 s) |

**TLS direction flags.** OpenSSL may need the opposite socket direction from the operation in
progress. Three booleans record that and `updateInterest()` adds `PollOut` whenever one of the
write-wanting flags is set:

| Flag | Set when | Cleared when |
|---|---|---|
| `hsWantWrite_` | `SSL_do_handshake` returned `WANT_WRITE` | handshake progresses |
| `readWantsWrite_` | `SSL_read` returned `WANT_WRITE` | the next successful read |
| `writeWantsRead_` | `SSL_write` returned `WANT_READ` | the next successful write |

`handleEvents` retries the stalled direction: after `PollIn` it runs `doRead()` and then `doWrite()`
if `writeWantsRead_`; after `PollOut` it runs `doRead()` if `readWantsWrite_` and then `doWrite()`.
`PollErr`/`PollHup` close with the `SO_ERROR` text.

**Byte accounting.** `pendingOutBytes_` is the only shared counter between `send()` (any thread,
under `outMu_`) and `doWrite()` (loop thread, no mutex); both use `fetch_add`/`fetch_sub`, never
load/store. `doClose` stores 0.

Reading: up to 64 x 16 KiB per event, early exit on a short read, `inBuf_` capped at `maxInBuffer`
(256 KiB), `onData` once per event, extra `doRead` posted when `SSL_pending() > 0`.

Writing: `flushQueued` moves `pending_` into the loop-owned `outBuf_`; `doWrite` loops from `outPos_`,
compacts after 64 KiB consumed. OpenSSL runs with `ENABLE_PARTIAL_WRITE | ACCEPT_MOVING_WRITE_BUFFER`,
so retrying with the remaining buffer after compaction is legal.

Close: `doClose` removes from the poller, `SSL_shutdown` (only after a finished handshake),
`SSL_free`, `closesocket`, clears buffers, `onClosed`, then `IoLoop::onConnectionClosed` parks the
`shared_ptr` in the loop's `graveyard_` until the end of the current batch.

## IoLoop

```
run():  poller.add(wakeup.fd, PollIn, nullptr)
        while running: wait(512, 500 ms) -> for each event: wakeup ? drain : (still in conns_ ? handleEvents)
                       runPosted(); every 1 s sweepTimeouts(); graveyard_.clear()
        on exit: doClose("server shutdown") for every connection; runPosted(); clear
```

`post()` coalesces wake-ups with `wakePending_`. `adopt()` (posted) creates the `SSL*`, the
`Connection` (id = `(loopIndex+1) << 40 | counter`), registers it, bumps `Stats.connectionsCurrent`
and calls `start()`. `closeAll(reason)` is used at shutdown.

## Acceptor

`addListener(cfg)` binds at once (`platform::listenTcp`) and registers the fd with its own `Poller`.
`run()` waits 500 ms at a time; `acceptAll` does up to 256 accepts per wake-up (`accept4` with
`SOCK_NONBLOCK|SOCK_CLOEXEC` on Linux), logs `EMFILE/ENFILE` with a 20 ms pause, counts
`connectionsAccepted`, closes and counts `connectionsRejected` when `totalConnections() >= maxConnections`,
otherwise sets options, builds the handler and calls `loops_[nextLoop_++ % n]->adopt(...)`.

`ListenerConfig`: `name`, `bindAddress`, `port`, `tls`, `backlog`, `limits`, `handlerFactory`.

## TlsContext

`init(cert, key)`: `TLS_server_method`, min TLS 1.2, `NO_COMPRESSION | CIPHER_SERVER_PREFERENCE |
NO_RENEGOTIATION | IGNORE_UNEXPECTED_EOF`, modes `ENABLE_PARTIAL_WRITE | ACCEPT_MOVING_WRITE_BUFFER |
RELEASE_BUFFERS`, `SSL_VERIFY_NONE`, session cache off, chain + key + `check_private_key`.

## Threading contract

| Thread | Owns |
|---|---|
| acceptor | listening sockets; calls `handlerFactory`; never touches a `Connection` |
| io-k | all `Connection` objects adopted by loop k, their `SSL*`, buffers, `conns_`, `graveyard_` |
| any | `Connection::send/close/abort/isClosed/peer/id/pendingOutBytes`, `IoLoop::post/adopt/closeAll/connectionCount` |

## Config keys read (through `GameServer`)

`bind_address`, `listen_port`, `dashboard_port`, `tls_enabled`, `tls_cert`, `tls_key`, `io_threads`,
`max_connections`, `listen_backlog`, `handshake_timeout_sec`, `heartbeat_timeout_sec`, `max_send_buffer_bytes`.

## Stats updated

`connectionsCurrent`, `connectionsAccepted`, `connectionsRejected`, `tlsHandshakesOk`, `tlsHandshakesFailed`,
`bytesIn`, `bytesOut`, `timeouts`, `sendBufferOverflows`, `protocolErrors` (inbound overflow).

## Extension points

* **IOCP or wepoll on Windows**: replace the `#ifdef _WIN32` half of `Poller.cpp`; nothing above changes.
* **Edge-triggered epoll**: add `EPOLLET` and loop reads/writes to `EAGAIN` unconditionally.
* **IPv6**: `listenTcp`/`peerAddress` use `sockaddr_in`; switch to `getaddrinfo`/`sockaddr_storage`.
* **Client certificates**: `SSL_VERIFY_PEER` + `SSL_CTX_load_verify_locations` in `TlsContext::init`.
* **Certificate reload**: build a second `TlsContext` and swap the pointer via `IoLoop::post`.
* **Per-IP limits**: `Acceptor::acceptAll` has the peer address before `adopt`.
* **Another protocol/port**: a `ListenerConfig` with a new `ConnectionHandler` (see `web::HttpHandler`).
