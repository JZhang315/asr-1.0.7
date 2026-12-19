using System.Text.Json;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

public static partial class AcceptanceTests
{
    // AT-006 City admission
    private static async Task AT006(TestContext ctx)
    {
        // No character → NO_CHARACTER
        var a = await ctx.NewUserAsync("adm", model: null);
        Check.Err(await a.EnterCityAsync("city_b", ctx.Ct), "NO_CHARACTER", "enterCity without character");
        Check.Ok(await a.SelectCharacterAsync("m1", ctx.Ct));
        Check.Err(await a.EnterCityAsync("city_nope", ctx.Ct), "CITY_NOT_FOUND", "enterCity unknown city");

        // Level restriction (city_a minLevel 3)
        var cities = (await a.CallAsync("listCities", null, null, ctx.Ct)).Arr("cities").ToList();
        var cityA = cities.FirstOrDefault(c => c.Str("id") == "city_a");
        Check.That(cityA.ValueKind == JsonValueKind.Object, "listCities lacks city_a");
        Check.Equal(3L, cityA.Long("minLevel") ?? -1, "city_a.minLevel");
        Check.Err(await a.EnterCityAsync("city_a", ctx.Ct), "LEVEL_TOO_LOW", "level-0 user enters city_a");
        ctx.RequireDev();
        var g = Check.Ok(await a.RequestAsync("devGrantExp", new { exp = 900 }, null, ctx.Ct), "devGrantExp 900");
        Check.That((g.Long("profile.level") ?? 0) >= 3, $"level after +900 EXP is {g.Long("profile.level")} (formula floor(sqrt(exp/100)) → 3)");
        Check.Ok(await a.EnterCityAsync("city_a", ctx.Ct), "enterCity city_a at level 3");
        Check.Err(await a.EnterCityAsync("city_b", ctx.Ct), "ALREADY_IN_CITY", "enterCity while in a city");
        Check.Ok(await a.RequestAsync("leaveCity", null, null, ctx.Ct));

        // Capacity restriction (city_t capacity 2)
        cities = (await a.CallAsync("listCities", null, null, ctx.Ct)).Arr("cities").ToList();
        var cityT = cities.FirstOrDefault(c => c.Str("id") == "city_t");
        Check.That(cityT.ValueKind == JsonValueKind.Object, "listCities lacks city_t");
        int cap = (int)(cityT.Long("capacity") ?? 0), users = (int)(cityT.Long("users") ?? 0);
        int need = cap - users;
        if (users > 0) ctx.Note($"city_t already had {users}/{cap} users before the test");
        if (need > 10) throw new SkipException($"city_t capacity {cap} too large for the capacity test");
        var fillers = new List<GameClient>();
        for (int i = 0; i < need; i++)
            fillers.Add(await ctx.NewUserAsync($"full{i}", "m1", "city_t"));
        var extra = await ctx.NewUserAsync("fullx", "f1");
        Check.Err(await extra.EnterCityAsync("city_t", ctx.Ct), "CITY_FULL", $"user #{cap + 1} enters city_t (capacity {cap})");
        if (fillers.Count > 0)
        {
            Check.Ok(await fillers[0].RequestAsync("leaveCity", null, null, ctx.Ct), "filler leaveCity");
            Check.Ok(await extra.EnterCityAsync("city_t", ctx.Ct), "enterCity after a slot was freed");
        }
    }

