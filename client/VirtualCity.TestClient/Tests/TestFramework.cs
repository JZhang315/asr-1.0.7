using System.Security.Cryptography;
using System.Text.Json;
using VirtualCity.TestClient.Cli;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;
using VirtualCity.TestClient.NetSim;

namespace VirtualCity.TestClient.Tests;

public enum Outcome { Pass, Fail, Skip }

public sealed class SkipException : Exception
{
    public SkipException(string reason) : base(reason) { }
}

public sealed class CheckFailedException : Exception
{
    public CheckFailedException(string message) : base(message) { }
}

public sealed record TestCase(string Id, string Title, Func<TestContext, Task> Run, bool NeedsAdmin = false, int TimeoutSec = 120);

public sealed class TestResult
{
    public required TestCase Test { get; init; }
    public Outcome Outcome { get; set; }
    public TimeSpan Duration { get; set; }
    public string Message { get; set; } = "";
    public List<string> Notes { get; } = new();
}

/// <summary>Assertions; failures throw <see cref="CheckFailedException"/>.</summary>
public static class Check
{
    public static void That(bool condition, string message)
    {
        if (!condition) throw new CheckFailedException(message);
    }

    public static JsonElement Ok(GameResponse r, string? what = null)
    {
        if (!r.Ok) throw new CheckFailedException($"{what ?? r.Op}: expected success, got {r.Err}{(r.Msg != null ? $" ({r.Msg})" : "")}");
        return r.Root;
    }

    public static void Err(GameResponse r, string code, string? what = null)
    {
        if (r.Ok) throw new CheckFailedException($"{what ?? r.Op}: expected error {code}, but the request succeeded: {Json.Compact(r.Root, 200)}");
        if (r.Err != code) throw new CheckFailedException($"{what ?? r.Op}: expected error {code}, got {r.Err}{(r.Msg != null ? $" ({r.Msg})" : "")}");
    }

    public static void ErrAny(GameResponse r, string what, params string[] codes)
    {
        if (r.Ok) throw new CheckFailedException($"{what}: expected one of {string.Join("/", codes)}, but the request succeeded");
        if (Array.IndexOf(codes, r.Err) < 0) throw new CheckFailedException($"{what}: expected one of {string.Join("/", codes)}, got {r.Err} ({r.Msg})");
    }

    public static void Equal<T>(T expected, T actual, string what)
    {
        if (!EqualityComparer<T>.Default.Equals(expected, actual))
            throw new CheckFailedException($"{what}: expected '{expected}', got '{actual}'");
    }

    public static void Near(double expected, double actual, double tol, string what)
    {
        if (Math.Abs(expected - actual) > tol)
            throw new CheckFailedException($"{what}: expected {expected:0.###} ± {tol}, got {actual:0.###}");
    }

    public static T NotNull<T>(T? v, string what) where T : struct =>
        v ?? throw new CheckFailedException($"{what}: missing");

    public static T NotNull<T>(T? v, string what) where T : class =>
        v ?? throw new CheckFailedException($"{what}: missing");
}

public sealed class TestSettings
{
    public required CommonOptions Common { get; init; }
    public string? AdminUrl { get; set; }
    public string? AdminToken { get; init; }
    public string? ReadToken { get; init; }
    public string? MediaToken { get; init; }
    public TimeSpan MatchTimeout { get; init; } = TimeSpan.FromSeconds(30);
    public TimeSpan EventTimeout { get; init; } = TimeSpan.FromSeconds(10);
    public bool SkipSevere { get; init; }
    public NetSimProxy? GlobalProxy { get; set; }
    /// <summary>Cluster mode (<c>--gateway</c>): shared gateway client; null = single-server mode.</summary>
    public GatewayClient? Gateway { get; init; }
    public string? GatewayAdminToken { get; init; }
    /// <summary><c>--server-admin gs-01=https://127.0.0.1:18443</c>: admin API base URL per game server id.</summary>
    public Dictionary<string, string> ServerAdmins { get; init; } = new(StringComparer.OrdinalIgnoreCase);
    public JsonElement? ServerHello { get; set; }
    public string RunId { get; } = Convert.ToHexString(RandomNumberGenerator.GetBytes(3)).ToLowerInvariant();
}

