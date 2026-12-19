using System.Collections.Concurrent;
using System.Net;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;

namespace VirtualCity.TestClient.Net;

// TLS through OpenSSL 3 (libssl/libcrypto) instead of the OS TLS stack (SChannel on Windows).
// Windows: the vendored DLLs from server/third_party/prebuilt/windows-x64/openssl/bin (copied next to the exe);
// Linux: the system libssl.so.3. Why: SChannel on Windows 10 / Server 2019 has no TLS 1.3, and the server, the
// gateway, the media service and this client should all use the same, vendored, TLS implementation.
//
// Design: the SSL object works on two memory BIOs; this class moves bytes between those BIOs and the TCP stream
// asynchronously. One reader and one writer may run at the same time (game connection: receive loop + send loop):
//   _sslLock  – short, never held across an await; protects every call into the SSL object
//   _sendLock – orders encrypted output on the socket (taken BEFORE _sslLock, so the lock order is fixed)
//   _readLock – one reader at a time

internal static unsafe class Native
{
    private const string Ssl = "vc_libssl", Crypto = "vc_libcrypto";
    private static IntPtr _ssl, _crypto;
    private static readonly object InitLock = new();

    public const int SSL_ERROR_NONE = 0, SSL_ERROR_SSL = 1, SSL_ERROR_WANT_READ = 2, SSL_ERROR_WANT_WRITE = 3,
        SSL_ERROR_SYSCALL = 5, SSL_ERROR_ZERO_RETURN = 6;
    public const int SSL_VERIFY_NONE = 0, SSL_VERIFY_PEER = 1;
    public const int SSL_CTRL_SET_TLSEXT_HOSTNAME = 55, SSL_CTRL_SET_MIN_PROTO_VERSION = 123, SSL_CTRL_SET_MAX_PROTO_VERSION = 124;
    public const int TLS1_2_VERSION = 0x0303, TLS1_3_VERSION = 0x0304;
    public const int X509_V_ERR_HOSTNAME_MISMATCH = 62, X509_V_ERR_IP_ADDRESS_MISMATCH = 64;

    static Native() => NativeLibrary.SetDllImportResolver(typeof(Native).Assembly, Resolve);

    private static IntPtr Resolve(string name, Assembly asm, DllImportSearchPath? path)
    {
        if (name != Ssl && name != Crypto) return IntPtr.Zero;
        lock (InitLock)
        {
            // libcrypto first: on Windows libssl's import of libcrypto-3-x64.dll then binds to the already loaded module
            // (the app directory is not always on the DLL search path, e.g. when started through dotnet.exe).
            if (_crypto == IntPtr.Zero) _crypto = Load(OperatingSystem.IsWindows() ? new[] { "libcrypto-3-x64.dll" }
                : OperatingSystem.IsMacOS() ? new[] { "libcrypto.3.dylib" } : new[] { "libcrypto.so.3" });
            if (_ssl == IntPtr.Zero) _ssl = Load(OperatingSystem.IsWindows() ? new[] { "libssl-3-x64.dll" }
                : OperatingSystem.IsMacOS() ? new[] { "libssl.3.dylib" } : new[] { "libssl.so.3" });
            return name == Ssl ? _ssl : _crypto;
        }
    }

    private static IntPtr Load(string[] names)
    {
        foreach (var n in names)
        {
            var local = Path.Combine(AppContext.BaseDirectory, n);
            if (File.Exists(local) && NativeLibrary.TryLoad(local, out var h)) return h;
            if (NativeLibrary.TryLoad(n, out h)) return h;
        }
        throw new DllNotFoundException($"OpenSSL 3 not found ({string.Join(", ", names)}). Windows: the DLLs must be next to the " +
            "executable (the build copies them from server/third_party/prebuilt/windows-x64/openssl/bin). Linux: install libssl3.");
    }

