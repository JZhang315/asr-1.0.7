using System.Collections.Concurrent;
using System.Text.Json;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Client;

public sealed class GameClientOptions
{
    public ConnectionOptions Connection { get; set; } = new();
    public bool AutoReconnect { get; set; } = true;
    public TimeSpan BackoffInitial { get; set; } = TimeSpan.FromMilliseconds(500);
    public TimeSpan BackoffMax { get; set; } = TimeSpan.FromSeconds(15);
    public int MaxReconnectAttempts { get; set; } = 30;
    public string ClientId { get; set; } = "VirtualCity.TestClient/1.0";
    public int EventLogCapacity { get; set; } = 4000;

    /// <summary>Cluster mode (PROTOCOL.md §9): register/login/resume go through this gateway. Null = single server.</summary>
    public GatewayClient? Gateway { get; set; }
    /// <summary>Follow <c>enterCity → {transfer}</c> automatically (reconnect + join, return the city as the enterCity response).</summary>
    public bool FollowTransfers { get; set; } = true;
}

/// <summary>Another player as known from spawn/despawn events and snapshots.</summary>
public sealed class RemotePlayer
{
    public long PlayerId { get; init; }
    public long UserId { get; set; }
    public string? Nickname { get; set; }
    public int Level { get; set; }
    public string? ModelId { get; set; }
    public float X { get; set; }
    public float Y { get; set; }
    public float Z { get; set; }
    public float Yaw { get; set; }
    public byte Anim { get; set; }
    public byte State { get; set; }
    public string? VehicleId { get; set; }
    public long SnapshotUpdates { get; set; }
    public DateTime LastUpdateUtc { get; set; } = DateTime.UtcNow;
    public bool LinkDead => (State & 2) != 0;
    public bool InVehicle => (State & 1) != 0;

    public double DistanceTo(double x, double z) => Math.Sqrt((X - x) * (X - x) + (Z - z) * (Z - z));

    public override string ToString() =>
        $"#{PlayerId} u{UserId} {Nickname} ({X:0.0},{Z:0.0}) anim={Anim} state={State}{(LinkDead ? " LINKDEAD" : "")}";
}

public sealed record LoggedEvent(long Seq, string Ev, JsonElement Data, DateTime AtUtc);

public sealed class ClientCounters
{
    public long ReconnectAttempts, ReconnectSucceeded, ReconnectRestored, ReconnectFailed, LinkDeadDetections;
    public long Corrections, ConnectionsLost;
    public long Transfers, ServerSwitches;
}

/// <summary>
/// High-level client: keeps the session (resumeToken, profile, city/position, known players),
/// reconnects automatically with bounded exponential backoff + jitter and resumes the session.
/// Thread-safe; server events are processed on the connection's reader task.
/// </summary>
public sealed class GameClient : IAsyncDisposable
{
    private readonly GameClientOptions _opts;
    private readonly object _state = new();
    private readonly object _logLock = new();
    private readonly List<LoggedEvent> _events = new();
    private readonly CancellationTokenSource _lifetime = new();
    private readonly Random _rng = new();
    private TaskCompletionSource _signal = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private TaskCompletionSource _connectedTcs = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private long _eventSeq;
    private int _reconnecting;
    private ConnectionOptions _endpoint;
    private volatile bool _disposed, _kicked;

    public GameClient(GameClientOptions opts, string? name = null)
    {
        _opts = opts;
        _endpoint = opts.Connection;
        Name = name ?? opts.Connection.Name;
    }

    public string Name { get; set; }
    public GameClientOptions Options => _opts;
    public GameConnection? Connection { get; private set; }
    public bool IsConnected => Connection?.IsOpen == true;
    public bool IsReconnecting => Volatile.Read(ref _reconnecting) != 0;
    public bool AutoReconnect { get; set; }
    /// <summary>When true, the reconnect loop waits (lets tests observe the link-dead state).</summary>
    public bool HoldReconnects { get; set; }

    public JsonElement? Hello { get; private set; }
    public bool DevMode => Hello?.Bool("devMode") == true;
    /// <summary><c>serverId</c> from the latest <c>hello</c> (the server this client is currently connected to).</summary>
    public string? ServerId => Hello?.Str("serverId");
    /// <summary>Endpoint of the current game server (changes on cluster login/transfer/resume redirects).</summary>
    public ConnectionOptions CurrentEndpoint => _endpoint;
    public bool UsesGateway => _opts.Gateway != null;
    public JsonElement? LastJoin { get; private set; }
    public GatewayResult? LastGatewayLogin { get; private set; }
    public GatewayResult? LastGatewayResume { get; private set; }
    /// <summary>Last <c>transfer</c> followed by enterCity (cluster mode).</summary>
    public ServerEndpoint? LastTransfer { get; private set; }
    /// <summary>The connection replaced by the last server switch (closed by then).</summary>
    public GameConnection? PreviousConnection { get; private set; }
    public string? Username { get; private set; }
    public string? Password { get; private set; }
    public long UserId { get; private set; }
    public string? ResumeToken { get; private set; }
    public JsonElement? Profile { get; private set; }
    public JsonElement? LastLogin { get; private set; }
    public JsonElement? LastResume { get; private set; }
    public string? Nickname => Profile?.Str("nickname");

