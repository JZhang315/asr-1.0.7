using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.Security.Cryptography;
using VirtualCity.TestClient.Cli;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;
using VirtualCity.TestClient.NetSim;

namespace VirtualCity.TestClient.Load;

public sealed class LoadSettings
{
    public required CommonOptions Common { get; init; }
    public int Bots { get; init; } = 50;
    public TimeSpan Duration { get; init; } = TimeSpan.FromSeconds(60);
    public string City { get; init; } = "city_b";
    public double RampPerSec { get; init; } = 5;
    public double MinHz { get; init; } = 5;
    public double MaxHz { get; init; } = 10;
    public double ChatEverySec { get; init; } = 20;
    public double ReportEverySec { get; init; } = 5;
    public bool Logout { get; init; } = true;
    /// <summary>Total photo uploads per minute across all photo bots (0 = off).</summary>
    public double PhotosPerMin { get; init; }
    public bool KeepPhotos { get; init; }
    /// <summary>Number of bots that upload photos (each ≤ 18/h, below the server default photos.uploadsPerHour = 20).</summary>
    public int PhotoBots => PhotosPerMin <= 0 ? 0 : Math.Min(Bots, (int)Math.Ceiling(PhotosPerMin * PhotoBotMinIntervalSec / 60));
    public const double PhotoBotMinIntervalSec = 200;
    public double PhotoIntervalSec => PhotoBots == 0 ? 0 : PhotoBots * 60.0 / PhotosPerMin;
    public string RunId { get; } = Convert.ToHexString(RandomNumberGenerator.GetBytes(3)).ToLowerInvariant();
    /// <summary>Cluster mode (<c>--gateway</c>): bots register/log in via the gateway and follow transfers.</summary>
    public GatewayClient? Gateway { get; init; }
}

/// <summary>Shared counters for all bots.</summary>
public sealed class LoadStats
{
    public long Started, Connected, Ready, SetupFailures, Errors, ExpectedErrors, ChatsSent, Disconnects;
    public readonly RttStats Rtt = new(500_000);
    public readonly RttStats LoginLatency = new(), EnterLatency = new(), ConnectLatency = new(), RequestLatency = new();
    public readonly ConcurrentDictionary<string, long> ErrorCodes = new();
    public long PhotoOk, PhotoFailed, PhotoBytes;
    public readonly RttStats PhotoTakeLatency = new(), PhotoUploadLatency = new();

    public void Error(string code)
    {
        Interlocked.Increment(ref Errors);
        ErrorCodes.AddOrUpdate(code, 1, (_, v) => v + 1);
    }
}

