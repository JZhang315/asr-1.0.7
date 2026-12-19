using System.Diagnostics;
using System.Globalization;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Authentication;
using System.Text;
using System.Text.Json;

namespace VirtualCity.TestClient.Net;

/// <summary>Result of a gateway HTTPS call (PROTOCOL.md §9.1).</summary>
public sealed class GatewayResult
{
    public GatewayResult(string path, int status, JsonElement? body, string raw, TimeSpan elapsed)
    {
        Path = path;
        Status = status;
        Body = body;
        Raw = raw;
        Elapsed = elapsed;
    }

    public string Path { get; }
    public int Status { get; }
    public JsonElement? Body { get; }
    public string Raw { get; }
    public TimeSpan Elapsed { get; }
    public bool Ok => Status == 200 && Body is { ValueKind: JsonValueKind.Object } b && b.Bool("ok") != false;
    /// <summary>Error code (<c>error</c> field, §2.4); <c>HTTP_&lt;status&gt;</c> if the body has none.</summary>
    public string? Error => Ok ? null : Body?.Str("error") ?? Body?.Str("err") ?? $"HTTP_{Status}";
    public string? Message => Body?.Str("message") ?? Body?.Str("msg");

    /// <summary>
    /// Converts to the game-connection response shape so callers can use <c>Check.Ok/Err</c>:
    /// success → body + <c>ok:true</c>; error → <c>{ok:false, err, msg, httpStatus}</c>.
    /// </summary>
    public GameResponse ToGameResponse(string op) => new(op, ClusterProtocol.GatewayToResponse(Status, Body, Raw), Elapsed);

    public string Brief(int max = 200)
    {
        var t = Raw.Length > max ? Raw[..max] + "…" : Raw;
        return $"{Path} → HTTP {Status} ({Elapsed.TotalMilliseconds:0} ms) {t}";
    }
}

/// <summary>Where the gateway (or a transfer) sends the client.</summary>
public sealed record ServerEndpoint(string ServerId, string Host, int Port, string? Ticket, string? CityId, long? ExpiresAtMs)
{
    public override string ToString() => $"{ServerId}@{Host}:{Port}{(CityId != null ? $" city={CityId}" : "")}";
}

/// <summary>Decoded payload of a join ticket (§9.2) – the client treats tickets as opaque; tests inspect them.</summary>
public sealed record TicketPayload(long Uid, string Sid, string City, long Exp, string Nonce, string Reason);

