using System.Collections.Concurrent;
using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

/// <summary>
/// Tiny in-process TLS server speaking the framing of PROTOCOL.md – used only by <c>selfcheck</c>
/// to exercise GameConnection/GameClient plumbing (it does not implement game logic).
/// </summary>
public sealed class FakeGameServer : IAsyncDisposable
{
    public sealed class Session
    {
        public required Stream Ssl { get; init; }
        public required Socket Socket { get; init; }
        public readonly SemaphoreSlim WriteLock = new(1, 1);
        public volatile bool Silent;
        public readonly ConcurrentQueue<(MoveInput move, double atMs)> Moves = new();
        public long PongsOk, PongsBad;
        public readonly ConcurrentDictionary<uint, ulong> PingsSent = new();
        public readonly List<string> Ops = new();

        public async Task SendAsync(FrameType t, byte[] payload)
        {
            if (Silent) return;
            var f = FrameCodec.Encode(t, payload);
            await WriteLock.WaitAsync();
            try { await Ssl.WriteAsync(f); await Ssl.FlushAsync(); }
            catch { /* closed */ }
            finally { WriteLock.Release(); }
        }

        public Task SendJsonAsync(FrameType t, object o) =>
            SendAsync(t, JsonSerializer.SerializeToUtf8Bytes(Json.ToElement(o), Json.Options));
    }

    private readonly TcpListener _listener = new(IPAddress.Loopback, 0);
    private readonly X509Certificate2 _cert;
    private readonly CancellationTokenSource _cts = new();
    private string _token = NewToken();

    private readonly OpenSslContext _tls;

    public FakeGameServer(X509Certificate2 serverCert) { _cert = serverCert; _tls = OpenSslContext.ForServer(serverCert); }

    public int Port { get; private set; }
    public TimeSpan PingInterval { get; set; } = TimeSpan.FromMilliseconds(300);
    public ConcurrentQueue<Session> Sessions { get; } = new();
    public Session? Last => Sessions.LastOrDefault();
    public int ResumeCount;
    /// <summary>hello/join serverId.</summary>
    public string ServerId { get; set; } = "fake";
    /// <summary>Cluster emulation: enterCity of these cities answers <c>{transfer}</c> to the given server.</summary>
    public ConcurrentDictionary<string, FakeGameServer> TransferTo { get; } = new();
    public int JoinCount;

    /// <summary>Fake join ticket understood by <see cref="FakeGameServer"/>: <c>fake:&lt;serverId&gt;:&lt;city&gt;</c>.</summary>
    public static string FakeTicket(string serverId, string city) => $"fake:{serverId}:{city}";

    private static string NewToken() => Convert.ToHexString(RandomNumberGenerator.GetBytes(32)).ToLowerInvariant();

    public void Start()
    {
        _listener.Start();
        Port = ((IPEndPoint)_listener.LocalEndpoint).Port;
        _ = Task.Run(AcceptLoop);
    }

    private async Task AcceptLoop()
    {
        while (!_cts.IsCancellationRequested)
        {
            Socket s;
            try { s = await _listener.AcceptSocketAsync(_cts.Token); }
            catch { return; }
            _ = Task.Run(() => HandleAsync(s));
        }
    }

    private async Task HandleAsync(Socket socket)
    {
        OpenSslStream ssl;
        try
        {
            ssl = await OpenSslStream.AcceptAsync(new NetworkStream(socket, true), _tls, _cts.Token);
        }
        catch
        {
            socket.Dispose();
            return;
        }
        var sess = new Session { Ssl = ssl, Socket = socket };
        Sessions.Enqueue(sess);
        _ = Task.Run(() => PingLoop(sess));
        var hdr = new byte[4];
        try
        {
            while (!_cts.IsCancellationRequested)
            {
                var f = await FrameCodec.ReadAsync(ssl, hdr, _cts.Token);
                if (f is null) break;
                var p = f.Value.Payload;
                switch (f.Value.Type)
                {
                    case FrameType.Pong:
                    {
                        var pp = PingPayload.Parse(p.Span);
                        if (sess.PingsSent.TryRemove(pp.Seq, out var t) && t == pp.TimeUs) Interlocked.Increment(ref sess.PongsOk);
                        else Interlocked.Increment(ref sess.PongsBad);
                        break;
                    }
                    case FrameType.CPing:
                    {
                        var cp = PingPayload.Parse(p.Span);
                        await sess.SendAsync(FrameType.CPong, new CPongPayload(cp.Seq, cp.TimeUs, Mono.NowUs).ToBytes());
                        break;
                    }
                    case FrameType.Move:
                        sess.Moves.Enqueue((MoveInput.Parse(p.Span), Mono.NowMs));
                        break;
                    case FrameType.Request:
                        await HandleRequest(sess, Json.Parse(p));
                        break;
                }
            }
        }
        catch { /* connection dropped */ }
        finally { ssl.Dispose(); }
    }