    // ---- libcrypto
    [DllImport(Crypto)] public static extern IntPtr OpenSSL_version(int t);
    [DllImport(Crypto)] public static extern IntPtr BIO_s_mem();
    [DllImport(Crypto)] public static extern IntPtr BIO_new(IntPtr method);
    [DllImport(Crypto)] public static extern IntPtr BIO_new_mem_buf(byte* buf, int len);
    [DllImport(Crypto)] public static extern int BIO_write(IntPtr b, byte* data, int len);
    [DllImport(Crypto)] public static extern int BIO_read(IntPtr b, byte* data, int len);
    [DllImport(Crypto)] public static extern nuint BIO_ctrl_pending(IntPtr b);
    [DllImport(Crypto)] public static extern int BIO_free(IntPtr b);
    [DllImport(Crypto)] public static extern IntPtr PEM_read_bio_X509(IntPtr bp, IntPtr x, IntPtr cb, IntPtr u);
    [DllImport(Crypto)] public static extern IntPtr PEM_read_bio_PrivateKey(IntPtr bp, IntPtr x, IntPtr cb, IntPtr u);
    [DllImport(Crypto)] public static extern void X509_free(IntPtr x);
    [DllImport(Crypto)] public static extern void EVP_PKEY_free(IntPtr k);
    [DllImport(Crypto)] public static extern CULong ERR_get_error();
    [DllImport(Crypto)] public static extern void ERR_clear_error();
    [DllImport(Crypto)] public static extern void ERR_error_string_n(CULong e, byte* buf, nuint len);
    [DllImport(Crypto)] public static extern IntPtr X509_verify_cert_error_string(CLong n);
    [DllImport(Crypto)] public static extern int X509_VERIFY_PARAM_set1_ip_asc(IntPtr param, [MarshalAs(UnmanagedType.LPUTF8Str)] string ip);

    // ---- libssl
    [DllImport(Ssl)] public static extern IntPtr TLS_client_method();
    [DllImport(Ssl)] public static extern IntPtr TLS_server_method();
    [DllImport(Ssl)] public static extern IntPtr SSL_CTX_new(IntPtr method);
    [DllImport(Ssl)] public static extern void SSL_CTX_free(IntPtr ctx);
    [DllImport(Ssl)] public static extern CLong SSL_CTX_ctrl(IntPtr ctx, int cmd, CLong larg, IntPtr parg);
    [DllImport(Ssl)] public static extern void SSL_CTX_set_verify(IntPtr ctx, int mode, IntPtr cb);
    [DllImport(Ssl)] public static extern int SSL_CTX_load_verify_file(IntPtr ctx, [MarshalAs(UnmanagedType.LPUTF8Str)] string file);
    [DllImport(Ssl)] public static extern int SSL_CTX_load_verify_store(IntPtr ctx, [MarshalAs(UnmanagedType.LPUTF8Str)] string uri);
    [DllImport(Ssl)] public static extern int SSL_CTX_set_default_verify_paths(IntPtr ctx);
    [DllImport(Ssl)] public static extern int SSL_CTX_use_certificate(IntPtr ctx, IntPtr x509);
    [DllImport(Ssl)] public static extern int SSL_CTX_use_PrivateKey(IntPtr ctx, IntPtr pkey);
    [DllImport(Ssl)] public static extern int SSL_CTX_check_private_key(IntPtr ctx);
    [DllImport(Ssl)] public static extern IntPtr SSL_new(IntPtr ctx);
    [DllImport(Ssl)] public static extern void SSL_free(IntPtr ssl);
    [DllImport(Ssl)] public static extern void SSL_set_bio(IntPtr ssl, IntPtr rbio, IntPtr wbio);
    [DllImport(Ssl)] public static extern void SSL_set_connect_state(IntPtr ssl);
    [DllImport(Ssl)] public static extern void SSL_set_accept_state(IntPtr ssl);
    [DllImport(Ssl)] public static extern int SSL_do_handshake(IntPtr ssl);
    [DllImport(Ssl)] public static extern int SSL_read_ex(IntPtr ssl, byte* buf, nuint num, out nuint read);
    [DllImport(Ssl)] public static extern int SSL_write_ex(IntPtr ssl, byte* buf, nuint num, out nuint written);
    [DllImport(Ssl)] public static extern int SSL_get_error(IntPtr ssl, int ret);
    [DllImport(Ssl)] public static extern int SSL_shutdown(IntPtr ssl);
    [DllImport(Ssl)] public static extern CLong SSL_ctrl(IntPtr ssl, int cmd, CLong larg, IntPtr parg);
    [DllImport(Ssl)] public static extern int SSL_set1_host(IntPtr ssl, [MarshalAs(UnmanagedType.LPUTF8Str)] string host);
    [DllImport(Ssl)] public static extern IntPtr SSL_get0_param(IntPtr ssl);
    [DllImport(Ssl)] public static extern CLong SSL_get_verify_result(IntPtr ssl);
    [DllImport(Ssl)] public static extern int SSL_version(IntPtr ssl);
    [DllImport(Ssl)] public static extern IntPtr SSL_get_current_cipher(IntPtr ssl);
    [DllImport(Ssl)] public static extern IntPtr SSL_CIPHER_standard_name(IntPtr cipher);

