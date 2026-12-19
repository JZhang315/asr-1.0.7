using System.Net;
using VirtualCity.TestClient.Cli;

namespace VirtualCity.TestClient.NetSim;

/// <summary><c>netsim --listen 17777 --target 127.0.0.1:7777 --profile poor [--seed N] [--drop]</c></summary>
public static class NetSimCommand
{
    public static async Task<int> RunAsync(Args a, CancellationToken ct)
    {
        var target = a.Str("target", "127.0.0.1:7777")!;
        int colon = target.LastIndexOf(':');
        if (colon <= 0) throw new ArgumentException("--target must be host:port");
        var profile = NetProfile.Parse(a.Str("profile", "normal")!);
        var listenAddr = a.Str("bind") is { } b ? IPAddress.Parse(b) : IPAddress.Loopback;
        var opts = new NetSimOptions
        {
            ListenAddress = listenAddr,
            ListenPort = a.Int("listen", 17777),
            TargetHost = target[..colon].Trim('[', ']'),
            TargetPort = int.Parse(target[(colon + 1)..]),
            Profile = profile,
            Seed = a.Has("seed") ? a.Int("seed", 0) : null,
            Interruptions = !a.Flag("no-interrupts"),
            InterruptEvery = TimeSpan.FromSeconds(a.Double("interrupt-every", 60)),
            DropOnInterrupt = a.Flag("drop"),
            Log = m => Out.Info(m),
        };
        double statsEvery = a.Double("stats-every", 5);
        a.WarnUnused();

        await using var proxy = new NetSimProxy(opts);
        proxy.Start();
        Out.Info("commands on stdin: 'stall <sec>', 'stall on|off', 'drop', 'stats', 'quit'");
        _ = Task.Run(() => StdinLoopAsync(proxy, ct), ct);

        long lastUp = 0, lastDown = 0;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                await Task.Delay(TimeSpan.FromSeconds(statsEvery), ct);
                var s = proxy.Stats;
                long up = Interlocked.Read(ref s.BytesUp), down = Interlocked.Read(ref s.BytesDown);
                Out.Dim($"[netsim] conns active={s.ConnectionsActive} total={s.ConnectionsTotal} refused={s.ConnectionsRefused} | " +
                        $"up {(up - lastUp) * 8 / 1000.0 / statsEvery:0.0} kbps down {(down - lastDown) * 8 / 1000.0 / statsEvery:0.0} kbps | " +
                        $"loss events up={s.LossEventsUp} down={s.LossEventsDown} | interruptions={s.Interruptions} drops={s.Drops}" +
                        (proxy.IsStalled ? " | STALLED" : ""));
                lastUp = up;
                lastDown = down;
            }
        }
        catch (OperationCanceledException) { }
        return 0;
    }

    private static async Task StdinLoopAsync(NetSimProxy proxy, CancellationToken ct)
    {
        while (!ct.IsCancellationRequested)
        {
            var line = await Task.Run(Console.ReadLine, ct);
            if (line == null) return;
            var parts = line.Trim().Split(' ', StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length == 0) continue;
            switch (parts[0].ToLowerInvariant())
            {
                case "stall" when parts.Length > 1 && parts[1] == "on": proxy.SetStalled(true); break;
                case "stall" when parts.Length > 1 && parts[1] == "off": proxy.SetStalled(false); break;
                case "stall" when parts.Length > 1 && double.TryParse(parts[1], System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var sec):
                    proxy.StallFor(TimeSpan.FromSeconds(sec)); break;
                case "drop": Out.Info($"dropped {proxy.DropAll()} connection(s)"); break;
                case "stats":
                    var s = proxy.Stats;
                    Out.Info($"total={s.ConnectionsTotal} active={s.ConnectionsActive} bytesUp={s.BytesUp} bytesDown={s.BytesDown} " +
                             $"lossUp={s.LossEventsUp} lossDown={s.LossEventsDown} interruptions={s.Interruptions} drops={s.Drops}");
                    break;
                case "quit" or "exit": Environment.Exit(0); break;
                default: Out.Warn("commands: stall <sec> | stall on|off | drop | stats | quit"); break;
            }
        }
    }
}
