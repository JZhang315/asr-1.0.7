using System.Globalization;
using Arena.Client;
using Arena.Client.Protocol;
using Arena.Client.Util;

namespace Arena.TestClient;

/// <summary>
/// Interactive console client: one player, commands typed on stdin, every server event printed
/// on one line. Used to poke the server by hand (match, move, drop the socket, watch reconnect).
/// </summary>
public static class PlayCommand
{
    public static async Task<int> Run(Options o)
    {
        string user = o.Get("user", "player1");
        string pass = o.Get("pass", "pw");
        bool verbose = o.GetBool("verbose", false);

        var client = new GameClient(o.ClientOptions(user));
        Wire(client, verbose);
        var portal = new PortalConsole(client, o);

        try
        {
            SimpleLog.Raw($"connecting to {client.Options.Host}:{client.Options.Port} tls={client.Options.UseTls} autoReady={client.Options.AutoReady} latency={client.Options.LatencyMs}ms altPort={(client.Options.AltPort > 0 ? client.Options.AltPort.ToString() : "off")} ...");
            var res = await client.LoginAsync(user, pass);
            SimpleLog.Raw($"<- {res}");
            if (res.Result != Result.Ok)
            {
                SimpleLog.Raw(res.Result == Result.AccountBanned ? "this account is banned." : "login failed; you can still type commands (login is not retried automatically).");
            }
            else if (o.GetBool("portal", true)) await portal.StartSequenceAsync();
        }
        catch (Exception e)
        {
            SimpleLog.Raw($"connect/login failed: {e.GetBaseException().Message}");
        }

        PrintHelp();
        while (true)
        {
            string? line = await Console.In.ReadLineAsync();
            if (line == null) break;
            line = line.Trim();
            if (line.Length == 0) continue;
            var parts = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            try
            {
                if (await portal.HandleAsync(line)) continue;
                if (!await Handle(client, parts, user, pass)) break;
            }
            catch (Exception e)
            {
                SimpleLog.Raw($"!! {e.GetBaseException().Message}");
            }
        }
        await client.DisposeAsync();
        return 0;
    }

    private static void PrintHelp()
    {
        SimpleLog.Raw("commands: match <2|4|8> | ready | cancel | move x y | attack <unitId> | skill <unitId> | skill x y | stop");
        SimpleLog.Raw("          status | units | ping | drop | blackhole on|off | leave | logout | login | help | quit");
        SimpleLog.Raw(PortalConsole.Help);
    }

    private static float F(string s) => float.Parse(s, CultureInfo.InvariantCulture);

    private static async Task<bool> Handle(GameClient c, string[] p, string user, string pass)
    {
        switch (p[0].ToLowerInvariant())
        {
            case "quit":
            case "exit":
                return false;
            case "help":
                PrintHelp();
                break;
            case "match":
                SimpleLog.Raw($"<- {await c.MatchAsync(p.Length > 1 ? byte.Parse(p[1]) : (byte)2)}");
                break;
            case "cancel":
                SimpleLog.Raw($"<- {await c.CancelMatchAsync()}");
                break;
            case "ready":
                await c.ReadyAsync();
                SimpleLog.Raw("-> ReadyReq");
                break;
            case "move":
                c.Move(F(p[1]), F(p[2]));
                break;
            case "attack":
                c.Attack(ushort.Parse(p[1]));
                break;
            case "skill":
                if (p.Length >= 3) c.SkillAt(F(p[1]), F(p[2])); else c.Skill(ushort.Parse(p[1]));
                break;
            case "stop":
                c.Stop();
                break;
            case "ping":
            {
                var sw = System.Diagnostics.Stopwatch.StartNew();
                var pong = await c.PingAsync();
                SimpleLog.Raw($"<- Pong rtt={sw.ElapsedMilliseconds}ms serverTime={pong.ServerTimeMs}");
                break;
            }
            case "drop":
                SimpleLog.Raw("hard-dropping socket (auto-reconnect will kick in if logged in)");
                c.HardDrop();
                break;
            case "blackhole":
                c.PauseHeartbeat(p.Length < 2 || p[1] != "off");
                SimpleLog.Raw(c.State == ClientState.Disconnected ? "not connected" : $"heartbeat paused={(p.Length < 2 || p[1] != "off")}; the server should time us out");
                break;
            case "leave":
                SimpleLog.Raw($"<- {await c.LeaveRoomAsync()}");
                break;
            case "logout":
                await c.LogoutAsync();
                SimpleLog.Raw("-> Logout");
                break;
            case "login":
                c.ResetUserDisconnect();
                SimpleLog.Raw($"<- {await c.LoginAsync(p.Length > 1 ? p[1] : user, p.Length > 2 ? p[2] : pass)}");
                break;
            case "reconnect":
                SimpleLog.Raw($"<- {await c.ReconnectAsync()}");
                break;
            case "status":
                PrintStatus(c);
                break;
            case "units":
            {
                var s = c.LastSnapshot;
                if (s == null) { SimpleLog.Raw("no snapshot yet"); break; }
                SimpleLog.Raw($"{s}");
                foreach (var u in s.Units.OrderBy(u => u.Type).ThenBy(u => u.UnitId)) SimpleLog.Raw("  " + u);
                break;
            }
            default:
                SimpleLog.Raw("unknown command; type help");
                break;
        }
        return true;
    }

