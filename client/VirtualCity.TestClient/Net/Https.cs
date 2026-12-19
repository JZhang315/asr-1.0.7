using System.Diagnostics;
using System.Globalization;
using System.Net;
using System.Net.Http.Headers;
using System.Net.Security;
using System.Security.Authentication;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.Json;

namespace VirtualCity.TestClient.Net;

/// <summary>
/// HttpClient factory with the SAME certificate validation as the game connection (<see cref="TlsValidator"/>):
/// custom root CA (<c>--ca</c>, CustomRootTrust) or OS store, host name always checked against the URL host,
/// <c>--insecure</c> only with the loud warning. <see cref="TlsSettings.Sni"/> is ignored (it is for the game port).
/// </summary>
public static class HttpsFactory
{
    public static HttpMessageHandler CreateHandler(TlsSettings tls, Action<string>? onTlsFailure = null)
    {
        if (tls.Insecure) TlsValidator.WarnInsecure();
        if (tls.Backend == TlsBackend.OpenSsl) return new OpenSslHttpHandler(tls, onTlsFailure);
        return new SocketsHttpHandler
        {
            SslOptions = new SslClientAuthenticationOptions
            {
                // TargetHost null → the handler uses the request URI host (SNI + name check).
                EnabledSslProtocols = tls.Protocols | SslProtocols.Tls12,
                CertificateRevocationCheckMode = X509RevocationMode.NoCheck,
                RemoteCertificateValidationCallback = (sender, cert, chain, errors) =>
                {
                    string target = (sender as SslStream)?.TargetHostName ?? "?";
                    bool ok = TlsValidator.Validate(tls with { Sni = null }, target, cert, chain, errors, out var failure);
                    if (!ok && failure != null) onTlsFailure?.Invoke(failure);
                    return ok;
                },
            },
            ConnectTimeout = TimeSpan.FromSeconds(10),
            PooledConnectionLifetime = TimeSpan.FromMinutes(5),
            MaxConnectionsPerServer = 256,
        };
    }
}

/// <summary>Result of an HTTPS call (body fully buffered).</summary>
public sealed class HttpResult
{
    public HttpStatusCode Status { get; init; }
    public int Code => (int)Status;
    public byte[] Body { get; init; } = Array.Empty<byte>();
    public string? ContentType { get; init; }
    public Dictionary<string, string> Headers { get; init; } = new(StringComparer.OrdinalIgnoreCase);
    public TimeSpan Elapsed { get; init; }
    public string Text => Encoding.UTF8.GetString(Body);

    public JsonElement? Json
    {
        get
        {
            if (Body.Length == 0 || Body[0] is not ((byte)'{' or (byte)'[')) return null;
            try { return Net.Json.Parse(Body); } catch (JsonException) { return null; }
        }
    }

    public string Header(string name) => Headers.TryGetValue(name, out var v) ? v : "";

    public string Brief(int max = 200)
    {
        string body = ContentType?.StartsWith("image/", StringComparison.Ordinal) == true
            ? $"<{Body.Length} bytes {ContentType}>" : Text;
        if (body.Length > max) body = body[..max] + "…";
        return $"HTTP {Code} ({Elapsed.TotalMilliseconds:0} ms) {body}";
    }
}

/// <summary>
/// HTTPS client for the media service (PROTOCOL.md §8): signed-URL PUT uploads and downloads.
/// <c>--media-url https://host:port</c> optionally rewrites scheme/host/port of the URLs handed out by the server.
/// </summary>
public sealed class HttpsClient : IDisposable
{
    private readonly HttpClient _http;
    private readonly Uri? _override;
    private volatile string? _lastTlsFailure;

    public HttpsClient(TlsSettings tls, string? urlOverride = null, TimeSpan? timeout = null)
    {
        _http = new HttpClient(HttpsFactory.CreateHandler(tls, f => _lastTlsFailure = f))
        {
            Timeout = timeout ?? TimeSpan.FromSeconds(30),
        };
        _http.DefaultRequestHeaders.UserAgent.ParseAdd("VirtualCity.TestClient/1.0");
        if (urlOverride != null) _override = new Uri(urlOverride.TrimEnd('/') + "/");
    }

