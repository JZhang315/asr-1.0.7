using System.Diagnostics;

namespace VirtualCity.TestClient.Net;

/// <summary>Monotonic clock helpers.</summary>
public static class Mono
{
    private static readonly double TicksToUs = 1_000_000.0 / Stopwatch.Frequency;
    private static readonly double TicksToMs = 1_000.0 / Stopwatch.Frequency;

    public static long Ticks => Stopwatch.GetTimestamp();
    public static ulong NowUs => (ulong)(Stopwatch.GetTimestamp() * TicksToUs);
    public static double NowMs => Stopwatch.GetTimestamp() * TicksToMs;
    public static double MsSince(long ticks) => (Stopwatch.GetTimestamp() - ticks) * TicksToMs;
    public static double ElapsedMs(long fromTicks, long toTicks) => (toTicks - fromTicks) * TicksToMs;
}

public readonly record struct RttSummary(
    int Count, double Min, double Mean, double Max, double P50, double P95, double P99, double Jitter, double Last)
{
    public static readonly RttSummary Empty = new(0, 0, 0, 0, 0, 0, 0, 0, 0);

    public override string ToString() => Count == 0
        ? "no samples"
        : $"n={Count} min={Min:0.0} mean={Mean:0.0} max={Max:0.0} p50={P50:0.0} p95={P95:0.0} p99={P99:0.0} jitter={Jitter:0.0} ms";

    /// <summary>Jitter = mean absolute difference between consecutive samples (in arrival order).</summary>
    public static RttSummary From(IReadOnlyList<double> samplesInOrder)
    {
        int n = samplesInOrder.Count;
        if (n == 0) return Empty;
        var sorted = samplesInOrder.ToArray();
        Array.Sort(sorted);
        double sum = 0, jit = 0;
        for (int i = 0; i < n; i++)
        {
            sum += samplesInOrder[i];
            if (i > 0) jit += Math.Abs(samplesInOrder[i] - samplesInOrder[i - 1]);
        }
        return new RttSummary(n, sorted[0], sum / n, sorted[^1],
            Percentile(sorted, 50), Percentile(sorted, 95), Percentile(sorted, 99),
            n > 1 ? jit / (n - 1) : 0, samplesInOrder[n - 1]);
    }

    /// <summary>Nearest-rank percentile on a sorted array.</summary>
    public static double Percentile(double[] sorted, double p)
    {
        if (sorted.Length == 0) return 0;
        int rank = (int)Math.Ceiling(p / 100.0 * sorted.Length);
        return sorted[Math.Clamp(rank - 1, 0, sorted.Length - 1)];
    }
}

/// <summary>Thread-safe RTT sample collector (bounded).</summary>
public sealed class RttStats
{
    private readonly object _lock = new();
    private readonly List<double> _samples = new();
    private readonly int _capacity;
    private int _windowStart;

    public RttStats(int capacity = 100_000) => _capacity = capacity;

    public int Count { get { lock (_lock) return _samples.Count; } }

    public void Add(double ms)
    {
        lock (_lock)
        {
            if (_samples.Count >= _capacity)
            {
                int drop = _capacity / 10;
                _samples.RemoveRange(0, drop);
                _windowStart = Math.Max(0, _windowStart - drop);
            }
            _samples.Add(ms);
        }
    }

    public RttSummary Summary()
    {
        lock (_lock) return RttSummary.From(_samples);
    }

    /// <summary>Summary of samples added since the previous call to this method.</summary>
    public RttSummary DrainWindow()
    {
        lock (_lock)
        {
            var w = _samples.GetRange(_windowStart, _samples.Count - _windowStart);
            _windowStart = _samples.Count;
            return RttSummary.From(w);
        }
    }

    public void Clear()
    {
        lock (_lock) { _samples.Clear(); _windowStart = 0; }
    }
}

/// <summary>Process-wide counters (all connections in this process). Used by the load generator.</summary>
public static class NetStats
{
    public static long WireBytesIn, WireBytesOut;
    public static long FramesIn, FramesOut;
    public static long RequestsSent, ResponsesOk, ResponsesErr, RequestTimeouts;
    public static long EventsIn, SnapshotsIn, CorrectionsIn, MovesOut, MovesCoalesced;
    public static long ProtocolErrors;
}

/// <summary>Per-connection counters.</summary>
public sealed class ConnectionCounters
{
    public long FramesIn, FramesOut, WireBytesIn, WireBytesOut;
    public long Requests, ResponsesOk, ResponsesErr, Timeouts;
    public long Events, Snapshots, Corrections, MovesSent, MovesCoalesced, PingsAnswered, CPingsSent, CPongs;
    public long ProtocolErrors;
}

/// <summary>Stream wrapper counting raw (TLS) bytes on the socket.</summary>
public sealed class CountingStream : Stream
{
    private readonly Stream _inner;
    private readonly ConnectionCounters? _counters;

    public CountingStream(Stream inner, ConnectionCounters? counters)
    {
        _inner = inner;
        _counters = counters;
    }

    private void CountIn(int n)
    {
        if (n <= 0) return;
        Interlocked.Add(ref NetStats.WireBytesIn, n);
        if (_counters != null) Interlocked.Add(ref _counters.WireBytesIn, n);
    }

    private void CountOut(int n)
    {
        Interlocked.Add(ref NetStats.WireBytesOut, n);
        if (_counters != null) Interlocked.Add(ref _counters.WireBytesOut, n);
    }

    public override bool CanRead => _inner.CanRead;
    public override bool CanSeek => false;
    public override bool CanWrite => _inner.CanWrite;
    public override long Length => throw new NotSupportedException();
    public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
    public override void Flush() => _inner.Flush();
    public override Task FlushAsync(CancellationToken ct) => _inner.FlushAsync(ct);
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();

    public override int Read(byte[] buffer, int offset, int count)
    {
        int n = _inner.Read(buffer, offset, count);
        CountIn(n);
        return n;
    }

    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct = default)
    {
        int n = await _inner.ReadAsync(buffer, ct).ConfigureAwait(false);
        CountIn(n);
        return n;
    }

    public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken ct) =>
        ReadAsync(buffer.AsMemory(offset, count), ct).AsTask();

    public override void Write(byte[] buffer, int offset, int count)
    {
        _inner.Write(buffer, offset, count);
        CountOut(count);
    }

    public override async ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken ct = default)
    {
        await _inner.WriteAsync(buffer, ct).ConfigureAwait(false);
        CountOut(buffer.Length);
    }

    public override Task WriteAsync(byte[] buffer, int offset, int count, CancellationToken ct) =>
        WriteAsync(buffer.AsMemory(offset, count), ct).AsTask();

    protected override void Dispose(bool disposing)
    {
        if (disposing) _inner.Dispose();
        base.Dispose(disposing);
    }
}
