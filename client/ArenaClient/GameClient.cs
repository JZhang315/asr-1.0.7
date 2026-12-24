using System.Collections.Concurrent;
using Arena.Client.Net;
using Arena.Client.Portal;
using Arena.Client.Protocol;
using Arena.Client.Util;

namespace Arena.Client;

/// <summary>Client-side view of where we are. Mirrors the server's PlayerState once logged in.</summary>
public enum ClientState
{
    Disconnected = 0,
    Connecting = 1,
    Connected = 2,   // socket + TLS up, not logged in
    Lobby = 3,
    Matching = 4,
    InRoom = 5,      // matched, countdown
    InBattle = 6,
}

public sealed class GameClientOptions : ConnectionOptions
{
    /// <summary>Reconnect automatically after an unexpected disconnect once logged in.</summary>
    public bool AutoReconnect { get; set; } = true;
    public int PingIntervalMs { get; set; } = 5_000;
    /// <summary>No Pong for this long = connection considered dead (triggers reconnect).</summary>
    public int PongTimeoutMs { get; set; } = 15_000;
    /// <summary>Back-off between reconnect attempts; the last value repeats.</summary>
    public int[] ReconnectBackoffSec { get; set; } = { 1, 2, 4, 8, 15 };
    public int RequestTimeoutMs { get; set; } = 10_000;
    /// <summary>Send ReadyReq automatically when we enter a room that is waiting for ready-up.</summary>
    public bool AutoReady { get; set; } = true;
    /// <summary>
    /// Second gateway port (0 = off). Reconnects alternate between AltPort and Port on every attempt,
    /// starting with AltPort, so a cross-gateway reconnect (token accepted by another gateway process)
    /// is exercised immediately.
    /// </summary>
    public int AltPort { get; set; } = 0;
    /// <summary>Name used in log lines.</summary>
    public string Name { get; set; } = "client";
}

public sealed class ConnectionLostException : IOException
{
    public ConnectionLostException(string reason) : base(reason) { }
}

/// <summary>
/// High level game client: connection + login + session token + room/battle state, with
/// heartbeat and automatic reconnection. One instance = one player. Safe to run thousands of
/// instances in one process: everything is async, there are no dedicated threads.
///
/// Events are raised from thread-pool threads (the receive loop); keep handlers short.
/// </summary>
public sealed class GameClient : IAsyncDisposable
{
    private static readonly int[] DefaultBackoff = { 1, 2, 4, 8, 15 };

    public GameClientOptions Options { get; }

    private readonly object _gate = new();
    private GameConnection? _conn;
    private CancellationTokenSource? _connCts;      // cancels the heartbeat loop of the current connection
    private readonly ConcurrentDictionary<MsgId, TaskCompletionSource<byte[]>> _pending = new();
    private volatile ClientState _state = ClientState.Disconnected;
    private int _reconnecting;       // 1 while the reconnect loop runs
    private bool _userDisconnect;    // true after DisconnectAsync(): never auto-reconnect
    private bool _loggedInOnce;      // auto-reconnect only makes sense after a successful login
    private bool _disposed;
    private long _lastPongTicks;     // Environment.TickCount64
    private long _lastPingSentTicks;
    private volatile bool _heartbeatPaused;

    // ------------------------------------------------------------ identity / state
    public ClientState State => _state;
    public ulong AccountId { get; private set; }
    public string? SessionToken { get; private set; }
    public string? Username { get; private set; }
    public string? Password { get; private set; }
    public uint Wins { get; private set; }
    public uint Losses { get; private set; }

    public uint RoomId { get; private set; }
    public byte MySlot { get; private set; } = ProtocolConstants.NoSlot;
    public byte MyTeam { get; private set; } = ProtocolConstants.NoTeam;
    public RoomEnterMsg? Room { get; private set; }
    public BattleStartMsg? Battle { get; private set; }
    public BattleSnapshotMsg? LastSnapshot { get; private set; }
    public BattleEndMsg? LastBattleEnd { get; private set; }
    /// <summary>True once the server confirmed our own ready state for the current room (RoomReady or RoomEnter).</summary>
    public bool MyReady { get; private set; }
    /// <summary>Last RoomReady received (readyCount/needed show the room's progress).</summary>
    public RoomReadyMsg? LastRoomReady { get; private set; }

