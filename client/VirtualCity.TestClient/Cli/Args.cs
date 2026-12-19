using System.Globalization;
using VirtualCity.TestClient.Net;
using VirtualCity.TestClient.NetSim;

namespace VirtualCity.TestClient.Cli;

/// <summary>Minimal "--key value" / "--flag" parser.</summary>
public sealed class Args
{
    private readonly Dictionary<string, string?> _opts = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> _used = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, List<string>> _multi = new(StringComparer.OrdinalIgnoreCase);

    public Args(IEnumerable<string> argv)
    {
        var list = argv.ToList();
        for (int i = 0; i < list.Count; i++)
        {
            var a = list[i];
            if (!a.StartsWith("--", StringComparison.Ordinal))
            {
                Positional.Add(a);
                continue;
            }
            var key = a[2..];
            string? val = null;
            int eq = key.IndexOf('=');
            if (eq >= 0)
            {
                val = key[(eq + 1)..];
                key = key[..eq];
            }
            else if (i + 1 < list.Count && !list[i + 1].StartsWith("--", StringComparison.Ordinal))
            {
                val = list[++i];
            }
            _opts[key] = val;
            if (val != null)
            {
                if (!_multi.TryGetValue(key, out var l)) _multi[key] = l = new List<string>();
                l.Add(val);
            }
        }
    }

    public List<string> Positional { get; } = new();

    public bool Has(string key)
    {
        _used.Add(key);
        return _opts.ContainsKey(key);
    }

    public bool Flag(string key)
    {
        _used.Add(key);
        if (!_opts.TryGetValue(key, out var v)) return false;
        return v == null || !(v.Equals("false", StringComparison.OrdinalIgnoreCase) || v == "0");
    }

    public string? Str(string key, string? def = null)
    {
        _used.Add(key);
        return _opts.TryGetValue(key, out var v) && v != null ? v : def;
    }

    /// <summary>All values of a repeatable option; each occurrence may also be a comma-separated list.</summary>
    public List<string> All(string key)
    {
        _used.Add(key);
        return _multi.TryGetValue(key, out var l)
            ? l.SelectMany(v => v.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)).ToList()
            : new List<string>();
    }

    public int Int(string key, int def)
    {
        var s = Str(key);
        if (s == null) return def;
        return int.TryParse(s, NumberStyles.Integer, CultureInfo.InvariantCulture, out var v)
            ? v : throw new ArgumentException($"--{key}: '{s}' is not an integer");
    }

    public double Double(string key, double def)
    {
        var s = Str(key);
        if (s == null) return def;
        return double.TryParse(s, NumberStyles.Float, CultureInfo.InvariantCulture, out var v)
            ? v : throw new ArgumentException($"--{key}: '{s}' is not a number");
    }

    public IEnumerable<string> Unused() => _opts.Keys.Where(k => !_used.Contains(k));

    public void WarnUnused()
    {
        foreach (var k in Unused()) Out.Warn($"unknown option --{k} (ignored)");
    }
}

/// <summary>Options shared by interactive/test/load: endpoint + TLS + optional in-process netsim.</summary>
public sealed class CommonOptions
{
    public string Host { get; init; } = "127.0.0.1";
    public int Port { get; init; } = 7777;
    public TlsSettings Tls { get; init; } = new();
    public NetProfile? ViaNetSim { get; init; }
    public int? NetSimSeed { get; init; }
    public bool NetSimInterrupts { get; init; }
    public bool NetSimDrop { get; init; }
    public double NetSimInterruptEverySec { get; init; } = 60;
    public TimeSpan RequestTimeout { get; init; } = TimeSpan.FromSeconds(15);
    public bool Verbose { get; init; }

    /// <summary><c>--media-url https://host:port</c>: rewrites scheme/host/port of media URLs handed out by the server.</summary>
    public string? MediaUrl { get; init; }

    /// <summary><c>--gateway https://host:9445</c>: cluster mode – register/login/resume via the gateway (PROTOCOL.md §9).</summary>
    public string? GatewayUrl { get; init; }

    /// <summary>Creates the shared gateway client (null without <c>--gateway</c>). Same CA trust as the game connection.</summary>
    public GatewayClient? CreateGateway() => GatewayUrl == null ? null : new GatewayClient(GatewayUrl, Tls with { Sni = null }, RequestTimeout);