    private async Task PingLoop(Session s)
    {
        uint seq = 0;
        while (!_cts.IsCancellationRequested && s.Socket.Connected)
        {
            try { await Task.Delay(PingInterval, _cts.Token); } catch { return; }
            if (s.Silent) continue;
            var pp = new PingPayload(++seq, Mono.NowUs);
            s.PingsSent[pp.Seq] = pp.TimeUs;
            await s.SendAsync(FrameType.Ping, pp.ToBytes());
        }
    }

    private static object Profile => new
    {
        userId = 7, username = "fake", nickname = "Fake", level = 0, exp = 0, currency = 1000, modelId = "m1",
        appearance = new { face = "face1" }, inventory = Array.Empty<object>(),
    };

    private async Task HandleRequest(Session s, JsonElement req)
    {
        long rid = req.Long("rid") ?? 0;
        string op = req.Str("op") ?? "";
        lock (s.Ops) s.Ops.Add(op);
        object resp = op switch
        {
            "hello" => new { rid, ok = true, protocol = 1, serverId = ServerId, serverTimeMs = 0, devMode = true, pingIntervalMs = 300 },
            "join" => Join(rid, req.Str("ticket") ?? ""),
            "enterCity" when req.Str("cityId") is { } tc && TransferTo.TryGetValue(tc, out var dst) => new
            {
                rid, ok = true,
                transfer = new { serverId = dst.ServerId, host = "127.0.0.1", port = dst.Port, ticket = FakeTicket(dst.ServerId, tc), cityId = tc },
            },
            "login" => new { rid, ok = true, userId = 7, resumeToken = _token, profile = Profile, needCharacter = false },
            "resume" when req.Str("resumeToken") == _token => ResumeOk(rid),
            "resume" => new { rid, ok = false, err = "RESUME_INVALID", msg = "bad token" },
            "enterCity" => new
            {
                rid, ok = true, cityId = req.Str("cityId"), playerId = 5, spawn = new { x = 200, y = 0, z = 200, yaw = 0 },
                bounds = new { minX = 0, minZ = 0, maxX = 400, maxZ = 400 },
                players = new[] { new { playerId = 9, userId = 90, nickname = "Other", level = 1, modelId = "f1", x = 201, y = 0, z = 201, yaw = 0, anim = 0 } },
                vehicles = Array.Empty<object>(), tickRate = 20,
            },
            "echo" => (object)Json.Parse(MergeEcho(rid, req)),
            "slow" => null!,
            _ => new { rid, ok = false, err = "UNKNOWN_OP", msg = op },
        };
        if (resp != null) await s.SendJsonAsync(FrameType.Response, resp);
    }

    private object Join(long rid, string ticket)
    {
        var p = ticket.Split(':');
        if (p.Length != 3 || p[0] != "fake" || p[1] != ServerId)
            return new { rid, ok = false, err = "TICKET_INVALID", msg = "bad ticket" };
        Interlocked.Increment(ref JoinCount);
        object? city = p[2].Length == 0 ? null : EnterCityBody(p[2]);
        return new { rid, ok = true, userId = 7, resumeToken = _token, profile = Profile, needCharacter = false, serverId = ServerId, city };
    }

    private static object EnterCityBody(string cityId) => new
    {
        cityId, playerId = 6, spawn = new { x = 50, y = 0, z = 60, yaw = 0 },
        bounds = new { minX = 0, minZ = 0, maxX = 400, maxZ = 400 },
        players = new[] { new { playerId = 12, userId = 120, nickname = "There", level = 3, modelId = "m2", x = 51, y = 0, z = 61, yaw = 0, anim = 0 } },
        vehicles = Array.Empty<object>(), tickRate = 20,
    };

    private object ResumeOk(long rid)
    {
        Interlocked.Increment(ref ResumeCount);
        _token = NewToken();
        return new
        {
            rid, ok = true, userId = 7, resumeToken = _token, profile = Profile, restored = true,
            state = new
            {
                cityId = "city_b", playerId = 5, pos = new { x = 210, y = 0, z = 210, yaw = 90 }, facilityId = "b_photo",
                roomIds = Array.Empty<string>(),
                players = new[] { new { playerId = 9, userId = 90, nickname = "Other", level = 1, modelId = "f1", x = 201, y = 0, z = 201, yaw = 0, anim = 0 } },
            },
        };
    }

    private static string MergeEcho(long rid, JsonElement req)
    {
        using var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms))
        {
            w.WriteStartObject();
            w.WriteNumber("rid", rid);
            w.WriteBoolean("ok", true);
            w.WritePropertyName("echo");
            req.WriteTo(w);
            w.WriteEndObject();
        }
        return System.Text.Encoding.UTF8.GetString(ms.ToArray());
    }

    public async ValueTask DisposeAsync()
    {
        _cts.Cancel();
        _listener.Stop();
        foreach (var s in Sessions) { try { s.Ssl.Dispose(); } catch { /* ignore */ } }
        await Task.Yield();
        _tls.Dispose();
    }
}
