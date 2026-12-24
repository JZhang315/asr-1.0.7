using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography.X509Certificates;
using System.Threading.Channels;
using Arena.Client.Protocol;
using Arena.Client.Util;

namespace Arena.Client.Net;

public class ConnectionOptions
{
    public string Host { get; set; } = "127.0.0.1";
    public int Port { get; set; } = 7777;
    /// <summary>Wrap the TCP stream in TLS (server must run with tls_enabled=true).</summary>
    public bool UseTls { get; set; } = true;
    /// <summary>Accept any server certificate (dev / self-signed). Default true for testing.</summary>
    public bool Insecure { get; set; } = true;
    /// <summary>Optional PEM/DER/PFX file of the CA (or the self-signed server cert) to trust when Insecure=false.</summary>
    public string? CaCertificatePath { get; set; }
    /// <summary>SNI / certificate name to expect. Defaults to Host.</summary>
    public string? TlsServerName { get; set; }
    public int ConnectTimeoutMs { get; set; } = 10_000;
    public int ReceiveBufferSize { get; set; } = 16 * 1024;
    /// <summary>
    /// Simulated network round-trip time in ms (0 = off). Every outgoing frame is held for
    /// LatencyMs/2 before it is written and every incoming frame for LatencyMs/2 before it is
    /// dispatched. Ordering is preserved in both directions. Lets tests run "on 3G" without root.
    /// </summary>
    public int LatencyMs { get; set; } = 0;

    /// <summary>The Insecure / CaCertificatePath policy, shared by the game connection and the portal client.</summary>
    internal bool AcceptsCertificate(X509Certificate? cert, SslPolicyErrors errors)
    {
        if (errors == SslPolicyErrors.None) return true;
        if (Insecure) return true;
        if (cert == null) return false;
        if (string.IsNullOrEmpty(CaCertificatePath)) return false;
        try
        {
            // Trust exactly the CA (or self-signed server cert) given on the command line.
            using var ca = new X509Certificate2(CaCertificatePath);
            using var leaf = new X509Certificate2(cert);
            if (leaf.Thumbprint == ca.Thumbprint) return true;
            using var custom = new X509Chain();
            custom.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
            custom.ChainPolicy.CustomTrustStore.Add(ca);
            custom.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;
            return custom.Build(leaf);
        }
        catch (Exception e)
        {
            SimpleLog.Warn($"certificate validation failed: {e.Message}");
            return false;
        }
    }
}

/// <summary>
/// One TCP (optionally TLS) connection speaking the frame protocol. Owns the receive loop and
/// serializes writes. A single instance is used for exactly one socket lifetime;
/// <see cref="GameClient"/> creates a fresh one for every (re)connect.
///
/// Thread-safety: <see cref="Send"/>/<see cref="SendAsync"/> may be called from any thread.
/// Events are raised on thread-pool threads (the receive loop, or the latency dispatcher);
/// handlers must not block.
/// </summary>
public sealed class GameConnection : IAsyncDisposable
{
    private readonly ConnectionOptions _opt;
    private readonly string _tag;
    private readonly int _port;
    private TcpClient? _tcp;
    private Stream? _stream;
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private readonly FrameParser _parser = new();
    private int _closed;             // 0 open, 1 closed (Interlocked)
    private int _disconnectRaised;   // ensure Disconnected fires once
    private string? _closeReason;
    private Task? _receiveTask;

    // --- latency simulation (only allocated when LatencyMs > 0) ---
    private readonly record struct Outbound(byte[] Frame, long DueTicks);
    private readonly record struct Inbound(MsgId Id, byte[]? Body, long DueTicks, string? DisconnectReason);
    private Channel<Outbound>? _outQueue;
    private Channel<Inbound>? _inQueue;
    private Task? _sendTask;
    private Task? _dispatchTask;
    private int HalfLatency => _opt.LatencyMs / 2;

    public event Action? Connected;
    public event Action<string>? Disconnected;
    public event Action<MsgId, byte[]>? FrameReceived;

    public bool IsConnected => _closed == 0 && _stream != null;
    public long BytesIn { get; private set; }
    public long BytesOut { get; private set; }
    public long FramesIn { get; private set; }
    public long FramesOut { get; private set; }
    public string? RemoteEndPoint { get; private set; }
    /// <summary>TCP port this connection targets (may differ from Options.Port when a gateway alternate is used).</summary>
    public int Port => _port;

    public GameConnection(ConnectionOptions options, string tag = "conn", int portOverride = 0)
    {
        _opt = options;
        _tag = tag;
        _port = portOverride > 0 ? portOverride : options.Port;
    }

