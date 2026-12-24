using System.Net;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using Arena.Client.Net;
using Arena.Client.Protocol;

namespace Arena.Client.Portal;

/// <summary>The portal answered with an error; Message is meant for the player.</summary>
public sealed class PortalException : Exception
{
    public HttpStatusCode Status { get; }
    public PortalException(HttpStatusCode status, string message) : base(message) => Status = status;
}

/// <summary>
/// HTTP client of the player portal for a player who is signed in to the game: advertisements,
/// news, rewards, statistics, feedback, files and application updates. Get it from
/// <see cref="GameClient.Portal"/>. Thread-safe.
/// </summary>
public sealed class PortalClient : IDisposable
{
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web);
    private readonly HttpClient _http;
    private readonly HttpClientHandler _handler;
    private readonly string _host;
    private volatile string _token;

    public Uri Base { get; }

    public PortalClient(Uri baseAddress, string token, ConnectionOptions tls)
    {
        Base = baseAddress;
        _host = baseAddress.Host;
        _token = token;
        _handler = new HttpClientHandler
        {
            AllowAutoRedirect = false,          // the token must not follow a redirect to another host
            UseCookies = false,
            ServerCertificateCustomValidationCallback = (_, cert, _, errors) => tls.AcceptsCertificate(cert, errors),
        };
        _http = new HttpClient(_handler) { BaseAddress = baseAddress, Timeout = Timeout.InfiniteTimeSpan };   // downloads may take long, see SendAsync
    }

    /// <summary>Address of the portal announced by the server.</summary>
    public static Uri BaseAddress(PortalInfoMsg info, string gameHost)
    {
        if (info.PublicUrl.Length > 0) return new Uri(info.PublicUrl.TrimEnd('/') + "/");
        return new UriBuilder(info.Tls ? "https" : "http", gameHost, info.Port, "/").Uri;
    }

    /// <summary>New token after a reconnect. False when the portal moved to another address.</summary>
    internal bool UpdateToken(Uri baseAddress, string token)
    {
        if (baseAddress != Base) return false;
        _token = token;
        return true;
    }

    // ------------------------------------------------------------ player pages

    public Task<PortalHome> GetHomeAsync(CancellationToken ct = default) => GetAsync<PortalHome>("api/home", ct);
    public Task<PortalMe> GetMeAsync(CancellationToken ct = default) => GetAsync<PortalMe>("api/me", ct);
    public Task<PortalPage<PortalNews>> GetNewsAsync(int page = 1, int limit = 20, CancellationToken ct = default) => GetAsync<PortalPage<PortalNews>>($"api/news?page={page}&limit={limit}", ct);
    public Task<PortalPage<PortalReward>> GetRewardsAsync(int page = 1, int limit = 20, CancellationToken ct = default) => GetAsync<PortalPage<PortalReward>>($"api/me/rewards?page={page}&limit={limit}", ct);
    public Task<PortalPage<PortalLogin>> GetLoginsAsync(int page = 1, int limit = 20, CancellationToken ct = default) => GetAsync<PortalPage<PortalLogin>>($"api/me/logins?page={page}&limit={limit}", ct);
    public Task<PortalPage<PortalFeedback>> GetFeedbackAsync(int page = 1, int limit = 20, CancellationToken ct = default) => GetAsync<PortalPage<PortalFeedback>>($"api/feedback?page={page}&limit={limit}", ct);

    /// <summary>category: bug, suggestion, account or other.</summary>
    public Task<PortalFeedback> SendFeedbackAsync(string category, string title, string message, CancellationToken ct = default) =>
        SendJsonAsync<PortalFeedback>(HttpMethod.Post, "api/feedback", new { category, title, message }, ct);

    /// <summary>Null leaves a field as it is. The birthday (YYYY-MM-DD) can be set only once.</summary>
    public Task<PortalMe> UpdateProfileAsync(string? nickname = null, string? email = null, string? birthday = null, CancellationToken ct = default)
    {
        var body = new Dictionary<string, string>();
        if (nickname != null) body["nickname"] = nickname;
        if (email != null) body["email"] = email;
        if (birthday != null) body["birthday"] = birthday;
        return SendJsonAsync<PortalMe>(HttpMethod.Put, "api/me", body, ct);
    }

    public async Task ChangePasswordAsync(string currentPassword, string newPassword, CancellationToken ct = default) =>
        await SendJsonAsync<JsonElement>(HttpMethod.Post, "api/me/password", new { currentPassword, newPassword }, ct).ConfigureAwait(false);

    // ------------------------------------------------------------ files and updates

    /// <summary>windows, linux or macos.</summary>
    public static string CurrentPlatform => RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? "windows" : RuntimeInformation.IsOSPlatform(OSPlatform.OSX) ? "macos" : "linux";

    public Task<PortalUpdate> CheckUpdateAsync(string version, string? platform = null, CancellationToken ct = default) =>
        GetAsync<PortalUpdate>($"api/app/update?platform={Uri.EscapeDataString(platform ?? CurrentPlatform)}&version={Uri.EscapeDataString(version)}", ct);
    public async Task<List<PortalFile>> GetFilesAsync(CancellationToken ct = default) => (await GetAsync<PortalList<PortalFile>>("api/files", ct).ConfigureAwait(false)).Items;

    /// <summary>Downloads a release into <paramref name="directory"/> and checks its SHA-256. Returns the file path.</summary>
    public Task<string> DownloadAsync(PortalRelease release, string directory, IProgress<long>? progress = null, CancellationToken ct = default) =>
        DownloadAsync(release.Url, Path.Combine(directory, SafeFileName(release.FileName)), release.Size, release.Sha256, progress, ct);
    public Task<string> DownloadAsync(PortalFile file, string directory, IProgress<long>? progress = null, CancellationToken ct = default) =>
        DownloadAsync(file.Url, Path.Combine(directory, SafeFileName(file.Name)), file.Size, null, progress, ct);

    /// <summary>
    /// Downloads to "path.part" and renames when complete. An interrupted download continues where
    /// it stopped (also in a later run), which matters on mobile links.
    /// </summary>
    public async Task<string> DownloadAsync(string url, string path, long size, string? sha256, IProgress<long>? progress = null, CancellationToken ct = default)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(path))!);
        // The hash names the partial file, so parts of two different versions are never joined.
        string part = $"{path}.{(sha256 ?? "x")[..Math.Min(8, (sha256 ?? "x").Length)]}.part";
        for (int attempt = 1; ; attempt++)
        {
            try
            {
                await FetchRestAsync(url, part, size, progress, ct).ConfigureAwait(false);
                break;
            }
            catch (Exception e) when (attempt < 5 && !ct.IsCancellationRequested && e is HttpRequestException or IOException or TaskCanceledException)
            {
                await Task.Delay(TimeSpan.FromSeconds(attempt), ct).ConfigureAwait(false);
            }
        }
        if (sha256 != null)
        {
            string actual;
            await using (var f = File.OpenRead(part)) actual = Convert.ToHexString(await SHA256.HashDataAsync(f, ct).ConfigureAwait(false));
            if (!actual.Equals(sha256, StringComparison.OrdinalIgnoreCase))
            {
                File.Delete(part);
                throw new InvalidDataException("the downloaded file is damaged (checksum mismatch); it was discarded");
            }
        }
        File.Move(part, path, overwrite: true);
        return path;
    }

    private async Task FetchRestAsync(string url, string part, long size, IProgress<long>? progress, CancellationToken ct)
    {
        long have = File.Exists(part) ? new FileInfo(part).Length : 0;
        if (have > size) { File.Delete(part); have = 0; }
        if (have == size && size > 0) return;
        using var req = new HttpRequestMessage(HttpMethod.Get, url.TrimStart('/'));
        if (have > 0) req.Headers.Range = new RangeHeaderValue(have, null);
        using var res = await SendAsync(req, ct).ConfigureAwait(false);
        bool resumed = res.StatusCode == HttpStatusCode.PartialContent;
        await using var body = await res.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
        await using var file = new FileStream(part, resumed ? FileMode.Append : FileMode.Create, FileAccess.Write);
        long done = resumed ? have : 0;
        var buffer = new byte[64 * 1024];
        while (true)
        {
            // A silent connection counts as broken after a while; a slow one does not.
            using var stall = CancellationTokenSource.CreateLinkedTokenSource(ct);
            stall.CancelAfter(TimeSpan.FromSeconds(30));
            int n = await body.ReadAsync(buffer, stall.Token).ConfigureAwait(false);
            if (n == 0) break;
            await file.WriteAsync(buffer.AsMemory(0, n), ct).ConfigureAwait(false);
            progress?.Report(done += n);
        }
        if (done != size) throw new IOException($"connection closed after {done} of {size} bytes");
    }

    /// <summary>
    /// The picture of an ad or a news item as a local file. Kept in <paramref name="cacheDirectory"/>:
    /// images never change under the same id, so each is downloaded once.
    /// </summary>
    public async Task<string?> GetImageAsync(string image, string cacheDirectory, CancellationToken ct = default)
    {
        if (image.Length == 0) return null;
        Directory.CreateDirectory(cacheDirectory);
        string stem = Path.Combine(cacheDirectory, SafeFileName($"{Base.Host}-{Base.Port}-{image[(image.LastIndexOf('/') + 1)..]}"));
        foreach (string ext in new[] { ".png", ".jpg", ".gif", ".webp" }) if (File.Exists(stem + ext)) return stem + ext;
        using var res = await SendAsync(new HttpRequestMessage(HttpMethod.Get, image.TrimStart('/')), ct).ConfigureAwait(false);
        string? suffix = res.Content.Headers.ContentType?.MediaType switch { "image/png" => ".png", "image/jpeg" => ".jpg", "image/gif" => ".gif", "image/webp" => ".webp", _ => null };
        if (suffix == null) return null;
        string tmp = stem + "." + Guid.NewGuid().ToString("N") + ".tmp";
        await using (var f = File.Create(tmp)) await res.Content.CopyToAsync(f, ct).ConfigureAwait(false);
        File.Move(tmp, stem + suffix, overwrite: true);
        return stem + suffix;
    }

    /// <summary>File name from the server reduced to something safe to create locally.</summary>
    public static string SafeFileName(string name)
    {
        name = name[(name.LastIndexOfAny(new[] { '/', '\\' }) + 1)..];
        var chars = name.Select(c => c < ' ' || "<>:\"|?*".Contains(c) ? '_' : c).ToArray();
        string safe = new string(chars).Trim('.', ' ');
        return safe.Length == 0 ? "download" : safe;
    }

    // ------------------------------------------------------------ transport

    private Task<T> GetAsync<T>(string path, CancellationToken ct) => ReadAsync<T>(new HttpRequestMessage(HttpMethod.Get, path), ct);
    private Task<T> SendJsonAsync<T>(HttpMethod method, string path, object body, CancellationToken ct)
    {
        var content = new StringContent(JsonSerializer.Serialize(body, body.GetType(), Json), System.Text.Encoding.UTF8, "application/json");   // sets Content-Length
        return ReadAsync<T>(new HttpRequestMessage(method, path) { Content = content }, ct);
    }

    private async Task<T> ReadAsync<T>(HttpRequestMessage req, CancellationToken ct)
    {
        using (req)
        using (var res = await SendAsync(req, ct).ConfigureAwait(false))
            return await res.Content.ReadFromJsonAsync<T>(Json, ct).ConfigureAwait(false) ?? throw new InvalidDataException("empty answer from the portal");
    }

    /// <summary>Sends with the token, waits up to 20 s for the response headers, turns errors into PortalException.</summary>
    private async Task<HttpResponseMessage> SendAsync(HttpRequestMessage req, CancellationToken ct)
    {
        req.Headers.Authorization = new AuthenticationHeaderValue("Bearer", _token);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeout.CancelAfter(TimeSpan.FromSeconds(20));
        HttpResponseMessage res;
        try { res = await _http.SendAsync(req, HttpCompletionOption.ResponseHeadersRead, timeout.Token).ConfigureAwait(false); }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested) { throw new IOException($"no answer from the portal at {_host}"); }
        if (res.IsSuccessStatusCode) return res;
        using (res)
        {
            string text = $"the portal answered {(int)res.StatusCode}";
            try
            {
                using var doc = JsonDocument.Parse(await res.Content.ReadAsStringAsync(ct).ConfigureAwait(false));
                if (doc.RootElement.TryGetProperty("error", out var e)) text = e.GetString() ?? text;
            }
            catch (JsonException) { }
            throw new PortalException(res.StatusCode, text);
        }
    }

    public void Dispose()
    {
        _http.Dispose();
        _handler.Dispose();
    }
}
