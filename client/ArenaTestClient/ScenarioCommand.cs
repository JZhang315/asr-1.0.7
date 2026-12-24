using Arena.Client;
using Arena.Client.Protocol;
using Arena.Client.Util;

namespace Arena.TestClient;

/// <summary>
/// Automated server-logic test suite. Runs against a live server. Each case prints PASS/FAIL/SKIP;
/// the process exits 1 if any case fails. Cases 7-9/11/12 share two clients in one battle
/// (a failure there skips the dependent cases).
/// </summary>
public static class ScenarioCommand
{
    private static int _pass, _fail, _skip;
    private static readonly TimeSpan Short = TimeSpan.FromSeconds(10);

    public static async Task<int> Run(Options o)
    {
        bool longRun = o.GetBool("long", false);
        int battleTimeout = o.GetInt("scenario-battle-timeout", 660);
        int readyTimeoutSec = o.GetInt("ready-timeout", 0);      // > 0 enables ready_timeout_starts_anyway
        int latencyMs = Math.Max(0, o.GetInt("latency", 0));
        int altPort = Math.Max(0, o.GetInt("alt-port", 0));          // > 0: case 9 reconnects through this gateway port
        var slack = TimeSpan.FromMilliseconds(latencyMs);          // extra allowance for simulated RTT
        string stamp = DateTime.UtcNow.ToString("HHmmssfff");
        string pass = "pw-" + stamp;
        Console.WriteLine($"== scenario tests against {o.Get("host", "127.0.0.1")}:{o.GetInt("port", 7777)} altPort={(altPort > 0 ? altPort.ToString() : "off")} tls={o.GetBool("tls", true)} latency={latencyMs}ms (user suffix {stamp}) ==");

        GameClient NewClient(string name, bool autoReady = true)
        {
            var opt = o.ClientOptions(name);
            opt.AutoReconnect = false;          // tests drive reconnection explicitly
            opt.AutoReady = autoReady;
            return new GameClient(opt);
        }

        // ------------------------------------------------------------ 1-2: login
        string user1 = $"sc_login_{stamp}";
        await Case("login_ok", async () =>
        {
            await using var c = NewClient("c1");
            var res = await c.LoginAsync(user1, pass);
            Expect(res.Result == Result.Ok, $"result {res.Result}");
            Expect(res.SessionToken.Length > 0, "empty token");
            Expect(res.State == PlayerState.Lobby, $"state {res.State}");
            Expect(c.State == ClientState.Lobby, $"client state {c.State}");
            Expect(res.AccountId != 0, "accountId 0");
        });

        await Case("login_bad_password", async () =>
        {
            await using var c = NewClient("c1");
            var res = await c.LoginAsync(user1, pass + "x");
            Expect(res.Result == Result.InvalidCredentials, $"result {res.Result}");
            Expect(c.State == ClientState.Connected, $"client state {c.State}");
        });

        // ------------------------------------------------------------ 3: duplicate login
        await Case("duplicate_login_kicks_old", async () =>
        {
            await using var a = NewClient("dupA");
            await using var b = NewClient("dupB");
            var logA = new FrameLog(a);
            var lostA = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
            a.ConnectionLost += r => lostA.TrySetResult(r);
            string u = $"sc_dup_{stamp}";
            var ra = await a.LoginAsync(u, pass);
            Expect(ra.Result == Result.Ok, $"first login {ra.Result}");
            var rb = await b.LoginAsync(u, pass);
            Expect(rb.Result == Result.Ok, $"second login {rb.Result}");
            var kick = await logA.WaitAsync(MsgId.S2C_Kick, b2 => KickMsg.Decode(b2), Short);
            Expect(kick.Reason == KickReason.DuplicateLogin, $"kick reason {kick.Reason}");
            var reason = await lostA.Task.WaitAsync(Short);
            Expect(!a.IsConnected, "old connection still open");
            Expect(b.IsConnected && b.State == ClientState.Lobby, $"new connection state {b.State} connected={b.IsConnected}");
            // the survivor still works
            var pong = await b.PingAsync();
            Expect(pong != null, "no pong on survivor");
        });

        // ------------------------------------------------------------ 4: ping
        await Case("ping_pong", async () =>
        {
            await using var c = NewClient("ping");
            await c.ConnectAsync();
            var log = new FrameLog(c);
            uint t = 0xCAFE1234;
            c.Send(new PingMsg { ClientTimeMs = t });
            var pong = await log.WaitAsync(MsgId.S2C_Pong, b => PongMsg.Decode(b), Short);
            Expect(pong.ClientTimeMs == t, $"clientTimeMs {pong.ClientTimeMs:X}");
            Expect(pong.ServerTimeMs > 1_600_000_000_000UL, $"serverTimeMs {pong.ServerTimeMs} does not look like unix ms");
        });

        // ------------------------------------------------------------ 5-6: matchmaking
        await Case("match_invalid_size", async () =>
        {
            await using var c = NewClient("m3");
            var lr = await c.LoginAsync($"sc_m3_{stamp}", pass);
            Expect(lr.Result == Result.Ok, $"login {lr.Result}");
            var mr = await c.MatchAsync(3);
            Expect(mr.Result == Result.InvalidParameter, $"result {mr.Result}");
            Expect(c.State == ClientState.Lobby, $"state {c.State}");
        });

        await Case("match_cancel", async () =>
        {
            await using var c = NewClient("mc");
            var lr = await c.LoginAsync($"sc_mc_{stamp}", pass);
            Expect(lr.Result == Result.Ok, $"login {lr.Result}");
            var mr = await c.MatchAsync(2);
            Expect(mr.Result == Result.Ok && mr.State == PlayerState.Matching && mr.RoomSize == 2, $"match -> {mr}");
            Expect(c.State == ClientState.Matching, $"client state {c.State}");
            var cr = await c.CancelMatchAsync();
            Expect(cr.Result == Result.Ok && cr.State == PlayerState.Lobby, $"cancel -> {cr}");
            Expect(c.State == ClientState.Lobby, $"client state {c.State}");
            // matching from Matching state must be rejected, from Lobby must work again
            var mr2 = await c.MatchAsync(4);
            Expect(mr2.Result == Result.Ok, $"re-match -> {mr2}");
            var mr3 = await c.MatchAsync(4);
            Expect(mr3.Result == Result.InvalidState, $"double match -> {mr3}");
            await c.CancelMatchAsync();
        });

        // ------------------------------------------------------------ 7-12: a real 1v1
        var A = NewClient("A");
        var B = NewClient("B");
        var logA2 = new FrameLog(A);
        var logB2 = new FrameLog(B);
        bool battleUp = false;
        BattleStartMsg? startA = null;

        battleUp = await Case("match_2_and_battle_start", async () =>
        {
            var la = await A.LoginAsync($"sc_A_{stamp}", pass);
            var lb = await B.LoginAsync($"sc_B_{stamp}", pass);
            Expect(la.Result == Result.Ok && lb.Result == Result.Ok, $"logins {la.Result}/{lb.Result}");
            var ma = await A.MatchAsync(2);
            Expect(ma.Result == Result.Ok, $"A match {ma}");
            var mb = await B.MatchAsync(2);
            Expect(mb.Result == Result.Ok, $"B match {mb}");

            var reA = await logA2.WaitAsync(MsgId.S2C_RoomEnter, b => RoomEnterMsg.Decode(b), Short);
            var reB = await logB2.WaitAsync(MsgId.S2C_RoomEnter, b => RoomEnterMsg.Decode(b), Short);
            Expect(reA.RoomId == reB.RoomId && reA.RoomId != 0, $"room ids {reA.RoomId}/{reB.RoomId}");
            Expect(reA.RoomSize == 2 && reA.Players.Count == 2, $"size {reA.RoomSize} players {reA.Players.Count}");
            Expect(reA.YourSlot != reB.YourSlot, "same slot");
            Expect(reA.YourTeam != reB.YourTeam, "same team");
            Expect(reA.Players.All(p => !p.IsBot && p.Connected), "bots or disconnected players in room");
            Expect(reA.Phase == RoomPhase.Waiting, $"RoomEnter phase {reA.Phase} (expected Waiting for ready-up)");
            Expect(A.State == ClientState.InRoom || A.State == ClientState.InBattle, $"A state {A.State}");

            // ready-up: AutoReady sends ReadyReq on RoomEnter; both clients must see RoomReady for both slots
            byte slotA = reA.YourSlot, slotB = reB.YourSlot;
            var (rdyAA, tAA) = await logA2.WaitWithTimeAsync(MsgId.S2C_RoomReady, b => RoomReadyMsg.Decode(b), Short, m => m.Slot == slotA && m.Ready);
            var (rdyAB, tAB) = await logA2.WaitWithTimeAsync(MsgId.S2C_RoomReady, b => RoomReadyMsg.Decode(b), Short, m => m.Slot == slotB && m.Ready);
            var (rdyBA, tBA) = await logB2.WaitWithTimeAsync(MsgId.S2C_RoomReady, b => RoomReadyMsg.Decode(b), Short, m => m.Slot == slotA && m.Ready);
            var (rdyBB, tBB) = await logB2.WaitWithTimeAsync(MsgId.S2C_RoomReady, b => RoomReadyMsg.Decode(b), Short, m => m.Slot == slotB && m.Ready);
            Expect(rdyAA.RoomId == reA.RoomId && rdyBB.RoomId == reA.RoomId, "RoomReady room id mismatch");
            Expect(rdyAA.Needed == 2 && rdyBB.Needed == 2, $"RoomReady needed {rdyAA.Needed}/{rdyBB.Needed} (expected 2)");
            Expect(Math.Max(rdyAA.ReadyCount, rdyAB.ReadyCount) == 2, $"final readyCount seen by A {Math.Max(rdyAA.ReadyCount, rdyAB.ReadyCount)} (expected 2)");
            Expect(A.MyReady && B.MyReady, $"client ready flags A={A.MyReady} B={B.MyReady}");
            Expect(A.Room!.Players.All(p => p.Ready) && B.Room!.Players.All(p => p.Ready), "cached room info not all ready");
            var bothReadyA = tAA > tAB ? tAA : tAB;
            var bothReadyB = tBA > tBB ? tBA : tBB;

            var (sA, tStartA) = await logA2.WaitWithTimeAsync(MsgId.S2C_BattleStart, b => BattleStartMsg.Decode(b), Short);
            var (startB, tStartB) = await logB2.WaitWithTimeAsync(MsgId.S2C_BattleStart, b => BattleStartMsg.Decode(b), Short);
            startA = sA;
            Expect(tStartA >= bothReadyA && tStartB >= bothReadyB, "BattleStart arrived before both RoomReady messages");
            var maxGap = TimeSpan.FromSeconds(2) + slack;
            Expect(tStartA - bothReadyA <= maxGap, $"A: BattleStart {(tStartA - bothReadyA).TotalMilliseconds:F0} ms after both ready (limit {maxGap.TotalMilliseconds:F0})");
            Expect(tStartB - bothReadyB <= maxGap, $"B: BattleStart {(tStartB - bothReadyB).TotalMilliseconds:F0} ms after both ready (limit {maxGap.TotalMilliseconds:F0})");
            Expect(startA.RoomId == reA.RoomId, "BattleStart room id mismatch");
            Expect(startA.MapW == 120 && startA.MapH == 60, $"map {startA.MapW}x{startA.MapH}");
            Expect(startA.TickMs > 0, "tickMs 0");
            Expect(startB.Seed == startA.Seed, "seeds differ");

            var wait = TimeSpan.FromMilliseconds(startA.StartInMs + 5000);
            var snapA = await logA2.WaitAsync(MsgId.S2C_BattleSnapshot, b => BattleSnapshotMsg.Decode(b), wait, s => s.Phase == RoomPhase.Running);
            var snapB = await logB2.WaitAsync(MsgId.S2C_BattleSnapshot, b => BattleSnapshotMsg.Decode(b), wait, s => s.Phase == RoomPhase.Running);
            Expect(snapA.Units.Count(u => u.Type == UnitType.Hero) == 2, $"heroes {snapA.Units.Count(u => u.Type == UnitType.Hero)}");
            Expect(snapA.Units.Count(u => u.Type == UnitType.Base) == 2, $"bases {snapA.Units.Count(u => u.Type == UnitType.Base)}");
            Expect(snapA.HeroOfSlot(A.MySlot) != null && snapB.HeroOfSlot(B.MySlot) != null, "own hero missing");
            Expect(snapA.HeroOfSlot(A.MySlot)!.Value.Team == A.MyTeam, "hero team != my team");
            Expect(A.State == ClientState.InBattle && B.State == ClientState.InBattle, $"states {A.State}/{B.State}");
        });

        await Case("input_moves_hero", async () =>
        {
            Require(battleUp, "battle not running");
            await Task.Delay(300);
            var before = A.MyHero ?? throw new Exception("no hero in snapshot");
            float targetX = ProtocolConstants.MapWidth / 2, targetY = ProtocolConstants.MapHeight / 2;
            A.Move(targetX, targetY);
            await Task.Delay(2000);
            var after = A.MyHero ?? throw new Exception("no hero in snapshot after move");
            float dBefore = MathF.Abs(before.X - targetX), dAfter = MathF.Abs(after.X - targetX);
            Expect(dAfter < dBefore - 1f, $"hero x {before.X:F1} -> {after.X:F1} (target {targetX}) did not approach");
            A.Stop();
        }, dependsOn: battleUp);

        await Case("reconnect_restores_battle", async () =>
        {
            Require(battleUp, "battle not running");
            uint roomId = A.RoomId;
            byte slotA = A.MySlot;
            logB2.Clear();
            logA2.Clear();
            var lost = new TaskCompletionSource<string>(TaskCreationOptions.RunContinuationsAsynchronously);
            A.ConnectionLost += r => lost.TrySetResult(r);
            A.HardDrop();
            await lost.Task.WaitAsync(Short);
            Expect(A.State == ClientState.Disconnected, $"A state after drop {A.State}");

            var off = await logB2.WaitAsync(MsgId.S2C_RoomPlayerStatus, b => RoomPlayerStatusMsg.Decode(b), Short, m => m.Slot == slotA && !m.Connected);
            Expect(off.RoomId == roomId, "status room id mismatch");

            await Task.Delay(1500);   // stay away a moment; the battle keeps running
            // With --alt-port the first reconnect attempt goes through the alternate gateway.
            var rr = await A.ReconnectAsync();
            int usedPort = A.CurrentPort;
            Console.WriteLine($"        reconnected via port {usedPort}{(usedPort != A.Options.Port ? " (alternate gateway)" : " (primary)")}");
            if (altPort > 0) Expect(usedPort == altPort, $"reconnect used port {usedPort}, expected alternate {altPort}");
            Expect(rr.Result == Result.Ok, $"reconnect -> {rr}");
            Expect(rr.State == PlayerState.InBattle, $"restored state {rr.State}");
            Expect(rr.RoomId == roomId, $"restored room {rr.RoomId} != {roomId}");

            var re = await logA2.WaitAsync(MsgId.S2C_RoomEnter, b => RoomEnterMsg.Decode(b), Short);
            Expect(re.RoomId == roomId && re.YourSlot == slotA && re.Phase == RoomPhase.Running, $"RoomEnter after reconnect: {re}");
            var bs = await logA2.WaitAsync(MsgId.S2C_BattleStart, b => BattleStartMsg.Decode(b), Short);
            Expect(bs.RoomId == roomId, "BattleStart room mismatch");
            var snap = await logA2.WaitAsync(MsgId.S2C_BattleSnapshot, b => BattleSnapshotMsg.Decode(b), Short);
            Expect(snap.Phase == RoomPhase.Running && snap.HeroOfSlot(slotA) != null, "snapshot missing my hero");
            Expect(A.State == ClientState.InBattle, $"A state {A.State}");

            var on = await logB2.WaitAsync(MsgId.S2C_RoomPlayerStatus, b => RoomPlayerStatusMsg.Decode(b), Short, m => m.Slot == slotA && m.Connected);
            Expect(on.RoomId == roomId, "status(on) room id mismatch");
        }, dependsOn: battleUp);

        await Case("reconnect_bad_token", async () =>
        {
            await using var c = NewClient("badtok");
            var lr = await c.LoginAsync($"sc_tok_{stamp}", pass);
            Expect(lr.Result == Result.Ok, $"login {lr.Result}");
            await c.DisconnectAsync();
            var rr = await c.ReconnectAsync(lr.AccountId, "00000000000000000000000000000000");
            Expect(rr.Result == Result.InvalidToken, $"result {rr.Result}");
            Expect(c.State == ClientState.Connected, $"state {c.State}");
            // the right token must still work
            await c.DisconnectAsync();
            var ok = await c.ReconnectAsync(lr.AccountId, lr.SessionToken);
            Expect(ok.Result == Result.Ok && ok.State == PlayerState.Lobby, $"good token -> {ok}");
        });

        await Case("leave_room_returns_to_lobby", async () =>
        {
            Require(battleUp, "battle not running");
            if (longRun) { Skip("skipped because --long needs both players in the battle"); return; }
            uint roomId = A.RoomId;
            var left = await A.LeaveRoomAsync();
            Expect(left.Result == Result.Ok, $"RoomLeft result {left.Result}");
            Expect(left.RoomId == roomId && roomId != 0, $"RoomLeft room {left.RoomId} != {roomId}");
            Expect(A.State == ClientState.Lobby && A.Room == null && A.RoomId == 0, $"A state {A.State} room {A.RoomId}");
            // frames of the old room still in flight (latency mode) must not flip us back
            await Task.Delay(300 + latencyMs);
            Expect(A.State == ClientState.Lobby, $"A state after late frames {A.State}");
            // leaving again is InvalidState (not in a room)
            var again = await A.LeaveRoomAsync();
            Expect(again.Result == Result.InvalidState, $"second LeaveRoom -> {again.Result}");
            var mr = await A.MatchAsync(2);
            Expect(mr.Result == Result.Ok && mr.State == PlayerState.Matching, $"match after leave -> {mr}");
            var cr = await A.CancelMatchAsync();
            Expect(cr.Result == Result.Ok, $"cancel -> {cr}");
            // B is still in the battle and still receives snapshots
            logB2.Clear();
            var snap = await logB2.WaitAsync(MsgId.S2C_BattleSnapshot, b => BattleSnapshotMsg.Decode(b), Short);
            Expect(snap.Phase == RoomPhase.Running, "B's battle stopped");
            var heroA = snap.Units.FirstOrDefault(u => u.Type == UnitType.Hero && u.Team != B.MyTeam);
            Expect(heroA.UnitId != 0 && heroA.OwnerDisconnected, "left player's hero is not flagged disconnected");
        }, dependsOn: battleUp);

        await Case("ready_timeout_starts_anyway", async () =>
        {
            if (readyTimeoutSec <= 0) { Skip("pass --ready-timeout <sec> (server started with the same ready_timeout_sec)"); return; }
            await using var c = NewClient("RT_C", autoReady: false);
            await using var d = NewClient("RT_D", autoReady: false);
            var logC = new FrameLog(c);
            var logD = new FrameLog(d);
            var lc = await c.LoginAsync($"sc_rtC_{stamp}", pass);
            var ld = await d.LoginAsync($"sc_rtD_{stamp}", pass);
            Expect(lc.Result == Result.Ok && ld.Result == Result.Ok, $"logins {lc.Result}/{ld.Result}");
            var mc = await c.MatchAsync(2);
            var md = await d.MatchAsync(2);
            Expect(mc.Result == Result.Ok && md.Result == Result.Ok, $"match {mc.Result}/{md.Result}");
            var (reC, tEnterC) = await logC.WaitWithTimeAsync(MsgId.S2C_RoomEnter, b => RoomEnterMsg.Decode(b), Short);
            var reD = await logD.WaitAsync(MsgId.S2C_RoomEnter, b => RoomEnterMsg.Decode(b), Short);
            Expect(reC.RoomId == reD.RoomId && reC.Phase == RoomPhase.Waiting, $"room {reC.RoomId}/{reD.RoomId} phase {reC.Phase}");
            Expect(!c.MyReady && !d.MyReady, "clients became ready without sending ReadyReq");
            // nobody sends ReadyReq: the server must start after ready_timeout_sec anyway
            var limit = TimeSpan.FromSeconds(readyTimeoutSec + 3) + slack;
            var (bsC, tStartC) = await logC.WaitWithTimeAsync(MsgId.S2C_BattleStart, b => BattleStartMsg.Decode(b), limit);
            var bsD = await logD.WaitAsync(MsgId.S2C_BattleStart, b => BattleStartMsg.Decode(b), Short);
            Expect(bsC.RoomId == reC.RoomId && bsD.RoomId == reC.RoomId, "BattleStart room id mismatch");
            var waited = tStartC - tEnterC;
            Expect(waited >= TimeSpan.FromSeconds(Math.Max(0, readyTimeoutSec - 1)), $"BattleStart came after only {waited.TotalSeconds:F1}s without any ReadyReq (ready_timeout_sec={readyTimeoutSec})");
            Console.WriteLine($"        BattleStart {waited.TotalSeconds:F1}s after RoomEnter without ready-up (limit {limit.TotalSeconds:F0}s)");
            var snap = await logC.WaitAsync(MsgId.S2C_BattleSnapshot, b => BattleSnapshotMsg.Decode(b), TimeSpan.FromMilliseconds(bsC.StartInMs + 5000) + slack, m => m.Phase == RoomPhase.Running);
            Expect(snap.Units.Count(u => u.Type == UnitType.Hero) == 2, "running snapshot without 2 heroes");
            Expect((await c.LeaveRoomAsync()).Result == Result.Ok, "C LeaveRoom not Ok");
            Expect((await d.LeaveRoomAsync()).Result == Result.Ok, "D LeaveRoom not Ok");
        });

        await Case("battle_ends_by_timeout_or_base", async () =>
        {
            Require(battleUp, "battle not running");
            if (!longRun) { Skip("pass --long to run (waits up to --scenario-battle-timeout seconds)"); return; }
            var endA = new TaskCompletionSource<BattleEndMsg>(TaskCreationOptions.RunContinuationsAsynchronously);
            var endB = new TaskCompletionSource<BattleEndMsg>(TaskCreationOptions.RunContinuationsAsynchronously);
            A.BattleEnded += m => endA.TrySetResult(m);
            B.BattleEnded += m => endB.TrySetResult(m);
            using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(battleTimeout));
            var ai = Task.Run(async () =>
            {
                while (!cts.IsCancellationRequested && !endA.Task.IsCompleted)
                {
                    if (A.State == ClientState.InBattle) BotsCommand.AiStep(A);
                    if (B.State == ClientState.InBattle) BotsCommand.AiStep(B);
                    await Task.Delay(500, cts.Token).ContinueWith(_ => { });
                }
            });
            var ea = await endA.Task.WaitAsync(cts.Token);
            var eb = await endB.Task.WaitAsync(TimeSpan.FromSeconds(10));
            Expect(ea.RoomId == eb.RoomId, "end room ids differ");
            Expect(ea.Reason == BattleEndReason.BaseDestroyed || ea.Reason == BattleEndReason.TimeLimit, $"reason {ea.Reason}");
            Expect(ea.Players.Count == 2, $"players {ea.Players.Count}");
            Expect(A.State == ClientState.Lobby && B.State == ClientState.Lobby, $"states after end {A.State}/{B.State}");
            Console.WriteLine($"        {ea}");
            await ai;
        }, dependsOn: battleUp);

