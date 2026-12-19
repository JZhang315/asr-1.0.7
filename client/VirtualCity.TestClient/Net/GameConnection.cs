using System.Collections.Concurrent;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Text.Json;

namespace VirtualCity.TestClient.Net;

public sealed class ConnectionOptions
{
    public string Host { get; set; } = "127.0.0.1";
    public int Port { get; set; } = 7777;
    public TlsSettings Tls { get; set; } = new();
    public TimeSpan ConnectTimeout { get; set; } = TimeSpan.FromSeconds(15);
    public TimeSpan RequestTimeout { get; set; } = TimeSpan.FromSeconds(15);
    /// <summary>CPING period; Zero disables client pings.</summary>
    public TimeSpan CPingInterval { get; set; } = TimeSpan.FromSeconds(2);
    /// <summary>Close the connection if no frame arrives for this long; Zero disables.</summary>
    public TimeSpan LinkDeadTimeout { get; set; } = TimeSpan.FromSeconds(10);
    /// <summary>MOVE coalescing period (≤ 10 Hz per PROTOCOL.md §3.1).</summary>
    public TimeSpan MinMoveInterval { get; set; } = TimeSpan.FromMilliseconds(100);
    public string Name { get; set; } = "conn";

    /// <summary>
    /// The game server these options really reach when <see cref="Host"/>:<see cref="Port"/> is a local proxy
    /// (netsim). Null = Host/Port themselves. Used to decide whether a cluster redirect stays on the proxy.
    /// </summary>
    public string? TargetHost { get; set; }
    public int? TargetPort { get; set; }
    /// <summary>TLS settings to use for a direct connection to another server (null = <see cref="Tls"/>).</summary>
    public TlsSettings? DirectTls { get; set; }

    public ConnectionOptions Clone() => (ConnectionOptions)MemberwiseClone();

    /// <summary>
    /// Options for game server <paramref name="host"/>:<paramref name="port"/> (cluster login/transfer/resume):
    /// these options if they already reach that server (possibly through a proxy), else a direct connection
    /// with the same timeouts and TLS trust.
    /// </summary>
    public ConnectionOptions ForServer(string host, int port)
    {
        var o = Clone();
        if (ClusterProtocol.SameEndpoint(host, port, TargetHost ?? Host, TargetPort ?? Port)) return o;
        o.Host = host;
        o.Port = port;
        o.Tls = DirectTls ?? Tls;
        o.TargetHost = null;
        o.TargetPort = null;
        o.DirectTls = null;
        return o;
    }
}

/// <summary>A RESPONSE (type 11) correlated to its request.</summary>
public sealed class GameResponse
{
    public GameResponse(string op, JsonElement root, TimeSpan elapsed)
    {
        Op = op;
        Root = root;
        Elapsed = elapsed;
    }

    public string Op { get; }
    public JsonElement Root { get; }
    public TimeSpan Elapsed { get; }
    public bool Ok => Root.Bool("ok") == true;
    public string? Err => Ok ? null : Root.Str("err") ?? "UNKNOWN";
    public string? Msg => Root.Str("msg");

    public JsonElement EnsureOk()
    {
        if (!Ok) throw new GameErrorException(Op, Err ?? "UNKNOWN", Msg, Root);
        return Root;
    }

    public override string ToString() =>
        Ok ? $"{Op}: ok ({Elapsed.TotalMilliseconds:0} ms)" : $"{Op}: {Err} {Msg} ({Elapsed.TotalMilliseconds:0} ms)";
}

/// <summary>Structured server error (ok:false).</summary>
public sealed class GameErrorException : Exception
{
    public GameErrorException(string op, string err, string? msg, JsonElement response)
        : base($"{op} failed: {err}{(string.IsNullOrEmpty(msg) ? "" : $" ({msg})")}")
    {
        Op = op;
        Err = err;
        ServerMessage = msg;
        Response = response;
    }

    public string Op { get; }
    public string Err { get; }
    public string? ServerMessage { get; }
    public JsonElement Response { get; }
}

public class ConnectionClosedException : IOException
{
    public ConnectionClosedException(string message, Exception? inner = null) : base(message, inner) { }
}

public sealed class LinkDeadException : ConnectionClosedException
{
    public LinkDeadException(string message) : base(message) { }
}

/// <summary>
/// One TLS connection to the game server: framing, read loop, write queue, request/response
/// correlation, event dispatch, PING→PONG, CPING RTT measurement, MOVE coalescing, SNAPSHOT
/// parsing and link-dead detection. All events are raised on the reader task – handlers must be
/// quick and thread-safe.
/// </summary>
public sealed class GameConnection : IAsyncDisposable
{
    private sealed record Pending(string Op, TaskCompletionSource<JsonElement> Tcs, long StartTicks);

