using System.Net;
using System.Net.Sockets;
using System.Threading.Channels;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.NetSim;

public sealed class NetSimOptions
{
    public IPAddress ListenAddress { get; set; } = IPAddress.Loopback;
    /// <summary>0 = pick a free port (see <see cref="NetSimProxy.LocalPort"/>).</summary>
    public int ListenPort { get; set; }
    public string TargetHost { get; set; } = "127.0.0.1";
    public int TargetPort { get; set; } = 7777;
    public NetProfile Profile { get; set; } = NetProfile.Normal;
    public int? Seed { get; set; }
    /// <summary>Enable periodic interruptions (stall for the profile's interruption duration).</summary>
    public bool Interruptions { get; set; } = true;
    /// <summary>Mean time between interruptions (actual: uniformly 0.5×..1.5×).</summary>
    public TimeSpan InterruptEvery { get; set; } = TimeSpan.FromSeconds(60);
    /// <summary>At an interruption hard-close (RST) all connections and refuse new ones for its duration.</summary>
    public bool DropOnInterrupt { get; set; }
    /// <summary>Max bytes buffered per direction before the proxy stops reading (back-pressure).</summary>
    public int MaxBufferedBytes { get; set; } = 1 << 20;
    public Action<string>? Log { get; set; }
}

public sealed class NetSimStats
{
    public long ConnectionsTotal, ConnectionsActive, ConnectionsRefused;
    public long BytesUp, BytesDown;          // client→server, server→client (delivered)
    public long SegmentsUp, SegmentsDown, LossEventsUp, LossEventsDown;
    public long Interruptions, Drops;
}

/// <summary>
/// TCP proxy that impairs a byte stream (raw TLS bytes, never decrypted) according to a
/// <see cref="NetProfile"/>: one-way delay RTT/2 ± jitter/2 per direction, serialization delay
/// for the direction's bandwidth, "loss" emulated as an RTO-like stall of the affected segment
/// (TCP is reliable, so loss shows up as head-of-line delay), and periodic interruptions
/// (stall, or hard close with <see cref="NetSimOptions.DropOnInterrupt"/>). Byte order is always
/// preserved.
/// </summary>
public sealed class NetSimProxy : IAsyncDisposable
{
    private const int SegmentSize = 1460;
    private readonly NetSimOptions _o;
    private readonly CancellationTokenSource _cts = new();
    private readonly List<Link> _links = new();
    private readonly object _linksLock = new();
    private readonly Random _seedRng;
    private TcpListener? _listener;
    private long _stalledUntilTicks;
    private long _refuseUntilTicks;
    private volatile bool _manualStall;
    private int _connIndex;

    public NetSimProxy(NetSimOptions options)
    {
        _o = options;
        _seedRng = options.Seed is { } s ? new Random(s) : new Random();
    }

    public NetSimStats Stats { get; } = new();
    public NetProfile Profile => _o.Profile;
    public int LocalPort { get; private set; }
    public bool IsStalled => _manualStall || Mono.Ticks < Interlocked.Read(ref _stalledUntilTicks);

    public void Start()
    {
        _listener = new TcpListener(_o.ListenAddress, _o.ListenPort);
        _listener.Start(512);
        LocalPort = ((IPEndPoint)_listener.LocalEndpoint).Port;
        Log($"netsim listening on {_o.ListenAddress}:{LocalPort} → {_o.TargetHost}:{_o.TargetPort} [{_o.Profile}]" +
            (_o.Interruptions && _o.Profile.InterruptMaxSec > 0
                ? $", interruption every ~{_o.InterruptEvery.TotalSeconds:0} s{(_o.DropOnInterrupt ? " (DROP connections)" : " (stall)")}"
                : ", interruptions off"));
        _ = Task.Run(AcceptLoopAsync);
        if (_o.Interruptions && _o.Profile.InterruptMaxSec > 0) _ = Task.Run(InterruptLoopAsync);
    }

    /// <summary>Freezes (true) / releases (false) all traffic in both directions.</summary>
    public void SetStalled(bool stalled)
    {
        _manualStall = stalled;
        Log(stalled ? "manual stall ON" : "manual stall OFF");
    }

    public void StallFor(TimeSpan d)
    {
        Interlocked.Exchange(ref _stalledUntilTicks, Mono.Ticks + (long)(d.TotalSeconds * System.Diagnostics.Stopwatch.Frequency));
        Interlocked.Increment(ref Stats.Interruptions);
        Log($"interruption: stall {d.TotalSeconds:0.0} s");
    }

    /// <summary>Hard-closes (RST) every proxied connection.</summary>
    public int DropAll()
    {
        Link[] links;
        lock (_linksLock) links = _links.ToArray();
        foreach (var l in links) l.Abort();
        Interlocked.Add(ref Stats.Drops, links.Length);
        return links.Length;
    }

