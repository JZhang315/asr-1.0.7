using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;

namespace VirtualCity.TestClient.Net;

/// <summary>TLS implementation: OpenSSL 3 (default, same library as the servers) or the .NET/OS stack (SChannel on Windows).</summary>
public enum TlsBackend { OpenSsl, DotNet }

/// <summary>TLS client settings (immutable; use <c>with</c> to derive variants).</summary>
public sealed record TlsSettings
{
    /// <summary>TLS implementation (<c>--tls-backend openssl|dotnet</c>).</summary>
    public TlsBackend Backend { get; init; } = TlsBackend.OpenSsl;

    /// <summary>PEM file with the trusted root CA(s). Null = use the OS trust store.</summary>
    public string? CaFile { get; init; }

    /// <summary>Host name to send as SNI and to validate against. Null = the connect host.</summary>
    public string? Sni { get; init; }

    /// <summary>Accept any certificate (prints a loud warning). For debugging only.</summary>
    public bool Insecure { get; init; }

    /// <summary>Allow fallback to TLS 1.2 (default: TLS 1.3 only).</summary>
    public bool AllowTls12 { get; init; }

    /// <summary>Overrides the protocol set (used by tests, e.g. TLS 1.2 only probe).</summary>
    public SslProtocols? ForceProtocols { get; init; }

    public SslProtocols Protocols =>
        ForceProtocols ?? (AllowTls12 ? SslProtocols.Tls13 | SslProtocols.Tls12 : SslProtocols.Tls13);

    public string Describe() =>
        Insecure ? "INSECURE (no validation)" :
        $"{(CaFile != null ? $"CA={CaFile}" : "OS trust store")}{(Sni != null ? $", name={Sni}" : "")}, {Protocols}, " +
        (Backend == TlsBackend.OpenSsl ? OpenSslContext.Version : ".NET/OS TLS");
}

public sealed class TlsValidationException : AuthenticationException
{
    public TlsValidationException(string message, Exception? inner) : base(message, inner) { }
}

public static class TlsValidator
{
    private static readonly ConcurrentDictionary<string, X509Certificate2Collection> CaCache = new();
    private static int _insecureWarned;
    private static readonly Oid ServerAuthEku = new("1.3.6.1.5.5.7.3.1");

    public static X509Certificate2Collection LoadCa(string path)
    {
        return CaCache.GetOrAdd(Path.GetFullPath(path), p =>
        {
            if (!File.Exists(p)) throw new FileNotFoundException($"CA file not found: {p}");
            var col = new X509Certificate2Collection();
            col.ImportFromPemFile(p);
            if (col.Count == 0) throw new InvalidDataException($"no certificates in CA file {p}");
            return col;
        });
    }

    public static void WarnInsecure()
    {
        if (Interlocked.Exchange(ref _insecureWarned, 1) != 0) return;
        var old = Console.ForegroundColor;
        Console.ForegroundColor = ConsoleColor.Red;
        Console.Error.WriteLine("**************************************************************************");
        Console.Error.WriteLine("*  WARNING: --insecure: TLS CERTIFICATE VALIDATION IS DISABLED.          *");
        Console.Error.WriteLine("*  Any server (or man-in-the-middle) will be accepted. Debug use only!   *");
        Console.Error.WriteLine("**************************************************************************");
        Console.ForegroundColor = old;
    }

    /// <summary>
    /// Validates the server certificate: host name (always), then chain against the custom CA
    /// (X509ChainTrustMode.CustomRootTrust) or the OS store.
    /// </summary>
    public static bool Validate(TlsSettings tls, string targetHost, X509Certificate? cert, X509Chain? presentedChain,
        SslPolicyErrors errors, out string? failure)
    {
        failure = null;
        if (tls.Insecure)
        {
            WarnInsecure();
            return true;
        }
        if (cert == null || (errors & SslPolicyErrors.RemoteCertificateNotAvailable) != 0)
        {
            failure = "server presented no certificate";
            return false;
        }
        if ((errors & SslPolicyErrors.RemoteCertificateNameMismatch) != 0)
        {
            failure = $"certificate name mismatch: expected '{targetHost}', certificate subject '{cert.Subject}'";
            return false;
        }
        if (tls.CaFile == null)
        {
            if (errors == SslPolicyErrors.None) return true;
            var st = presentedChain?.ChainStatus.Select(s => s.Status.ToString()) ?? Array.Empty<string>();
            failure = $"certificate not trusted by OS store ({errors}: {string.Join(",", st)}); pass --ca <ca.crt>";
            return false;
        }

        X509Certificate2Collection roots;
        try { roots = LoadCa(tls.CaFile); }
        catch (Exception ex) { failure = $"cannot load CA: {ex.Message}"; return false; }

        var leaf = cert as X509Certificate2 ?? new X509Certificate2(cert);
        using var chain = new X509Chain();
        chain.ChainPolicy.TrustMode = X509ChainTrustMode.CustomRootTrust;
        chain.ChainPolicy.CustomTrustStore.AddRange(roots);
        chain.ChainPolicy.RevocationMode = X509RevocationMode.NoCheck;
        chain.ChainPolicy.VerificationFlags = X509VerificationFlags.NoFlag;
        chain.ChainPolicy.ApplicationPolicy.Add(ServerAuthEku);
        if (presentedChain != null)
        {
            foreach (var el in presentedChain.ChainElements)
                if (!el.Certificate.RawData.AsSpan().SequenceEqual(leaf.RawData))
                    chain.ChainPolicy.ExtraStore.Add(el.Certificate);
        }
        if (!chain.Build(leaf))
        {
            failure = "certificate chain not trusted by the given CA: " +
                      string.Join("; ", chain.ChainStatus.Select(s => $"{s.Status} {s.StatusInformation.Trim()}"));
            return false;
        }
        return true;
    }
}

