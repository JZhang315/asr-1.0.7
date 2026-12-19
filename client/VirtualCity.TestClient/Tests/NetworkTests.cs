using System.Diagnostics;
using System.Security.Authentication;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;
using VirtualCity.TestClient.NetSim;

namespace VirtualCity.TestClient.Tests;

public static partial class AcceptanceTests
{
    // AT-022 Disconnection & session recovery
    private static async Task AT022(TestContext ctx)
    {
        var a = await ctx.NewUserAsync("dcA", "m1", "city_b");
        await ctx.EnterFacilityAsync(a, "b_photo");
        var b = await ctx.NewUserAsync("dcB", "f1", "city_b", (75, 205)); // just outside the studio, near a
        long aPid = Check.NotNull(a.PlayerId, "a.playerId");
        await b.WaitForAsync(() => b.Players.ContainsKey(aPid), ctx.EventTimeout, "b knows a", ctx.Ct);
        string oldToken = a.ResumeToken!;

        a.HoldReconnects = true;
        var sw = Stopwatch.StartNew();
        a.DropConnection();
        await b.WaitForAsync(() => b.Players.TryGetValue(aPid, out var p) && p.LinkDead, TimeSpan.FromSeconds(15),
            "observer sees link-dead bit (state bit1) for the dropped player", ctx.Ct);
        ctx.Note($"link-dead visible to observer after {sw.ElapsedMilliseconds} ms");

        a.HoldReconnects = false;
        await a.WaitForAsync(() => a.IsConnected && !a.IsReconnecting && a.Counters.ReconnectSucceeded > 0,
            TimeSpan.FromSeconds(20), "automatic reconnect + resume", ctx.Ct);
        var resume = Check.NotNull(a.LastResume, "resume response");
        Check.Equal(true, resume.Bool("restored"), "resume.restored within grace period");
        Check.Equal("city_b", resume.Str("state.cityId"), "resume state.cityId");
        Check.Equal("b_photo", resume.Str("state.facilityId"), "resume state.facilityId");
        Check.Equal(aPid, resume.Long("state.playerId") ?? -1, "resume state.playerId (same in-world entity)");
        Check.That(a.ResumeToken != null && a.ResumeToken != oldToken, "resumeToken must rotate on resume");
        ctx.Note($"reconnected+resumed after {sw.ElapsedMilliseconds} ms total");

        await b.WaitForAsync(() => b.Players.TryGetValue(aPid, out var p) && !p.LinkDead, TimeSpan.FromSeconds(10),
            "observer sees link-dead bit cleared after resume", ctx.Ct);
        Check.Ok(await a.ChatAsync("public", "I'm back", ct: ctx.Ct), "chat after resume");

        // The rotated-out token must not work any more.
        var probe = await ctx.ConnectAsync("dcProbe", autoReconnect: false);
        Check.Err(await probe.RequestAsync("resume", new { resumeToken = oldToken }, null, ctx.Ct), "RESUME_INVALID", "resume with the old (rotated) token");
        Check.Err(await probe.RequestAsync("resume", new { resumeToken = new string('0', 64) }, null, ctx.Ct), "RESUME_INVALID", "resume with a bogus token");
    }