    public static string ErrorQueue()
    {
        var sb = new StringBuilder();
        var buf = stackalloc byte[256];
        for (CULong e; (e = ERR_get_error()).Value != 0;)
        {
            ERR_error_string_n(e, buf, 256);
            if (sb.Length > 0) sb.Append("; ");
            sb.Append(Marshal.PtrToStringUTF8((IntPtr)buf));
        }
        return sb.Length > 0 ? sb.ToString() : "no OpenSSL error details";
    }
}

/// <summary>An OpenSSL SSL_CTX: protocol range, trust anchors (client) or certificate + key (server). Thread-safe after creation.</summary>
public sealed class OpenSslContext : IDisposable
{
    private static readonly ConcurrentDictionary<(string?, bool, SslProtocols), OpenSslContext> ClientCache = new();
    internal IntPtr Handle { get; private set; }
    public bool Verify { get; }
    public bool OsStore { get; }

    private OpenSslContext(IntPtr h, bool verify, bool osStore) { Handle = h; Verify = verify; OsStore = osStore; }

    public static string Version => Marshal.PtrToStringUTF8(Native.OpenSSL_version(0)) ?? "OpenSSL";

    /// <summary>Client context for these settings (cached: loading a CA file per connection is wasted work).</summary>
    public static OpenSslContext ForClient(TlsSettings tls) =>
        ClientCache.GetOrAdd((tls.CaFile is null ? null : Path.GetFullPath(tls.CaFile), tls.Insecure, tls.Protocols), _ => CreateClient(tls));

    private static OpenSslContext CreateClient(TlsSettings tls)
    {
        var ctx = Native.SSL_CTX_new(Native.TLS_client_method());
        if (ctx == IntPtr.Zero) throw new AuthenticationException("SSL_CTX_new failed: " + Native.ErrorQueue());
        try
        {
            SetProtocols(ctx, tls.Protocols);
            if (tls.Insecure)
            {
                TlsValidator.WarnInsecure();
                Native.SSL_CTX_set_verify(ctx, Native.SSL_VERIFY_NONE, IntPtr.Zero);
                return new OpenSslContext(ctx, false, false);
            }
            Native.SSL_CTX_set_verify(ctx, Native.SSL_VERIFY_PEER, IntPtr.Zero);
            if (tls.CaFile != null)
            {
                if (!File.Exists(tls.CaFile)) throw new FileNotFoundException($"CA file not found: {tls.CaFile}");
                // Only this CA is trusted (no OS store) - same rule as before (CustomRootTrust).
                if (Native.SSL_CTX_load_verify_file(ctx, Path.GetFullPath(tls.CaFile)) != 1)
                    throw new TlsValidationException($"cannot load CA file {tls.CaFile}: {Native.ErrorQueue()}", null);
                return new OpenSslContext(ctx, true, false);
            }
            // OS trust store: Windows certificate store (OpenSSL >= 3.2 "winstore"), elsewhere the system CA paths.
            bool ok = OperatingSystem.IsWindows()
                ? Native.SSL_CTX_load_verify_store(ctx, "org.openssl.winstore://") == 1
                : Native.SSL_CTX_set_default_verify_paths(ctx) == 1;
            if (!ok) throw new TlsValidationException("cannot load the OS trust store: " + Native.ErrorQueue(), null);
            return new OpenSslContext(ctx, true, true);
        }
        catch
        {
            Native.SSL_CTX_free(ctx);
            throw;
        }
    }