    private readonly ConnectionOptions _opts;
    private readonly Socket _socket;
    private readonly Stream _ssl; // OpenSslStream (default) or SslStream (--tls-backend dotnet)
    private readonly CancellationTokenSource _cts = new();
    private readonly ConcurrentDictionary<long, Pending> _pending = new();
    private readonly ConcurrentQueue<byte[]> _outQ = new();
    private readonly SemaphoreSlim _wake = new(0, 1);
    private readonly TaskCompletionSource _completion = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private readonly object _moveLock = new();
    private MoveInput _pendingMove, _lastSentMove;
    private bool _hasPendingMove, _anyMoveSent;
    private long _lastMoveTicks;
    private uint _moveSeq;
    private long _rid;
    private long _lastRxTicks;
    private int _closed;
    private volatile bool _shutdownRequested;
    private uint _cpingSeq;

    public event Action<GameConnection, string, JsonElement>? EventReceived;
    public event Action<GameConnection, Snapshot>? SnapshotReceived;
    public event Action<GameConnection, double>? RttSampled;
    public event Action<GameConnection, Exception?>? Closed;
    /// <summary>Diagnostic messages (protocol warnings, handler failures).</summary>
    public event Action<GameConnection, string>? Diagnostic;

    public string Name => _opts.Name;
    public ConnectionOptions Options => _opts;
    public RttStats Rtt { get; } = new(20_000);
    public ConnectionCounters Counters { get; }
    public SslProtocols Protocol { get; }
    public string CipherSuite { get; }
    public TimeSpan TcpConnectTime { get; }
    public TimeSpan HandshakeTime { get; }
    public DateTime ConnectedAtUtc { get; } = DateTime.UtcNow;
    public bool IsOpen => Volatile.Read(ref _closed) == 0;
    /// <summary>The server answered enterCity with a cluster <c>transfer</c> on this connection (§9.3): it is finished.</summary>
    public bool TransferReceived { get; private set; }
    public Exception? CloseReason { get; private set; }
    public Task Completion => _completion.Task;
    public uint LastMoveSeq { get { lock (_moveLock) return _moveSeq; } }
    public uint LastAckInputSeq { get; private set; }
    public double MsSinceLastFrame => Mono.MsSince(Interlocked.Read(ref _lastRxTicks));

    private GameConnection(ConnectionOptions opts, TlsConnectResult tls, ConnectionCounters counters)
    {
        _opts = opts;
        _socket = tls.Socket;
        _ssl = tls.Ssl;
        Counters = counters;
        Protocol = tls.Protocol;
        CipherSuite = tls.CipherSuite;
        TcpConnectTime = tls.TcpConnectTime;
        HandshakeTime = tls.HandshakeTime;
        _lastRxTicks = Mono.Ticks;
    }

    public static async Task<GameConnection> ConnectAsync(ConnectionOptions opts, CancellationToken ct = default)
    {
        var counters = new ConnectionCounters();
        var tls = await TlsConnector.ConnectAsync(opts.Host, opts.Port, opts.Tls, opts.ConnectTimeout, counters, ct)
            .ConfigureAwait(false);
        var c = new GameConnection(opts, tls, counters);
        c.Start();
        return c;
    }

    private void Start()
    {
        _ = Task.Run(ReadLoopAsync);
        _ = Task.Run(WriteLoopAsync);
        _ = Task.Run(TimerLoopAsync);
    }

    // ------------------------------------------------------------------------------------------
    // Sending
    // ------------------------------------------------------------------------------------------

    /// <summary>Queues a raw frame (reliable, FIFO).</summary>
    public void Send(FrameType type, ReadOnlySpan<byte> payload)
    {
        if (!IsOpen) throw new ConnectionClosedException($"{Name}: connection is closed", CloseReason);
        _outQ.Enqueue(FrameCodec.Encode(type, payload));
        Wake();
    }