/// <summary>Per-test context: creates tracked clients and cleans them up (logout) afterwards.</summary>
public sealed class TestContext : IAsyncDisposable
{
    public const string Password = "Secr3t-pass!";
    private static int _userCounter;
    private readonly List<GameClient> _clients = new();
    private readonly List<IAsyncDisposable> _disposables = new();
    private readonly TestResult _result;
    private static JsonElement? _mapCache;

    public TestContext(TestSettings settings, TestResult result, CancellationToken ct)
    {
        Settings = settings;
        _result = result;
        Ct = ct;
    }

    public TestSettings Settings { get; }
    public CancellationToken Ct { get; }
    public TimeSpan EventTimeout => Settings.EventTimeout;
    public bool DevMode => Settings.ServerHello?.Bool("devMode") == true;

    public void Note(string s)
    {
        lock (_result.Notes) _result.Notes.Add(s);
        if (Settings.Common.Verbose) Out.Dim($"    note: {s}");
    }

    /// <summary>Non-fatal check: records a warning note instead of failing.</summary>
    public void Soft(bool condition, string message)
    {
        if (!condition) Note("WARN " + message);
    }

    public void RequireDev()
    {
        if (!DevMode) throw new SkipException("server devMode=false (test needs dev ops: devTeleport/devGrantExp/devSetCurrency)");
    }

    public void Track(IAsyncDisposable d) => _disposables.Add(d);

    public bool Cluster => Settings.Gateway != null;

    public GatewayClient RequireCluster() =>
        Settings.Gateway ?? throw new SkipException("cluster test: needs --gateway <url> (cluster mode, PROTOCOL.md §9)");

    /// <summary>Admin API URL for game server <paramref name="serverId"/> (<c>--server-admin</c>), else <c>--admin-url</c>.</summary>
    public string? AdminUrlFor(string? serverId) =>
        serverId != null && Settings.ServerAdmins.TryGetValue(serverId, out var u) ? u : Settings.AdminUrl;

    public string NewUsername(string tag)
    {
        int n = Interlocked.Increment(ref _userCounter);
        var u = $"{tag}_{Settings.RunId}_{n}";
        return u.Length <= 24 ? u : u[..24];
    }

    public static string NewKey() => "k" + Guid.NewGuid().ToString("N");

    public ConnectionOptions DefaultConnection(string name) =>
        Settings.GlobalProxy != null ? Settings.Common.Via(Settings.GlobalProxy, name) : Settings.Common.Direct(name);

    /// <summary>Connects (TLS + hello) a tracked client.</summary>
    public async Task<GameClient> ConnectAsync(string name, ConnectionOptions? conn = null, bool autoReconnect = true)
    {
        var c = new GameClient(new GameClientOptions
        {
            Connection = conn ?? DefaultConnection(name),
            AutoReconnect = autoReconnect,
            Gateway = Settings.Gateway,
            BackoffInitial = TimeSpan.FromMilliseconds(300),
            BackoffMax = TimeSpan.FromSeconds(5),
        }, name);
        if (Settings.Common.Verbose)
        {
            c.Log += (cl, m) => Out.Dim($"    [{cl.Name}] {m}");
            c.EventReceived += (cl, ev, e) => Out.Dim($"    [{cl.Name}] << {ev} {Json.Compact(e, 200)}");
        }
        lock (_clients) _clients.Add(c);
        await c.ConnectAsync(Ct);
        return c;
    }

