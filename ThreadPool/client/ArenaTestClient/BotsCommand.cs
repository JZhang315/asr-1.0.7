using Arena.Client;
using Arena.Client.Protocol;
using Arena.Client.Util;

namespace Arena.TestClient;

/// <summary>
/// Load and behaviour test: N bots log in, queue for a room, play with a trivial AI, re-queue
/// after every battle, and optionally drop their socket at random to exercise reconnection.
/// Everything is async so 10 000 bots fit in one process (raise `ulimit -n` on Linux).
/// </summary>
public static class BotsCommand
{
    private sealed class Counters
    {
        public long Reconnects, CrossGatewayReconnects, Kicks, Errors, Snapshots, BattlesFinished, LoginFailures, ConnectFailures, Disconnects, SessionResets;
    }

    public static async Task<int> Run(Options o)
    {
        int count = o.GetInt("count", 10);
        byte room = (byte)o.GetInt("room", 2);
        string prefix = o.Get("prefix", "bot");
        string pass = o.Get("pass", "pw");
        int rampPerSec = Math.Max(1, o.GetInt("ramp-per-sec", 200));
        int duration = o.GetInt("duration", 120);
        double chaos = o.GetDouble("chaos", 0.0);
        double inputHz = Math.Max(0.1, o.GetDouble("input-hz", 2));
        int startIndex = o.GetInt("start", 0);

        if (room != 2 && room != 4 && room != 8) { Console.Error.WriteLine("--room must be 2, 4 or 8"); return 2; }

        ThreadPool.SetMinThreads(Math.Max(Environment.ProcessorCount * 4, 64), Math.Max(Environment.ProcessorCount * 4, 64));

        var ctr = new Counters();
        var bots = new List<GameClient>(count);
        var cts = new CancellationTokenSource();
        if (duration > 0) cts.CancelAfter(TimeSpan.FromSeconds(duration));
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };

        SimpleLog.Raw($"bots: count={count} room={room} prefix={prefix} ramp={rampPerSec}/s duration={(duration > 0 ? duration + "s" : "forever")} chaos={chaos} inputHz={inputHz} " +
                      $"server={o.Get("host", "127.0.0.1")}:{o.GetInt("port", 7777)} altPort={(o.GetInt("alt-port", 0) > 0 ? o.GetInt("alt-port", 0).ToString() : "off")} tls={o.GetBool("tls", true)} latency={o.GetInt("latency", 0)}ms");

        var tasks = new List<Task>(count);
        var reporter = Task.Run(() => ReportLoopAsync(bots, ctr, cts.Token));

        var started = DateTime.UtcNow;
        for (int i = 0; i < count && !cts.IsCancellationRequested; i++)
        {
            var client = new GameClient(o.ClientOptions($"{prefix}{startIndex + i}"));
            Wire(client, ctr);
            lock (bots) bots.Add(client);
            tasks.Add(RunBotAsync(client, $"{prefix}{startIndex + i}", pass, room, chaos, inputHz, ctr, cts.Token));
            // ramp: i+1 connections should have started after (i+1)/rampPerSec seconds
            var due = started + TimeSpan.FromSeconds((double)(i + 1) / rampPerSec);
            var wait = due - DateTime.UtcNow;
            if (wait > TimeSpan.Zero) { try { await Task.Delay(wait, cts.Token); } catch (OperationCanceledException) { } }
        }

        try { await Task.Delay(Timeout.Infinite, cts.Token); } catch (OperationCanceledException) { }