    /// <summary>Sends a request and waits for the correlated response (ok or error). Throws on timeout / close.</summary>
    public async Task<GameResponse> SendRequestAsync(string op, JsonElement? fields, TimeSpan? timeout = null,
        CancellationToken ct = default)
    {
        if (!IsOpen) throw new ConnectionClosedException($"{Name}: connection is closed", CloseReason);
        long rid = Interlocked.Increment(ref _rid);
        var tcs = new TaskCompletionSource<JsonElement>(TaskCreationOptions.RunContinuationsAsynchronously);
        long start = Mono.Ticks;
        _pending[rid] = new Pending(op, tcs, start);
        var body = Json.BuildRequest(rid, op, fields);
        Interlocked.Increment(ref Counters.Requests);
        Interlocked.Increment(ref NetStats.RequestsSent);
        try
        {
            Send(FrameType.Request, body);
        }
        catch
        {
            _pending.TryRemove(rid, out _);
            throw;
        }

        var to = timeout ?? _opts.RequestTimeout;
        using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        cts.CancelAfter(to);
        using var reg = cts.Token.Register(() => tcs.TrySetCanceled());
        JsonElement root;
        try
        {
            root = await tcs.Task.ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            _pending.TryRemove(rid, out _);
            Interlocked.Increment(ref Counters.Timeouts);
            Interlocked.Increment(ref NetStats.RequestTimeouts);
            throw new TimeoutException($"{Name}: request '{op}' (rid {rid}) timed out after {to.TotalSeconds:0.#} s");
        }
        var resp = new GameResponse(op, root, TimeSpan.FromMilliseconds(Mono.MsSince(start)));
        if (resp.Ok) { Interlocked.Increment(ref Counters.ResponsesOk); Interlocked.Increment(ref NetStats.ResponsesOk); }
        else { Interlocked.Increment(ref Counters.ResponsesErr); Interlocked.Increment(ref NetStats.ResponsesErr); }
        return resp;
    }

    public Task<GameResponse> SendRequestAsync(string op, object? fields = null, TimeSpan? timeout = null,
        CancellationToken ct = default) =>
        SendRequestAsync(op, fields is null ? null : Json.ToElement(fields), timeout, ct);

    /// <summary>Like <see cref="SendRequestAsync(string, object?, TimeSpan?, CancellationToken)"/> but throws <see cref="GameErrorException"/> on ok:false.</summary>
    public async Task<JsonElement> RequestAsync(string op, object? fields = null, TimeSpan? timeout = null,
        CancellationToken ct = default) =>
        (await SendRequestAsync(op, fields, timeout, ct).ConfigureAwait(false)).EnsureOk();

    /// <summary>
    /// Queues a movement input. Only the newest pending input is kept (coalescing); it is sent when
    /// at least <see cref="ConnectionOptions.MinMoveInterval"/> passed since the previous MOVE and only
    /// if it differs from the last sent input.
    /// </summary>
    public void QueueMove(float x, float y, float z, float yaw, byte anim, byte flags)
    {
        if (!IsOpen) return;
        var m = new MoveInput(x, y, z, yaw, anim, flags);
        lock (_moveLock)
        {
            if (_hasPendingMove)
            {
                Interlocked.Increment(ref Counters.MovesCoalesced);
                Interlocked.Increment(ref NetStats.MovesCoalesced);
            }
            else if (_anyMoveSent && _lastSentMove.SameContent(m))
            {
                return; // nothing changed
            }
            _pendingMove = m;
            _hasPendingMove = true;
        }
        Wake();
    }

    private void Wake()
    {
        try
        {
            if (_wake.CurrentCount == 0) _wake.Release();
        }
        catch (SemaphoreFullException) { }
        catch (ObjectDisposedException) { }
    }