    /// <summary>TCP connect + optional TLS handshake, then starts the receive loop.</summary>
    public async Task ConnectAsync(CancellationToken ct = default)
    {
        if (_stream != null) throw new InvalidOperationException("already connected; create a new GameConnection");

        var tcp = new TcpClient(AddressFamily.InterNetwork) { NoDelay = true };
        tcp.Client.LingerState = new LingerOption(false, 0);
        using var timeoutCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeoutCts.CancelAfter(_opt.ConnectTimeoutMs);
        try
        {
            await tcp.ConnectAsync(_opt.Host, _port, timeoutCts.Token).ConfigureAwait(false);
            RemoteEndPoint = tcp.Client.RemoteEndPoint?.ToString();
            Stream stream = tcp.GetStream();
            if (_opt.UseTls)
            {
                var ssl = new SslStream(stream, false, ValidateServerCertificate);
                var sslOpts = new SslClientAuthenticationOptions
                {
                    TargetHost = _opt.TlsServerName ?? _opt.Host,
                    EnabledSslProtocols = SslProtocols.Tls12 | SslProtocols.Tls13,
                    CertificateRevocationCheckMode = X509RevocationMode.NoCheck,
                };
                await ssl.AuthenticateAsClientAsync(sslOpts, timeoutCts.Token).ConfigureAwait(false);
                stream = ssl;
            }
            _tcp = tcp;
            _stream = stream;
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            tcp.Dispose();
            throw new TimeoutException($"connect to {_opt.Host}:{_port} timed out after {_opt.ConnectTimeoutMs} ms");
        }
        catch
        {
            tcp.Dispose();
            throw;
        }

        if (_opt.LatencyMs > 0)
        {
            _outQueue = Channel.CreateUnbounded<Outbound>(new UnboundedChannelOptions { SingleReader = true });
            _inQueue = Channel.CreateUnbounded<Inbound>(new UnboundedChannelOptions { SingleReader = true, SingleWriter = false });
            _sendTask = Task.Run(SendLoopAsync);
            _dispatchTask = Task.Run(DispatchLoopAsync);
        }

        Connected?.Invoke();
        _receiveTask = Task.Run(ReceiveLoopAsync);
    }

    private bool ValidateServerCertificate(object sender, X509Certificate? cert, X509Chain? chain, SslPolicyErrors errors) =>
        _opt.AcceptsCertificate(cert, errors);

    // ------------------------------------------------------------ receive side

    private async Task ReceiveLoopAsync()
    {
        var buf = new byte[_opt.ReceiveBufferSize];
        string reason = "closed by peer";
        try
        {
            while (_closed == 0)
            {
                int n = await _stream!.ReadAsync(buf.AsMemory(0, buf.Length)).ConfigureAwait(false);
                if (n <= 0) break;
                BytesIn += n;
                _parser.Append(buf.AsSpan(0, n));
                while (_parser.TryRead(out MsgId id, out byte[] body))
                {
                    FramesIn++;
                    if (_inQueue != null)
                        _inQueue.Writer.TryWrite(new Inbound(id, body, Environment.TickCount64 + HalfLatency, null));
                    else
                        Dispatch(id, body);
                }
            }
        }
        catch (InvalidDataException e)
        {
            reason = "protocol error: " + e.Message;
        }
        catch (ObjectDisposedException)
        {
            reason = _closeReason ?? "closed locally";
        }
        catch (IOException e)
        {
            reason = _closeReason ?? ("io error: " + (e.InnerException?.Message ?? e.Message));
        }
        catch (Exception e)
        {
            reason = _closeReason ?? ("error: " + e.Message);
        }
        Close(reason);
    }

    private void Dispatch(MsgId id, byte[] body)
    {
        try
        {
            FrameReceived?.Invoke(id, body);
        }
        catch (Exception e)
        {
            SimpleLog.Error($"{_tag}: unhandled exception in FrameReceived({id}): {e}");
        }
    }

    /// <summary>Latency mode: delivers inbound frames (and finally the Disconnected event) in order, each after its due time.</summary>
    private async Task DispatchLoopAsync()
    {
        try
        {
            await foreach (var item in _inQueue!.Reader.ReadAllAsync().ConfigureAwait(false))
            {
                long wait = item.DueTicks - Environment.TickCount64;
                if (wait > 0) await Task.Delay((int)wait).ConfigureAwait(false);
                if (item.DisconnectReason != null)
                {
                    RaiseDisconnected(item.DisconnectReason);
                    return;
                }
                Dispatch(item.Id, item.Body!);
            }
        }
        catch (Exception e)
        {
            SimpleLog.Error($"{_tag}: dispatch loop died: {e.Message}");
            RaiseDisconnected(_closeReason ?? "dispatch loop failed");
        }
    }

    private void RaiseDisconnected(string reason)
    {
        if (Interlocked.Exchange(ref _disconnectRaised, 1) != 0) return;
        try { Disconnected?.Invoke(reason); }
        catch (Exception e) { SimpleLog.Error($"{_tag}: exception in Disconnected handler: {e}"); }
    }

