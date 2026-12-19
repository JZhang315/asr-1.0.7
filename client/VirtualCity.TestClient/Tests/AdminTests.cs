using System.Net;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

/// <summary>Minimal HTTPS client for the telemetry/admin API (PROTOCOL.md §7), same TLS validation as the game connection.</summary>
public sealed class AdminApi : IDisposable
{
    private readonly HttpClient _http;

    public AdminApi(string baseUrl, TlsSettings tls)
    {
        var uri = new Uri(baseUrl.TrimEnd('/') + "/");
        _http = new HttpClient(HttpsFactory.CreateHandler(tls)) { BaseAddress = uri, Timeout = TimeSpan.FromSeconds(15) };
    }

    public async Task<(HttpStatusCode status, JsonElement? body)> SendAsync(HttpMethod method, string path, string? token,
        object? body, CancellationToken ct)
    {
        using var req = new HttpRequestMessage(method, path.TrimStart('/'));
        if (token != null) req.Headers.Authorization = new AuthenticationHeaderValue("Bearer", token);
        req.Headers.Add("X-Admin-User", "vc-testclient");
        if (body != null)
            req.Content = new StringContent(JsonSerializer.Serialize(body, Json.Options), Encoding.UTF8, "application/json");
        using var resp = await _http.SendAsync(req, ct);
        var text = await resp.Content.ReadAsStringAsync(ct);
        JsonElement? json = null;
        try { if (text.Length > 0) json = Json.Parse(text); } catch (JsonException) { /* not JSON */ }
        return (resp.StatusCode, json);
    }

    public void Dispose() => _http.Dispose();
}

public static partial class AcceptanceTests
{
    /// <summary>Admin API of the default server, or (cluster mode) of game server <paramref name="serverId"/>.</summary>
    private static AdminApi Admin(TestContext ctx, string? serverId = null)
    {
        var s = ctx.Settings;
        var url = ctx.AdminUrlFor(serverId);
        if (url == null || s.AdminToken == null)
            throw new SkipException("needs --admin-url and --admin-token (Monitor/admin API)");
        if (serverId != null && ctx.Cluster && !s.ServerAdmins.ContainsKey(serverId))
            ctx.Note($"WARN no --server-admin for {serverId}; using {url}");
        return new AdminApi(url, s.Common.Tls with { Sni = null });
    }

    // AT-029 (API level): telemetry contains the documented sections
    private static async Task AT029(TestContext ctx)
    {
        using var api0 = Admin(ctx); // skip early without admin settings
        var keep = await ctx.NewUserAsync("tel", "m1", "city_b"); // ensures connections ≥ 1, city_b users ≥ 1
        using var api = ctx.Cluster ? Admin(ctx, keep.ServerId) : null;
        var adm = api ?? api0;
        var (hs, health) = await adm.SendAsync(HttpMethod.Get, "/api/v1/health", ctx.Settings.AdminToken, null, ctx.Ct);
        Check.Equal(HttpStatusCode.OK, hs, "GET /api/v1/health");
        Check.Equal(true, health?.Bool("ok"), "health.ok");

        var (st, tel) = await adm.SendAsync(HttpMethod.Get, "/api/v1/telemetry", ctx.Settings.AdminToken, null, ctx.Ct);
        Check.Equal(HttpStatusCode.OK, st, "GET /api/v1/telemetry");
        var t = Check.NotNull(tel, "telemetry JSON");
        foreach (var path in new[] { "serverId", "timestampMs", "status", "host", "host.cpu", "host.memory", "host.disks",
                     "host.network", "service", "service.connections", "service.reconnects", "service.tick", "network", "cities", "facilities" })
            Check.That(t.Get(path) is not null, $"telemetry lacks '{path}'");
        Check.That(t.Str("host.osFamily") is "linux" or "windows", $"host.osFamily = {t.Str("host.osFamily")}");
        Check.That((t.Long("service.connections") ?? 0) >= 1, "service.connections should count our connection");
        var cityB = t.Arr("cities").FirstOrDefault(c => c.Str("id") == "city_b");
        Check.That(cityB.ValueKind == JsonValueKind.Object, "telemetry.cities lacks city_b");
        Check.That((cityB.Long("users") ?? 0) >= 1, "telemetry city_b.users should be ≥ 1");
        Check.That(t.Arr("facilities").Any(f => f.Str("id") == "b_tennis"), "telemetry.facilities lacks b_tennis");
        var json = t.GetRawText();
        Check.That(!json.Contains(TestContext.Password, StringComparison.Ordinal), "telemetry leaks a password");
        if (keep.ResumeToken != null) Check.That(!json.Contains(keep.ResumeToken, StringComparison.Ordinal), "telemetry leaks a resume token");
        ctx.Note($"telemetry: os={t.Str("host.os")} conns={t.Long("service.connections")} tick={t.Num("service.tick.actualHz")}Hz rtt p50={t.Num("network.rttMs.p50")}");

        var (ss, sess) = await adm.SendAsync(HttpMethod.Get, $"/api/v1/sessions?q={keep.Nickname}", ctx.Settings.AdminToken, null, ctx.Ct);
        Check.Equal(HttpStatusCode.OK, ss, "GET /api/v1/sessions");
        ctx.Soft(sess?.Arr("sessions").Any(x => x.Long("userId") == keep.UserId) == true, "sessions?q=<nick> does not list our session");
        var (aus, _) = await adm.SendAsync(HttpMethod.Get, "/api/v1/audit?limit=5", ctx.Settings.AdminToken, null, ctx.Ct);
        Check.Equal(HttpStatusCode.OK, aus, "GET /api/v1/audit");
    }