    /// <summary>Registers + logs in a fresh user; optionally selects a model, enters a city and teleports.</summary>
    public async Task<GameClient> NewUserAsync(string tag, string? model = "m1", string? city = null,
        (double x, double z)? at = null, ConnectionOptions? conn = null)
    {
        var u = NewUsername(tag);
        var c = await ConnectAsync(tag, conn);
        Check.Ok(await c.RegisterAsync(u, Password, $"{tag}{Settings.RunId}", Ct), $"register {u}");
        Check.Ok(await c.LoginAsync(u, Password, Ct), $"login {u}");
        if (model != null) Check.Ok(await c.SelectCharacterAsync(model, Ct), $"selectCharacter {model}");
        if (city != null) Check.Ok(await c.EnterCityAsync(city, Ct), $"{tag}: enterCity {city}");
        if (at is { } p)
        {
            RequireDev();
            Check.Ok(await c.TeleportAsync(p.x, p.z, Ct), $"{tag}: devTeleport {p}");
        }
        return c;
    }

    /// <summary>Logs out the old connection and logs in again on a new one (checks persistence).</summary>
    public async Task<GameClient> ReloginAsync(GameClient old)
    {
        var (u, p) = (old.Username!, old.Password!);
        await old.ShutdownAsync(logout: true);
        var c = await ConnectAsync(old.Name + "'");
        Check.Ok(await c.LoginAsync(u, p, Ct), $"re-login {u}");
        return c;
    }

    /// <summary>Facility entrance from mapStatus (cached), falling back to world.json defaults.</summary>
    public async Task<(double x, double z)> EntranceAsync(GameClient c, string facilityId)
    {
        if (_mapCache == null)
        {
            var r = await c.RequestAsync("mapStatus", new { cityId = "city_b" }, null, Ct);
            if (r.Ok) _mapCache = r.Root.Get("map") ?? r.Root;
        }
        if (_mapCache is { } m)
            foreach (var f in m.Arr("facilities"))
                if (f.Str("id") == facilityId && f.Num("entrance.x") is { } x && f.Num("entrance.z") is { } z)
                    return (x, z);
        return World.Entrances.TryGetValue(facilityId, out var e)
            ? e : throw new CheckFailedException($"unknown facility {facilityId}");
    }

    /// <summary>devTeleport to the facility entrance and enterFacility.</summary>
    public async Task<JsonElement> EnterFacilityAsync(GameClient c, string facilityId)
    {
        RequireDev();
        var (x, z) = await EntranceAsync(c, facilityId);
        Check.Ok(await c.TeleportAsync(x, z, Ct), $"{c.Name}: devTeleport to {facilityId} entrance");
        return Check.Ok(await c.RequestAsync("enterFacility", new { facilityId }, null, Ct), $"{c.Name}: enterFacility {facilityId}");
    }

    public async ValueTask DisposeAsync()
    {
        GameClient[] list;
        lock (_clients) list = _clients.ToArray();
        await Task.WhenAll(list.Select(async c =>
        {
            try { await c.ShutdownAsync(logout: true); } catch { /* ignore */ }
            try { await c.DisposeAsync(); } catch { /* ignore */ }
        }));
        foreach (var d in _disposables)
        {
            try { await d.DisposeAsync(); } catch { /* ignore */ }
        }
    }
}

/// <summary>Defaults from server/config/world.json (used only if mapStatus is unavailable).</summary>
public static class World
{
    public static readonly Dictionary<string, (double x, double z)> Entrances = new()
    {
        ["b_clothes"] = (40, 40), ["b_shoes"] = (90, 40), ["b_dept"] = (155, 50), ["b_restaurant"] = (50, 130),
        ["b_photo"] = (45, 205), ["b_icerink"] = (340, 190), ["b_sports"] = (200, 330), ["b_bball"] = (40, 355),
        ["b_gym"] = (80, 355), ["b_tennis"] = (120, 355), ["b_badminton"] = (160, 355), ["b_bowling"] = (200, 355),
        ["b_swim"] = (240, 355), ["b_volley"] = (280, 355), ["b_tt"] = (320, 355), ["b_boxing"] = (360, 355),
    };

    public static readonly (double x, double z) Plaza = (200, 205);
    public static readonly (double x, double z) Highway = (100, 300);
}