    /// <summary>Applies the <c>--media-url</c> override (scheme/host/port) to an absolute URL.</summary>
    public Uri Resolve(string url)
    {
        var u = new Uri(url, UriKind.Absolute);
        if (_override == null) return u;
        return new UriBuilder(u) { Scheme = _override.Scheme, Host = _override.Host, Port = _override.Port }.Uri;
    }

    public Task<HttpResult> PutAsync(string url, byte[] body, string? contentType, CancellationToken ct = default)
    {
        var content = new ByteArrayContent(body);
        if (contentType != null) content.Headers.ContentType = new MediaTypeHeaderValue(contentType);
        return SendAsync(HttpMethod.Put, url, content, null, ct);
    }

    public Task<HttpResult> GetAsync(string url, string? bearer = null, CancellationToken ct = default) =>
        SendAsync(HttpMethod.Get, url, null, bearer, ct);

    public async Task<HttpResult> SendAsync(HttpMethod method, string url, HttpContent? content, string? bearer,
        CancellationToken ct = default, Action<HttpRequestMessage>? configure = null)
    {
        var uri = Resolve(url);
        using var req = new HttpRequestMessage(method, uri) { Content = content };
        if (bearer != null) req.Headers.Authorization = new AuthenticationHeaderValue("Bearer", bearer);
        configure?.Invoke(req);
        var sw = Stopwatch.StartNew();
        try
        {
            using var resp = await _http.SendAsync(req, HttpCompletionOption.ResponseContentRead, ct).ConfigureAwait(false);
            var body = await resp.Content.ReadAsByteArrayAsync(ct).ConfigureAwait(false);
            var headers = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            foreach (var h in resp.Headers) headers[h.Key] = string.Join(", ", h.Value);
            foreach (var h in resp.Content.Headers) headers[h.Key] = string.Join(", ", h.Value);
            return new HttpResult
            {
                Status = resp.StatusCode, Body = body, ContentType = resp.Content.Headers.ContentType?.MediaType,
                Headers = headers, Elapsed = sw.Elapsed,
            };
        }
        catch (HttpRequestException ex) when (FindAuth(ex) != null)
        {
            throw new TlsValidationException($"{uri.Host}:{uri.Port}: " + (_lastTlsFailure ?? FindAuth(ex)!.Message), ex);
        }
        catch (TaskCanceledException ex) when (!ct.IsCancellationRequested)
        {
            throw new TimeoutException($"{method} {uri.GetLeftPart(UriPartial.Path)} timed out after {_http.Timeout.TotalSeconds:0} s", ex);
        }
    }

    private static AuthenticationException? FindAuth(Exception? e)
    {
        for (; e != null; e = e.InnerException)
            if (e is AuthenticationException a) return a;
        return null;
    }

    /// <summary>Returns <paramref name="url"/> with query parameter <paramref name="key"/> replaced/added (null = removed).</summary>
    public static string WithQuery(string url, string key, string? value)
    {
        var u = new Uri(url, UriKind.Absolute);
        var parts = u.Query.TrimStart('?').Split('&', StringSplitOptions.RemoveEmptyEntries)
            .Where(p => !p.Split('=')[0].Equals(key, StringComparison.Ordinal)).ToList();
        if (value != null) parts.Add($"{key}={Uri.EscapeDataString(value)}");
        return new UriBuilder(u) { Query = string.Join("&", parts) }.Uri.AbsoluteUri;
    }

    public static string? QueryValue(string url, string key)
    {
        var u = new Uri(url, UriKind.Absolute);
        foreach (var p in u.Query.TrimStart('?').Split('&', StringSplitOptions.RemoveEmptyEntries))
        {
            int eq = p.IndexOf('=');
            if (eq > 0 && p[..eq] == key) return Uri.UnescapeDataString(p[(eq + 1)..]);
        }
        return null;
    }

    public static string WithPath(string url, string path) =>
        new UriBuilder(new Uri(url, UriKind.Absolute)) { Path = path }.Uri.AbsoluteUri;

    public static long NowSec => DateTimeOffset.UtcNow.ToUnixTimeSeconds();

    public static string Inv(long v) => v.ToString(CultureInfo.InvariantCulture);

    public void Dispose() => _http.Dispose();
}
