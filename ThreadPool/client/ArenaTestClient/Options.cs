using System.Globalization;
using Arena.Client;

namespace Arena.TestClient;

/// <summary>
/// Tiny command line parser: "--key value" or "--key=value"; boolean flags without a value are true.
/// The first non-option argument is the command.
/// </summary>
public sealed class Options
{
    private readonly Dictionary<string, string> _values = new(StringComparer.OrdinalIgnoreCase);
    public string? Command { get; private set; }
    public List<string> Positional { get; } = new();

    public static Options Parse(string[] args)
    {
        var o = new Options();
        for (int i = 0; i < args.Length; i++)
        {
            string a = args[i];
            if (a.StartsWith("--"))
            {
                string key = a.Substring(2);
                string? val = null;
                int eq = key.IndexOf('=');
                if (eq >= 0) { val = key.Substring(eq + 1); key = key.Substring(0, eq); }
                else if (i + 1 < args.Length && !args[i + 1].StartsWith("--")) { val = args[++i]; }
                o._values[key] = val ?? "true";
            }
            else if (o.Command == null) o.Command = a;
            else o.Positional.Add(a);
        }
        return o;
    }

    public bool Has(string key) => _values.ContainsKey(key);
    public string Get(string key, string def) => _values.TryGetValue(key, out var v) ? v : def;
    public int GetInt(string key, int def) => _values.TryGetValue(key, out var v) && int.TryParse(v, out var n) ? n : def;
    public double GetDouble(string key, double def) =>
        _values.TryGetValue(key, out var v) && double.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out var d) ? d : def;
    public bool GetBool(string key, bool def)
    {
        if (!_values.TryGetValue(key, out var v)) return def;
        v = v.ToLowerInvariant();
        return v is "1" or "true" or "yes" or "on";
    }

    /// <summary>Builds client options from the common --host/--port/--tls/--insecure/--ca switches.</summary>
    public GameClientOptions ClientOptions(string name)
    {
        return new GameClientOptions
        {
            Name = name,
            Host = Get("host", "127.0.0.1"),
            Port = GetInt("port", 7777),
            UseTls = GetBool("tls", true),
            Insecure = GetBool("insecure", true),
            CaCertificatePath = Has("ca") ? Get("ca", "") : null,
            TlsServerName = Has("sni") ? Get("sni", "") : null,
            ConnectTimeoutMs = GetInt("connect-timeout", 10_000),
            RequestTimeoutMs = GetInt("request-timeout", 10_000),
            AutoReconnect = GetBool("auto-reconnect", true),
            AutoReady = GetBool("auto-ready", true),
            LatencyMs = Math.Max(0, GetInt("latency", 0)),
            AltPort = Math.Max(0, GetInt("alt-port", 0)),
        };
    }
}