    public double RttMs { get; private set; }
    public int Reconnects { get; private set; }
    public int Kicks { get; private set; }
    /// <summary>SessionReset frames received (lobby restarts survived on the same socket).</summary>
    public int SessionResets { get; private set; }
    public int Errors { get; private set; }
    public long SnapshotsReceived { get; private set; }
    public int BattlesFinished { get; private set; }
    public bool IsConnected => _conn?.IsConnected ?? false;
    public string? LastDisconnectReason { get; private set; }
    /// <summary>Port of the current (or last) connection; 0 before the first connect.</summary>
    public int CurrentPort => _conn?.Port ?? 0;
    /// <summary>Successful reconnects that went through a port other than Options.Port.</summary>
    public int CrossGatewayReconnects { get; private set; }
    private int _reconnectPortToggle;   // counts reconnect connection attempts for port alternation

    // ------------------------------------------------------------ player portal
    private PortalInfoMsg? _portalInfo;
    private PortalClient? _portal;
    private readonly TaskCompletionSource _portalKnown = new(TaskCreationOptions.RunContinuationsAsynchronously);
    /// <summary>Coins after the last reward notice; null until one arrived (ask Portal.GetMeAsync for the balance).</summary>
    public ulong? Coins { get; private set; }

    /// <summary>
    /// Ads, news, rewards, feedback and downloads of the signed-in player. Null until the server
    /// announced its portal (right after login) or when it has none; see <see cref="WaitForPortalAsync"/>.
    /// Stays valid across reconnects: the token is refreshed in place.
    /// </summary>
    public PortalClient? Portal
    {
        get
        {
            lock (_gate)
            {
                if (_portal != null || _portalInfo == null) return _portal;
                return _portal = new PortalClient(PortalClient.BaseAddress(_portalInfo, Options.Host), _portalInfo.Token, Options);
            }
        }
    }

    /// <summary>The portal, or null when the server does not announce one within the timeout.</summary>
    public async Task<PortalClient?> WaitForPortalAsync(int timeoutMs = 3000, CancellationToken ct = default)
    {
        try { await _portalKnown.Task.WaitAsync(TimeSpan.FromMilliseconds(timeoutMs), ct).ConfigureAwait(false); }
        catch (TimeoutException) { }
        return Portal;
    }

    // ------------------------------------------------------------ events
    /// <summary>Coins were credited: daily login, birthday, victory or consecutive days.</summary>
    public event Action<RewardNoticeMsg>? RewardReceived;
    public event Action<ClientState, ClientState>? StateChanged;
    public event Action<RoomEnterMsg>? RoomEntered;
    public event Action<RoomPlayerStatusMsg>? RoomPlayerStatusChanged;
    /// <summary>A player's ready flag changed (ours included).</summary>
    public event Action<RoomReadyMsg>? RoomReady;
    /// <summary>Reply to LeaveRoom.</summary>
    public event Action<RoomLeftMsg>? RoomLeft;
    public event Action<BattleStartMsg>? BattleStarted;
    public event Action<BattleSnapshotMsg>? SnapshotReceived;
    public event Action<BattleEventMsg>? BattleEventReceived;
    public event Action<BattleEndMsg>? BattleEnded;
    public event Action<KickMsg>? Kicked;
    /// <summary>The gateway asked us to re-authenticate on the open connection (lobby restarted).</summary>
    public event Action<SessionResetMsg>? SessionReset;
    public event Action<ErrorMsg>? ErrorReceived;
    public event Action<PongMsg>? PongReceived;
    /// <summary>Socket closed for any reason. Argument = reason text.</summary>
    public event Action<string>? ConnectionLost;
    /// <summary>Automatic reconnect succeeded (ReconnectReq or fallback login).</summary>
    public event Action? Reconnected;
    /// <summary>Automatic reconnect gave up (bad token and no saved password, kicked, ...).</summary>
    public event Action<string>? ReconnectFailed;
    /// <summary>Every inbound frame, raw. For test tools that need to assert on exact traffic.</summary>
    public event Action<MsgId, byte[]>? FrameReceived;

    public GameClient(GameClientOptions options)
    {
        Options = options;
    }

    public override string ToString() => $"{Options.Name}({Username ?? "?"}, {State})";

    // ============================================================ connection

    /// <summary>Opens the socket (and TLS) to Options.Port. Does nothing if already connected.</summary>
    public Task ConnectAsync(CancellationToken ct = default) => ConnectAsync(0, ct);