    private static void PrintStatus(GameClient c)
    {
        SimpleLog.Raw($"state={c.State} connected={c.IsConnected} port={c.CurrentPort} account={c.AccountId} token={(c.SessionToken == null ? "-" : c.SessionToken[..8] + "...")} " +
                      $"rtt={c.RttMs:F0}ms reconnects={c.Reconnects} crossGateway={c.CrossGatewayReconnects} w/l={c.Wins}/{c.Losses}");
        if (c.Room != null) SimpleLog.Raw($"room={c.Room.RoomId} size={c.Room.RoomSize} me=slot{c.MySlot}/team{c.MyTeam} ready={c.MyReady} players={string.Join(" ", c.Room.Players)}");
        var s = c.LastSnapshot;
        if (s != null)
        {
            var me = c.MyHero;
            var b0 = s.BaseOfTeam(0);
            var b1 = s.BaseOfTeam(1);
            SimpleLog.Raw($"snapshot tick={s.Tick} t={s.ElapsedMs / 1000.0:F1}s phase={s.Phase} units={s.Units.Count} snapshots={c.SnapshotsReceived}");
            if (me != null) SimpleLog.Raw($"  my hero: {me.Value}");
            if (b0 != null) SimpleLog.Raw($"  base team0: hp {b0.Value.Hp}/{b0.Value.MaxHp}");
            if (b1 != null) SimpleLog.Raw($"  base team1: hp {b1.Value.Hp}/{b1.Value.MaxHp}");
        }
    }

    private static void Wire(GameClient c, bool verbose)
    {
        c.StateChanged += (a, b) => SimpleLog.Raw($"** state {a} -> {b}");
        c.RoomEntered += m => SimpleLog.Raw($"<- {m}");
        c.RoomPlayerStatusChanged += m => SimpleLog.Raw($"<- {m}");
        c.RoomReady += m => SimpleLog.Raw($"<- {m}{(m.Slot == c.MySlot ? " (me)" : "")}");
        c.RoomLeft += m => SimpleLog.Raw($"<- {m}");
        c.BattleStarted += m => SimpleLog.Raw($"<- {m}");
        c.BattleEventReceived += m => SimpleLog.Raw($"<- {m}");
        c.BattleEnded += m => SimpleLog.Raw($"<- {m}");
        c.RewardReceived += m => SimpleLog.Raw($"$$ {m.Message}: +{m.Amount} coins (balance {m.Balance})");
        c.Kicked += m => SimpleLog.Raw($"<- {m}");
        c.ErrorReceived += m => SimpleLog.Raw($"<- {m}");
        c.ConnectionLost += r => SimpleLog.Raw($"** connection lost: {r}");
        c.Reconnected += () => SimpleLog.Raw($"** reconnected via port {c.CurrentPort}{(c.CurrentPort != c.Options.Port ? " (alternate gateway)" : "")} (total {c.Reconnects}, cross-gateway {c.CrossGatewayReconnects})");
        c.ReconnectFailed += r => SimpleLog.Raw($"** reconnect failed: {r}");
        if (verbose) c.SnapshotReceived += m => SimpleLog.Raw($"<- {m} me={(c.MyHero?.ToString() ?? "-")}");
    }
}
