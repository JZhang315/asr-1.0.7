using VirtualCity.TestClient.Cli;
using VirtualCity.TestClient.Load;
using VirtualCity.TestClient.NetSim;
using VirtualCity.TestClient.Tests;

namespace VirtualCity.TestClient;

public static class Program
{
    private const string Usage =
        "VirtualCity.TestClient – console test client for the Virtual City game server\n\n" +
        "usage: VirtualCity.TestClient <mode> [options]\n\n" +
        "modes:\n" +
        "  interactive   REPL against the server            (e.g. --host 127.0.0.1 --port 7777 --ca ca.crt)\n" +
        "  test          automated acceptance test suite    [--only AT-006,AT-010] [--list]\n" +
        "                [--admin-url https://127.0.0.1:8443 --admin-token <t> [--read-token <t>]] [--media-token <t>]\n" +
        "                [--match-timeout 30] [--skip-severe] [--via-netsim normal|poor|severe]\n" +
        "                cluster: --gateway https://localhost:9445 [--server-admin gs-01=https://127.0.0.1:18443 ...]\n" +
        "                [--gateway-admin-token <t>]   (CL-* tests run only with --gateway; --only CL selects them)\n" +
        "  load          bot load generator                 --bots 50 --duration 60 --city city_b [--ramp 5/s]\n" +
        "                [--photos-per-min N [--keep-photos]]  (photo bots: takePhoto + HTTPS upload)\n" +
        "                [--gateway https://localhost:9445]  (cluster: bots log in via the gateway)\n" +
        "  netsim        3G network simulator TCP proxy     --listen 17777 --target 127.0.0.1:7777 --profile poor\n" +
        "  selfcheck     offline unit checks of this client (framing, snapshot, TLS, images, HTTPS, netsim, reconnect)\n" +
        "                [--dump-images <dir>] [--parse-image <file>]\n\n" +
        "common options:\n" + CommonOptions.Help;

    public static async Task<int> Main(string[] argv)
    {
        if (argv.Length == 0 || argv[0] is "-h" or "--help" or "help")
        {
            Console.WriteLine(Usage);
            return argv.Length == 0 ? 2 : 0;
        }
        var mode = argv[0].ToLowerInvariant();
        var args = new Args(argv.Skip(1));
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) =>
        {
            if (!cts.IsCancellationRequested)
            {
                e.Cancel = true;
                Out.Warn("Ctrl+C – stopping (press again to force)");
                cts.Cancel();
            }
        };
        try
        {
            return mode switch
            {
                "interactive" or "i" => await InteractiveMode.RunAsync(args, cts.Token),
                "test" => await TestRunner.RunAsync(args, cts.Token),
                "load" => await LoadRunner.RunAsync(args, cts.Token),
                "netsim" => await NetSimCommand.RunAsync(args, cts.Token),
                "selfcheck" => await SelfCheck.RunAsync(args, cts.Token),
                _ => BadMode(mode),
            };
        }
        catch (ArgumentException ex)
        {
            Out.Error($"error: {ex.Message}");
            return 2;
        }
        catch (OperationCanceledException) when (cts.IsCancellationRequested)
        {
            return 130;
        }
    }

    private static int BadMode(string mode)
    {
        Console.Error.WriteLine($"unknown mode '{mode}'\n");
        Console.WriteLine(Usage);
        return 2;
    }
}