    // AT-027 Reconnection after a link stall (client link-dead detection)
    private static async Task AT027(TestContext ctx)
    {
        ctx.RequireDev();
        var common = ctx.Settings.Common;
        var proxy = common.StartProxy(NetProfile.None, interrupts: false, log: null);
        ctx.Track(proxy);
        var conn = common.Via(proxy, "stall");
        var a = await ctx.NewUserAsync("stl", "m1", "city_b", conn: conn);
        await ctx.EnterFacilityAsync(a, "b_restaurant");
        string room = await FreeRoomAsync(ctx, a);
        Check.Ok(await a.RequestAsync("reserveRoom", new { facilityId = "b_restaurant", roomId = room, durationMin = 2, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "reserveRoom");
        try
        {
            var sw = Stopwatch.StartNew();
            proxy.SetStalled(true);
            await a.WaitForAsync(() => a.Counters.LinkDeadDetections > 0, TimeSpan.FromSeconds(20),
                "client link-dead detection (no frames for 10 s)", ctx.Ct);
            ctx.Note($"link-dead detected after {sw.ElapsedMilliseconds} ms of stall");
            proxy.DropAll(); // the stalled TCP connection is useless now
            proxy.SetStalled(false);
            await a.WaitForAsync(() => a.IsConnected && !a.IsReconnecting && a.Counters.ReconnectSucceeded > 0,
                TimeSpan.FromSeconds(30), "reconnect + resume after the stall", ctx.Ct);
            ctx.Note($"recovered after {sw.ElapsedMilliseconds} ms, attempts={a.Counters.ReconnectAttempts}");
            var res = Check.NotNull(a.LastResume, "resume response");
            Check.Equal(true, res.Bool("restored"), "restored");
            Check.Equal("b_restaurant", res.Str("state.facilityId"), "facility kept");
            Check.That(res.Arr("state.reservations").Any(r => r.Str("roomId") == room), $"reservation {room} not reconciled in resume state");
            Check.That(res.Arr("state.roomIds").Any(r => r.GetString() is { } s && s.EndsWith(room, StringComparison.Ordinal)),
                $"state.roomIds lacks {room}");
            Check.Ok(await a.RequestAsync("whereAmI", null, null, ctx.Ct), "request after recovery");
        }
        finally
        {
            proxy.SetStalled(false);
            try { await a.RequestAsync("releaseRoom", new { roomId = room }, TimeSpan.FromSeconds(5)); } catch { /* cleanup */ }
        }
    }

    // AT-025 TLS
    private static async Task AT025(TestContext ctx)
    {
        var common = ctx.Settings.Common;
        if (common.Tls.Insecure) ctx.Note("WARN --insecure was given; the 'valid connection' check below does not prove validation");
        if (common.Tls.CaFile == null) ctx.Note("no --ca given: validating against the OS trust store");

        // 1) Valid connection
        var ok = await GameConnection.ConnectAsync(common.Direct("tls-ok"), ctx.Ct);
        await using (ok)
        {
            Check.That(ok.Protocol is SslProtocols.Tls13 or SslProtocols.Tls12, $"negotiated {ok.Protocol}");
            ctx.Soft(ok.Protocol == SslProtocols.Tls13, $"negotiated {ok.Protocol} (TLS 1.3 recommended)");
            ctx.Note($"valid: {ok.Protocol} {ok.CipherSuite}, handshake {ok.HandshakeTime.TotalMilliseconds:0} ms");
            Check.Ok(await ok.SendRequestAsync("hello", new { protocol = 1, client = "AT-025" }, null, ctx.Ct), "hello over TLS");
        }

        var strict = common.Tls with { Insecure = false };

        // 2) Wrong expected host name
        await ExpectTlsFailure(ctx, "wrong host name", Mutate(common.Direct("tls-name"), strict with { Sni = "wrong-host.invalid" }));

        // 3) Untrusted CA (fresh self-signed root as the only trust anchor)
        using var rogue = CertUtil.CreateSelfSignedCa("Rogue Test Root");
        var tmp = Path.Combine(Path.GetTempPath(), $"vc-rogue-ca-{Guid.NewGuid():N}.crt");
        await File.WriteAllTextAsync(tmp, CertUtil.ToPem(rogue), ctx.Ct);
        try
        {
            await ExpectTlsFailure(ctx, "untrusted CA", Mutate(common.Direct("tls-ca"), strict with { CaFile = tmp }));
        }
        finally
        {
            try { File.Delete(tmp); } catch { /* ignore */ }
        }

        // 4) Informational: does the server accept TLS 1.2 only clients?
        try
        {
            var t12 = await GameConnection.ConnectAsync(Mutate(common.Direct("tls12"), strict with { ForceProtocols = SslProtocols.Tls12 }), ctx.Ct);
            await t12.DisposeAsync();
            ctx.Note("info: server accepts TLS 1.2 clients (allowed by SRS if configured)");
        }
        catch (Exception ex)
        {
            ctx.Note($"info: TLS 1.2-only client rejected ({ex.GetType().Name}) – server is TLS 1.3 only");
        }
    }

    private static ConnectionOptions Mutate(ConnectionOptions o, TlsSettings tls)
    {
        o.Tls = tls;
        o.ConnectTimeout = TimeSpan.FromSeconds(10);
        return o;
    }

    private static async Task ExpectTlsFailure(TestContext ctx, string what, ConnectionOptions o)
    {
        try
        {
            var c = await GameConnection.ConnectAsync(o, ctx.Ct);
            await c.DisposeAsync();
        }
        catch (TlsValidationException ex)
        {
            ctx.Note($"{what}: rejected – {ex.Message}");
            return;
        }
        catch (AuthenticationException ex)
        {
            ctx.Note($"{what}: rejected – {ex.Message}");
            return;
        }
        throw new CheckFailedException($"{what}: TLS connection was ACCEPTED but must be rejected");
    }

    // AT-026 3G simulation
    private static async Task AT026(TestContext ctx)
    {
        ctx.RequireDev();
        var profiles = new List<(NetProfile p, bool mandatory)> { (NetProfile.Normal, true), (NetProfile.Poor, true) };
        if (!ctx.Settings.SkipSevere) profiles.Add((NetProfile.Severe, false));
        var failures = new List<string>();
        foreach (var (prof, mandatory) in profiles)
        {
            try
            {
                var summary = await RunProfileAsync(ctx, prof);
                ctx.Note($"{prof.Name}: {summary}");
            }
            catch (Exception ex) when (ex is not OperationCanceledException || !ctx.Ct.IsCancellationRequested)
            {
                if (mandatory) failures.Add($"{prof.Name}: {ex.Message}");
                else ctx.Note($"WARN {prof.Name} (informational): {ex.Message}");
            }
        }
        if (failures.Count > 0) throw new CheckFailedException(string.Join(" | ", failures));
    }

    private static async Task<string> RunProfileAsync(TestContext ctx, NetProfile prof)
    {
        var common = ctx.Settings.Common;
        var proxy = common.StartProxy(prof, interrupts: false, log: null);
        ctx.Track(proxy);
        var slow = TimeSpan.FromSeconds(prof == NetProfile.Severe ? 60 : 30);
        ConnectionOptions Opts(string n)
        {
            var o = common.Via(proxy, n);
            o.ConnectTimeout = slow;
            o.RequestTimeout = slow;
            o.LinkDeadTimeout = TimeSpan.FromSeconds(prof == NetProfile.Severe ? 20 : 10);
            return o;
        }

        var t = new Dictionary<string, double>();
        var sw = Stopwatch.StartNew();
        var a = await ctx.ConnectAsync($"{prof.Name}A", Opts($"{prof.Name}A"));
        t["connect+tls+hello"] = sw.Elapsed.TotalMilliseconds;
        var u = ctx.NewUsername(prof.Name[..2]);
        sw.Restart(); Check.Ok(await a.RegisterAsync(u, TestContext.Password, "netsim", ctx.Ct)); t["register"] = sw.Elapsed.TotalMilliseconds;
        sw.Restart(); Check.Ok(await a.LoginAsync(u, TestContext.Password, ctx.Ct)); t["login"] = sw.Elapsed.TotalMilliseconds;
        sw.Restart(); Check.Ok(await a.SelectCharacterAsync("m1", ctx.Ct)); t["select"] = sw.Elapsed.TotalMilliseconds;
        sw.Restart(); Check.Ok(await a.EnterCityAsync("city_b", ctx.Ct)); t["enterCity"] = sw.Elapsed.TotalMilliseconds;
        Check.Ok(await a.TeleportAsync(190, 190, ctx.Ct));

        // Observer B also over the impaired link.
        var b = await ctx.NewUserAsync($"{prof.Name[..2]}B", "f1", "city_b", (192, 192), Opts($"{prof.Name}B"));
        long aPid = a.PlayerId!.Value;
        await b.WaitForAsync(() => b.Players.ContainsKey(aPid), slow, "observer knows A", ctx.Ct);

        string text = $"3g {prof.Name} {Guid.NewGuid():N}";
        long mark = b.EventMark;
        sw.Restart();
        Check.Ok(await a.ChatAsync("public", text, ct: ctx.Ct), "chat");
        await b.WaitEventAsync("chat", e => e.Str("text") == text, slow, mark, ctx.Ct);
        t["chat delivered"] = sw.Elapsed.TotalMilliseconds;

        await Task.Delay(300, ctx.Ct); // let the post-teleport correction (if any) arrive first
        long corrBefore = a.Counters.Corrections;
        sw.Restart();
        await a.WalkToAsync(198, 190, 4.0, 10, ctx.Ct);
        await b.WaitForAsync(() => b.Players.TryGetValue(aPid, out var p) && p.DistanceTo(198, 190) < 1.0, slow,
            "observer sees A's movement", ctx.Ct);
        t["walk 8m + visible"] = sw.Elapsed.TotalMilliseconds;

        await Task.Delay(TimeSpan.FromSeconds(prof == NetProfile.Severe ? 5 : 3), ctx.Ct); // collect some CPING samples
        var rtt = a.Rtt.Summary();
        return string.Join(", ", t.Select(kv => $"{kv.Key}={kv.Value:0}ms")) +
               $"; CPING p50={rtt.P50:0} p95={rtt.P95:0} max={rtt.Max:0} ms (n={rtt.Count}); corrections during walk={a.Counters.Corrections - corrBefore}; " +
               $"proxy loss events up/down={proxy.Stats.LossEventsUp}/{proxy.Stats.LossEventsDown}";
    }
}