public sealed record TlsConnectResult(
    Socket Socket, Stream Ssl, CountingStream Raw, TimeSpan TcpConnectTime, TimeSpan HandshakeTime,
    SslProtocols Protocol, string CipherSuite);

public static class TlsConnector
{
    public static async Task<TlsConnectResult> ConnectAsync(string host, int port, TlsSettings tls, TimeSpan timeout,
        ConnectionCounters? counters, CancellationToken ct)
    {
        using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
        cts.CancelAfter(timeout);
        var sw = Stopwatch.StartNew();
        var socket = new Socket(SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
        Stream? ssl = null;
        try
        {
            await socket.ConnectAsync(host, port, cts.Token).ConfigureAwait(false);
            var tcpTime = sw.Elapsed;
            var raw = new CountingStream(new NetworkStream(socket, ownsSocket: true), counters);
            string target = tls.Sni ?? host;
            if (tls.Backend == TlsBackend.OpenSsl)
            {
                var os = await OpenSslStream.ConnectAsync(raw, OpenSslContext.ForClient(tls), target, cts.Token).ConfigureAwait(false);
                ssl = os;
                return new TlsConnectResult(socket, os, raw, tcpTime, sw.Elapsed, os.Protocol, os.CipherSuite);
            }
            var dn = new SslStream(raw, leaveInnerStreamOpen: false);
            ssl = dn;
            string? failure = null;
            var opts = new SslClientAuthenticationOptions
            {
                TargetHost = target,
                EnabledSslProtocols = tls.Protocols,
                CertificateRevocationCheckMode = X509RevocationMode.NoCheck,
                RemoteCertificateValidationCallback = (_, cert, chain, errors) =>
                {
                    bool ok = TlsValidator.Validate(tls, target, cert, chain, errors, out var f);
                    failure = f;
                    return ok;
                },
            };
            try
            {
                await dn.AuthenticateAsClientAsync(opts, cts.Token).ConfigureAwait(false);
            }
            catch (AuthenticationException ex)
            {
                throw new TlsValidationException(failure ?? $"TLS handshake failed: {ex.Message}", ex);
            }
            catch (IOException ex) when (failure != null)
            {
                throw new TlsValidationException(failure, ex);
            }
            return new TlsConnectResult(socket, dn, raw, tcpTime, sw.Elapsed, dn.SslProtocol,
                dn.NegotiatedCipherSuite.ToString());
        }
        catch (OperationCanceledException) when (!ct.IsCancellationRequested)
        {
            ssl?.Dispose();
            socket.Dispose();
            throw new TimeoutException($"connect/TLS handshake to {host}:{port} timed out after {timeout.TotalSeconds:0.#} s");
        }
        catch
        {
            ssl?.Dispose();
            socket.Dispose();
            throw;
        }
    }
}

/// <summary>Certificate helpers (BCL only) – generating throw-away CAs/leaf certificates for tests.</summary>
public static class CertUtil
{
    public static X509Certificate2 CreateSelfSignedCa(string cn)
    {
        using var key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
        var req = new CertificateRequest($"CN={cn}", key, HashAlgorithmName.SHA256);
        req.CertificateExtensions.Add(new X509BasicConstraintsExtension(true, false, 0, true));
        req.CertificateExtensions.Add(new X509KeyUsageExtension(
            X509KeyUsageFlags.KeyCertSign | X509KeyUsageFlags.CrlSign | X509KeyUsageFlags.DigitalSignature, true));
        req.CertificateExtensions.Add(new X509SubjectKeyIdentifierExtension(req.PublicKey, false));
        var cert = req.CreateSelfSigned(DateTimeOffset.UtcNow.AddDays(-1), DateTimeOffset.UtcNow.AddDays(30));
        return Reimport(cert);
    }

    public static X509Certificate2 CreateServerCert(X509Certificate2 ca, string cn, IEnumerable<string> dnsNames,
        IEnumerable<System.Net.IPAddress> ips)
    {
        using var key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
        var req = new CertificateRequest($"CN={cn}", key, HashAlgorithmName.SHA256);
        req.CertificateExtensions.Add(new X509BasicConstraintsExtension(false, false, 0, true));
        req.CertificateExtensions.Add(new X509KeyUsageExtension(X509KeyUsageFlags.DigitalSignature, true));
        req.CertificateExtensions.Add(new X509EnhancedKeyUsageExtension(new OidCollection { new("1.3.6.1.5.5.7.3.1") }, false));
        var san = new SubjectAlternativeNameBuilder();
        foreach (var d in dnsNames) san.AddDnsName(d);
        foreach (var ip in ips) san.AddIpAddress(ip);
        req.CertificateExtensions.Add(san.Build());
        var serial = RandomNumberGenerator.GetBytes(12);
        serial[0] &= 0x7F;
        var notAfter = DateTimeOffset.UtcNow.AddDays(30);
        if (notAfter > ca.NotAfter.ToUniversalTime()) notAfter = ca.NotAfter.ToUniversalTime(); // never outlive the issuer
        using var signed = req.Create(ca, DateTimeOffset.UtcNow.AddDays(-1), notAfter, serial);
        using var withKey = signed.CopyWithPrivateKey(key);
        return Reimport(withKey);
    }

    public static string ToPem(X509Certificate2 cert) =>
        new string(PemEncoding.Write("CERTIFICATE", cert.RawData));

    /// <summary>PFX round-trip so the private key is usable by SslStream on all platforms.</summary>
    private static X509Certificate2 Reimport(X509Certificate2 c)
    {
        var pfx = c.Export(X509ContentType.Pfx);
        c.Dispose();
        return new X509Certificate2(pfx, (string?)null, X509KeyStorageFlags.Exportable);
    }
}