    // AT-007 Movement synchronization
    private static async Task AT007(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("mv1", "m1", "city_b", (210, 210));
        var b = await ctx.NewUserAsync("mv2", "f1", "city_b", (212, 212));
        long aPid = Check.NotNull(a.PlayerId, "a.playerId");
        await b.WaitForAsync(() => b.Players.ContainsKey(aPid), ctx.EventTimeout, "b knows a (enterCity players / spawn)", ctx.Ct);
        await b.WaitForAsync(() => b.Players.TryGetValue(aPid, out var p) && p.DistanceTo(210, 210) < 1.0,
            ctx.EventTimeout, "b sees a at its teleport position", ctx.Ct);
        // The teleport itself makes the server send `a` one correction (snap to the new position). It can arrive after b
        // already sees a – wait for it, otherwise it is counted as a correction during the walk below.
        await a.WaitForAsync(() => a.LastCorrection is { } lc && Math.Abs(lc.X - 210) < 1 && Math.Abs(lc.Z - 210) < 1,
            ctx.EventTimeout, "a receives the teleport correction", ctx.Ct);

        long corr0 = a.Counters.Corrections;
        var sw = System.Diagnostics.Stopwatch.StartNew();
        await a.WalkToAsync(222, 210, speed: 5.0, hz: 10, ct: ctx.Ct);
        await b.WaitForAsync(() => b.Players.TryGetValue(aPid, out var p) && p.DistanceTo(222, 210) < 1.0,
            TimeSpan.FromSeconds(5), "b sees a's walk end position (222,210) via SNAPSHOT", ctx.Ct);
        ctx.Note($"walk 12 m + sync visible after {sw.ElapsedMilliseconds} ms, moves sent={a.Connection?.Counters.MovesSent}, b snapshot updates for a={b.Players[aPid].SnapshotUpdates}");
        Check.Equal(corr0, a.Counters.Corrections, "corrections during legal walk");
        await Task.Delay(300, ctx.Ct);
        ctx.Soft(a.Connection!.LastAckInputSeq >= a.Connection.LastMoveSeq,
            $"ackInputSeq {a.Connection.LastAckInputSeq} < last MOVE seq {a.Connection.LastMoveSeq}");

        // Teleport-sized jump without devTeleport → server rejects and sends a correction.
        a.Move(222, a.Y, 360, 0, Anim.Run, true);
        await a.WaitForAsync(() => a.Counters.Corrections > corr0, TimeSpan.FromSeconds(5), "correction after illegal 150 m jump", ctx.Ct);
        var c = a.LastCorrection!.Value;
        Check.That(Math.Abs(c.X - 222) < 3 && Math.Abs(c.Z - 210) < 3,
            $"correction should snap back near (222,210), got ({c.X:0.0},{c.Z:0.0})");
        await Task.Delay(500, ctx.Ct);
        Check.That(b.Players[aPid].DistanceTo(222, 210) < 3,
            $"observer sees a at ({b.Players[aPid].X:0.0},{b.Players[aPid].Z:0.0}) – illegal jump leaked");
    }