    public string? CityId { get; private set; }
    public long? PlayerId { get; private set; }
    public string? FacilityId { get; private set; }
    public float X { get; private set; }
    public float Y { get; private set; }
    public float Z { get; private set; }
    public float Yaw { get; private set; }
    public Pose? LastCorrection { get; private set; }
    public JsonElement? Bounds { get; private set; }

    public ConcurrentDictionary<long, RemotePlayer> Players { get; } = new();
    public RttStats Rtt { get; } = new(50_000);
    public ClientCounters Counters { get; } = new();
    public long EventMark => Interlocked.Read(ref _eventSeq);

    public event Action<GameClient, string>? Log;
    public event Action<GameClient, string, JsonElement>? EventReceived;
    public event Action<GameClient, Snapshot>? SnapshotReceived;
    public event Action<GameClient, double>? RttSampled;
    public event Action<GameClient, bool>? Reconnected;
    public event Action<GameClient, Exception?>? ConnectionLost;

    // ------------------------------------------------------------------------------------------
    // Connection management
    // ------------------------------------------------------------------------------------------

    /// <summary>Connects (TLS) and performs <c>hello</c>.</summary>
    public async Task<JsonElement> ConnectAsync(CancellationToken ct = default)
    {
        AutoReconnect = _opts.AutoReconnect;
        var conn = await GameConnection.ConnectAsync(_endpoint, ct).ConfigureAwait(false);
        Attach(conn);
        try
        {
            var hello = await HelloAsync(conn, ct).ConfigureAwait(false);
            _connectedTcs.TrySetResult();
            return hello;
        }
        catch
        {
            conn.Abort("hello failed");
            throw;
        }
    }

    private async Task<JsonElement> HelloAsync(GameConnection conn, CancellationToken ct)
    {
        var hello = await conn.RequestAsync("hello", new { protocol = 1, client = _opts.ClientId }, null, ct)
            .ConfigureAwait(false);
        Hello = hello;
        return hello;
    }

    private void Attach(GameConnection conn)
    {
        conn.EventReceived += OnEvent;
        conn.SnapshotReceived += OnSnapshot;
        conn.RttSampled += (_, ms) =>
        {
            Rtt.Add(ms);
            RttSampled?.Invoke(this, ms);
        };
        conn.Closed += OnConnectionClosed;
        conn.Diagnostic += (_, m) => Emit($"protocol: {m}");
        Connection = conn;
        Pulse();
    }

    private async Task<GameConnection> GetConnectionAsync(TimeSpan timeout, CancellationToken ct)
    {
        var c = Connection;
        if (c is { IsOpen: true } && !IsReconnecting) return c;
        if (!IsReconnecting || _disposed)
            throw new ConnectionClosedException($"{Name}: not connected", c?.CloseReason);
        var t = _connectedTcs.Task;
        var done = await Task.WhenAny(t, Task.Delay(timeout, ct)).ConfigureAwait(false);
        if (done != t || Connection is not { IsOpen: true } nc)
            throw new ConnectionClosedException($"{Name}: still reconnecting after {timeout.TotalSeconds:0.#} s");
        return nc;
    }

    /// <summary>Simulates an abrupt connection loss (RST). Auto-reconnect kicks in if enabled.</summary>
    public void DropConnection() => Connection?.Abort("simulated connection drop");