        await A.DisposeAsync();
        await B.DisposeAsync();

        // ------------------------------------------------------------ player portal
        await PortalScenario.Run(o, stamp, NewClient, (name, body) => Case(name, body));

        Console.WriteLine($"== {_pass} passed, {_fail} failed, {_skip} skipped ==");
        return _fail == 0 ? 0 : 1;
    }

    // ------------------------------------------------------------ helpers

    private sealed class SkipException : Exception { public SkipException(string m) : base(m) { } }

    internal static void Expect(bool cond, string what)
    {
        if (!cond) throw new Exception(what);
    }

    private static void Require(bool cond, string what)
    {
        if (!cond) throw new SkipException(what);
    }

    internal static void Skip(string why) => throw new SkipException(why);

    private static async Task<bool> Case(string name, Func<Task> body, bool dependsOn = true)
    {
        var sw = System.Diagnostics.Stopwatch.StartNew();
        if (!dependsOn)
        {
            _skip++;
            Console.WriteLine($"  [SKIP] {name}  -- dependency failed");
            return false;
        }
        try
        {
            await body();
            _pass++;
            Console.WriteLine($"  [PASS] {name}  ({sw.ElapsedMilliseconds} ms)");
            return true;
        }
        catch (SkipException e)
        {
            _skip++;
            Console.WriteLine($"  [SKIP] {name}  -- {e.Message}");
            return false;
        }
        catch (Exception e)
        {
            _fail++;
            Console.WriteLine($"  [FAIL] {name}  -- {e.GetBaseException().Message}  ({sw.ElapsedMilliseconds} ms)");
            if (SimpleLog.Enabled(LogLevel.Debug)) Console.WriteLine(e);
            return false;
        }
    }
}