/// <summary>Pure helpers for the cluster-mode wire format (selfcheck-tested).</summary>
public static class ClusterProtocol
{
    /// <summary>Gateway HTTP status + body → game-style response JSON (see <see cref="GatewayResult.ToGameResponse"/>).</summary>
    public static JsonElement GatewayToResponse(int status, JsonElement? body, string raw)
    {
        bool ok = status == 200 && body is { ValueKind: JsonValueKind.Object } b && b.Bool("ok") != false;
        using var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms))
        {
            w.WriteStartObject();
            w.WriteBoolean("ok", ok);
            w.WriteNumber("httpStatus", status);
            if (!ok)
            {
                w.WriteString("err", body?.Str("error") ?? body?.Str("err") ?? $"HTTP_{status}");
                var msg = body?.Str("message") ?? body?.Str("msg") ?? (body == null && raw.Length > 0 ? (raw.Length > 200 ? raw[..200] : raw) : null);
                if (msg != null) w.WriteString("msg", msg);
            }
            if (body is { ValueKind: JsonValueKind.Object } bo)
                foreach (var p in bo.EnumerateObject())
                {
                    if (p.NameEquals("ok") || p.NameEquals("httpStatus") || (!ok && (p.NameEquals("err") || p.NameEquals("msg")))) continue;
                    p.WriteTo(w);
                }
            w.WriteEndObject();
        }
        return Json.Parse(ms.ToArray());
    }

    /// <summary>Parses <c>{serverId, host, port, ticket?, cityId?, expiresAtMs?}</c> (gateway login/resume or <c>transfer</c>).</summary>
    public static ServerEndpoint? ParseEndpoint(JsonElement e)
    {
        if (e.ValueKind != JsonValueKind.Object) return null;
        var host = e.Str("host");
        long? port = e.Long("port");
        if (port == null && e.Str("port") is { } ps && int.TryParse(ps, NumberStyles.Integer, CultureInfo.InvariantCulture, out var pp)) port = pp;
        if (string.IsNullOrEmpty(host) || port is not (> 0 and < 65536)) return null;
        return new ServerEndpoint(e.Str("serverId") ?? "?", host, (int)port.Value, e.Str("ticket"), e.Str("cityId"), e.Long("expiresAtMs"));
    }

    /// <summary>An <c>enterCity</c> response that asks the client to move to another server (§9.3), else null.</summary>
    public static ServerEndpoint? ParseTransfer(JsonElement enterCityResponse) =>
        enterCityResponse.Get("transfer") is { ValueKind: JsonValueKind.Object } t ? ParseEndpoint(t) : null;

    /// <summary>
    /// The <c>join</c> response embeds the enterCity result: <c>city</c> (success) or <c>cityError:{code,message}</c>.
    /// Returns it as a stand-alone enterCity response JSON (<c>ok:true</c> + city fields, or <c>ok:false, err, msg</c>);
    /// null if the join response has neither.
    /// </summary>
    public static JsonElement? CityResultFromJoin(JsonElement join)
    {
        using var ms = new MemoryStream();
        using (var w = new Utf8JsonWriter(ms))
        {
            w.WriteStartObject();
            if (join.Get("city") is { ValueKind: JsonValueKind.Object } city)
            {
                w.WriteBoolean("ok", true);
                foreach (var p in city.EnumerateObject())
                    if (!p.NameEquals("ok") && !p.NameEquals("rid")) p.WriteTo(w);
                if (city.Str("cityId") == null && join.Str("cityId") is { } jc) w.WriteString("cityId", jc);
            }
            else if (join.Get("cityError") is { } ce && ce.ValueKind != JsonValueKind.Null)
            {
                w.WriteBoolean("ok", false);
                string code = ce.ValueKind == JsonValueKind.String ? ce.GetString()! : ce.Str("code") ?? ce.Str("err") ?? "UNKNOWN";
                w.WriteString("err", code);
                if (ce.ValueKind == JsonValueKind.Object && (ce.Str("message") ?? ce.Str("msg")) is { } m) w.WriteString("msg", m);
            }
            else return null;
            w.WriteEndObject();
        }
        return Json.Parse(ms.ToArray());
    }

    /// <summary>Decodes <c>vt1.&lt;base64url(JSON)&gt;.&lt;hex hmac&gt;</c>; null if it is not in that format.</summary>
    public static TicketPayload? DecodeTicket(string ticket)
    {
        var parts = ticket.Split('.');
        if (parts.Length != 3 || parts[0] != "vt1") return null;
        try
        {
            var j = Json.Parse(Base64UrlDecode(parts[1]));
            return new TicketPayload(j.Long("uid") ?? 0, j.Str("sid") ?? "", j.Str("city") ?? "", j.Long("exp") ?? 0,
                j.Str("n") ?? "", j.Str("r") ?? "");
        }
        catch (Exception ex) when (ex is FormatException or JsonException)
        {
            return null;
        }
    }

    /// <summary>
    /// Returns a forged ticket: the payload is re-encoded with <paramref name="mutate"/> applied (e.g. another uid/sid)
    /// while the original signature is kept, so the HMAC no longer matches. Falls back to flipping a character.
    /// </summary>
    public static string TamperTicket(string ticket, Func<string, string>? mutatePayloadJson = null)
    {
        var parts = ticket.Split('.');
        if (parts.Length == 3 && parts[0] == "vt1")
        {
            try
            {
                var json = Encoding.UTF8.GetString(Base64UrlDecode(parts[1]));
                var mutated = mutatePayloadJson?.Invoke(json) ?? json.Replace("\"uid\":", "\"uid\":1", StringComparison.Ordinal);
                if (mutated != json) return $"vt1.{Base64UrlEncode(Encoding.UTF8.GetBytes(mutated))}.{parts[2]}";
            }
            catch (FormatException) { /* fall through */ }
        }
        if (ticket.Length == 0) return "x";
        var chars = ticket.ToCharArray();
        int i = chars.Length - 1;
        chars[i] = chars[i] == '0' ? '1' : '0';
        return new string(chars);
    }

    public static byte[] Base64UrlDecode(string s)
    {
        s = s.Replace('-', '+').Replace('_', '/');
        switch (s.Length % 4)
        {
            case 2: s += "=="; break;
            case 3: s += "="; break;
            case 1: throw new FormatException("invalid base64url length");
        }
        return Convert.FromBase64String(s);
    }

    public static string Base64UrlEncode(byte[] b) => Convert.ToBase64String(b).TrimEnd('=').Replace('+', '-').Replace('/', '_');

    /// <summary>True if both endpoints name the same host:port (localhost ≡ 127.0.0.1 ≡ ::1).</summary>
    public static bool SameEndpoint(string h1, int p1, string h2, int p2)
    {
        if (p1 != p2) return false;
        static string Norm(string h)
        {
            h = h.Trim().Trim('[', ']').ToLowerInvariant();
            return h is "localhost" or "::1" or "127.0.0.1" ? "loopback" : h;
        }
        return Norm(h1) == Norm(h2);
    }
}