    private void OnConnectionClosed(GameConnection conn, Exception? reason)
    {
        if (!ReferenceEquals(conn, Connection)) return;
        if (conn.TransferReceived)
        {
            Emit("connection closed after a cluster transfer (expected)");
            return;
        }
        Interlocked.Increment(ref Counters.ConnectionsLost);
        if (reason is LinkDeadException) Interlocked.Increment(ref Counters.LinkDeadDetections);
        Emit($"connection lost: {reason?.Message ?? "closed"}");
        Pulse();
        if (_disposed || !AutoReconnect || _kicked || ResumeToken == null)
        {
            ConnectionLost?.Invoke(this, reason);
            return;
        }
        if (Interlocked.Exchange(ref _reconnecting, 1) == 1) return;
        Interlocked.Exchange(ref _connectedTcs, new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously));
        _ = Task.Run(() => ReconnectLoopAsync(reason));
    }

    private async Task ReconnectLoopAsync(Exception? reason)
    {
        var ct = _lifetime.Token;
        string? prevCity;
        string? prevFacility;
        lock (_state) { prevCity = CityId; prevFacility = FacilityId; }
        try
        {
            for (int attempt = 1; attempt <= _opts.MaxReconnectAttempts && !ct.IsCancellationRequested; attempt++)
            {
                while (HoldReconnects && !ct.IsCancellationRequested) await Task.Delay(50, ct).ConfigureAwait(false);

                // Bounded exponential backoff with "equal jitter": d/2 + rand(0, d/2).
                double baseMs = attempt == 1
                    ? 200
                    : Math.Min(_opts.BackoffMax.TotalMilliseconds,
                        _opts.BackoffInitial.TotalMilliseconds * Math.Pow(2, attempt - 2));
                double delay;
                lock (_rng) delay = baseMs / 2 + _rng.NextDouble() * baseMs / 2;
                Emit($"reconnect attempt {attempt} in {delay:0} ms");
                await Task.Delay(TimeSpan.FromMilliseconds(delay), ct).ConfigureAwait(false);
                Interlocked.Increment(ref Counters.ReconnectAttempts);

                GameConnection? conn = null;
                try
                {
                    var target = await ReconnectTargetAsync(ct).ConfigureAwait(false);
                    conn = await GameConnection.ConnectAsync(target, ct).ConfigureAwait(false);
                    _endpoint = target;
                    Attach(conn);
                    await HelloAsync(conn, ct).ConfigureAwait(false);
                    bool restored = await ResumeOrReloginAsync(conn, prevCity, ct).ConfigureAwait(false);
                    Interlocked.Increment(ref Counters.ReconnectSucceeded);
                    if (restored) Interlocked.Increment(ref Counters.ReconnectRestored);
                    Emit($"reconnected (restored={restored}, city={CityId}, facility={FacilityId ?? "-"}, prevFacility={prevFacility ?? "-"})");
                    Interlocked.Exchange(ref _reconnecting, 0);
                    _connectedTcs.TrySetResult();
                    Pulse();
                    Reconnected?.Invoke(this, restored);
                    return;
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested)
                {
                    conn?.Abort("disposed");
                    break;
                }
                catch (Exception ex)
                {
                    Emit($"reconnect attempt {attempt} failed: {ex.Message}");
                    conn?.Abort("reconnect failed");
                    if (!ReferenceEquals(Connection, conn)) Connection?.Abort("reconnect failed");
                    if (ex is GameErrorException { Err: "ACCOUNT_BANNED" or "MAINTENANCE" } ge && attempt >= 3)
                    {
                        Emit($"giving up: {ge.Err}");
                        break;
                    }
                }
            }
        }
        catch (OperationCanceledException) { }
        Interlocked.Increment(ref Counters.ReconnectFailed);
        Interlocked.Exchange(ref _reconnecting, 0);
        Emit("reconnect gave up");
        Pulse();
        ConnectionLost?.Invoke(this, reason);
    }

    /// <summary>resume(token); falls back to login if the token is invalid; re-enters the previous city when not restored.</summary>
    private async Task<bool> ResumeOrReloginAsync(GameConnection conn, string? prevCity, CancellationToken ct)
    {
        var token = ResumeToken;
        var resp = await conn.SendRequestAsync("resume", new { resumeToken = token }, null, ct).ConfigureAwait(false);
        bool restored;
        if (resp.Ok)
        {
            ApplyResponse("resume", null, resp.Root);
            restored = resp.Root.Bool("restored") == true;
        }
        else if (resp.Err == "RESUME_INVALID" && Username != null && Password != null && _opts.Gateway != null)
        {
            Emit("resume token rejected (RESUME_INVALID) – logging in again via the gateway");
            await ReloginViaGatewayAsync(conn, prevCity, ct).ConfigureAwait(false);
            restored = false;
        }
        else if (resp.Err == "RESUME_INVALID" && Username != null && Password != null)
        {
            Emit("resume token rejected (RESUME_INVALID) – logging in again");
            var login = await conn.RequestAsync("login", new { username = Username, password = Password }, null, ct)
                .ConfigureAwait(false);
            ApplyResponse("login", null, login);
            restored = false;
        }
        else
        {
            resp.EnsureOk();
            return false;
        }

        if (!restored && prevCity != null && CityId == null)
        {
            Emit($"session not restored – re-entering {prevCity}");
            var cur = Connection ?? conn;
            var enter = await cur.SendRequestAsync("enterCity", new { cityId = prevCity }, null, ct).ConfigureAwait(false);
            if (enter.Ok && ClusterProtocol.ParseTransfer(enter.Root) is { } tr)
                Emit($"re-entering {prevCity} answered with a transfer to {tr} – not followed during reconnect");
            else if (enter.Ok) ApplyResponse("enterCity", null, enter.Root);
            else Emit($"re-entering {prevCity} failed: {enter.Err} {enter.Msg}");
        }
        return restored;
    }

    // ------------------------------------------------------------------------------------------
    // Requests
    // ------------------------------------------------------------------------------------------

    /// <summary>Sends a request; returns the response (ok or error). Waits for an in-progress reconnect.</summary>
    public async Task<GameResponse> RequestAsync(string op, object? fields = null, TimeSpan? timeout = null,
        CancellationToken ct = default)
    {
        var to = timeout ?? _opts.Connection.RequestTimeout;
        var conn = await GetConnectionAsync(to, ct).ConfigureAwait(false);
        JsonElement? f = fields is null ? null : Json.ToElement(fields);
        var resp = await conn.SendRequestAsync(op, f, to, ct).ConfigureAwait(false);
        if (resp.Ok) ApplyResponse(op, f, resp.Root);
        if (op == "enterCity" && resp.Ok && _opts.FollowTransfers && ClusterProtocol.ParseTransfer(resp.Root) is { } t)
            return await FollowTransferAsync(t, resp, ct).ConfigureAwait(false);
        return resp;
    }

    /// <summary>Sends a request and throws <see cref="GameErrorException"/> on ok:false.</summary>
    public async Task<JsonElement> CallAsync(string op, object? fields = null, TimeSpan? timeout = null,
        CancellationToken ct = default) =>
        (await RequestAsync(op, fields, timeout, ct).ConfigureAwait(false)).EnsureOk();

    /// <summary>register on the game server, or <c>POST /v1/register</c> on the gateway in cluster mode.</summary>
    public async Task<GameResponse> RegisterAsync(string username, string password, string nickname, CancellationToken ct = default)
    {
        if (_opts.Gateway is { } g)
            return (await g.RegisterAsync(username, password, nickname, ct).ConfigureAwait(false)).ToGameResponse("register");
        return await RequestAsync("register", new { username, password, nickname }, null, ct).ConfigureAwait(false);
    }

    /// <summary>login on the game server, or gateway login → connect to the assigned server → hello → join in cluster mode.</summary>
    public async Task<GameResponse> LoginAsync(string username, string password, CancellationToken ct = default)
    {
        if (_opts.Gateway != null) return await LoginViaGatewayAsync(username, password, null, ct).ConfigureAwait(false);
        var r = await RequestAsync("login", new { username, password }, null, ct).ConfigureAwait(false);
        if (r.Ok)
        {
            Username = username;
            Password = password;
        }
        return r;
    }

    public Task<GameResponse> SelectCharacterAsync(string modelId, CancellationToken ct = default) =>
        RequestAsync("selectCharacter", new { modelId }, null, ct);

    public Task<GameResponse> EnterCityAsync(string cityId, CancellationToken ct = default) =>
        RequestAsync("enterCity", new { cityId }, null, ct);

    public Task<GameResponse> TeleportAsync(double x, double z, CancellationToken ct = default) =>
        RequestAsync("devTeleport", new { x, z }, null, ct);

    public Task<GameResponse> ChatAsync(string channel, string text, long? to = null, string? roomId = null,
        CancellationToken ct = default) =>
        RequestAsync("chat", new { channel, text, to, roomId }, null, ct);

    /// <summary>Logout (best effort) and graceful close. Disables auto-reconnect.</summary>
    public async Task ShutdownAsync(bool logout = true)
    {
        AutoReconnect = false;
        var c = Connection;
        if (c is { IsOpen: true })
        {
            if (logout && ResumeToken != null)
            {
                try { await c.SendRequestAsync("logout", (JsonElement?)null, TimeSpan.FromSeconds(3)).ConfigureAwait(false); }
                catch { /* best effort */ }
            }
            await c.CloseAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false);
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (_disposed) return;
        try { await ShutdownAsync().ConfigureAwait(false); } catch { /* ignore */ }
        _disposed = true;
        _lifetime.Cancel();
        Connection?.Close(null);
    }

    // ------------------------------------------------------------------------------------------
    // Cluster mode (PROTOCOL.md §9): gateway login, join tickets, transfers, resume lookup
    // ------------------------------------------------------------------------------------------

    /// <summary><c>join {ticket}</c> on the current connection (after hello). Applies it like a login (+ <c>city</c>).</summary>
    public Task<GameResponse> JoinAsync(string ticket, CancellationToken ct = default) =>
        RequestAsync("join", new { ticket }, null, ct);

    /// <summary>
    /// Gateway <c>POST /v1/login</c> → (re)connect to the assigned server unless this connection already is an
    /// unauthenticated connection to it → <c>hello</c> → <c>join {ticket}</c>. Gateway errors come back as a failed
    /// response (<c>err</c> = gateway <c>error</c>, plus <c>httpStatus</c>).
    /// </summary>
    public async Task<GameResponse> LoginViaGatewayAsync(string username, string password, string? cityId = null,
        CancellationToken ct = default)
    {
        var g = _opts.Gateway ?? throw new InvalidOperationException($"{Name}: no gateway configured (--gateway)");
        var gr = await g.LoginAsync(username, password, cityId, ct).ConfigureAwait(false);
        // SERVER_FULL / CLUSTER_UNAVAILABLE are transient (player counts reach the gateway with ~2 s delay): retry briefly
        for (int attempt = 1; !gr.Ok && gr.Error is "SERVER_FULL" or "CLUSTER_UNAVAILABLE" && attempt <= 6; attempt++)
        {
            Emit($"gateway login: {gr.Error}, retry {attempt}/6");
            await Task.Delay(500 * attempt, ct).ConfigureAwait(false);
            gr = await g.LoginAsync(username, password, cityId, ct).ConfigureAwait(false);
        }
        LastGatewayLogin = gr;
        if (!gr.Ok) return gr.ToGameResponse("login");
        var ep = ClusterProtocol.ParseEndpoint(gr.Body!.Value);
        if (ep?.Ticket == null) return BadGatewayResponse("login", gr);
        Emit($"gateway login → {ep}");
        await EnsureServerAsync(ep, ct).ConfigureAwait(false);
        var join = await JoinAsync(ep.Ticket, ct).ConfigureAwait(false);
        if (join.Ok)
        {
            Username = username;
            Password = password;
        }
        return join;
    }

    /// <summary>
    /// Gateway <c>POST /v1/resume</c> → connect to the returned server → <c>resume</c> (explicit variant of what the
    /// automatic reconnect does in cluster mode). Returns the resume response (or the gateway error).
    /// </summary>
    public async Task<GameResponse> ResumeViaGatewayAsync(CancellationToken ct = default)
    {
        var g = _opts.Gateway ?? throw new InvalidOperationException($"{Name}: no gateway configured (--gateway)");
        var token = ResumeToken ?? throw new InvalidOperationException($"{Name}: no resume token");
        var gr = await g.ResumeAsync(token, ct).ConfigureAwait(false);
        LastGatewayResume = gr;
        if (!gr.Ok) return gr.ToGameResponse("resume");
        var ep = ClusterProtocol.ParseEndpoint(gr.Body!.Value);
        if (ep == null) return BadGatewayResponse("resume", gr);
        await SwitchServerAsync(ep.Host, ep.Port, ct).ConfigureAwait(false);
        return await RequestAsync("resume", new { resumeToken = token }, null, ct).ConfigureAwait(false);
    }

    private static GameResponse BadGatewayResponse(string op, GatewayResult gr) =>
        new(op, Json.ToElement(new { ok = false, err = "BAD_GATEWAY_RESPONSE", msg = gr.Brief() }), gr.Elapsed);

    /// <summary>Reuses the current connection if it is an open, unauthenticated connection to <paramref name="ep"/>'s server.</summary>
    private async Task EnsureServerAsync(ServerEndpoint ep, CancellationToken ct)
    {
        if (Connection is { IsOpen: true } && !IsReconnecting && ResumeToken == null && ServerId == ep.ServerId) return;
        await SwitchServerAsync(ep.Host, ep.Port, ct).ConfigureAwait(false);
    }

    /// <summary>
    /// Closes the current connection (without triggering auto-reconnect) and connects + hellos to another game server.
    /// Session state, event log, counters and subscribers of this <see cref="GameClient"/> are kept.
    /// </summary>
    public async Task<JsonElement> SwitchServerAsync(string host, int port, CancellationToken ct = default)
    {
        var old = Connection;
        if (old != null)
        {
            old.Closed -= OnConnectionClosed;
            if (old.IsOpen)
            {
                try { await old.CloseAsync(TimeSpan.FromSeconds(2)).ConfigureAwait(false); } catch { /* best effort */ }
            }
            PreviousConnection = old;
        }
        var target = _opts.Connection.ForServer(host, port);
        Emit($"switching server → {host}:{port}{(target.TargetHost != null ? $" (via {target.Host}:{target.Port})" : "")}");
        var conn = await GameConnection.ConnectAsync(target, ct).ConfigureAwait(false);
        _endpoint = target;
        Attach(conn);
        Interlocked.Increment(ref Counters.ServerSwitches);
        try
        {
            var hello = await HelloAsync(conn, ct).ConfigureAwait(false);
            _connectedTcs.TrySetResult();
            return hello;
        }
        catch
        {
            conn.Abort("hello failed");
            throw;
        }
    }

    /// <summary>enterCity answered <c>{transfer}</c>: reconnect to the target, join with the ticket, return <c>city</c> as the enterCity response.</summary>
    private async Task<GameResponse> FollowTransferAsync(ServerEndpoint t, GameResponse transferResp, CancellationToken ct)
    {
        LastTransfer = t;
        Interlocked.Increment(ref Counters.Transfers);
        Emit($"enterCity → transfer to {t}");
        long start = Mono.Ticks;
        if (t.Ticket == null)
            return new GameResponse("enterCity", Json.ToElement(new { ok = false, err = "BAD_TRANSFER", msg = "transfer without ticket" }), transferResp.Elapsed);
        await SwitchServerAsync(t.Host, t.Port, ct).ConfigureAwait(false);
        var join = await JoinAsync(t.Ticket, ct).ConfigureAwait(false);
        var elapsed = transferResp.Elapsed + TimeSpan.FromMilliseconds(Mono.MsSince(start));
        if (!join.Ok) return new GameResponse("enterCity", join.Root, elapsed);
        var city = ClusterProtocol.CityResultFromJoin(join.Root)
                   ?? Json.ToElement(new { ok = false, err = "TRANSFER_NO_CITY", msg = "join after transfer returned neither city nor cityError" });
        return new GameResponse("enterCity", city, elapsed);
    }

    /// <summary>Where to reconnect: in cluster mode ask the gateway (<c>/v1/resume</c>), else the current endpoint.</summary>
    private async Task<ConnectionOptions> ReconnectTargetAsync(CancellationToken ct)
    {
        if (_opts.Gateway is not { } g || ResumeToken is not { } token) return _endpoint;
        try
        {
            var gr = await g.ResumeAsync(token, ct).ConfigureAwait(false);
            LastGatewayResume = gr;
            if (gr.Ok && ClusterProtocol.ParseEndpoint(gr.Body!.Value) is { } ep)
            {
                Emit($"gateway resume lookup → {ep}");
                return _opts.Connection.ForServer(ep.Host, ep.Port);
            }
            Emit($"gateway resume lookup failed: {gr.Brief()}");
        }
        catch (Exception ex) when (ex is not OperationCanceledException || !ct.IsCancellationRequested)
        {
            Emit($"gateway resume lookup failed: {ex.Message}");
        }
        return _endpoint;
    }

    /// <summary>Reconnect fallback in cluster mode: gateway login (city = previous city) → join, switching server if needed.</summary>
    private async Task ReloginViaGatewayAsync(GameConnection conn, string? prevCity, CancellationToken ct)
    {
        var g = _opts.Gateway!;
        var gr = await g.LoginAsync(Username!, Password!, prevCity, ct).ConfigureAwait(false);
        LastGatewayLogin = gr;
        if (!gr.Ok) gr.ToGameResponse("login").EnsureOk();
        var ep = ClusterProtocol.ParseEndpoint(gr.Body!.Value);
        if (ep?.Ticket == null) BadGatewayResponse("login", gr).EnsureOk();
        var target = conn;
        if (ServerId != ep!.ServerId)
        {
            var opts = _opts.Connection.ForServer(ep.Host, ep.Port);
            conn.Closed -= OnConnectionClosed;
            conn.Abort("relogin on another server");
            target = await GameConnection.ConnectAsync(opts, ct).ConfigureAwait(false);
            _endpoint = opts;
            Attach(target);
            await HelloAsync(target, ct).ConfigureAwait(false);
        }
        var join = await target.RequestAsync("join", new { ticket = ep.Ticket }, null, ct).ConfigureAwait(false);
        ApplyResponse("join", null, join);
    }

    // ------------------------------------------------------------------------------------------
    // Movement
    // ------------------------------------------------------------------------------------------

    /// <summary>Updates the local position and queues a MOVE (coalesced ≤10 Hz by the connection).</summary>
    public void Move(float x, float y, float z, float yaw, Anim anim, bool running = false)
    {
        lock (_state) { X = x; Y = y; Z = z; Yaw = yaw; }
        Connection?.QueueMove(x, y, z, yaw, (byte)anim, (byte)(running ? 1 : 0));
    }

    /// <summary>
    /// Walks in a straight line to (x,z) at <paramref name="speed"/> m/s, queuing a MOVE every
    /// 1/<paramref name="hz"/> s; step length follows real elapsed time so the server's speed budget holds.
    /// </summary>
    public async Task WalkToAsync(double tx, double tz, double speed = 5.5, double hz = 10, CancellationToken ct = default)
    {
        var anim = speed > 3 ? Anim.Run : Anim.Walk;
        long last = Mono.Ticks;
        while (!ct.IsCancellationRequested)
        {
            await Task.Delay(TimeSpan.FromSeconds(1.0 / hz), ct).ConfigureAwait(false);
            double dt = Mono.MsSince(last) / 1000.0;
            last = Mono.Ticks;
            float x, y, z;
            lock (_state) { x = X; y = Y; z = Z; }
            double dx = tx - x, dz = tz - z;
            double dist = Math.Sqrt(dx * dx + dz * dz);
            if (dist < 0.01) break;
            double step = Math.Min(dist, speed * Math.Min(dt, 0.5));
            float nx = (float)(x + dx / dist * step), nz = (float)(z + dz / dist * step);
            float yaw = (float)((Math.Atan2(dx, dz) * 180 / Math.PI + 360) % 360);
            Move(nx, y, nz, yaw, step >= dist ? Anim.Idle : anim, anim == Anim.Run);
            if (step >= dist) break;
        }
    }

    // ------------------------------------------------------------------------------------------
    // State tracking
    // ------------------------------------------------------------------------------------------

    private void ApplyResponse(string op, JsonElement? req, JsonElement r)
    {
        lock (_state)
        {
            switch (op)
            {
                case "login":
                    UserId = r.Long("userId") ?? 0;
                    ResumeToken = r.Str("resumeToken");
                    if (r.Get("profile") is { } p) Profile = p;
                    LastLogin = r;
                    _kicked = false;
                    if (req is { } lr && lr.Str("username") is { } u && lr.Str("password") is { } pw)
                    {
                        Username = u;
                        Password = pw;
                    }
                    ClearWorld();
                    break;
                case "join":
                    UserId = r.Long("userId") ?? 0;
                    ResumeToken = r.Str("resumeToken");
                    if (r.Get("profile") is { } jp) Profile = jp;
                    LastLogin = r;
                    LastJoin = r;
                    _kicked = false;
                    ClearWorld();
                    if (r.Get("city") is { ValueKind: JsonValueKind.Object } jc) ApplyEnterCity(jc, null);
                    break;
                case "resume":
                    UserId = r.Long("userId") ?? UserId;
                    ResumeToken = r.Str("resumeToken") ?? ResumeToken;
                    if (r.Get("profile") is { } rp) Profile = rp;
                    LastResume = r;
                    ClearWorld();
                    if (r.Get("state") is { ValueKind: JsonValueKind.Object } st) ApplyState(st);
                    break;
                case "logout":
                    ResumeToken = null;
                    ClearWorld();
                    break;
                case "selectCharacter":
                case "devGrantExp":
                case "devSetCurrency":
                    if (r.Get("profile") is { } sp) Profile = sp;
                    break;
                case "getProfile":
                    if (req?.Long("userId") is null || req?.Long("userId") == UserId)
                        if (r.Get("profile") is { } gp) Profile = gp;
                    break;
                case "enterCity":
                    ClearWorld();
                    if (r.Get("transfer") is { ValueKind: JsonValueKind.Object }) break; // we left this server
                    ApplyEnterCity(r, req);
                    break;
                case "leaveCity":
                    ClearWorld();
                    break;
                case "devTeleport":
                case "exitVehicle":
                    SetPos(r.Get("pos"));
                    break;
                case "enterFacility":
                    FacilityId = r.Str("facility.id") ?? req?.Str("facilityId");
                    break;
                case "leaveFacility":
                    FacilityId = null;
                    break;
            }
        }
        Pulse();
    }

    private void ApplyEnterCity(JsonElement r, JsonElement? req)
    {
        CityId = r.Str("cityId") ?? req?.Str("cityId");
        PlayerId = r.Long("playerId");
        Bounds = r.Get("bounds");
        SetPos(r.Get("spawn"));
        foreach (var sp0 in r.Arr("players")) AddSpawn(sp0);
    }

    private void ApplyState(JsonElement st)
    {
        CityId = st.Str("cityId");
        PlayerId = st.Long("playerId");
        FacilityId = st.Str("facilityId");
        SetPos(st.Get("pos"));
        foreach (var p in st.Arr("players")) AddSpawn(p);
    }

    private void ClearWorld()
    {
        CityId = null;
        PlayerId = null;
        FacilityId = null;
        Players.Clear();
    }

    private void SetPos(JsonElement? pos)
    {
        if (pos is not { ValueKind: JsonValueKind.Object } p) return;
        X = (float)(p.Num("x") ?? X);
        Y = (float)(p.Num("y") ?? Y);
        Z = (float)(p.Num("z") ?? Z);
        Yaw = (float)(p.Num("yaw") ?? Yaw);
    }

    private void AddSpawn(JsonElement p)
    {
        if (p.Long("playerId") is not { } pid || pid == PlayerId) return;
        var rp = Players.GetOrAdd(pid, id => new RemotePlayer { PlayerId = id });
        rp.UserId = p.Long("userId") ?? rp.UserId;
        rp.Nickname = p.Str("nickname") ?? rp.Nickname;
        rp.Level = (int)(p.Long("level") ?? rp.Level);
        rp.ModelId = p.Str("modelId") ?? rp.ModelId;
        rp.X = (float)(p.Num("x") ?? rp.X);
        rp.Y = (float)(p.Num("y") ?? rp.Y);
        rp.Z = (float)(p.Num("z") ?? rp.Z);
        rp.Yaw = (float)(p.Num("yaw") ?? rp.Yaw);
        rp.Anim = (byte)(p.Long("anim") ?? rp.Anim);
        rp.VehicleId = p.Str("vehicleId");
        rp.LastUpdateUtc = DateTime.UtcNow;
    }

    private void OnEvent(GameConnection conn, string ev, JsonElement e)
    {
        lock (_state)
        {
            switch (ev)
            {
                case "spawn":
                    if (e.Get("player") is { } sp) AddSpawn(sp);
                    break;
                case "despawn":
                    if (e.Long("playerId") is { } dp) Players.TryRemove(dp, out _);
                    break;
                case "appearance":
                    if (e.Long("playerId") is { } ap && Players.TryGetValue(ap, out var rp))
                        rp.ModelId = e.Str("modelId") ?? rp.ModelId;
                    break;
                case "profileUpdate":
                    if (e.Get("profile") is { ValueKind: JsonValueKind.Object } pu) Profile = pu;
                    break;
                case "facilityLeft":
                    if (FacilityId == null || e.Str("facilityId") == FacilityId) FacilityId = null;
                    break;
                case "kicked":
                    if (ReferenceEquals(conn, Connection)) _kicked = true;
                    break;
            }
        }
        lock (_logLock)
        {
            long seq = Interlocked.Increment(ref _eventSeq);
            _events.Add(new LoggedEvent(seq, ev, e, DateTime.UtcNow));
            if (_events.Count > _opts.EventLogCapacity) _events.RemoveRange(0, _events.Count / 4);
        }
        Pulse();
        EventReceived?.Invoke(this, ev, e);
    }

    private void OnSnapshot(GameConnection conn, Snapshot s)
    {
        lock (_state)
        {
            if (s.Correction is { } c)
            {
                X = c.X; Y = c.Y; Z = c.Z; Yaw = c.Yaw;
                LastCorrection = c;
                Interlocked.Increment(ref Counters.Corrections);
            }
            var now = DateTime.UtcNow;
            foreach (var en in s.Entries)
            {
                if (en.PlayerId == PlayerId) continue;
                var rp = Players.GetOrAdd(en.PlayerId, id => new RemotePlayer { PlayerId = id });
                rp.X = en.X; rp.Y = en.Y; rp.Z = en.Z; rp.Yaw = en.Yaw;
                rp.Anim = en.Anim; rp.State = en.State;
                rp.SnapshotUpdates++;
                rp.LastUpdateUtc = now;
            }
        }
        Pulse();
        SnapshotReceived?.Invoke(this, s);
    }

    // ------------------------------------------------------------------------------------------
    // Waiting helpers (for tests)
    // ------------------------------------------------------------------------------------------

    private void Pulse()
    {
        var old = Interlocked.Exchange(ref _signal, new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously));
        old.TrySetResult();
    }

    private void Emit(string msg) => Log?.Invoke(this, msg);

    public IReadOnlyList<LoggedEvent> EventsSince(long mark, string? ev = null)
    {
        lock (_logLock) return _events.Where(e => e.Seq > mark && (ev == null || e.Ev == ev)).ToList();
    }

    /// <summary>Waits until <paramref name="condition"/> is true (re-evaluated on every state change and every 200 ms).</summary>
    public async Task WaitForAsync(Func<bool> condition, TimeSpan timeout, string description, CancellationToken ct = default)
    {
        long deadline = Mono.Ticks + (long)(timeout.TotalSeconds * System.Diagnostics.Stopwatch.Frequency);
        while (true)
        {
            var sig = Volatile.Read(ref _signal).Task;
            if (condition()) return;
            double remaining = (deadline - Mono.Ticks) * 1000.0 / System.Diagnostics.Stopwatch.Frequency;
            if (remaining <= 0)
                throw new TimeoutException($"{Name}: timed out after {timeout.TotalSeconds:0.#} s waiting for {description}");
            await Task.WhenAny(sig, Task.Delay(TimeSpan.FromMilliseconds(Math.Min(remaining, 200)), ct)).ConfigureAwait(false);
            ct.ThrowIfCancellationRequested();
        }
    }

    /// <summary>Waits for an event named one of <paramref name="evs"/> received after <paramref name="sinceMark"/> that matches.</summary>
    public async Task<LoggedEvent> WaitEventAsync(string[] evs, Func<JsonElement, bool>? match, TimeSpan timeout,
        long sinceMark, CancellationToken ct = default)
    {
        LoggedEvent? found = null;
        await WaitForAsync(() =>
        {
            lock (_logLock)
            {
                foreach (var e in _events)
                {
                    if (e.Seq <= sinceMark || Array.IndexOf(evs, e.Ev) < 0) continue;
                    if (match == null || match(e.Data)) { found = e; return true; }
                }
            }
            return false;
        }, timeout, $"event {string.Join("|", evs)}", ct).ConfigureAwait(false);
        return found!;
    }

    public async Task<JsonElement> WaitEventAsync(string ev, Func<JsonElement, bool>? match, TimeSpan timeout,
        long sinceMark, CancellationToken ct = default) =>
        (await WaitEventAsync(new[] { ev }, match, timeout, sinceMark, ct).ConfigureAwait(false)).Data;
}