    /// <summary>Server context from a certificate with private key (used by the in-process fake servers).</summary>
    public static unsafe OpenSslContext ForServer(X509Certificate2 cert, SslProtocols protocols = SslProtocols.Tls12 | SslProtocols.Tls13)
    {
        var ctx = Native.SSL_CTX_new(Native.TLS_server_method());
        if (ctx == IntPtr.Zero) throw new AuthenticationException("SSL_CTX_new failed: " + Native.ErrorQueue());
        try
        {
            SetProtocols(ctx, protocols);
            var certPem = Encoding.ASCII.GetBytes(cert.ExportCertificatePem());
            var keyPem = Encoding.ASCII.GetBytes(PrivateKeyPem(cert));
            fixed (byte* c = certPem)
            fixed (byte* k = keyPem)
            {
                var cb = Native.BIO_new_mem_buf(c, certPem.Length);
                var x = Native.PEM_read_bio_X509(cb, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
                Native.BIO_free(cb);
                var kb = Native.BIO_new_mem_buf(k, keyPem.Length);
                var pk = Native.PEM_read_bio_PrivateKey(kb, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
                Native.BIO_free(kb);
                try
                {
                    if (x == IntPtr.Zero || pk == IntPtr.Zero || Native.SSL_CTX_use_certificate(ctx, x) != 1 ||
                        Native.SSL_CTX_use_PrivateKey(ctx, pk) != 1 || Native.SSL_CTX_check_private_key(ctx) != 1)
                        throw new AuthenticationException("cannot load server certificate/key: " + Native.ErrorQueue());
                }
                finally
                {
                    if (x != IntPtr.Zero) Native.X509_free(x);   // the SSL_CTX holds its own references
                    if (pk != IntPtr.Zero) Native.EVP_PKEY_free(pk);
                }
            }
            return new OpenSslContext(ctx, false, false);
        }
        catch
        {
            Native.SSL_CTX_free(ctx);
            throw;
        }
    }

    // Windows (CNG) keys from a PFX allow only *encrypted* export: round-trip through encrypted PKCS#8 into an ephemeral key.
    private static string PrivateKeyPem(X509Certificate2 cert)
    {
        using AsymmetricAlgorithm key = (AsymmetricAlgorithm?)cert.GetECDsaPrivateKey() ?? cert.GetRSAPrivateKey()
            ?? throw new AuthenticationException("certificate has no ECDSA/RSA private key");
        const string pw = "vc-temp";
        var enc = key.ExportEncryptedPkcs8PrivateKey(pw, new PbeParameters(PbeEncryptionAlgorithm.Aes128Cbc, HashAlgorithmName.SHA256, 1));
        using AsymmetricAlgorithm tmp = key is ECDsa ? ECDsa.Create() : RSA.Create();
        tmp.ImportEncryptedPkcs8PrivateKey(pw, enc, out _);
        return tmp.ExportPkcs8PrivateKeyPem();
    }

    private static void SetProtocols(IntPtr ctx, SslProtocols p)
    {
        int min = p.HasFlag(SslProtocols.Tls12) ? Native.TLS1_2_VERSION : Native.TLS1_3_VERSION;
        int max = p.HasFlag(SslProtocols.Tls13) ? Native.TLS1_3_VERSION : Native.TLS1_2_VERSION;
        Native.SSL_CTX_ctrl(ctx, Native.SSL_CTRL_SET_MIN_PROTO_VERSION, new CLong(min), IntPtr.Zero);
        Native.SSL_CTX_ctrl(ctx, Native.SSL_CTRL_SET_MAX_PROTO_VERSION, new CLong(max), IntPtr.Zero);
    }

    public void Dispose()
    {
        if (Handle != IntPtr.Zero && !ClientCache.Values.Contains(this)) { Native.SSL_CTX_free(Handle); Handle = IntPtr.Zero; }
    }
}

/// <summary>TLS stream over any transport stream, implemented with OpenSSL memory BIOs.</summary>
public sealed class OpenSslStream : Stream
{
    private readonly Stream _inner;
    private IntPtr _ssl, _rbio, _wbio;
    private readonly object _sslLock = new();
    private readonly SemaphoreSlim _sendLock = new(1, 1), _readLock = new(1, 1);
    private readonly byte[] _netIn = new byte[32 * 1024];
    private bool _disposed;

    public SslProtocols Protocol { get; private set; }
    public string CipherSuite { get; private set; } = "";

    private OpenSslStream(Stream inner, OpenSslContext ctx)
    {
        _inner = inner;
        _ssl = Native.SSL_new(ctx.Handle);
        if (_ssl == IntPtr.Zero) throw new AuthenticationException("SSL_new failed: " + Native.ErrorQueue());
        _rbio = Native.BIO_new(Native.BIO_s_mem());
        _wbio = Native.BIO_new(Native.BIO_s_mem());
        Native.SSL_set_bio(_ssl, _rbio, _wbio); // the SSL object owns the BIOs now
    }

    /// <summary>Client handshake. <paramref name="host"/> is sent as SNI (DNS names only) and checked against the certificate.</summary>
    public static async Task<OpenSslStream> ConnectAsync(Stream inner, OpenSslContext ctx, string host, CancellationToken ct)
    {
        var s = new OpenSslStream(inner, ctx);
        try
        {
            bool isIp = IPAddress.TryParse(host, out _);
            lock (s._sslLock)
            {
                Native.SSL_set_connect_state(s._ssl);
                if (!isIp)
                {
                    var name = Marshal.StringToCoTaskMemUTF8(host);
                    try { Native.SSL_ctrl(s._ssl, Native.SSL_CTRL_SET_TLSEXT_HOSTNAME, new CLong(0), name); }
                    finally { Marshal.FreeCoTaskMem(name); }
                }
                if (ctx.Verify)
                {
                    int ok = isIp ? Native.X509_VERIFY_PARAM_set1_ip_asc(Native.SSL_get0_param(s._ssl), host)
                                  : Native.SSL_set1_host(s._ssl, host);
                    if (ok != 1) throw new TlsValidationException($"cannot set expected host '{host}': {Native.ErrorQueue()}", null);
                }
            }
            await s.HandshakeAsync(ctx, host, ct).ConfigureAwait(false);
            return s;
        }
        catch
        {
            s.Dispose();
            throw;
        }
    }

    /// <summary>Server handshake (fake servers in the self-check).</summary>
    public static async Task<OpenSslStream> AcceptAsync(Stream inner, OpenSslContext ctx, CancellationToken ct)
    {
        var s = new OpenSslStream(inner, ctx);
        try
        {
            lock (s._sslLock) Native.SSL_set_accept_state(s._ssl);
            await s.HandshakeAsync(ctx, null, ct).ConfigureAwait(false);
            return s;
        }
        catch
        {
            s.Dispose();
            throw;
        }
    }

    private async Task HandshakeAsync(OpenSslContext ctx, string? host, CancellationToken ct)
    {
        while (true)
        {
            int rc, err;
            lock (_sslLock)
            {
                CheckAlive();
                Native.ERR_clear_error();
                rc = Native.SSL_do_handshake(_ssl);
                err = rc == 1 ? Native.SSL_ERROR_NONE : Native.SSL_get_error(_ssl, rc);
            }
            await FlushOutAsync(ct).ConfigureAwait(false); // send whatever the handshake produced (also alerts)
            if (rc == 1) break;
            if (err == Native.SSL_ERROR_WANT_READ)
            {
                if (!await FeedAsync(ct).ConfigureAwait(false)) throw new IOException("connection closed during the TLS handshake");
                continue;
            }
            if (err == Native.SSL_ERROR_WANT_WRITE) continue;
            throw HandshakeError(ctx, host);
        }
        lock (_sslLock)
        {
            Protocol = Native.SSL_version(_ssl) switch
            {
                Native.TLS1_3_VERSION => SslProtocols.Tls13,
                Native.TLS1_2_VERSION => SslProtocols.Tls12,
                _ => SslProtocols.None,
            };
            CipherSuite = Marshal.PtrToStringUTF8(Native.SSL_CIPHER_standard_name(Native.SSL_get_current_cipher(_ssl))) ?? "";
        }
    }

    private Exception HandshakeError(OpenSslContext ctx, string? host)
    {
        string details = Native.ErrorQueue();
        long vr;
        lock (_sslLock) vr = Native.SSL_get_verify_result(_ssl).Value;
        if (ctx.Verify && vr != 0)
        {
            string reason = Marshal.PtrToStringUTF8(Native.X509_verify_cert_error_string(new CLong((nint)vr))) ?? $"error {vr}";
            if (vr is Native.X509_V_ERR_HOSTNAME_MISMATCH or Native.X509_V_ERR_IP_ADDRESS_MISMATCH)
                return new TlsValidationException($"certificate name mismatch: expected '{host}' ({reason})", null);
            return new TlsValidationException(ctx.OsStore
                ? $"certificate not trusted by OS store ({reason}); pass --ca <ca.crt>"
                : $"certificate chain not trusted by the given CA: {reason}", null);
        }
        return new AuthenticationException($"TLS handshake failed: {details}");
    }

    private void CheckAlive()
    {
        if (_ssl == IntPtr.Zero) throw new ObjectDisposedException(nameof(OpenSslStream));
    }

    /// <summary>Reads ciphertext from the network into the read BIO. False = the peer closed TCP.</summary>
    private async Task<bool> FeedAsync(CancellationToken ct)
    {
        int n = await _inner.ReadAsync(_netIn, ct).ConfigureAwait(false);
        if (n == 0) return false;
        lock (_sslLock)
        {
            CheckAlive();
            BioWriteAll(_rbio, _netIn, n);
        }
        return true;
    }

    // ---- pointer helpers (synchronous; called with _sslLock held)
    private static unsafe void BioWriteAll(IntPtr bio, byte[] data, int n)
    {
        fixed (byte* p = data)
        {
            int off = 0;
            while (off < n)
            {
                int w = Native.BIO_write(bio, p + off, n - off);
                if (w <= 0) throw new IOException("BIO_write failed");
                off += w;
            }
        }
    }

    private static unsafe int BioRead(IntPtr bio, byte[] chunk)
    {
        fixed (byte* p = chunk) return Native.BIO_read(bio, p, chunk.Length);
    }

    private static unsafe int SslRead(IntPtr ssl, Memory<byte> buffer, out nuint got)
    {
        using var pin = buffer.Pin();
        return Native.SSL_read_ex(ssl, (byte*)pin.Pointer, (nuint)buffer.Length, out got);
    }

    private static unsafe int SslWrite(IntPtr ssl, ReadOnlyMemory<byte> buffer, out nuint wrote)
    {
        using var pin = buffer.Pin();
        return Native.SSL_write_ex(ssl, (byte*)pin.Pointer, (nuint)buffer.Length, out wrote);
    }

    private async Task FlushOutAsync(CancellationToken ct)
    {
        await _sendLock.WaitAsync(ct).ConfigureAwait(false);
        try { await DrainAndSendAsync(ct).ConfigureAwait(false); }
        finally { _sendLock.Release(); }
    }

    // Caller holds _sendLock.
    private async Task DrainAndSendAsync(CancellationToken ct)
    {
        bool sent = false;
        while (true)
        {
            byte[] chunk;
            int len;
            lock (_sslLock)
            {
                if (_ssl == IntPtr.Zero) return;
                int pending = (int)Math.Min((ulong)Native.BIO_ctrl_pending(_wbio), 1 << 20);
                if (pending == 0) break;
                chunk = new byte[pending];
                len = BioRead(_wbio, chunk);
            }
            if (len <= 0) break;
            await _inner.WriteAsync(chunk.AsMemory(0, len), ct).ConfigureAwait(false);
            sent = true;
        }
        if (sent) await _inner.FlushAsync(ct).ConfigureAwait(false);
    }

    private bool HasPendingOutput()
    {
        lock (_sslLock) return _ssl != IntPtr.Zero && Native.BIO_ctrl_pending(_wbio) > 0;
    }

    public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct = default)
    {
        if (buffer.Length == 0) return 0;
        await _readLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            while (true)
            {
                int rc, err;
                nuint got;
                lock (_sslLock)
                {
                    CheckAlive();
                    Native.ERR_clear_error();
                    rc = SslRead(_ssl, buffer, out got);
                    err = rc == 1 ? Native.SSL_ERROR_NONE : Native.SSL_get_error(_ssl, rc);
                }
                if (HasPendingOutput()) await FlushOutAsync(ct).ConfigureAwait(false); // e.g. TLS 1.3 key update reply
                if (rc == 1) return (int)got;
                switch (err)
                {
                    case Native.SSL_ERROR_WANT_READ:
                        if (!await FeedAsync(ct).ConfigureAwait(false)) return 0; // TCP closed without close_notify
                        continue;
                    case Native.SSL_ERROR_ZERO_RETURN:
                        return 0; // close_notify
                    case Native.SSL_ERROR_WANT_WRITE:
                        continue;
                    default:
                        throw new IOException("TLS read failed: " + Native.ErrorQueue());
                }
            }
        }
        finally { _readLock.Release(); }
    }