    /// <summary>Opens the socket (and TLS) to the given port (0 = Options.Port). Does nothing if already connected.</summary>
    public async Task ConnectAsync(int port, CancellationToken ct = default)
    {
        ThrowIfDisposed();
        GameConnection? old;
        lock (_gate)
        {
            if (_conn != null && _conn.IsConnected) return;
            old = _conn;
            _conn = null;
        }
        if (old != null) await old.DisposeAsync().ConfigureAwait(false);

        SetState(ClientState.Connecting);
        var conn = new GameConnection(Options, Options.Name, port);
        conn.FrameReceived += OnFrame;
        conn.Disconnected += OnDisconnected;
        try
        {
            await conn.ConnectAsync(ct).ConfigureAwait(false);
        }
        catch
        {
            // Never connected: do not report this as a lost connection.
            conn.FrameReceived -= OnFrame;
            conn.Disconnected -= OnDisconnected;
            SetState(ClientState.Disconnected);
            await conn.DisposeAsync().ConfigureAwait(false);
            throw;
        }
        var cts = new CancellationTokenSource();
        lock (_gate)
        {
            _conn = conn;
            _connCts?.Cancel();
            _connCts = cts;
            _lastPongTicks = Environment.TickCount64;
            _lastPingSentTicks = 0;
        }
        SetState(ClientState.Connected);
        _ = Task.Run(() => HeartbeatLoopAsync(conn, cts.Token));
    }

    /// <summary>User-initiated close: no automatic reconnect afterwards.</summary>
    public async Task DisconnectAsync()
    {
        GameConnection? conn;
        lock (_gate)
        {
            _userDisconnect = true;
            conn = _conn;
        }
        if (conn != null) await conn.DisposeAsync().ConfigureAwait(false);
        SetState(ClientState.Disconnected);
    }

    /// <summary>Re-enables auto reconnect after a DisconnectAsync (used by the interactive tool).</summary>
    public void ResetUserDisconnect()
    {
        lock (_gate) _userDisconnect = false;
    }

    /// <summary>
    /// Simulates a 3G drop: resets the socket without a clean shutdown. If AutoReconnect is on
    /// and we were logged in, the reconnect loop starts (first attempt after 1 s).
    /// </summary>
    public void HardDrop()
    {
        GameConnection? conn;
        lock (_gate) conn = _conn;
        conn?.HardDrop();
    }

    /// <summary>
    /// Stops sending Ping (and ignores Pong timeouts) so the server's heartbeat timeout can be
    /// tested: the server should close us after heartbeat_timeout_sec and we then reconnect.
    /// </summary>
    public void PauseHeartbeat(bool pause) => _heartbeatPaused = pause;

    // ============================================================ requests

    public async Task<LoginRes> LoginAsync(string username, string password, CancellationToken ct = default)
    {
        await ConnectAsync(ct).ConfigureAwait(false);
        var res = await RequestAsync(new LoginReq { Username = username, Password = password },
            MsgId.S2C_LoginRes, b => LoginRes.Decode(b), ct).ConfigureAwait(false);
        if (res.Result == Result.Ok)
        {
            lock (_gate)
            {
                Username = username;
                Password = password;
                AccountId = res.AccountId;
                SessionToken = res.SessionToken;
                Wins = res.Wins;
                Losses = res.Losses;
                RoomId = res.RoomId;
                _loggedInOnce = true;
                _userDisconnect = false;
            }
            SetState(Map(res.State));
        }
        return res;
    }

    /// <summary>Reconnect with the stored account id and token. Connects first if needed.</summary>
    public Task<ReconnectRes> ReconnectAsync(CancellationToken ct = default)
    {
        if (SessionToken == null) throw new InvalidOperationException("no session token; login first");
        return ReconnectAsync(AccountId, SessionToken, ct);
    }

    public async Task<ReconnectRes> ReconnectAsync(ulong accountId, string token, CancellationToken ct = default)
    {
        if (!IsConnected) await ConnectAsync(NextReconnectPort(), ct).ConfigureAwait(false);
        var res = await RequestAsync(new ReconnectReq { AccountId = accountId, SessionToken = token },
            MsgId.S2C_ReconnectRes, b => ReconnectRes.Decode(b), ct).ConfigureAwait(false);
        if (res.Result == Result.Ok)
        {
            lock (_gate)
            {
                AccountId = accountId;
                SessionToken = token;
                RoomId = res.RoomId;
                _loggedInOnce = true;
                _userDisconnect = false;
            }
            SetState(Map(res.State));
        }
        return res;
    }

    public async Task<MatchRes> MatchAsync(byte roomSize, CancellationToken ct = default)
    {
        var res = await RequestAsync(new MatchReq { RoomSize = roomSize }, MsgId.S2C_MatchRes, b => MatchRes.Decode(b), ct).ConfigureAwait(false);
        if (res.Result == Result.Ok) SetState(Map(res.State));   // Lobby -> Matching
        return res;
    }

