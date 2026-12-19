using System.Net;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

/// <summary>
/// Minimal HTTPS/1.1 server for <c>selfcheck</c> (one request per connection): PUT → 200 JSON with the received byte
/// count, or 413 straight after the headers when Content-Length exceeds <see cref="MaxBytes"/>; GET → a small JPEG.
/// </summary>
public sealed class FakeMediaServer : IAsyncDisposable
{
    private readonly TcpListener _listener = new(IPAddress.Loopback, 0);
    private readonly X509Certificate2 _cert;
    private readonly CancellationTokenSource _cts = new();
    private Task? _loop;

    private readonly OpenSslContext _tls;

    public FakeMediaServer(X509Certificate2 cert) { _cert = cert; _tls = OpenSslContext.ForServer(cert); }

    public int Port { get; private set; }
    public long MaxBytes { get; set; } = 64 * 1024;
    public byte[]? LastBody { get; private set; }
    public string? LastContentType { get; private set; }
    /// <summary>When set, every request is answered with JSON from this handler: (method, path, body) → (status, json).</summary>
    public Func<string, string, byte[], (int status, string json)>? JsonHandler { get; set; }

    public void Start()
    {
        _listener.Start();
        Port = ((IPEndPoint)_listener.LocalEndpoint).Port;
        _loop = Task.Run(async () =>
        {
            while (!_cts.IsCancellationRequested)
            {
                TcpClient c;
                try { c = await _listener.AcceptTcpClientAsync(_cts.Token); } catch { return; }
                _ = Task.Run(() => HandleAsync(c));
            }
        });
    }

    private async Task HandleAsync(TcpClient client)
    {
        using var _ = client;
        try
        {
            await using var ssl = await OpenSslStream.AcceptAsync(client.GetStream(), _tls, _cts.Token);
            var head = new MemoryStream();
            var one = new byte[1];
            while (!EndsWithCrlfCrlf(head))
            {
                if (await ssl.ReadAsync(one, _cts.Token) == 0) return;
                head.WriteByte(one[0]);
            }
            var lines = Encoding.ASCII.GetString(head.ToArray()).Split("\r\n");
            var method = lines[0].Split(' ')[0];
            var headers = lines.Skip(1).Where(l => l.Contains(':'))
                .ToDictionary(l => l[..l.IndexOf(':')].Trim(), l => l[(l.IndexOf(':') + 1)..].Trim(), StringComparer.OrdinalIgnoreCase);
            long len = headers.TryGetValue("Content-Length", out var cl) ? long.Parse(cl) : 0;
            if (JsonHandler is { } jh)
            {
                var body = new byte[len];
                await ssl.ReadExactlyAsync(body, _cts.Token);
                var (code, json) = jh(method, lines[0].Split(' ')[1], body);
                await RespondAsync(ssl, code, "application/json", Encoding.UTF8.GetBytes(json));
                return;
            }
            if (method == "PUT")
            {
                if (!headers.ContainsKey("Content-Length")) { await RespondAsync(ssl, 411, "application/json", "{\"error\":\"length required\"}"u8.ToArray()); return; }
                if (len > MaxBytes) { await RespondAsync(ssl, 413, "application/json", "{\"error\":\"too large\"}"u8.ToArray()); return; }
                if (headers.TryGetValue("Expect", out var e) && e.Equals("100-continue", StringComparison.OrdinalIgnoreCase))
                    await ssl.WriteAsync("HTTP/1.1 100 Continue\r\n\r\n"u8.ToArray());
                var body = new byte[len];
                await ssl.ReadExactlyAsync(body, _cts.Token);
                LastBody = body;
                LastContentType = headers.GetValueOrDefault("Content-Type");
                await RespondAsync(ssl, 200, "application/json",
                    Encoding.UTF8.GetBytes($"{{\"photoId\":1,\"status\":\"pending\",\"bytes\":{len},\"type\":\"{Images.Sniff(body)}\"}}"));
            }
            else
            {
                await RespondAsync(ssl, 200, "image/jpeg", Images.Jpeg(64, 32), "Cache-Control: private, max-age=300\r\nETag: \"x\"\r\n");
            }
        }
        catch { /* client went away */ }
    }

    private static bool EndsWithCrlfCrlf(MemoryStream m)
    {
        if (m.Length < 4) return false;
        var b = m.GetBuffer();
        long n = m.Length;
        return b[n - 4] == '\r' && b[n - 3] == '\n' && b[n - 2] == '\r' && b[n - 1] == '\n';
    }

    private static async Task RespondAsync(Stream s, int code, string type, byte[] body, string extra = "")
    {
        var h = $"HTTP/1.1 {code} X\r\nContent-Type: {type}\r\nContent-Length: {body.Length}\r\n{extra}Connection: close\r\n\r\n";
        await s.WriteAsync(Encoding.ASCII.GetBytes(h));
        await s.WriteAsync(body);
        await s.FlushAsync();
    }

    public async ValueTask DisposeAsync()
    {
        _cts.Cancel();
        _listener.Stop();
        if (_loop != null) { try { await _loop; } catch { /* ignore */ } }
        _tls.Dispose();
    }
}