/// <summary>
/// HTTPS JSON client for the cluster gateway (PROTOCOL.md §9.1). Same certificate validation as the
/// game connection (<c>--ca</c>, host name checked against the URL host). Thread-safe; share one instance.
/// </summary>
public sealed class GatewayClient : IDisposable
{
    private readonly HttpClient _http;
    private volatile string? _lastTlsFailure;

    public GatewayClient(string baseUrl, TlsSettings tls, TimeSpan? timeout = null)
    {
        BaseUrl = baseUrl.TrimEnd('/');
        var tlsNoSni = tls with { Sni = null };
        _http = new HttpClient(HttpsFactory.CreateHandler(tlsNoSni, f => _lastTlsFailure = f))
        {
            BaseAddress = new Uri(BaseUrl + "/"),
            Timeout = timeout ?? TimeSpan.FromSeconds(15),
        };
        _http.DefaultRequestHeaders.UserAgent.ParseAdd("VirtualCity.TestClient/1.0");
    }

    public string BaseUrl { get; }

    public Task<GatewayResult> RegisterAsync(string username, string password, string? nickname, CancellationToken ct = default) =>
        SendAsync(HttpMethod.Post, "/v1/register", new { username, password, nickname }, null, ct);

    public Task<GatewayResult> LoginAsync(string username, string password, string? cityId = null, CancellationToken ct = default) =>
        SendAsync(HttpMethod.Post, "/v1/login", new { username, password, cityId }, null, ct);

    public Task<GatewayResult> ResumeAsync(string resumeToken, CancellationToken ct = default) =>
        SendAsync(HttpMethod.Post, "/v1/resume", new { resumeToken }, null, ct);

    public Task<GatewayResult> CitiesAsync(CancellationToken ct = default) => SendAsync(HttpMethod.Get, "/v1/cities", null, null, ct);

    public Task<GatewayResult> HealthAsync(CancellationToken ct = default) => SendAsync(HttpMethod.Get, "/v1/health", null, null, ct);

    public Task<GatewayResult> ServersAsync(string? adminToken, CancellationToken ct = default) =>
        SendAsync(HttpMethod.Get, "/v1/servers", null, adminToken, ct);

    public async Task<GatewayResult> SendAsync(HttpMethod method, string path, object? body, string? bearer, CancellationToken ct = default)
    {
        using var req = new HttpRequestMessage(method, path.TrimStart('/'));
        if (bearer != null) req.Headers.Authorization = new AuthenticationHeaderValue("Bearer", bearer);
        if (body != null)
            req.Content = new StringContent(JsonSerializer.Serialize(body, body.GetType(), Json.Options), Encoding.UTF8, "application/json");
        var sw = Stopwatch.StartNew();
        try
        {
            using var resp = await _http.SendAsync(req, ct).ConfigureAwait(false);
            var text = await resp.Content.ReadAsStringAsync(ct).ConfigureAwait(false);
            JsonElement? json = null;
            try { if (text.Length > 0) json = Json.Parse(text); } catch (JsonException) { /* not JSON */ }
            return new GatewayResult($"{method} {path}", (int)resp.StatusCode, json, text, sw.Elapsed);
        }
        catch (HttpRequestException ex) when (FindAuth(ex) != null)
        {
            throw new TlsValidationException($"gateway {BaseUrl}: " + (_lastTlsFailure ?? FindAuth(ex)!.Message), ex);
        }
        catch (TaskCanceledException ex) when (!ct.IsCancellationRequested)
        {
            throw new TimeoutException($"gateway {method} {path} timed out after {_http.Timeout.TotalSeconds:0} s", ex);
        }
    }

    private static AuthenticationException? FindAuth(Exception? e)
    {
        for (; e != null; e = e.InnerException)
            if (e is AuthenticationException a) return a;
        return null;
    }

    public void Dispose() => _http.Dispose();
}
