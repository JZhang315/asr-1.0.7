using Arena.Client;
using Arena.Client.Protocol;

namespace Arena.TestClient;

/// <summary>
/// Records every inbound frame of one client so a test can wait for "the next X that matches",
/// in arrival order, with a timeout. Frames are consumed when matched.
/// </summary>
public sealed class FrameLog
{
    private readonly object _gate = new();
    private readonly List<(MsgId id, byte[] body, DateTime at)> _frames = new();
    private readonly SemaphoreSlim _signal = new(0, int.MaxValue);
    private readonly GameClient _client;

    public FrameLog(GameClient client)
    {
        _client = client;
        client.FrameReceived += OnFrame;
    }

    private void OnFrame(MsgId id, byte[] body)
    {
        lock (_gate) _frames.Add((id, body, DateTime.UtcNow));
        _signal.Release();
    }

    public int Count(MsgId id)
    {
        lock (_gate) return _frames.Count(f => f.id == id);
    }

    /// <summary>Drops everything recorded so far.</summary>
    public void Clear()
    {
        lock (_gate) _frames.Clear();
    }

    /// <summary>Waits for a frame with the given id (optionally satisfying a predicate) and returns its body.</summary>
    public async Task<byte[]> WaitAsync(MsgId id, TimeSpan timeout, Func<byte[], bool>? pred = null)
        => (await WaitWithTimeAsync(id, timeout, pred).ConfigureAwait(false)).body;

    /// <summary>Same as WaitAsync but also returns the UTC time the frame arrived (for timing assertions).</summary>
    public async Task<(byte[] body, DateTime at)> WaitWithTimeAsync(MsgId id, TimeSpan timeout, Func<byte[], bool>? pred = null)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (true)
        {
            lock (_gate)
            {
                for (int i = 0; i < _frames.Count; i++)
                {
                    if (_frames[i].id == id && (pred == null || pred(_frames[i].body)))
                    {
                        var hit = (_frames[i].body, _frames[i].at);
                        _frames.RemoveAt(i);
                        return hit;
                    }
                }
            }
            var remaining = deadline - DateTime.UtcNow;
            if (remaining <= TimeSpan.Zero)
                throw new TimeoutException($"{_client.Options.Name}: no {id} within {timeout.TotalSeconds:F0}s");
            await _signal.WaitAsync(remaining).ConfigureAwait(false);
        }
    }

    public async Task<T> WaitAsync<T>(MsgId id, Func<byte[], T?> decode, TimeSpan timeout, Func<T, bool>? pred = null) where T : class
        => (await WaitWithTimeAsync(id, decode, timeout, pred).ConfigureAwait(false)).msg;

    public async Task<(T msg, DateTime at)> WaitWithTimeAsync<T>(MsgId id, Func<byte[], T?> decode, TimeSpan timeout, Func<T, bool>? pred = null) where T : class
    {
        var (body, at) = await WaitWithTimeAsync(id, timeout, b =>
        {
            var m = decode(b);
            return m != null && (pred == null || pred(m));
        }).ConfigureAwait(false);
        return (decode(body)!, at);
    }
}