    public override async ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken ct = default)
    {
        await _sendLock.WaitAsync(ct).ConfigureAwait(false);
        try
        {
            int off = 0;
            while (off < buffer.Length)
            {
                int rc, err;
                nuint wrote;
                lock (_sslLock)
                {
                    CheckAlive();
                    Native.ERR_clear_error();
                    rc = SslWrite(_ssl, buffer[off..], out wrote);
                    err = rc == 1 ? Native.SSL_ERROR_NONE : Native.SSL_get_error(_ssl, rc);
                }
                if (rc != 1 && err != Native.SSL_ERROR_WANT_WRITE) throw new IOException("TLS write failed: " + Native.ErrorQueue());
                off += (int)wrote;
                await DrainAndSendAsync(ct).ConfigureAwait(false); // memory BIO grows as needed; send it out
            }
        }
        finally { _sendLock.Release(); }
    }

    /// <summary>Sends close_notify (best effort).</summary>
    public async Task ShutdownAsync()
    {
        lock (_sslLock)
        {
            if (_ssl == IntPtr.Zero) return;
            Native.ERR_clear_error();
            Native.SSL_shutdown(_ssl);
        }
        try { await FlushOutAsync(CancellationToken.None).ConfigureAwait(false); } catch { /* best effort */ }
    }

    public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken ct) =>
        ReadAsync(buffer.AsMemory(offset, count), ct).AsTask();
    public override Task WriteAsync(byte[] buffer, int offset, int count, CancellationToken ct) =>
        WriteAsync(buffer.AsMemory(offset, count), ct).AsTask();
    public override int Read(byte[] buffer, int offset, int count) => ReadAsync(buffer.AsMemory(offset, count)).AsTask().GetAwaiter().GetResult();
    public override void Write(byte[] buffer, int offset, int count) => WriteAsync(buffer.AsMemory(offset, count)).AsTask().GetAwaiter().GetResult();
    public override Task FlushAsync(CancellationToken ct) => _inner.FlushAsync(ct);
    public override void Flush() => _inner.Flush();
    public override bool CanRead => !_disposed;
    public override bool CanWrite => !_disposed;
    public override bool CanSeek => false;
    public override long Length => throw new NotSupportedException();
    public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();

    protected override void Dispose(bool disposing)
    {
        if (_disposed) return;
        _disposed = true;
        if (disposing) try { _inner.Dispose(); } catch { /* ignore */ } // first: wakes up a pending read
        lock (_sslLock)
        {
            if (_ssl != IntPtr.Zero) Native.SSL_free(_ssl); // frees both BIOs
            _ssl = _rbio = _wbio = IntPtr.Zero;
        }
        base.Dispose(disposing);
    }
}

