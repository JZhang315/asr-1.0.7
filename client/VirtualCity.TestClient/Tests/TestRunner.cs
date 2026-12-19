using System.Diagnostics;
using System.Runtime.InteropServices;
using VirtualCity.TestClient.Cli;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

/// <summary><c>test</c> mode: runs the acceptance suite and prints a PASS/FAIL/SKIP table.</summary>
public static class TestRunner
{
    public static async Task<int> RunAsync(Args a, CancellationToken ct)
    {
        var common = CommonOptions.Parse(a, netsimInterruptsDefault: false);
        var only = a.Str("only")?.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .Select(s => s.ToUpperInvariant()).ToHashSet();
        bool list = a.Flag("list");
        var serverAdmins = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var kv in a.All("server-admin"))
        {
            int eq = kv.IndexOf('=');
            if (eq <= 0 || !kv[(eq + 1)..].StartsWith("https://", StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException($"--server-admin: expected <serverId>=https://host:port, got '{kv}'");
            serverAdmins[kv[..eq]] = kv[(eq + 1)..];
        }
        using var gateway = common.CreateGateway();
        var settings = new TestSettings
        {
            Common = common,
            AdminUrl = a.Str("admin-url"),
            AdminToken = a.Str("admin-token"),
            ReadToken = a.Str("read-token"),
            MediaToken = a.Str("media-token"),
            MatchTimeout = TimeSpan.FromSeconds(a.Double("match-timeout", 30)),
            EventTimeout = TimeSpan.FromSeconds(a.Double("event-timeout", 10)),
            SkipSevere = a.Flag("skip-severe"),
            Gateway = gateway,
            GatewayAdminToken = a.Str("gateway-admin-token"),
            ServerAdmins = serverAdmins,
        };
        a.WarnUnused();

        var all = AcceptanceTests.All();
        if (list)
        {
            foreach (var t in all) Out.Raw($"{t.Id,-10} {t.Title}");
            return 0;
        }
        // An --only entry selects the exact id or, as a prefix, a group ("CL" → CL-001, CL-002, ...).
        static bool Matches(TestCase t, string id) =>
            t.Id.Equals(id, StringComparison.OrdinalIgnoreCase) || t.Id.StartsWith(id + "-", StringComparison.OrdinalIgnoreCase);
        var selected = all.Where(t => only == null || only.Any(id => Matches(t, id))).ToList();
        if (only != null)
            foreach (var id in only.Where(id => !all.Any(t => Matches(t, id))))
                Out.Warn($"--only: unknown test id {id}");
        if (selected.Count == 0)
        {
            Out.Error("no tests selected");
            return 2;
        }

        Out.Info($"Virtual City acceptance tests – run id {settings.RunId}, server {common.Host}:{common.Port}, TLS {common.Tls.Describe()}");
        if (gateway != null)
            Out.Info($"CLUSTER mode: gateway {gateway.BaseUrl}; {common.Host}:{common.Port} is only the first hop" +
                     (serverAdmins.Count > 0 ? $"; admin APIs: {string.Join(", ", serverAdmins.Select(kv => $"{kv.Key}={kv.Value}"))}" : ""));
        Out.Info($"client OS: {RuntimeInformation.OSDescription} ({RuntimeInformation.RuntimeIdentifier}), {RuntimeInformation.FrameworkDescription}");
        if (common.ViaNetSim is { } prof)
        {
            settings.GlobalProxy = common.StartProxy(prof, common.NetSimInterrupts, m => Out.Warn(m));
            Out.Info($"all test connections go through netsim proxy 127.0.0.1:{settings.GlobalProxy.LocalPort} [{prof}]");
        }

        var results = new List<TestResult>();
        string? preflightError = await PreflightAsync(settings, ct);

        foreach (var t in selected)
        {
            ct.ThrowIfCancellationRequested();
            var r = new TestResult { Test = t };
            results.Add(r);
            if (preflightError != null)
            {
                r.Outcome = Outcome.Fail;
                r.Message = "preflight failed: " + preflightError;
                continue;
            }
            Out.Line($"▶ {t.Id} {t.Title}", ConsoleColor.White);
            var sw = Stopwatch.StartNew();
            using var tcts = CancellationTokenSource.CreateLinkedTokenSource(ct);
            await using (var ctx = new TestContext(settings, r, tcts.Token))
            {
                try
                {
                    var run = t.Run(ctx);
                    var timeout = Task.Delay(TimeSpan.FromSeconds(t.TimeoutSec), ct);
                    if (await Task.WhenAny(run, timeout) == timeout)
                    {
                        tcts.Cancel();
                        throw new TimeoutException($"test exceeded {t.TimeoutSec} s");
                    }
                    await run;
                    r.Outcome = Outcome.Pass;
                }
                catch (SkipException ex)
                {
                    r.Outcome = Outcome.Skip;
                    r.Message = ex.Message;
                }
                catch (OperationCanceledException) when (ct.IsCancellationRequested)
                {
                    r.Outcome = Outcome.Fail;
                    r.Message = "cancelled";
                }
                catch (Exception ex)
                {
                    r.Outcome = Outcome.Fail;
                    r.Message = ex switch
                    {
                        CheckFailedException => ex.Message,
                        GameErrorException ge => ge.Message,
                        TimeoutException => ex.Message,
                        _ => $"{ex.GetType().Name}: {ex.Message}",
                    };
                    if (common.Verbose) Out.Dim(ex.ToString());
                }
            }
            r.Duration = sw.Elapsed;
            var color = r.Outcome switch { Outcome.Pass => ConsoleColor.Green, Outcome.Fail => ConsoleColor.Red, _ => ConsoleColor.Yellow };
            Out.Line($"  {r.Outcome.ToString().ToUpperInvariant()} {t.Id} ({r.Duration.TotalSeconds:0.0} s){(r.Message.Length > 0 ? " – " + r.Message : "")}", color);
            foreach (var n in r.Notes) Out.Dim($"    {n}");
        }

        if (settings.GlobalProxy != null) await settings.GlobalProxy.DisposeAsync();
        PrintTable(results);
        return results.Any(r => r.Outcome == Outcome.Fail) ? 1 : 0;
    }

    private static async Task<string?> PreflightAsync(TestSettings s, CancellationToken ct)
    {
        try
        {
            var opts = s.GlobalProxy != null ? s.Common.Via(s.GlobalProxy, "preflight") : s.Common.Direct("preflight");
            await using var c = new GameClient(new GameClientOptions { Connection = opts, AutoReconnect = false }, "preflight");
            var hello = await c.ConnectAsync(ct);
            s.ServerHello = hello;
            Out.Info($"preflight: connected ({c.Connection!.Protocol}, {c.Connection.CipherSuite}, handshake {c.Connection.HandshakeTime.TotalMilliseconds:0} ms); hello: {Json.Compact(hello, 300)}");
            if (hello.Bool("devMode") != true)
                Out.Warn("server devMode=false – tests that need devTeleport/devGrantExp/devSetCurrency will be SKIPPED");
            if (s.Gateway is { } gw)
            {
                var h = await gw.HealthAsync(ct);
                if (h.Status != 200) return $"gateway health: {h.Brief()}";
                Out.Info($"preflight: gateway {h.Brief(300)}");
                if (s.AdminUrl == null && hello.Str("serverId") is { } sid && s.ServerAdmins.TryGetValue(sid, out var url))
                {
                    s.AdminUrl = url;
                    Out.Info($"preflight: --admin-url defaults to {url} (--server-admin of {sid})");
                }
            }
            return null;
        }
        catch (Exception ex)
        {
            Out.Error($"preflight failed: {ex.Message}");
            return ex.Message;
        }
    }

    private static void PrintTable(List<TestResult> results)
    {
        Out.Raw("");
        Out.Raw("=================================================================================================");
        Out.Raw($"{"ID",-10} {"RESULT",-6} {"TIME",8}  TITLE / REASON");
        Out.Raw("-------------------------------------------------------------------------------------------------");
        foreach (var r in results)
        {
            var color = r.Outcome switch { Outcome.Pass => ConsoleColor.Green, Outcome.Fail => ConsoleColor.Red, _ => ConsoleColor.Yellow };
            Out.Raw($"{r.Test.Id,-10} {r.Outcome.ToString().ToUpperInvariant(),-6} {r.Duration.TotalSeconds,7:0.0}s  {r.Test.Title}", color);
            if (r.Message.Length > 0) Out.Raw($"{"",-27}  → {r.Message}", color);
            foreach (var n in r.Notes.Where(n => n.StartsWith("WARN", StringComparison.Ordinal)))
                Out.Raw($"{"",-27}  ! {n}", ConsoleColor.DarkYellow);
        }
        Out.Raw("-------------------------------------------------------------------------------------------------");
        int p = results.Count(r => r.Outcome == Outcome.Pass), f = results.Count(r => r.Outcome == Outcome.Fail),
            s = results.Count(r => r.Outcome == Outcome.Skip);
        Out.Raw($"PASS {p}   FAIL {f}   SKIP {s}   total {results.Count}   ({results.Sum(r => r.Duration.TotalSeconds):0.0} s)",
            f > 0 ? ConsoleColor.Red : ConsoleColor.Green);
    }
}