        SimpleLog.Raw("stopping bots ...");
        await Task.WhenAll(bots.Select(b => b.DisposeAsync().AsTask()));
        try { await Task.WhenAll(tasks); } catch { }
        try { await reporter; } catch { }
        PrintSummary(bots, ctr, "FINAL");
        return 0;
    }

    private static void Wire(GameClient c, Counters ctr)
    {
        c.Reconnected += () =>
        {
            Interlocked.Increment(ref ctr.Reconnects);
            if (c.CurrentPort != 0 && c.CurrentPort != c.Options.Port) Interlocked.Increment(ref ctr.CrossGatewayReconnects);
        };
        c.Kicked += _ => Interlocked.Increment(ref ctr.Kicks);
        c.SessionReset += _ => Interlocked.Increment(ref ctr.SessionResets);
        c.ErrorReceived += _ => Interlocked.Increment(ref ctr.Errors);
        c.SnapshotReceived += _ => Interlocked.Increment(ref ctr.Snapshots);
        c.BattleEnded += _ => Interlocked.Increment(ref ctr.BattlesFinished);
        c.ConnectionLost += _ => Interlocked.Increment(ref ctr.Disconnects);
    }

    /// <summary>One bot's life: login, then loop { lobby -> match ; battle -> AI step } until cancelled.</summary>
    private static async Task RunBotAsync(GameClient c, string user, string pass, byte room, double chaos, double inputHz, Counters ctr, CancellationToken ct)
    {
        var rng = new Random(user.GetHashCode() ^ Environment.TickCount);
        // initial login with retries (the server may still be ramping)
        for (int attempt = 0; !ct.IsCancellationRequested; attempt++)
        {
            try
            {
                var res = await c.LoginAsync(user, pass, ct);
                if (res.Result == Result.Ok) break;
                Interlocked.Increment(ref ctr.LoginFailures);
                SimpleLog.Debug($"{user}: login failed: {res.Result}");
                if (res.Result != Result.ServerFull && res.Result != Result.InternalError) return;
            }
            catch (OperationCanceledException) { return; }
            catch (Exception e)
            {
                Interlocked.Increment(ref ctr.ConnectFailures);
                SimpleLog.Debug($"{user}: connect failed: {e.GetBaseException().Message}");
            }
            try { await Task.Delay(TimeSpan.FromSeconds(Math.Min(15, 1 << Math.Min(attempt, 4))), ct); } catch (OperationCanceledException) { return; }
        }

        int stepMs = (int)(1000 / inputHz);
        double chaosPerStep = chaos * stepMs / 1000.0;
        long lastMatchTicks = 0;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                await Task.Delay(stepMs, ct);
                if (chaos > 0 && c.State >= ClientState.Lobby && rng.NextDouble() < chaosPerStep)
                {
                    SimpleLog.Debug($"{user}: chaos drop");
                    c.HardDrop();
                    continue;
                }
                switch (c.State)
                {
                    case ClientState.Lobby:
                        // after a battle wait 1 s before re-queueing; also throttle retries
                        if (Environment.TickCount64 - lastMatchTicks < 1000) break;
                        lastMatchTicks = Environment.TickCount64;
                        try
                        {
                            var mr = await c.MatchAsync(room, ct);
                            if (mr.Result != Result.Ok) SimpleLog.Debug($"{user}: match -> {mr.Result} ({mr.State})");
                        }
                        catch (ConnectionLostException) { }
                        catch (TimeoutException) { }
                        break;
                    case ClientState.InBattle:
                        AiStep(c);
                        break;
                    default:
                        break; // Disconnected (reconnect loop running), Connecting, Matching, InRoom: nothing to do
                }
            }
        }
        catch (OperationCanceledException) { }
        catch (Exception e)
        {
            SimpleLog.Warn($"{user}: bot loop died: {e.GetBaseException().Message}");
        }
    }

    /// <summary>
    /// Trivial AI from the latest snapshot: attack the nearest living enemy within 12 units
    /// (cast the skill when ready and within 10), otherwise walk towards the enemy base.
    /// </summary>
    public static void AiStep(GameClient c)
    {
        var snap = c.LastSnapshot;
        if (snap == null || snap.Phase != RoomPhase.Running) return;
        var meOpt = snap.HeroOfSlot(c.MySlot);
        if (meOpt == null) return;
        var me = meOpt.Value;
        if (me.Dead) return;

        UnitSnapshot? nearest = null;
        float nearestD = float.MaxValue;
        UnitSnapshot? enemyBase = null;
        foreach (var u in snap.Units)
        {
            if (u.Team == me.Team || u.Dead) continue;
            if (u.Type == UnitType.Base) enemyBase = u;
            float d = me.DistanceTo(u);
            if (d < nearestD) { nearestD = d; nearest = u; }
        }

        if (nearest != null && nearestD <= 12f)
        {
            var target = nearest.Value;
            if (me.SkillReady && nearestD <= 10f) c.Skill(target.UnitId);
            else if (me.TargetId != target.UnitId || !me.Attacking) c.Attack(target.UnitId);
            return;
        }
        if (enemyBase != null)
        {
            var b = enemyBase.Value;
            // stop a little short so the auto-attack range (6) reaches the base
            float dx = b.X - me.X, dy = b.Y - me.Y;
            float len = MathF.Sqrt(dx * dx + dy * dy);
            if (len > 5f)
            {
                float k = (len - 4f) / len;
                c.Move(me.X + dx * k, me.Y + dy * k);
            }
            else c.Attack(b.UnitId);
        }
    }

    private static async Task ReportLoopAsync(List<GameClient> bots, Counters ctr, CancellationToken ct)
    {
        long lastSnapshots = 0;
        var last = DateTime.UtcNow;
        try
        {
            while (!ct.IsCancellationRequested)
            {
                await Task.Delay(5000, ct);
                var now = DateTime.UtcNow;
                long snaps = Interlocked.Read(ref ctr.Snapshots);
                double perSec = (snaps - lastSnapshots) / (now - last).TotalSeconds;
                lastSnapshots = snaps;
                last = now;
                PrintSummary(bots, ctr, $"{perSec,7:F0} snap/s");
            }
        }
        catch (OperationCanceledException) { }
    }

    private static void PrintSummary(List<GameClient> bots, Counters ctr, string tag)
    {
        int connected = 0, loggedIn = 0, matching = 0, inRoom = 0, inBattle = 0, n = 0;
        double rttSum = 0; int rttN = 0;
        GameClient[] copy;
        lock (bots) copy = bots.ToArray();
        foreach (var b in copy)
        {
            n++;
            if (b.IsConnected) connected++;
            if (b.State >= ClientState.Lobby) loggedIn++;
            if (b.State == ClientState.Matching) matching++;
            if (b.State == ClientState.InRoom) inRoom++;
            if (b.State == ClientState.InBattle) inBattle++;
            if (b.RttMs > 0) { rttSum += b.RttMs; rttN++; }
        }
        SimpleLog.Raw($"{DateTime.Now:HH:mm:ss} [{tag}] bots={n} connected={connected} loggedIn={loggedIn} matching={matching} inRoom={inRoom} inBattle={inBattle} " +
                      $"reconnects={Interlocked.Read(ref ctr.Reconnects)} crossGatewayReconnects={Interlocked.Read(ref ctr.CrossGatewayReconnects)} disconnects={Interlocked.Read(ref ctr.Disconnects)} kicks={Interlocked.Read(ref ctr.Kicks)} sessionResets={Interlocked.Read(ref ctr.SessionResets)} errors={Interlocked.Read(ref ctr.Errors)} " +
                      $"loginFail={Interlocked.Read(ref ctr.LoginFailures)} connFail={Interlocked.Read(ref ctr.ConnectFailures)} battlesDone={Interlocked.Read(ref ctr.BattlesFinished)} " +
                      $"avgRtt={(rttN > 0 ? rttSum / rttN : 0):F1}ms");
    }
}