/// <summary><c>load --bots 50 --duration 60 --city city_b [--ramp 5/s] [--via-netsim poor]</c></summary>
public static class LoadRunner
{
    public static async Task<int> RunAsync(Args a, CancellationToken ct)
    {
        var common = CommonOptions.Parse(a, netsimInterruptsDefault: true);
        using var gateway = common.CreateGateway();
        var ramp = a.Str("ramp", "5/s")!;
        var s = new LoadSettings
        {
            Common = common,
            Bots = a.Int("bots", 50),
            Duration = TimeSpan.FromSeconds(a.Double("duration", 60)),
            City = a.Str("city", "city_b")!,
            RampPerSec = double.Parse(ramp.Split('/')[0], NumberStyles.Float, CultureInfo.InvariantCulture),
            MinHz = a.Double("min-hz", 5),
            MaxHz = a.Double("max-hz", 10),
            ChatEverySec = a.Double("chat-every", 20),
            ReportEverySec = a.Double("report-every", 5),
            Logout = !a.Flag("no-logout"),
            PhotosPerMin = a.Double("photos-per-min", 0),
            KeepPhotos = a.Flag("keep-photos"),
            Gateway = gateway,
        };
        a.WarnUnused();
        if (s.Bots <= 0 || s.RampPerSec <= 0) throw new ArgumentException("--bots and --ramp must be > 0");
        if (s.PhotosPerMin > 0 && s.City != "city_b")
            throw new ArgumentException("--photos-per-min needs --city city_b (the photo studio b_photo is in city_b)");
        using var media = s.PhotosPerMin > 0 ? new HttpsClient(common.Tls with { Sni = null }, common.MediaUrl) : null;
        var photo = s.PhotosPerMin > 0 ? Images.GradientPng(640, 480, seed: 7) : null;
        if (s.PhotoBots > 0)
        {
            double rate = s.PhotoBots * 60.0 / s.PhotoIntervalSec;
            Out.Info($"photos: {s.PhotoBots} photo bot(s) each upload a {photo!.Length / 1024} KiB PNG every ~{s.PhotoIntervalSec:0} s " +
                     $"(≈{rate:0.#}/min total) to the media service directly (not through netsim){(s.KeepPhotos ? "" : "; photos are deleted after upload")}");
        }

        NetSimProxy? proxy = null;
        if (common.ViaNetSim is { } prof) proxy = common.StartProxy(prof, common.NetSimInterrupts, m => Out.Warn(m));
        Out.Info($"load: {s.Bots} bots → {common.Host}:{common.Port} city={s.City}, ramp {s.RampPerSec}/s, duration {s.Duration.TotalSeconds:0} s, " +
                 $"MOVE {s.MinHz}-{s.MaxHz} Hz, chat every ~{s.ChatEverySec} s{(proxy != null ? $", via netsim [{proxy.Profile}]" : "")}, run id {s.RunId}");
        if (gateway != null)
            Out.Info($"cluster mode: bots log in via gateway {gateway.BaseUrl}" +
                     (proxy != null ? $" (netsim applies only to bots placed on {common.Host}:{common.Port})" : ""));

        var stats = new LoadStats();
        var bots = new List<Bot>();
        using var runCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        var total = Stopwatch.StartNew();
        var reporter = Task.Run(() => ReportLoopAsync(s, stats, bots, total, runCts.Token));

        // Ramp up
        var tasks = new List<Task>();
        var rampInterval = TimeSpan.FromSeconds(1.0 / s.RampPerSec);
        for (int i = 0; i < s.Bots && !runCts.IsCancellationRequested; i++)
        {
            var conn = proxy != null ? common.Via(proxy, $"bot{i}") : common.Direct($"bot{i}");
            var bot = new Bot(i, s, stats, conn) { Media = i < s.PhotoBots ? media : null, Photo = photo };
            lock (bots) bots.Add(bot);
            tasks.Add(Task.Run(() => bot.RunAsync(runCts.Token)));
            try { await Task.Delay(rampInterval, runCts.Token); } catch (OperationCanceledException) { break; }
        }

        // Run for the requested duration (measured from the start of the ramp).
        var remaining = s.Duration - total.Elapsed;
        if (remaining > TimeSpan.Zero)
        {
            try { await Task.Delay(remaining, runCts.Token); } catch (OperationCanceledException) { }
        }
        Out.Info("duration reached – stopping bots");
        runCts.Cancel();
        await Task.WhenAll(tasks);
        try { await reporter; } catch (OperationCanceledException) { }
        if (proxy != null) await proxy.DisposeAsync();

        FinalReport(s, stats, bots, total.Elapsed);
        return Interlocked.Read(ref stats.Ready) > 0 ? 0 : 1;
    }

    private sealed class Snap
    {
        public long FramesIn, FramesOut, WireIn, WireOut, Moves, Snapshots;
        public static Snap Now() => new()
        {
            FramesIn = Interlocked.Read(ref NetStats.FramesIn), FramesOut = Interlocked.Read(ref NetStats.FramesOut),
            WireIn = Interlocked.Read(ref NetStats.WireBytesIn), WireOut = Interlocked.Read(ref NetStats.WireBytesOut),
            Moves = Interlocked.Read(ref NetStats.MovesOut), Snapshots = Interlocked.Read(ref NetStats.SnapshotsIn),
        };
    }