    // AT-031 Admin permissions
    private static async Task AT031(TestContext ctx)
    {
        using var api = Admin(ctx);
        var (s1, _) = await api.SendAsync(HttpMethod.Get, "/api/v1/telemetry", null, null, ctx.Ct);
        Check.That(s1 is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden, $"telemetry without token → {(int)s1} (expected 401/403)");
        var (s2, _) = await api.SendAsync(HttpMethod.Get, "/api/v1/telemetry", "wrong-token-" + Guid.NewGuid().ToString("N"), null, ctx.Ct);
        Check.That(s2 is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden, $"telemetry with wrong token → {(int)s2} (expected 401/403)");
        var (s3, _) = await api.SendAsync(HttpMethod.Post, "/api/v1/admin/announce", "wrong-token", new { text = "should not be sent" }, ctx.Ct);
        Check.That(s3 is HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden, $"announce with wrong token → {(int)s3} (expected 401/403)");
        if (ctx.Settings.ReadToken is { } rt)
        {
            var (s4, _) = await api.SendAsync(HttpMethod.Get, "/api/v1/telemetry", rt, null, ctx.Ct);
            Check.Equal(HttpStatusCode.OK, s4, "telemetry with read token");
            var (s5, _) = await api.SendAsync(HttpMethod.Post, "/api/v1/admin/announce", rt, new { text = "read token must not announce" }, ctx.Ct);
            Check.That(s5 is HttpStatusCode.Forbidden or HttpStatusCode.Unauthorized, $"announce with READ token → {(int)s5} (expected 403)");
        }
        else ctx.Note("no --read-token given: read-vs-admin separation not checked");
    }

    // Admin announce reaches clients
    private static async Task ADMANN(TestContext ctx)
    {
        using var api = Admin(ctx);
        var c = await ctx.NewUserAsync("ann", "m1", "city_b");
        using var apiOwn = ctx.Cluster ? Admin(ctx, c.ServerId) : null; // cluster: the admin API of c's server
        var adm = apiOwn ?? api;
        long mark = c.EventMark;
        string text = $"test announcement {Guid.NewGuid():N}";
        var (st, body) = await adm.SendAsync(HttpMethod.Post, "/api/v1/admin/announce", ctx.Settings.AdminToken, new { text }, ctx.Ct);
        Check.Equal(HttpStatusCode.OK, st, "POST /api/v1/admin/announce");
        Check.Equal(true, body?.Bool("ok"), "announce response ok");
        await c.WaitEventAsync("announcement", e => e.Str("text") == text, ctx.EventTimeout, mark, ctx.Ct);
        var (au, audit) = await adm.SendAsync(HttpMethod.Get, "/api/v1/audit?limit=20", ctx.Settings.AdminToken, null, ctx.Ct);
        if (au == HttpStatusCode.OK)
            ctx.Soft(audit?.Arr("entries").Any(e => e.Str("action")?.Contains("announce", StringComparison.OrdinalIgnoreCase) == true) == true,
                "announce not found in the audit log");
    }
}