    public async Task<MatchRes> CancelMatchAsync(CancellationToken ct = default)
    {
        var res = await RequestAsync(new MatchCancel(), MsgId.S2C_MatchRes, b => MatchRes.Decode(b), ct).ConfigureAwait(false);
        if (res.Result == Result.Ok) SetState(Map(res.State));   // Matching -> Lobby
        return res;
    }

    public async Task<PongMsg> PingAsync(CancellationToken ct = default)
    {
        uint now = (uint)Environment.TickCount64;
        return await RequestAsync(new PingMsg { ClientTimeMs = now, LastRttMs = LastRttForPing() }, MsgId.S2C_Pong, b => PongMsg.Decode(b), ct).ConfigureAwait(false);
    }

    /// <summary>
    /// Surrender / leave. Awaits the server's RoomLeft; only on Ok the local room/battle caches are
    /// cleared and the state becomes Lobby. Frames of the old room still in flight are then ignored.
    /// </summary>
    public async Task<RoomLeftMsg> LeaveRoomAsync(CancellationToken ct = default)
    {
        var res = await RequestAsync(new LeaveRoomMsg(), MsgId.S2C_RoomLeft, b => RoomLeftMsg.Decode(b), ct).ConfigureAwait(false);
        if (res.Result == Result.Ok)
        {
            ClearRoom();
            SetState(ClientState.Lobby);
        }
        return res;
    }

    /// <summary>Forget the current room so late frames from it are dropped (see HandleFrame).</summary>
    private void ClearRoom()
    {
        lock (_gate)
        {
            Room = null;
            Battle = null;
            RoomId = 0;
            MyReady = false;
        }
    }

    /// <summary>
    /// Tells the server we are ready to start (room phase Waiting). No reply message; the server
    /// broadcasts RoomReady to everyone in the room. With <see cref="GameClientOptions.AutoReady"/>
    /// this happens automatically on RoomEnter.
    /// </summary>
    public Task ReadyAsync(CancellationToken ct = default)
    {
        var conn = RequireConnection();
        return conn.SendAsync(new ReadyReq(), ct);
    }

    public async Task LogoutAsync(CancellationToken ct = default)
    {
        var conn = RequireConnection();
        lock (_gate)
        {
            _loggedInOnce = false;   // a server-side close after logout is not a reason to reconnect
            SessionToken = null;
        }
        ClearRoom();
        SetState(ClientState.Connected);
        await conn.SendAsync(new LogoutReq(), ct).ConfigureAwait(false);
    }

    // ------------------------------------------------------------ battle input (fire and forget)

    public void SendInput(InputCmd cmd, float x = 0, float y = 0, ushort target = 0)
    {
        var conn = _conn;
        if (conn == null || !conn.IsConnected) return;
        conn.Send(new BattleInputMsg { Cmd = cmd, X = x, Y = y, TargetUnitId = target });
    }

    public void Move(float x, float y) => SendInput(InputCmd.Move, x, y);
    public void Attack(ushort unitId) => SendInput(InputCmd.Attack, 0, 0, unitId);
    public void Skill(ushort unitId) => SendInput(InputCmd.Skill, 0, 0, unitId);
    public void SkillAt(float x, float y) => SendInput(InputCmd.Skill, x, y, 0);
    public void Stop() => SendInput(InputCmd.Stop);

    /// <summary>Sends any message without waiting for a reply.</summary>
    public void Send(IMessage m) => RequireConnection().Send(m);

    /// <summary>Sends a raw frame (for protocol-level tests such as bad tokens or invalid sizes).</summary>
    public void SendRaw(MsgId id, byte[] body) => RequireConnection().SendRaw(id, body);

    /// <summary>My hero in the latest snapshot, if any.</summary>
    public UnitSnapshot? MyHero => LastSnapshot?.HeroOfSlot(MySlot);

    // ============================================================ internals

    private GameConnection RequireConnection()
    {
        var c = _conn;
        if (c == null || !c.IsConnected) throw new ConnectionLostException("not connected");
        return c;
    }

    private void ThrowIfDisposed()
    {
        if (_disposed) throw new ObjectDisposedException(nameof(GameClient));
    }