    private async Task WriteLoopAsync()
    {
        var ct = _cts.Token;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                bool wrote = false;
                while (_outQ.TryDequeue(out var frame))
                {
                    await _ssl.WriteAsync(frame, ct).ConfigureAwait(false);
                    CountOut();
                    wrote = true;
                }

                int waitMs = Timeout.Infinite;
                byte[]? moveFrame = null;
                lock (_moveLock)
                {
                    if (_hasPendingMove)
                    {
                        long now = Mono.Ticks;
                        double since = _anyMoveSent ? Mono.ElapsedMs(_lastMoveTicks, now) : double.MaxValue;
                        double min = _opts.MinMoveInterval.TotalMilliseconds;
                        if (since >= min)
                        {
                            var m = _pendingMove;
                            m.Seq = ++_moveSeq;
                            _hasPendingMove = false;
                            _anyMoveSent = true;
                            _lastSentMove = m;
                            _lastMoveTicks = now;
                            moveFrame = FrameCodec.Encode(FrameType.Move, m.ToBytes());
                        }
                        else
                        {
                            waitMs = Math.Max(1, (int)Math.Ceiling(min - since));
                        }
                    }
                }
                if (moveFrame != null)
                {
                    await _ssl.WriteAsync(moveFrame, ct).ConfigureAwait(false);
                    CountOut();
                    Interlocked.Increment(ref Counters.MovesSent);
                    Interlocked.Increment(ref NetStats.MovesOut);
                    continue;
                }
                if (wrote) await _ssl.FlushAsync(ct).ConfigureAwait(false);

                if (_shutdownRequested && _outQ.IsEmpty)
                {
                    try
                    {
                        if (_ssl is OpenSslStream os) await os.ShutdownAsync().ConfigureAwait(false);
                        else if (_ssl is SslStream ss) await ss.ShutdownAsync().ConfigureAwait(false);
                    }
                    catch { /* best effort */ }
                    Close(null);
                    return;
                }
                if (_outQ.IsEmpty)
                    await _wake.WaitAsync(waitMs, ct).ConfigureAwait(false);
            }
        }
        catch (Exception ex)
        {
            Close(ex);
        }
    }

    private void CountOut()
    {
        Interlocked.Increment(ref Counters.FramesOut);
        Interlocked.Increment(ref NetStats.FramesOut);
    }

    // ------------------------------------------------------------------------------------------
    // Receiving
    // ------------------------------------------------------------------------------------------

    private async Task ReadLoopAsync()
    {
        var hdr = new byte[4];
        Exception? reason = null;
        try
        {
            while (!_cts.IsCancellationRequested)
            {
                var f = await FrameCodec.ReadAsync(_ssl, hdr, _cts.Token).ConfigureAwait(false);
                if (f is null)
                {
                    reason = new ConnectionClosedException("server closed the connection");
                    break;
                }
                Interlocked.Exchange(ref _lastRxTicks, Mono.Ticks);
                Interlocked.Increment(ref Counters.FramesIn);
                Interlocked.Increment(ref NetStats.FramesIn);
                Dispatch(f.Value);
            }
        }
        catch (Exception ex)
        {
            reason = ex;
        }
        Close(reason ?? new ConnectionClosedException("closed"));
    }

    private void Dispatch(Frame f)
    {
        var span = f.Payload.Span;
        switch (f.Type)
        {
            case FrameType.Ping:
                // Echo immediately (reliable queue, sent before any pending MOVE).
                if (span.Length != PingPayload.Size) Warn($"PING payload has {span.Length} bytes (expected 12)");
                try { Send(FrameType.Pong, span); } catch (ConnectionClosedException) { }
                Interlocked.Increment(ref Counters.PingsAnswered);
                break;

            case FrameType.CPong:
                try
                {
                    var p = CPongPayload.Parse(span);
                    ulong now = Mono.NowUs;
                    if (p.ClientTimeUs <= now)
                    {
                        double rtt = (now - p.ClientTimeUs) / 1000.0;
                        Rtt.Add(rtt);
                        Interlocked.Increment(ref Counters.CPongs);
                        Raise(() => RttSampled?.Invoke(this, rtt));
                    }
                }
                catch (ProtocolException ex) { Warn(ex.Message); }
                break;

            case FrameType.Response:
                HandleResponse(f.Payload);
                break;

            case FrameType.Event:
                HandleEvent(f.Payload);
                break;

            case FrameType.Snapshot:
                try
                {
                    var s = Snapshot.Parse(span);
                    LastAckInputSeq = s.AckInputSeq;
                    Interlocked.Increment(ref Counters.Snapshots);
                    Interlocked.Increment(ref NetStats.SnapshotsIn);
                    if (s.HasCorrection)
                    {
                        Interlocked.Increment(ref Counters.Corrections);
                        Interlocked.Increment(ref NetStats.CorrectionsIn);
                    }
                    if (s.TrailingBytes != 0) Warn($"SNAPSHOT has {s.TrailingBytes} trailing bytes");
                    Raise(() => SnapshotReceived?.Invoke(this, s));
                }
                catch (ProtocolException ex) { Warn(ex.Message); }
                break;

            default:
                Warn($"unexpected frame type {(ushort)f.Type} ({span.Length} bytes)");
                break;
        }
    }

    private void HandleResponse(ReadOnlyMemory<byte> payload)
    {
        JsonElement root;
        try { root = Json.Parse(payload); }
        catch (JsonException ex) { Warn($"invalid RESPONSE JSON: {ex.Message}"); return; }
        if (root.Long("rid") is not { } rid)
        {
            Warn($"RESPONSE without rid: {Json.Compact(root, 200)}");
            return;
        }
        if (_pending.TryRemove(rid, out var p))
        {
            // Set synchronously (before the awaiting code runs) so a close right after it is not mistaken for a loss.
            if (p.Op == "enterCity" && root.Get("transfer") is { ValueKind: JsonValueKind.Object }) TransferReceived = true;
            p.Tcs.TrySetResult(root);
        }
        else Warn($"RESPONSE for unknown/expired rid {rid}");
    }

    private void HandleEvent(ReadOnlyMemory<byte> payload)
    {
        JsonElement root;
        try { root = Json.Parse(payload); }
        catch (JsonException ex) { Warn($"invalid EVENT JSON: {ex.Message}"); return; }
        var ev = root.Str("ev");
        if (ev == null)
        {
            Warn($"EVENT without ev: {Json.Compact(root, 200)}");
            return;
        }
        Interlocked.Increment(ref Counters.Events);
        Interlocked.Increment(ref NetStats.EventsIn);
        Raise(() => EventReceived?.Invoke(this, ev, root));
    }

    private void Raise(Action a)
    {
        try { a(); }
        catch (Exception ex) { Warn($"event handler threw: {ex}"); }
    }

    private void Warn(string msg)
    {
        Interlocked.Increment(ref Counters.ProtocolErrors);
        Interlocked.Increment(ref NetStats.ProtocolErrors);
        try { Diagnostic?.Invoke(this, msg); } catch { /* ignore */ }
    }

    // ------------------------------------------------------------------------------------------
    // Timers: CPING + link-dead watchdog
    // ------------------------------------------------------------------------------------------

    private async Task TimerLoopAsync()
    {
        var ct = _cts.Token;
        long nextCping = Mono.Ticks;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                await Task.Delay(100, ct).ConfigureAwait(false);
                if (_opts.LinkDeadTimeout > TimeSpan.Zero &&
                    MsSinceLastFrame > _opts.LinkDeadTimeout.TotalMilliseconds)
                {
                    Close(new LinkDeadException(
                        $"link dead: no frame from server for {MsSinceLastFrame / 1000:0.0} s"));
                    return;
                }
                if (_opts.CPingInterval > TimeSpan.Zero && Mono.Ticks >= nextCping)
                {
                    nextCping = Mono.Ticks + (long)(_opts.CPingInterval.TotalSeconds * System.Diagnostics.Stopwatch.Frequency);
                    var p = new PingPayload(++_cpingSeq, Mono.NowUs);
                    try { Send(FrameType.CPing, p.ToBytes()); } catch (ConnectionClosedException) { return; }
                    Interlocked.Increment(ref Counters.CPingsSent);
                }
            }
        }
        catch (OperationCanceledException) { }
    }

    // ------------------------------------------------------------------------------------------
    // Closing
    // ------------------------------------------------------------------------------------------

    /// <summary>Closes immediately (no TLS close_notify). Idempotent; the first reason wins.</summary>
    public void Close(Exception? reason)
    {
        if (Interlocked.Exchange(ref _closed, 1) != 0) return;
        CloseReason = reason;
        try { _cts.Cancel(); } catch { /* ignore */ }
        try { _ssl.Dispose(); } catch { /* ignore */ }
        try { _socket.Dispose(); } catch { /* ignore */ }
        var ex = new ConnectionClosedException(
            $"{Name}: connection closed ({reason?.Message ?? "by client"})", reason);
        foreach (var key in _pending.Keys)
            if (_pending.TryRemove(key, out var p)) p.Tcs.TrySetException(ex);
        _completion.TrySetResult();
        try { Closed?.Invoke(this, reason); } catch { /* ignore */ }
    }

    /// <summary>Simulates an abrupt network loss: RST, no TLS shutdown.</summary>
    public void Abort(string why = "aborted by client")
    {
        try { _socket.LingerState = new LingerOption(true, 0); } catch { /* ignore */ }
        try { _socket.Close(0); } catch { /* ignore */ }
        Close(new ConnectionClosedException(why));
    }

    /// <summary>Graceful close: flushes the queue, sends TLS close_notify, closes.</summary>
    public async Task CloseAsync(TimeSpan? timeout = null)
    {
        if (!IsOpen) return;
        _shutdownRequested = true;
        Wake();
        var t = await Task.WhenAny(Completion, Task.Delay(timeout ?? TimeSpan.FromSeconds(2))).ConfigureAwait(false);
        if (t != Completion) Close(null);
    }

    public async ValueTask DisposeAsync()
    {
        await CloseAsync().ConfigureAwait(false);
    }
}