    // AT-008 Interaction area: public chat
    private static async Task AT008(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("ch1", "m1", "city_b", World.Plaza);
        var b = await ctx.NewUserAsync("ch2", "f1", "city_b", (World.Plaza.x + 2, World.Plaza.z));
        var w = await a.CallAsync("whereAmI", null, null, ctx.Ct);
        Check.Equal("b_plaza", w.Str("zoneId"), "whereAmI.zoneId");
        Check.Equal(true, w.Bool("interaction"), "whereAmI.interaction");

        var text = $"hello plaza {Guid.NewGuid():N}";
        long mark = b.EventMark;
        Check.Ok(await a.ChatAsync("public", text, ct: ctx.Ct), "public chat in plaza");
        var ev = await b.WaitEventAsync("chat", e => e.Str("text") == text, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal("public", ev.Str("channel"), "chat.channel");
        Check.Equal(a.UserId, ev.Long("fromUserId") ?? 0, "chat.fromUserId");

        var pm = $"psst {Guid.NewGuid():N}";
        mark = b.EventMark;
        Check.Ok(await a.ChatAsync("private", pm, b.UserId, ct: ctx.Ct), "private chat");
        var pev = await b.WaitEventAsync("chat", e => e.Str("text") == pm, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal("private", pev.Str("channel"), "private chat.channel");
    }

    // AT-009 Non-interaction area
    private static async Task AT009(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("nc1", "m1", "city_b", World.Highway);
        var b = await ctx.NewUserAsync("nc2", "f1", "city_b", World.Plaza);
        var w = await a.CallAsync("whereAmI", null, null, ctx.Ct);
        Check.Equal("b_highway", w.Str("zoneId"), "whereAmI.zoneId on highway");
        Check.Equal(false, w.Bool("interaction"), "whereAmI.interaction on highway");
        Check.Err(await a.ChatAsync("public", "can anyone hear me", ct: ctx.Ct), "CHAT_DISABLED", "public chat on highway");
        Check.Err(await a.ChatAsync("private", "pm from highway", b.UserId, ct: ctx.Ct), "CHAT_DISABLED", "private chat from highway");
        Check.ErrAny(await b.ChatAsync("private", "pm to highway", a.UserId, ct: ctx.Ct), "private chat to a user on the highway",
            "TARGET_UNAVAILABLE", "CHAT_DISABLED");
        Check.Ok(await a.TeleportAsync(World.Plaza.x, World.Plaza.z + 3, ctx.Ct));
        Check.Ok(await a.ChatAsync("public", "back in the plaza", ct: ctx.Ct), "public chat after returning to the plaza");
    }

    // AT-021 Map status
    private static async Task AT021(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("map1", "m1", "city_b", World.Plaza);
        var map0 = Check.Ok(await a.RequestAsync("mapStatus", new { cityId = "city_b" }, null, ctx.Ct)).Get("map");
        var m0 = Check.NotNull(map0, "mapStatus.map");
        Check.Equal("city_b", m0.Str("city.id"), "map.city.id");
        Check.That((m0.Long("city.users") ?? 0) >= 1, "map.city.users should count us");
        var zones = m0.Arr("zones").ToList();
        Check.That(zones.Any(z => z.Str("id") == "b_plaza" && z.Bool("interaction") == true), "zones lack interactive b_plaza");
        Check.That(zones.Any(z => z.Str("id") == "b_highway" && z.Bool("interaction") == false), "zones lack non-interactive b_highway");
        Check.That(m0.Arr("roads").Any(), "map has no roads");
        var facs = m0.Arr("facilities").ToList();
        Check.That(facs.Any(f => f.Str("id") == "b_tennis" && f.Str("parent") == "b_sports"), "b_tennis should be an L3 child of b_sports");
        var rest = facs.FirstOrDefault(f => f.Str("id") == "b_restaurant");
        Check.That(rest.ValueKind == JsonValueKind.Object && rest.Arr("sections").Count() == 4, "b_restaurant should list 4 eating-room sections");
        long occ0 = Occupancy(m0, "b_photo");
        ctx.Note($"b_photo occupancy before: {occ0}");

        Check.Ok(await a.RequestAsync("mapSubscribe", new { on = true }, null, ctx.Ct), "mapSubscribe on");
        long mark = a.EventMark;
        var b = await ctx.NewUserAsync("map2", "f1", "city_b");
        await ctx.EnterFacilityAsync(b, "b_photo");

        var m1 = Check.Ok(await a.RequestAsync("mapStatus", new { cityId = "city_b" }, null, ctx.Ct)).Get("map")!.Value;
        long occ1 = Occupancy(m1, "b_photo");
        Check.That(occ1 >= occ0 + 1, $"b_photo occupancy did not increase after entry ({occ0} → {occ1})");
        ctx.Soft(occ1 == occ0 + 1, $"b_photo occupancy {occ0} → {occ1} (expected +1; other users active?)");

        var upd = await a.WaitEventAsync("mapUpdate",
            e => e.Arr("facilities").Any(f => f.Str("id") == "b_photo" && f.Long("occupancy") >= occ0 + 1),
            TimeSpan.FromSeconds(15), mark, ctx.Ct);
        ctx.Note($"mapUpdate received: {Json.Compact(upd, 160)}");

        Check.Ok(await b.RequestAsync("leaveFacility", null, null, ctx.Ct));
        var m2 = Check.Ok(await a.RequestAsync("mapStatus", new { cityId = "city_b" }, null, ctx.Ct)).Get("map")!.Value;
        Check.Equal(occ1 - 1, Occupancy(m2, "b_photo"), "b_photo occupancy after leaveFacility");

        // Any city's map can be requested when not in a city.
        Check.Ok(await b.RequestAsync("leaveCity", null, null, ctx.Ct));
        var ma = Check.Ok(await b.RequestAsync("mapStatus", new { cityId = "city_a" }, null, ctx.Ct)).Get("map")!.Value;
        Check.Equal(3L, ma.Long("city.minLevel") ?? -1, "city_a map minLevel");
    }

    private static long Occupancy(JsonElement map, string facilityId) =>
        map.Arr("facilities").Where(f => f.Str("id") == facilityId).Select(f => f.Long("occupancy") ?? -1).FirstOrDefault(-1);
}