    private static async Task ReportLoopAsync(LoadSettings s, LoadStats st, List<Bot> bots, Stopwatch total, CancellationToken ct)
    {
        var last = Snap.Now();
        var sw = Stopwatch.StartNew();
        while (!ct.IsCancellationRequested)
        {
            await Task.Delay(TimeSpan.FromSeconds(s.ReportEverySec), ct);
            var now = Snap.Now();
            double dt = sw.Elapsed.TotalSeconds;
            sw.Restart();
            int connected;
            long reconnects, restored, corrections;
            lock (bots)
            {
                connected = bots.Count(b => b.Client?.IsConnected == true);
                reconnects = bots.Sum(b => b.Client?.Counters.ReconnectSucceeded ?? 0);
                restored = bots.Sum(b => b.Client?.Counters.ReconnectRestored ?? 0);
                corrections = bots.Sum(b => b.Client?.Counters.Corrections ?? 0);
            }
            var w = st.Rtt.DrainWindow();
            Out.Line(
                $"[{total.Elapsed.TotalSeconds,5:0}s] bots {st.Started}/{s.Bots} connected {connected} ready {st.Ready} | " +
                $"err {st.Errors} (setup {st.SetupFailures}) | RTT p50 {w.P50:0} p95 {w.P95:0} p99 {w.P99:0} max {w.Max:0} ms (n={w.Count}) | " +
                $"msg/s in {(now.FramesIn - last.FramesIn) / dt:0} out {(now.FramesOut - last.FramesOut) / dt:0} | " +
                $"kB/s in {(now.WireIn - last.WireIn) / dt / 1000:0.0} out {(now.WireOut - last.WireOut) / dt / 1000:0.0} | " +
                $"reconnects {reconnects} (restored {restored}) | corrections {corrections}" +
                (s.PhotoBots > 0 ? $" | photos ok {Interlocked.Read(ref st.PhotoOk)} failed {Interlocked.Read(ref st.PhotoFailed)}" : ""),
                ConsoleColor.Gray);
            last = now;
        }
    }