    /// <summary>Closes the socket. Idempotent. Raises Disconnected exactly once (delayed by LatencyMs/2 in latency mode).</summary>
    public void Close(string reason = "closed locally")
    {
        if (Interlocked.Exchange(ref _closed, 1) == 0)
        {
            _closeReason ??= reason;
            try { _stream?.Dispose(); } catch { }
            try { _tcp?.Dispose(); } catch { }
            _outQueue?.Writer.TryComplete();
            if (_inQueue != null)
            {
                // Frames already "in flight" are still delivered, then the disconnect notice.
                _inQueue.Writer.TryWrite(new Inbound(default, null, Environment.TickCount64 + HalfLatency, _closeReason));
                _inQueue.Writer.TryComplete();
            }
        }
        if (_inQueue != null) return;   // the dispatcher raises Disconnected
        RaiseDisconnected(_closeReason ?? reason);
    }

    /// <summary>
    /// Simulates an abrupt network drop (RST instead of a clean TLS shutdown). The server sees
    /// a reset or, on a real mobile network, nothing at all until its heartbeat timeout.
    /// </summary>
    public void HardDrop()
    {
        if (_closed != 0) return;
        _closeReason = "hard drop (simulated network loss)";
        try
        {
            if (_tcp?.Client != null)
            {
                _tcp.Client.LingerState = new LingerOption(true, 0);
                _tcp.Client.Close(0);
            }
        }
        catch { }
        Close(_closeReason);
    }

    // ------------------------------------------------------------ send side

    /// <summary>
    /// Writes one frame. Serialized with other writers. Throws if the connection is closed.
    /// In latency mode the frame is queued and written LatencyMs/2 later; the task completes
    /// when it is queued.
    /// </summary>
    public Task SendAsync(byte[] frame, CancellationToken ct = default)
    {
        if (_stream == null || _closed != 0) throw new IOException("connection is closed");
        if (_outQueue != null)
        {
            if (!_outQueue.Writer.TryWrite(new Outbound(frame, Environment.TickCount64 + HalfLatency)))
                throw new IOException("connection is closed");
            return Task.CompletedTask;
        }
        return WriteDirectAsync(frame, ct);
    }

    private async Task WriteDirectAsync(byte[] frame, CancellationToken ct)
    {
        var s = _stream;
        if (s == null || _closed != 0) throw new IOException("connection is closed");
        await _writeLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            await s.WriteAsync(frame, ct).ConfigureAwait(false);
            BytesOut += frame.Length;
            FramesOut++;
        }
        catch (Exception e) when (e is IOException or ObjectDisposedException or SocketException)
        {
            Close("send failed: " + e.Message);
            throw;
        }
        finally
        {
            _writeLock.Release();
        }
    }

    /// <summary>Latency mode: writes queued frames in order, each after its due time.</summary>
    private async Task SendLoopAsync()
    {
        try
        {
            await foreach (var item in _outQueue!.Reader.ReadAllAsync().ConfigureAwait(false))
            {
                long wait = item.DueTicks - Environment.TickCount64;
                if (wait > 0) await Task.Delay((int)wait).ConfigureAwait(false);
                if (_closed != 0) return;
                await WriteDirectAsync(item.Frame, CancellationToken.None).ConfigureAwait(false);
            }
        }
        catch (Exception e)
        {
            SimpleLog.Debug($"{_tag}: send loop ended: {e.Message}");
        }
    }

    public Task SendAsync(IMessage m, CancellationToken ct = default) => SendAsync(Frame.Build(m), ct);

    /// <summary>Fire-and-forget send; errors close the connection and are logged at debug level.</summary>
    public void Send(IMessage m) => Send(Frame.Build(m));

    public void Send(byte[] frame)
    {
        try
        {
            _ = SendAsync(frame).ContinueWith(
                t => SimpleLog.Debug($"{_tag}: send failed: {t.Exception?.GetBaseException().Message}"),
                TaskContinuationOptions.OnlyOnFaulted);
        }
        catch (IOException e)
        {
            SimpleLog.Debug($"{_tag}: send failed: {e.Message}");
        }
    }

    public void SendRaw(MsgId id, byte[] body) => Send(Frame.Build(id, body));

    public async ValueTask DisposeAsync()
    {
        Close("disposed");
        if (_receiveTask != null)
        {
            try { await _receiveTask.ConfigureAwait(false); } catch { }
        }
        if (_dispatchTask != null)
        {
            // Bounded wait: never dead-lock if Dispose is called from inside a frame handler.
            try { await Task.WhenAny(_dispatchTask, Task.Delay(_opt.LatencyMs + 1000)).ConfigureAwait(false); } catch { }
        }
        _writeLock.Dispose();
    }
}