    public static CommonOptions Parse(Args a, bool netsimInterruptsDefault)
    {
        var o = new CommonOptions
        {
            Host = a.Str("host", "127.0.0.1")!,
            Port = a.Int("port", 7777),
            Tls = new TlsSettings
            {
                CaFile = a.Str("ca"),
                Sni = a.Str("sni"),
                Insecure = a.Flag("insecure"),
                AllowTls12 = a.Flag("tls12"),
                Backend = a.Str("tls-backend") switch
                {
                    null or "openssl" => TlsBackend.OpenSsl,
                    "dotnet" => TlsBackend.DotNet,
                    var v => throw new ArgumentException($"--tls-backend must be openssl or dotnet, not '{v}'"),
                },
            },
            ViaNetSim = a.Str("via-netsim") is { } p ? NetProfile.Parse(p) : null,
            NetSimSeed = a.Has("netsim-seed") ? a.Int("netsim-seed", 0) : null,
            NetSimInterrupts = a.Has("netsim-interrupts") ? a.Flag("netsim-interrupts") : netsimInterruptsDefault,
            NetSimDrop = a.Flag("netsim-drop"),
            NetSimInterruptEverySec = a.Double("netsim-interrupt-every", 60),
            RequestTimeout = TimeSpan.FromSeconds(a.Double("timeout", 15)),
            Verbose = a.Flag("verbose"),
            MediaUrl = a.Str("media-url"),
            GatewayUrl = a.Str("gateway"),
        };
        if (o.GatewayUrl != null && !o.GatewayUrl.StartsWith("https://", StringComparison.OrdinalIgnoreCase))
            throw new ArgumentException($"--gateway: expected an https:// URL, got '{o.GatewayUrl}'");
        if (o.Tls.Insecure) TlsValidator.WarnInsecure();
        if (o.Tls.CaFile != null && !File.Exists(o.Tls.CaFile))
            throw new ArgumentException($"--ca: file not found: {o.Tls.CaFile}");
        return o;
    }

    /// <summary>Connection options to the real server (direct).</summary>
    public ConnectionOptions Direct(string name) => new()
    {
        Host = Host, Port = Port, Tls = Tls, Name = name, RequestTimeout = RequestTimeout,
    };

    /// <summary>Connection options going through a local proxy while still validating the real server name.</summary>
    public ConnectionOptions Via(NetSimProxy proxy, string name) => new()
    {
        Host = "127.0.0.1", Port = proxy.LocalPort, Tls = Tls with { Sni = Tls.Sni ?? Host }, Name = name,
        RequestTimeout = RequestTimeout, TargetHost = Host, TargetPort = Port, DirectTls = Tls,
    };

    public NetSimProxy StartProxy(NetProfile profile, bool interrupts, Action<string>? log)
    {
        var p = new NetSimProxy(new NetSimOptions
        {
            TargetHost = Host, TargetPort = Port, Profile = profile, Seed = NetSimSeed,
            Interruptions = interrupts, DropOnInterrupt = NetSimDrop,
            InterruptEvery = TimeSpan.FromSeconds(NetSimInterruptEverySec), Log = log,
        });
        p.Start();
        return p;
    }

    public const string Help =
        "  --host <h>            server host (default 127.0.0.1)\n" +
        "  --port <p>            server port (default 7777)\n" +
        "  --ca <ca.crt>         trusted root CA (PEM); default: OS trust store\n" +
        "  --sni <name>          host name to send/validate (default: --host)\n" +
        "  --tls12               allow TLS 1.2 fallback (default TLS 1.3 only)\n" +
        "  --tls-backend <b>     openssl (default: OpenSSL 3, TLS 1.3 everywhere) | dotnet (OS TLS, e.g. SChannel)\n" +
        "  --insecure            DISABLE certificate validation (prints a warning)\n" +
        "  --timeout <s>         request timeout (default 15)\n" +
        "  --via-netsim <prof>   route through an in-process netsim proxy (normal|poor|severe|none)\n" +
        "  --netsim-seed <n>     RNG seed for the proxy\n" +
        "  --netsim-interrupts   enable periodic interruptions (default: off for test, on for load)\n" +
        "  --netsim-drop         interruptions hard-close connections instead of stalling\n" +
        "  --netsim-interrupt-every <s>  mean seconds between interruptions (default 60)\n" +
        "  --gateway <url>       cluster mode: register/login/resume through the gateway (e.g. https://localhost:9445);\n" +
        "                        the game server reached via --host/--port is only the first hop\n" +
        "  --media-url <url>     override scheme/host/port of the media URLs from the server (e.g. https://localhost:9444)\n" +
        "  --verbose             more logging\n";
}