    private void Log(string m) => _o.Log?.Invoke($"[netsim] {m}");

    private int NextSeed()
    {
        lock (_seedRng) return _seedRng.Next();
    }

    private async Task AcceptLoopAsync()
    {
        var ct = _cts.Token;
        while (!ct.IsCancellationRequested)
        {
            Socket client;
            try { client = await _listener!.AcceptSocketAsync(ct).ConfigureAwait(false); }
            catch (OperationCanceledException) { return; }
            catch (ObjectDisposedException) { return; }
            catch (SocketException ex) { Log($"accept failed: {ex.Message}"); continue; }

            if (Mono.Ticks < Interlocked.Read(ref _refuseUntilTicks))
            {
                Interlocked.Increment(ref Stats.ConnectionsRefused);
                Reset(client);
                continue;
            }
            _ = Task.Run(() => HandleAsync(client, ct));
        }
    }

    private async Task HandleAsync(Socket client, CancellationToken ct)
    {
        client.NoDelay = true;
        var server = new Socket(SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
        try
        {
            using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
            cts.CancelAfter(TimeSpan.FromSeconds(10));
            await server.ConnectAsync(_o.TargetHost, _o.TargetPort, cts.Token).ConfigureAwait(false);
        }
        catch (Exception ex)
        {
            Log($"upstream connect failed: {ex.Message}");
            Reset(client);
            server.Dispose();
            return;
        }

        int idx = Interlocked.Increment(ref _connIndex);
        var link = new Link(this, client, server, idx);
        lock (_linksLock) _links.Add(link);
        Interlocked.Increment(ref Stats.ConnectionsTotal);
        Interlocked.Increment(ref Stats.ConnectionsActive);
        try
        {
            await link.RunAsync(ct).ConfigureAwait(false);
        }
        finally
        {
            lock (_linksLock) _links.Remove(link);
            Interlocked.Decrement(ref Stats.ConnectionsActive);
        }
    }

    private async Task InterruptLoopAsync()
    {
        var ct = _cts.Token;
        var rng = new Random(NextSeed());
        try
        {
            while (!ct.IsCancellationRequested)
            {
                double wait = _o.InterruptEvery.TotalSeconds * (0.5 + rng.NextDouble());
                await Task.Delay(TimeSpan.FromSeconds(wait), ct).ConfigureAwait(false);
                double dur = _o.Profile.InterruptMinSec + rng.NextDouble() * (_o.Profile.InterruptMaxSec - _o.Profile.InterruptMinSec);
                if (_o.DropOnInterrupt)
                {
                    Interlocked.Increment(ref Stats.Interruptions);
                    Interlocked.Exchange(ref _refuseUntilTicks, Mono.Ticks + (long)(dur * System.Diagnostics.Stopwatch.Frequency));
                    int n = DropAll();
                    Log($"interruption: dropped {n} connection(s), refusing new ones for {dur:0.0} s");
                }
                else
                {
                    StallFor(TimeSpan.FromSeconds(dur));
                }
            }
        }
        catch (OperationCanceledException) { }
    }

    internal static void Reset(Socket s)
    {
        try { s.LingerState = new LingerOption(true, 0); } catch { /* ignore */ }
        try { s.Close(0); } catch { /* ignore */ }
    }

    public async ValueTask DisposeAsync()
    {
        _cts.Cancel();
        try { _listener?.Stop(); } catch { /* ignore */ }
        DropAll();
        await Task.Yield();
    }

    // ------------------------------------------------------------------------------------------

    private sealed class Link
    {
        private readonly NetSimProxy _p;
        private readonly Socket _client, _server;
        private readonly int _idx;
        private int _aborted;

        public Link(NetSimProxy p, Socket client, Socket server, int idx)
        {
            _p = p;
            _client = client;
            _server = server;
            _idx = idx;
        }

        public async Task RunAsync(CancellationToken ct)
        {
            var prof = _p._o.Profile;
            var up = new Pipe(_p, _client, _server, prof.UpKbps, prof, new Random(_p.NextSeed()), upstream: true);
            var down = new Pipe(_p, _server, _client, prof.DownKbps, prof, new Random(_p.NextSeed()), upstream: false);
            var tUp = up.RunAsync(ct);
            var tDown = down.RunAsync(ct);
            var first = await Task.WhenAny(tUp, tDown).ConfigureAwait(false);
            // If one direction failed hard (not a clean half-close), tear the whole link down.
            if (first.IsFaulted || (first == tUp ? up.Failed : down.Failed)) Abort();
            try { await Task.WhenAll(tUp, tDown).ConfigureAwait(false); } catch { /* ignore */ }
            Close();
        }

        public void Abort()
        {
            if (Interlocked.Exchange(ref _aborted, 1) != 0) return;
            Reset(_client);
            Reset(_server);
        }

        private void Close()
        {
            try { _client.Dispose(); } catch { /* ignore */ }
            try { _server.Dispose(); } catch { /* ignore */ }
        }
    }

    private readonly record struct Segment(byte[] Data, double ReleaseMs);

    /// <summary>One direction of a link.</summary>
    private sealed class Pipe
    {
        private readonly NetSimProxy _p;
        private readonly Socket _src, _dst;
        private readonly int _kbps;
        private readonly NetProfile _prof;
        private readonly Random _rng;
        private readonly bool _up;
        private readonly Channel<Segment> _q = Channel.CreateUnbounded<Segment>(new UnboundedChannelOptions { SingleReader = true, SingleWriter = true });
        private long _buffered;
        private double _linkFreeMs, _lastReleaseMs;

        public Pipe(NetSimProxy p, Socket src, Socket dst, int kbps, NetProfile prof, Random rng, bool upstream)
        {
            _p = p; _src = src; _dst = dst; _kbps = kbps; _prof = prof; _rng = rng; _up = upstream;
        }

        public bool Failed { get; private set; }

        public Task RunAsync(CancellationToken ct) => Task.WhenAll(ReadLoopAsync(ct), WriteLoopAsync(ct));

        private async Task ReadLoopAsync(CancellationToken ct)
        {
            var buf = new byte[16 * 1024];
            try
            {
                while (!ct.IsCancellationRequested)
                {
                    while (Interlocked.Read(ref _buffered) > _p._o.MaxBufferedBytes)
                        await Task.Delay(5, ct).ConfigureAwait(false);
                    int n = await _src.ReceiveAsync(buf, SocketFlags.None, ct).ConfigureAwait(false);
                    if (n == 0) break;
                    double now = Mono.NowMs;
                    for (int off = 0; off < n; off += SegmentSize)
                    {
                        int len = Math.Min(SegmentSize, n - off);
                        var data = buf.AsSpan(off, len).ToArray();
                        Interlocked.Add(ref _buffered, len);
                        _q.Writer.TryWrite(new Segment(data, Schedule(now, len)));
                    }
                }
            }
            catch (Exception)
            {
                Failed = true;
            }
            finally
            {
                _q.Writer.TryComplete();
            }
        }

        /// <summary>Release time for a segment: serialization (bandwidth) + one-way delay ± jitter + loss stall, monotonic.</summary>
        private double Schedule(double nowMs, int len)
        {
            double txStart = Math.Max(nowMs, _linkFreeMs);
            double txTime = _kbps > 0 ? len * 8.0 / _kbps : 0; // bits / (kbit/s) = ms
            _linkFreeMs = txStart + txTime;
            double delay = _prof.RttMs / 2.0;
            if (_prof.JitterMs > 0) delay += (_rng.NextDouble() - 0.5) * _prof.JitterMs;
            delay = Math.Max(0, delay);
            if (_prof.LossPercent > 0 && _rng.NextDouble() * 100 < _prof.LossPercent)
            {
                delay += _prof.RtoMs;
                if (_up) Interlocked.Increment(ref _p.Stats.LossEventsUp);
                else Interlocked.Increment(ref _p.Stats.LossEventsDown);
            }
            double release = Math.Max(_linkFreeMs + delay, _lastReleaseMs); // TCP: in-order delivery
            _lastReleaseMs = release;
            return release;
        }

        private async Task WriteLoopAsync(CancellationToken ct)
        {
            try
            {
                await foreach (var seg in _q.Reader.ReadAllAsync(ct).ConfigureAwait(false))
                {
                    double wait = seg.ReleaseMs - Mono.NowMs;
                    if (wait >= 1) await Task.Delay(TimeSpan.FromMilliseconds(wait), ct).ConfigureAwait(false);
                    while (_p.IsStalled) await Task.Delay(20, ct).ConfigureAwait(false);
                    int sent = 0;
                    while (sent < seg.Data.Length)
                        sent += await _dst.SendAsync(seg.Data.AsMemory(sent), SocketFlags.None, ct).ConfigureAwait(false);
                    Interlocked.Add(ref _buffered, -seg.Data.Length);
                    if (_up) { Interlocked.Add(ref _p.Stats.BytesUp, sent); Interlocked.Increment(ref _p.Stats.SegmentsUp); }
                    else { Interlocked.Add(ref _p.Stats.BytesDown, sent); Interlocked.Increment(ref _p.Stats.SegmentsDown); }
                }
                if (!Failed)
                {
                    try { _dst.Shutdown(SocketShutdown.Send); } catch { /* ignore */ }
                }
            }
            catch (Exception)
            {
                Failed = true;
            }
        }
    }
}