    private static void FinalReport(LoadSettings s, LoadStats st, List<Bot> bots, TimeSpan elapsed)
    {
        long reconAttempts = bots.Sum(b => b.Client?.Counters.ReconnectAttempts ?? 0);
        long reconOk = bots.Sum(b => b.Client?.Counters.ReconnectSucceeded ?? 0);
        long restored = bots.Sum(b => b.Client?.Counters.ReconnectRestored ?? 0);
        long linkDead = bots.Sum(b => b.Client?.Counters.LinkDeadDetections ?? 0);
        long corrections = bots.Sum(b => b.Client?.Counters.Corrections ?? 0);
        double secs = elapsed.TotalSeconds;
        double perClientIn = NetStats.WireBytesIn * 8.0 / 1000 / secs / Math.Max(1, st.Ready);
        double perClientOut = NetStats.WireBytesOut * 8.0 / 1000 / secs / Math.Max(1, st.Ready);

        Out.Raw("");
        Out.Raw("======================================= LOAD REPORT =======================================");
        Out.Raw($"bots started {st.Started}/{s.Bots}, ready (in city) {st.Ready}, setup failures {st.SetupFailures}, run {secs:0.0} s");
        Out.Raw($"connect+TLS+hello : {Fmt(st.ConnectLatency.Summary())}");
        Out.Raw($"login             : {Fmt(st.LoginLatency.Summary())}");
        Out.Raw($"enterCity         : {Fmt(st.EnterLatency.Summary())}");
        Out.Raw($"other requests    : {Fmt(st.RequestLatency.Summary())}");
        Out.Raw($"CPING RTT         : {st.Rtt.Summary()}");
        Out.Raw($"frames in {NetStats.FramesIn} out {NetStats.FramesOut} | requests {NetStats.RequestsSent} ok {NetStats.ResponsesOk} err {NetStats.ResponsesErr} timeouts {NetStats.RequestTimeouts}");
        Out.Raw($"MOVE sent {NetStats.MovesOut} (coalesced {NetStats.MovesCoalesced}) | snapshots {NetStats.SnapshotsIn} | events {NetStats.EventsIn} | chats {st.ChatsSent}");
        Out.Raw($"wire bytes in {NetStats.WireBytesIn / 1e6:0.00} MB out {NetStats.WireBytesOut / 1e6:0.00} MB → avg per ready client: down {perClientIn:0.0} kbps, up {perClientOut:0.0} kbps (SRS 23.4 city navigation budget: 50 kbps)");
        Out.Raw($"reconnects attempts {reconAttempts} succeeded {reconOk} restored {restored} | link-dead detections {linkDead} | corrections {corrections} | protocol warnings {NetStats.ProtocolErrors}");
        if (s.PhotoBots > 0)
        {
            Out.Raw($"photo uploads     : ok {st.PhotoOk} failed {st.PhotoFailed} ({st.PhotoBytes / 1e6:0.00} MB) with {s.PhotoBots} photo bot(s), target {s.PhotosPerMin:0.#}/min");
            Out.Raw($"  takePhoto       : {Fmt(st.PhotoTakeLatency.Summary())}");
            Out.Raw($"  HTTPS PUT       : {Fmt(st.PhotoUploadLatency.Summary())}");
        }
        Out.Raw($"errors {st.Errors} (expected/benign {st.ExpectedErrors})" +
                (st.ErrorCodes.IsEmpty ? "" : ": " + string.Join(", ", st.ErrorCodes.OrderByDescending(kv => kv.Value).Select(kv => $"{kv.Key}×{kv.Value}"))));
        Out.Raw("===========================================================================================");
    }

    private static string Fmt(RttSummary r) =>
        r.Count == 0 ? "n/a" : $"n={r.Count} p50={r.P50:0} p95={r.P95:0} p99={r.P99:0} max={r.Max:0} ms";
}

/// <summary>One simulated player: register → login → select → enterCity → random walk + occasional chat.</summary>
public sealed class Bot
{
    private readonly int _idx;
    private readonly LoadSettings _s;
    private readonly LoadStats _st;
    private readonly ConnectionOptions _conn;
    private readonly Random _rng;
    private static readonly string[] Models = { "m1", "m2", "m3", "f1", "f2", "f3" };

    public Bot(int idx, LoadSettings s, LoadStats st, ConnectionOptions conn)
    {
        _idx = idx;
        _s = s;
        _st = st;
        _conn = conn;
        _rng = new Random(HashCode.Combine(idx, s.RunId));
    }

    public GameClient? Client { get; private set; }
    /// <summary>Set for photo bots: shared media HTTPS client and the image to upload.</summary>
    public HttpsClient? Media { get; init; }
    public byte[]? Photo { get; init; }