    /// <summary>
    /// Port for the next reconnect attempt: with AltPort set, odd attempts use AltPort and even ones
    /// Options.Port (1st = alternate, 2nd = primary, ...). Without AltPort always Options.Port.
    /// </summary>
    private int NextReconnectPort()
    {
        if (Options.AltPort <= 0 || Options.AltPort == Options.Port) return Options.Port;
        int n = Interlocked.Increment(ref _reconnectPortToggle);
        return (n % 2 == 1) ? Options.AltPort : Options.Port;
    }

    private void CountReconnect()
    {
        Reconnects++;
        if (CurrentPort != 0 && CurrentPort != Options.Port) CrossGatewayReconnects++;
    }

    /// <summary>Smoothed RTT rounded to whole ms for the Ping report; 0 = unknown.</summary>
    private ushort LastRttForPing()
    {
        double r = RttMs;
        if (r <= 0) return 0;
        return r >= 65535 ? (ushort)65535 : (ushort)Math.Round(r);
    }

    private static ClientState Map(PlayerState s) => s switch
    {
        PlayerState.Lobby => ClientState.Lobby,
        PlayerState.Matching => ClientState.Matching,
        PlayerState.InRoom => ClientState.InRoom,
        PlayerState.InBattle => ClientState.InBattle,
        _ => ClientState.Connected,
    };

    private void SetState(ClientState next)
    {
        ClientState prev;
        lock (_gate)
        {
            prev = _state;
            if (prev == next) return;
            _state = next;
        }
        if (SimpleLog.Enabled(LogLevel.Debug)) SimpleLog.Debug($"{Options.Name}: state {prev} -> {next}");
        try { StateChanged?.Invoke(prev, next); }
        catch (Exception e) { SimpleLog.Error($"{Options.Name}: StateChanged handler threw: {e.Message}"); }
    }