/// <summary>
/// HttpClient over OpenSSL: https:// requests are sent to an inner SocketsHttpHandler as http:// and its ConnectCallback
/// wraps the TCP connection in <see cref="OpenSslStream"/> (host name = URL host, same validation as the game port).
/// </summary>
public sealed class OpenSslHttpHandler : DelegatingHandler
{
    private static readonly HttpRequestOptionsKey<bool> TlsKey = new("vc-openssl-tls");

    public OpenSslHttpHandler(TlsSettings tls, Action<string>? onTlsFailure)
    {
        var ctx = OpenSslContext.ForClient(tls with { Sni = null });
        InnerHandler = new SocketsHttpHandler
        {
            ConnectTimeout = TimeSpan.FromSeconds(10),
            PooledConnectionLifetime = TimeSpan.FromMinutes(5),
            MaxConnectionsPerServer = 256,
            AllowAutoRedirect = false, // a redirect would bypass the scheme rewrite below
            ConnectCallback = async (cc, ct) =>
            {
                var sock = new System.Net.Sockets.Socket(System.Net.Sockets.SocketType.Stream, System.Net.Sockets.ProtocolType.Tcp) { NoDelay = true };
                try
                {
                    await sock.ConnectAsync(cc.DnsEndPoint, ct).ConfigureAwait(false);
                    var ns = new System.Net.Sockets.NetworkStream(sock, ownsSocket: true);
                    if (!cc.InitialRequestMessage.Options.TryGetValue(TlsKey, out bool tlsOn) || !tlsOn) return ns;
                    try { return await OpenSslStream.ConnectAsync(ns, ctx, cc.DnsEndPoint.Host, ct).ConfigureAwait(false); }
                    catch (TlsValidationException ex) { onTlsFailure?.Invoke(ex.Message); throw; }
                }
                catch
                {
                    sock.Dispose();
                    throw;
                }
            },
        };
    }

    protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
    {
        if (request.RequestUri is { Scheme: "https" } u)
        {
            request.RequestUri = new UriBuilder(u) { Scheme = Uri.UriSchemeHttp, Port = u.Port }.Uri;
            request.Options.Set(TlsKey, true);
        }
        return base.SendAsync(request, ct);
    }
}