    public async Task RunAsync(CancellationToken ct)
    {
        Interlocked.Increment(ref _st.Started);
        var c = new GameClient(new GameClientOptions
        {
            Connection = _conn,
            AutoReconnect = true,
            BackoffInitial = TimeSpan.FromSeconds(1),
            BackoffMax = TimeSpan.FromSeconds(15),
            MaxReconnectAttempts = 1000,
            EventLogCapacity = 50,
            Gateway = _s.Gateway,
        }, $"bot{_idx}");
        Client = c;
        c.RttSampled += (_, ms) => _st.Rtt.Add(ms);
        try
        {
            if (!await SetupAsync(c, ct)) return;
            Interlocked.Increment(ref _st.Ready);
            if (Media != null && Photo != null) await PhotoLoopAsync(c, ct);
            else await WanderAsync(c, ct);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
        catch (Exception ex)
        {
            _st.Error(ex.GetType().Name);
            if (_s.Common.Verbose) Out.Warn($"bot{_idx}: {ex.Message}");
        }
        finally
        {
            if (_s.Logout) await c.ShutdownAsync(logout: true);
            await c.DisposeAsync();
        }
    }

    private async Task<bool> SetupAsync(GameClient c, CancellationToken ct)
    {
        var sw = Stopwatch.StartNew();
        try
        {
            await c.ConnectAsync(ct);
            _st.ConnectLatency.Add(sw.Elapsed.TotalMilliseconds);
            Interlocked.Increment(ref _st.Connected);
            string user = $"lb_{_s.RunId}_{_idx}";
            const string pw = "Load-test-pw1";
            var reg = await c.RegisterAsync(user, pw, $"Bot{_idx}", ct);
            if (!reg.Ok && reg.Err != "USERNAME_TAKEN") return SetupFail($"register: {reg.Err}");
            sw.Restart();
            var login = await c.LoginAsync(user, pw, ct);
            if (!login.Ok) return SetupFail($"login: {login.Err}");
            _st.LoginLatency.Add(sw.Elapsed.TotalMilliseconds);
            var sel = await c.SelectCharacterAsync(Models[_idx % Models.Length], ct);
            if (!sel.Ok) return SetupFail($"select: {sel.Err}");
            sw.Restart();
            var enter = await c.EnterCityAsync(_s.City, ct);
            if (!enter.Ok) return SetupFail($"enterCity: {enter.Err}");
            _st.EnterLatency.Add(sw.Elapsed.TotalMilliseconds);
            return true;
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
        catch (Exception ex)
        {
            return SetupFail(ex.GetType().Name + ": " + ex.Message);
        }
    }

    private bool SetupFail(string why)
    {
        Interlocked.Increment(ref _st.SetupFailures);
        _st.Error("SETUP:" + why.Split(':')[0]);
        if (_s.Common.Verbose) Out.Warn($"bot{_idx} setup failed: {why}");
        return false;
    }

    private async Task WanderAsync(GameClient c, CancellationToken ct)
    {
        double hz = _s.MinHz + _rng.NextDouble() * (_s.MaxHz - _s.MinHz);
        double speed = 2.5 + _rng.NextDouble() * 3.0; // 2.5..5.5 m/s (< runSpeed 6)
        var bounds = c.Bounds;
        double minX = bounds?.Num("minX") ?? 0, minZ = bounds?.Num("minZ") ?? 0;
        double maxX = bounds?.Num("maxX") ?? 400, maxZ = bounds?.Num("maxZ") ?? 400;
        // Stay within ±60 m of spawn so bots see each other (interest management).
        double cx = c.X, cz = c.Z;
        (double x, double z) NewTarget() => (
            Math.Clamp(cx + (_rng.NextDouble() * 2 - 1) * 60, minX + 1, maxX - 1),
            Math.Clamp(cz + (_rng.NextDouble() * 2 - 1) * 60, minZ + 1, maxZ - 1));
        var target = NewTarget();
        double chatP = 1.0 / (_s.ChatEverySec * hz);
        long last = Mono.Ticks;
        while (!ct.IsCancellationRequested)
        {
            await Task.Delay(TimeSpan.FromSeconds(1.0 / hz), ct);
            double dt = Math.Min(Mono.MsSince(last) / 1000.0, 0.5);
            last = Mono.Ticks;
            if (!c.IsConnected || c.CityId == null) continue; // reconnecting / not restored yet
            double dx = target.x - c.X, dz = target.z - c.Z, dist = Math.Sqrt(dx * dx + dz * dz);
            if (dist < 0.5)
            {
                target = NewTarget();
                continue;
            }
            double step = Math.Min(dist, speed * dt);
            float yaw = (float)((Math.Atan2(dx, dz) * 180 / Math.PI + 360) % 360);
            c.Move((float)(c.X + dx / dist * step), c.Y, (float)(c.Z + dz / dist * step), yaw,
                speed > 3 ? Anim.Run : Anim.Walk, speed > 3);

            if (_rng.NextDouble() < chatP) _ = ChatAsync(c, ct);
        }
    }

    /// <summary>Photo bot: stays in b_photo and periodically does takePhoto + HTTPS PUT (+ deletePhoto unless --keep-photos).</summary>
    private async Task PhotoLoopAsync(GameClient c, CancellationToken ct)
    {
        double interval = _s.PhotoIntervalSec;
        await Task.Delay(TimeSpan.FromSeconds(_rng.NextDouble() * interval), ct); // spread the bots over one interval
        while (!ct.IsCancellationRequested)
        {
            if (c.IsConnected && c.CityId != null) await UploadOnceAsync(c, ct);
            await Task.Delay(TimeSpan.FromSeconds(interval * (0.8 + 0.4 * _rng.NextDouble())), ct);
        }
    }

    private async Task UploadOnceAsync(GameClient c, CancellationToken ct)
    {
        try
        {
            if (c.FacilityId != "b_photo")
            {
                var (x, z) = Tests.World.Entrances["b_photo"];
                if (c.DevMode) await c.TeleportAsync(x, z, ct);
                else await c.WalkToAsync(x, z, 5.5, 10, ct);
                var ef = await c.RequestAsync("enterFacility", new { facilityId = "b_photo" }, null, ct);
                if (!ef.Ok) { PhotoFail("enterFacility:" + ef.Err); return; }
            }
            var sw = Stopwatch.StartNew();
            var tp = await c.RequestAsync("takePhoto",
                new { facilityId = "b_photo", title = $"bot{_idx} {DateTime.UtcNow:HH:mm:ss}", category = "load", exhibit = false }, null, ct);
            _st.PhotoTakeLatency.Add(sw.Elapsed.TotalMilliseconds);
            if (!tp.Ok || tp.Root.Str("upload.url") is not { } url) { PhotoFail("takePhoto:" + (tp.Err ?? "no upload.url")); return; }
            sw.Restart();
            var r = await Media!.PutAsync(url, Photo!, Images.PngType, ct);
            _st.PhotoUploadLatency.Add(sw.Elapsed.TotalMilliseconds);
            if (r.Code == 200)
            {
                Interlocked.Increment(ref _st.PhotoOk);
                Interlocked.Add(ref _st.PhotoBytes, Photo!.Length);
            }
            else PhotoFail($"PUT:{r.Code}");
            if (!_s.KeepPhotos && tp.Root.Long("photo.photoId") is { } id)
                await c.RequestAsync("deletePhoto", new { photoId = id }, null, ct);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { throw; }
        catch (Exception ex)
        {
            PhotoFail("PUT:" + ex.GetType().Name);
            if (_s.Common.Verbose) Out.Warn($"bot{_idx} photo: {ex.Message}");
        }
    }

    private void PhotoFail(string code)
    {
        Interlocked.Increment(ref _st.PhotoFailed);
        _st.Error("PHOTO:" + code);
    }

    private async Task ChatAsync(GameClient c, CancellationToken ct)
    {
        try
        {
            var sw = Stopwatch.StartNew();
            var r = await c.ChatAsync("public", $"bot{_idx} says hi #{_rng.Next(1000)}", ct: ct);
            _st.RequestLatency.Add(sw.Elapsed.TotalMilliseconds);
            Interlocked.Increment(ref _st.ChatsSent);
            if (!r.Ok)
            {
                if (r.Err is "CHAT_DISABLED" or "RATE_LIMITED") Interlocked.Increment(ref _st.ExpectedErrors);
                _st.Error(r.Err ?? "?");
            }
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested) { }
        catch (Exception ex)
        {
            _st.Error(ex.GetType().Name);
        }
    }
}