    /// <summary>Send a request and await the reply frame of type <paramref name="resId"/>.</summary>
    private async Task<TRes> RequestAsync<TRes>(IMessage req, MsgId resId, Func<byte[], TRes?> decode, CancellationToken ct)
        where TRes : class
    {
        var conn = RequireConnection();
        var tcs = new TaskCompletionSource<byte[]>(TaskCreationOptions.RunContinuationsAsynchronously);
        if (!_pending.TryAdd(resId, tcs))
            throw new InvalidOperationException($"a request waiting for {resId} is already in flight");
        try
        {
            await conn.SendAsync(req, ct).ConfigureAwait(false);
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
            timeout.CancelAfter(Options.RequestTimeoutMs);
            byte[] body;
            try
            {
                body = await tcs.Task.WaitAsync(timeout.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException) when (!ct.IsCancellationRequested)
            {
                throw new TimeoutException($"no {resId} within {Options.RequestTimeoutMs} ms");
            }
            return decode(body) ?? throw new InvalidDataException($"malformed {resId}");
        }
        finally
        {
            _pending.TryRemove(new KeyValuePair<MsgId, TaskCompletionSource<byte[]>>(resId, tcs));
        }
    }

    private void OnFrame(MsgId id, byte[] body)
    {
        // 1) update our own state from the message
        try
        {
            HandleFrame(id, body);
        }
        catch (Exception e)
        {
            SimpleLog.Error($"{Options.Name}: error handling {id}: {e.Message}");
        }
        // 2) wake up a waiting request, if any
        if (_pending.TryGetValue(id, out var tcs)) tcs.TrySetResult(body);
        // 3) raw observers
        FrameReceived?.Invoke(id, body);
    }

    private void HandleFrame(MsgId id, byte[] body)
    {
        switch (id)
        {
            case MsgId.S2C_Pong:
            {
                var m = PongMsg.Decode(body);
                if (m == null) break;
                long now = Environment.TickCount64;
                _lastPongTicks = now;
                double rtt = (uint)now - m.ClientTimeMs;   // u32 wrap-safe subtraction
                if (rtt >= 0 && rtt < 60_000) RttMs = RttMs == 0 ? rtt : RttMs * 0.7 + rtt * 0.3;
                PongReceived?.Invoke(m);
                break;
            }
            case MsgId.S2C_LoginRes:
            case MsgId.S2C_ReconnectRes:
            case MsgId.S2C_MatchRes:
            {
                // Handled by the awaiting request (state is set there) but a MatchRes may also arrive
                // unsolicited after a reconnect; keep state in sync when it says Ok.
                if (id == MsgId.S2C_MatchRes && !_pending.ContainsKey(id))
                {
                    var m = MatchRes.Decode(body);
                    if (m != null && m.Result == Result.Ok) SetState(Map(m.State));
                }
                break;
            }
            case MsgId.S2C_RoomLeft:
            {
                var m = RoomLeftMsg.Decode(body);
                if (m == null) break;
                // LeaveRoomAsync (the awaiting request) clears the caches; an unsolicited RoomLeft
                // (server-side removal) must do the same.
                if (m.Result == Result.Ok && !_pending.ContainsKey(id))
                {
                    bool mine; lock (_gate) mine = RoomId == m.RoomId && RoomId != 0;
                    if (mine) { ClearRoom(); SetState(ClientState.Lobby); }
                }
                RoomLeft?.Invoke(m);
                break;
            }
            case MsgId.S2C_Kick:
            {
                var m = KickMsg.Decode(body);
                if (m == null) break;
                Kicks++;
                lock (_gate)
                {
                    // Another login took over (or the server told us to go away): do not fight it.
                    _loggedInOnce = false;
                    SessionToken = null;
                }
                SimpleLog.Info($"{Options.Name}: kicked: {m}");
                Kicked?.Invoke(m);
                break;
            }
            case MsgId.S2C_SessionReset:
            {
                var m = SessionResetMsg.Decode(body);
                if (m == null) break;
                SessionResets++;
                SimpleLog.Info($"{Options.Name}: session reset by server ({m.Message}); resuming on the same connection");
                SessionReset?.Invoke(m);
                _ = Task.Run(ResumeSessionAsync);
                break;
            }
            case MsgId.S2C_Error:
            {
                var m = ErrorMsg.Decode(body);
                if (m == null) break;
                Errors++;
                SimpleLog.Debug($"{Options.Name}: server error {m}");
                ErrorReceived?.Invoke(m);
                break;
            }
            case MsgId.S2C_RoomEnter:
            {
                var m = RoomEnterMsg.Decode(body);
                if (m == null) break;
                bool meReady = false;
                lock (_gate)
                {
                    Room = m;
                    RoomId = m.RoomId;
                    MySlot = m.YourSlot;
                    MyTeam = m.YourTeam;
                    LastSnapshot = null;
                    LastRoomReady = null;
                    foreach (var p in m.Players) if (p.Slot == m.YourSlot) meReady = p.Ready;
                    MyReady = meReady;
                }
                SetState(m.Phase == RoomPhase.Running ? ClientState.InBattle : ClientState.InRoom);
                RoomEntered?.Invoke(m);
                if (Options.AutoReady && m.Phase == RoomPhase.Waiting && !meReady)
                {
                    var conn = _conn;
                    if (conn != null && conn.IsConnected) conn.Send(new ReadyReq());
                }
                break;
            }
            case MsgId.S2C_RoomPlayerStatus:
            {
                var m = RoomPlayerStatusMsg.Decode(body);
                if (m == null) break;
                var room = Room;
                if (room == null || room.RoomId != m.RoomId) break;   // stale (left room / late frame)
                foreach (var p in room.Players) if (p.Slot == m.Slot) p.Connected = m.Connected;
                RoomPlayerStatusChanged?.Invoke(m);
                break;
            }
            case MsgId.S2C_RoomReady:
            {
                var m = RoomReadyMsg.Decode(body);
                if (m == null) break;
                lock (_gate)
                {
                    var room = Room;
                    if (room == null || room.RoomId != m.RoomId) break;   // stale (left room / late frame)
                    LastRoomReady = m;
                    foreach (var p in room.Players) if (p.Slot == m.Slot) p.Ready = m.Ready;
                    if (m.Slot == MySlot) MyReady = m.Ready;
                }
                RoomReady?.Invoke(m);
                break;
            }
            case MsgId.S2C_BattleStart:
            {
                var m = BattleStartMsg.Decode(body);
                if (m == null) break;
                lock (_gate)
                {
                    if (RoomId == 0 || RoomId != m.RoomId) break;   // stale (left room / late frame)
                    Battle = m;
                }
                BattleStarted?.Invoke(m);
                break;
            }
            case MsgId.S2C_BattleSnapshot:
            {
                var m = BattleSnapshotMsg.Decode(body);
                if (m == null) break;
                lock (_gate)
                {
                    // Snapshots carry no room id: while no room is current (after RoomLeft/BattleEnd)
                    // they are leftovers from the old room and must not flip us back to InBattle.
                    if (RoomId == 0) break;
                    LastSnapshot = m;
                }
                SnapshotsReceived++;
                if (m.Phase == RoomPhase.Running && _state != ClientState.InBattle && _state >= ClientState.Lobby)
                    SetState(ClientState.InBattle);
                SnapshotReceived?.Invoke(m);
                break;
            }
            case MsgId.S2C_BattleEvent:
            {
                var m = BattleEventMsg.Decode(body);
                if (m == null) break;
                if (RoomId == 0) break;   // stale (no current room)
                BattleEventReceived?.Invoke(m);
                break;
            }
            case MsgId.S2C_BattleEnd:
            {
                var m = BattleEndMsg.Decode(body);
                if (m == null) break;
                lock (_gate)
                {
                    if (RoomId == 0 || RoomId != m.RoomId) break;   // stale (left room / late frame)
                    LastBattleEnd = m;
                    foreach (var p in m.Players)
                        if (p.AccountId == AccountId) { if (p.Won) Wins++; else if (m.WinnerTeam != ProtocolConstants.NoTeam) Losses++; }
                }
                BattlesFinished++;
                ClearRoom();
                SetState(ClientState.Lobby);
                BattleEnded?.Invoke(m);
                break;
            }
            case MsgId.S2C_PortalInfo:
            {
                var m = PortalInfoMsg.Decode(body);
                if (m == null) break;
                lock (_gate)
                {
                    _portalInfo = m;
                    if (_portal != null && !_portal.UpdateToken(PortalClient.BaseAddress(m, Options.Host), m.Token)) _portal = null;   // moved: a new one is made on demand
                }
                _portalKnown.TrySetResult();
                break;
            }
            case MsgId.S2C_RewardNotice:
            {
                var m = RewardNoticeMsg.Decode(body);
                if (m == null) break;
                Coins = m.Balance;
                RewardReceived?.Invoke(m);
                break;
            }
            default:
                SimpleLog.Debug($"{Options.Name}: unexpected message {id} ({body.Length} bytes)");
                break;
        }
    }

    private void OnDisconnected(string reason)
    {
        LastDisconnectReason = reason;
        lock (_gate) _connCts?.Cancel();
        // Fail every in-flight request.
        foreach (var kv in _pending)
            kv.Value.TrySetException(new ConnectionLostException(reason));
        SetState(ClientState.Disconnected);
        SimpleLog.Debug($"{Options.Name}: connection lost: {reason}");
        try { ConnectionLost?.Invoke(reason); }
        catch (Exception e) { SimpleLog.Error($"{Options.Name}: ConnectionLost handler threw: {e.Message}"); }

        bool reconnect;
        lock (_gate)
        {
            reconnect = Options.AutoReconnect && _loggedInOnce && !_userDisconnect && !_disposed && SessionToken != null;
        }
        if (reconnect && Interlocked.CompareExchange(ref _reconnecting, 1, 0) == 0)
            _ = Task.Run(ReconnectLoopAsync);
    }

    /// <summary>
    /// Reconnect algorithm: wait back-off, connect, ReconnectReq(accountId, token).
    ///   Ok                         -> done (server restores room/battle, events follow)
    ///   InvalidToken/TokenExpired  -> LoginReq with saved credentials, if any
    ///   transport error            -> next back-off step and retry
    /// Stops when the user disconnects, the client is disposed, or the server rejects us.
    /// </summary>
    private async Task ReconnectLoopAsync()
    {
        try
        {
            int[] backoff = Options.ReconnectBackoffSec is { Length: > 0 } b ? b : DefaultBackoff;
            int attempt = 0;
            while (true)
            {
                lock (_gate)
                {
                    if (_userDisconnect || _disposed || !Options.AutoReconnect) return;
                }
                int delaySec = backoff[Math.Min(attempt, backoff.Length - 1)];
                await Task.Delay(TimeSpan.FromSeconds(delaySec)).ConfigureAwait(false);
                lock (_gate)
                {
                    if (_userDisconnect || _disposed) return;
                }
                attempt++;
                try
                {
                    SimpleLog.Debug($"{Options.Name}: reconnect attempt {attempt}");
                    ulong acc; string? token; string? user; string? pass;
                    lock (_gate) { acc = AccountId; token = SessionToken; user = Username; pass = Password; }
                    if (token == null) { Fail("no session token"); return; }

                    var res = await ReconnectAsync(acc, token).ConfigureAwait(false);
                    if (res.Result == Result.Ok)
                    {
                        CountReconnect();
                        SimpleLog.Info($"{Options.Name}: reconnected after {attempt} attempt(s) via port {CurrentPort}{(CurrentPort != Options.Port ? " (alternate gateway)" : "")}: {res}");
                        Reconnected?.Invoke();
                        return;
                    }
                    if ((res.Result == Result.InvalidToken || res.Result == Result.TokenExpired) && user != null && pass != null)
                    {
                        var lr = await LoginAsync(user, pass).ConfigureAwait(false);   // same connection, same port
                        if (lr.Result == Result.Ok)
                        {
                            CountReconnect();
                            SimpleLog.Info($"{Options.Name}: token rejected ({res.Result}); re-login ok via port {CurrentPort}: {lr}");
                            Reconnected?.Invoke();
                            return;
                        }
                        Fail($"re-login failed: {lr.Result}");
                        return;
                    }
                    Fail($"server rejected reconnect: {res.Result}");
                    return;
                }
                catch (Exception e)
                {
                    SimpleLog.Debug($"{Options.Name}: reconnect attempt {attempt} failed: {e.GetBaseException().Message}");
                    // Loop again with a longer back-off.
                }
            }
        }
        finally
        {
            Interlocked.Exchange(ref _reconnecting, 0);
        }

        void Fail(string why)
        {
            SimpleLog.Warn($"{Options.Name}: giving up reconnecting: {why}");
            var c = _conn;
            c?.Close("reconnect failed: " + why);
            try { ReconnectFailed?.Invoke(why); } catch { }
        }
    }

    /// <summary>
    /// After SessionReset: the socket is still up but the (restarted) lobby has no binding for it.
    /// ReconnectReq(token) on the same connection restores the session (and the seat in a running
    /// battle) without a TLS handshake. Falls back to LoginReq with saved credentials, and finally
    /// to closing the socket so the normal reconnect loop takes over.
    /// </summary>
    private async Task ResumeSessionAsync()
    {
        ulong acc; string? token; string? user; string? pass; bool loggedIn;
        lock (_gate) { acc = AccountId; token = SessionToken; user = Username; pass = Password; loggedIn = _loggedInOnce; }
        if (!loggedIn || token == null) return;   // nothing to resume (a pending login was already answered with InternalError)
        try
        {
            var res = await ReconnectAsync(acc, token).ConfigureAwait(false);
            if (res.Result == Result.Ok)
            {
                CountReconnect();
                SimpleLog.Info($"{Options.Name}: session resumed on the same connection: {res}");
                Reconnected?.Invoke();
                return;
            }
            if ((res.Result == Result.InvalidToken || res.Result == Result.TokenExpired) && user != null && pass != null)
            {
                var lr = await LoginAsync(user, pass).ConfigureAwait(false);
                if (lr.Result == Result.Ok)
                {
                    CountReconnect();
                    SimpleLog.Info($"{Options.Name}: token rejected after reset ({res.Result}); re-login ok: {lr}");
                    Reconnected?.Invoke();
                    return;
                }
            }
            SimpleLog.Warn($"{Options.Name}: resume after session reset failed ({res.Result}); reconnecting");
            _conn?.Close("resume failed: " + res.Result);   // OnDisconnected starts the reconnect loop
        }
        catch (Exception e)
        {
            // Connection lost while resuming: the reconnect loop (OnDisconnected) handles it.
            SimpleLog.Debug($"{Options.Name}: resume after session reset aborted: {e.GetBaseException().Message}");
        }
    }

    /// <summary>Sends Ping every PingIntervalMs; declares the connection dead without Pong for PongTimeoutMs.</summary>
    private async Task HeartbeatLoopAsync(GameConnection conn, CancellationToken ct)
    {
        try
        {
            while (!ct.IsCancellationRequested && conn.IsConnected)
            {
                await Task.Delay(Options.PingIntervalMs, ct).ConfigureAwait(false);
                if (_heartbeatPaused) continue;
                long now = Environment.TickCount64;
                if (_lastPingSentTicks > _lastPongTicks && now - _lastPongTicks > Options.PongTimeoutMs)
                {
                    conn.Close($"heartbeat timeout (no Pong for {now - _lastPongTicks} ms)");
                    return;
                }
                _lastPingSentTicks = now;
                conn.Send(new PingMsg { ClientTimeMs = (uint)now, LastRttMs = LastRttForPing() });
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception e)
        {
            SimpleLog.Debug($"{Options.Name}: heartbeat loop ended: {e.Message}");
        }
    }

    public async ValueTask DisposeAsync()
    {
        GameConnection? conn;
        lock (_gate)
        {
            _disposed = true;
            _userDisconnect = true;
            conn = _conn;
            _connCts?.Cancel();
        }
        if (conn != null) await conn.DisposeAsync().ConfigureAwait(false);
        lock (_gate) _portal?.Dispose();
    }
}
