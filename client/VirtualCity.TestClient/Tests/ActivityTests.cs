using System.Text.Json;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

public static partial class AcceptanceTests
{
    // AT-013 Ice rink training
    private static async Task AT013(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("ice", "f1", "city_b");
        await ctx.EnterFacilityAsync(c, "b_icerink");
        var info = Check.Ok(await c.RequestAsync("activityInfo", new { facilityId = "b_icerink" }, null, ctx.Ct), "activityInfo");
        Check.Equal("ice_skating", info.Str("sport"), "activityInfo.sport");
        Check.That(info.Arr("skills").Any(s => s.GetString() == "basic"), "ice skating skills lack 'basic'");
        Check.That(info.Has("trainings.basic"), "ice skating trainings lack 'basic'");
        Check.That(info.Has("modes.pair_beginner"), "ice skating modes lack 'pair_beginner'");

        var sk0 = Check.Ok(await c.RequestAsync("skills", null, null, ctx.Ct));
        double before = sk0.Num("skills.ice_skating.basic") ?? 0;
        long exp0 = c.Profile?.Long("exp") ?? 0;

        var t1 = Check.Ok(await c.RequestAsync("train", new { facilityId = "b_icerink", training = "basic" }, null, ctx.Ct), "train basic");
        double gain = t1.Num("gains.basic") ?? 0;
        Check.That(gain > 0, $"train basic: gains.basic = {gain}");
        Check.That((t1.Num("skills.basic") ?? 0) > before, $"skills.basic did not increase ({before} → {t1.Num("skills.basic")})");
        Check.That((t1.Long("expGained") ?? 0) > 0, "train: expGained should be > 0");

        Check.Err(await c.RequestAsync("train", new { facilityId = "b_icerink", training = "basic" }, null, ctx.Ct), "COOLDOWN", "immediate re-train");
        Check.Err(await c.RequestAsync("train", new { facilityId = "b_icerink", training = "no_such_training" }, null, ctx.Ct), "TRAINING_NOT_FOUND", "unknown training");
        await Task.Delay(TimeSpan.FromSeconds(2.3), ctx.Ct);
        var t2 = Check.Ok(await c.RequestAsync("train", new { facilityId = "b_icerink", training = "speed" }, null, ctx.Ct), "train speed after cooldown");
        Check.That((t2.Num("gains.speed") ?? 0) > 0, "train speed: gains.speed should be > 0");

        var sk1 = Check.Ok(await c.RequestAsync("skills", null, null, ctx.Ct));
        Check.That((sk1.Num("skills.ice_skating.basic") ?? 0) > before, "skills op does not reflect the basic training");
        Check.That((sk1.Num("skills.ice_skating.speed") ?? 0) > 0, "skills op does not reflect the speed training");
        var prof = Check.Ok(await c.RequestAsync("getProfile", null, null, ctx.Ct));
        Check.That((prof.Long("profile.exp") ?? 0) > exp0, "profile.exp did not increase after training");
    }

    private sealed record MatchOutcome(long MatchId, JsonElement Found, Dictionary<GameClient, JsonElement> Results);

    /// <summary>After joinQueue: waits matchFound → ready → matchStarted → matchResult for all players.</summary>
    private static async Task<MatchOutcome> PlayMatchAsync(TestContext ctx, IReadOnlyList<GameClient> players,
        Dictionary<GameClient, long> marks, bool waitResult = true)
    {
        var to = ctx.Settings.MatchTimeout;
        long matchId = 0;
        JsonElement found = default;
        foreach (var p in players)
        {
            var ev = await p.WaitEventAsync(new[] { "matchFound", "matchCancelled" }, null, to, marks[p], ctx.Ct);
            if (ev.Ev == "matchCancelled") throw new CheckFailedException($"{p.Name}: matchCancelled {Json.Compact(ev.Data, 200)}");
            long id = ev.Data.Long("match.matchId") ?? throw new CheckFailedException("matchFound without match.matchId");
            if (matchId == 0) { matchId = id; found = ev.Data; }
            else Check.Equal(matchId, id, $"{p.Name}: matchId");
        }
        var inMatch = found.Arr("match.teams").SelectMany(t => t.EnumerateArray()).Select(m => m.Long("userId") ?? 0).ToHashSet();
        foreach (var p in players)
            Check.That(inMatch.Contains(p.UserId), $"matchFound teams lack {p.Name} (userId {p.UserId}): {Json.Compact(found, 300)}");

        foreach (var p in players)
            Check.Ok(await p.RequestAsync("ready", new { matchId }, null, ctx.Ct), $"{p.Name}: ready");
        foreach (var p in players)
        {
            var ev = await p.WaitEventAsync(new[] { "matchStarted", "matchCancelled" }, e => e.Long("matchId") == matchId, to, marks[p], ctx.Ct);
            if (ev.Ev == "matchCancelled") throw new CheckFailedException($"{p.Name}: matchCancelled {Json.Compact(ev.Data, 200)}");
        }
        var results = new Dictionary<GameClient, JsonElement>();
        if (waitResult)
        {
            double dur = found.Num("match.durationSec") ?? 8;
            var rto = TimeSpan.FromSeconds(dur) + to;
            foreach (var p in players)
                results[p] = await p.WaitEventAsync("matchResult", e => e.Long("matchId") == matchId, rto, marks[p], ctx.Ct);
        }
        return new MatchOutcome(matchId, found, results);
    }

    private static IEnumerable<long> ResultUserIds(JsonElement result) =>
        result.Arr("teams").SelectMany(t => t.Arr("players")).Select(p => p.Long("userId") ?? 0);

    // AT-014 Pair competition (ice rink)
    private static async Task AT014(TestContext ctx)
    {
        var a = await ctx.NewUserAsync("pairA", "m1", "city_b");
        var b = await ctx.NewUserAsync("pairB", "f1", "city_b");
        await ctx.EnterFacilityAsync(a, "b_icerink");
        await ctx.EnterFacilityAsync(b, "b_icerink");

        var dir = Check.Ok(await a.RequestAsync("players", new { facilityId = "b_icerink" }, null, ctx.Ct), "players directory");
        Check.That(dir.Arr("players").Any(p => p.Long("userId") == b.UserId), "partner not listed in the facility player directory");

        long bMark = b.EventMark, aMark = a.EventMark;
        var inv = Check.Ok(await a.RequestAsync("invite", new { facilityId = "b_icerink", userId = b.UserId, mode = "pair_beginner" }, null, ctx.Ct), "invite");
        var inviteId = Check.NotNull(inv.Get("inviteId"), "inviteId");
        var ie = await b.WaitEventAsync("invite", e => e.Get("inviteId")?.ToString() == inviteId.ToString(), ctx.EventTimeout, bMark, ctx.Ct);
        Check.Equal(a.UserId, ie.Long("fromUserId") ?? 0, "invite.fromUserId");

        var acc = Check.Ok(await b.RequestAsync("respondInvite", new { inviteId, accept = true }, null, ctx.Ct), "respondInvite accept");
        var party = Check.NotNull(acc.Get("party"), "respondInvite.party");
        Check.Equal(2, party.Arr("members").Count(), "party members");
        var ir = await a.WaitEventAsync("inviteResponse", e => e.Get("inviteId")?.ToString() == inviteId.ToString(), ctx.EventTimeout, aMark, ctx.Ct);
        Check.Equal(true, ir.Bool("accepted"), "inviteResponse.accepted");

        // Waiting-room chat
        string roomId = party.Str("roomId") ?? $"party:{party.Long("partyId")}";
        string text = $"ready to skate {Guid.NewGuid():N}";
        bMark = b.EventMark;
        Check.Ok(await a.ChatAsync("room", text, roomId: roomId, ct: ctx.Ct), $"waiting-room chat {roomId}");
        await b.WaitEventAsync("chat", e => e.Str("text") == text, ctx.EventTimeout, bMark, ctx.Ct);

        Check.Err(await b.RequestAsync("joinQueue", new { facilityId = "b_icerink", mode = "pair_beginner" }, null, ctx.Ct), "NOT_PARTY_LEADER", "non-leader joinQueue");
        var marks = new Dictionary<GameClient, long> { [a] = a.EventMark, [b] = b.EventMark };
        var q = Check.Ok(await a.RequestAsync("joinQueue", new { facilityId = "b_icerink", mode = "pair_beginner" }, null, ctx.Ct), "joinQueue pair_beginner");
        ctx.Soft(q.Bool("queued") == true, "joinQueue.queued != true");

        var m = await PlayMatchAsync(ctx, new[] { a, b }, marks);
        var ra = m.Results[a];
        var ids = ResultUserIds(ra).ToHashSet();
        Check.That(ids.Contains(a.UserId) && ids.Contains(b.UserId), $"matchResult lacks a participant: {Json.Compact(ra, 300)}");
        Check.Equal("ice_skating", ra.Str("sport"), "matchResult.sport");
        ctx.Soft(ra.Has("judges") || ra.Has("score") || ra.Arr("teams").Any(t => t.Has("score")), "judged result lacks judges/score");
        ctx.Note($"pair result: {Json.Compact(ra, 300)}");
    }

    // AT-015 Sports facility entry
    private static async Task AT015(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("spf", "m2", "city_b");
        var f = await ctx.EnterFacilityAsync(c, "b_tennis");
        Check.Equal("b_tennis", f.Str("facility.id"), "facility.id");
        Check.Equal("b_sports", f.Str("facility.parent"), "facility.parent");
        var info = Check.Ok(await c.RequestAsync("activityInfo", new { facilityId = "b_tennis" }, null, ctx.Ct), "activityInfo tennis");
        Check.Equal("tennis", info.Str("sport"), "tennis sport");
        Check.That(info.Has("modes.singles") && info.Has("modes.doubles"), "tennis modes singles/doubles missing");

        var (bx, bz) = await ctx.EntranceAsync(c, "b_boxing");
        Check.Ok(await c.TeleportAsync(bx, bz, ctx.Ct));
        Check.Err(await c.RequestAsync("enterFacility", new { facilityId = "b_boxing" }, null, ctx.Ct), "LEVEL_TOO_LOW", "level-0 user enters b_boxing (minLevel 2)");
        Check.Err(await c.RequestAsync("enterFacility", new { facilityId = "b_nope" }, null, ctx.Ct), "FACILITY_NOT_FOUND", "unknown facility");
        Check.Ok(await c.RequestAsync("devGrantExp", new { exp = 400 }, null, ctx.Ct), "devGrantExp 400 (→ level 2)");
        Check.Ok(await c.RequestAsync("enterFacility", new { facilityId = "b_boxing" }, null, ctx.Ct), "enter b_boxing at level 2");
    }

    // AT-016 Matchmaking
    private static async Task AT016(TestContext ctx)
    {
        var a = await ctx.NewUserAsync("mmA", "m1", "city_b");
        var b = await ctx.NewUserAsync("mmB", "f2", "city_b");
        await ctx.EnterFacilityAsync(a, "b_tennis");
        await ctx.EnterFacilityAsync(b, "b_tennis");
        Check.Err(await a.RequestAsync("joinQueue", new { facilityId = "b_tennis", mode = "no_mode" }, null, ctx.Ct), "MODE_NOT_FOUND", "unknown mode");
        var marks = new Dictionary<GameClient, long> { [a] = a.EventMark, [b] = b.EventMark };
        Check.Ok(await a.RequestAsync("joinQueue", new { facilityId = "b_tennis", mode = "singles" }, null, ctx.Ct), "a joinQueue singles");
        Check.Err(await a.RequestAsync("joinQueue", new { facilityId = "b_tennis", mode = "singles" }, null, ctx.Ct), "ALREADY_IN_QUEUE", "double joinQueue");
        Check.Ok(await b.RequestAsync("joinQueue", new { facilityId = "b_tennis", mode = "singles" }, null, ctx.Ct), "b joinQueue singles");
        var m = await PlayMatchAsync(ctx, new[] { a, b }, marks);
        var teams = m.Found.Arr("match.teams").ToList();
        Check.Equal(2, teams.Count, "singles match teams");
        var t0 = teams[0].EnumerateArray().Select(x => x.Long("userId")).ToHashSet();
        Check.That(t0.Contains(a.UserId) != t0.Contains(b.UserId), "singles opponents must be on different teams");
        ctx.Note($"match {m.MatchId}: found→result OK");
    }

    // AT-017 Competition result stored
    private static async Task AT017(TestContext ctx)
    {
        var a = await ctx.NewUserAsync("cmpA", "m3", "city_b");
        var b = await ctx.NewUserAsync("cmpB", "f3", "city_b");
        await ctx.EnterFacilityAsync(a, "b_badminton");
        await ctx.EnterFacilityAsync(b, "b_badminton");
        var marks = new Dictionary<GameClient, long> { [a] = a.EventMark, [b] = b.EventMark };
        Check.Ok(await a.RequestAsync("joinQueue", new { facilityId = "b_badminton", mode = "singles" }, null, ctx.Ct));
        Check.Ok(await b.RequestAsync("joinQueue", new { facilityId = "b_badminton", mode = "singles" }, null, ctx.Ct));
        var m = await PlayMatchAsync(ctx, new[] { a, b }, marks);
        var res = m.Results[a];
        Check.Equal("badminton", res.Str("sport"), "matchResult.sport");
        Check.That(res.Long("winnerTeam") is not null, "matchResult.winnerTeam missing");
        var entries = res.Arr("teams").SelectMany(t => t.Arr("players")).ToList();
        foreach (var p in new[] { a, b })
        {
            var e = entries.FirstOrDefault(x => x.Long("userId") == p.UserId);
            Check.That(e.ValueKind == JsonValueKind.Object, $"result lacks {p.Name}");
            Check.That(e.Long("ratingAfter") != e.Long("ratingBefore"), $"{p.Name}: rating unchanged ({e.Long("ratingBefore")})");
        }
        Check.That((m.Results[a].Long("self.expGained") ?? 0) > 0, "self.expGained should be > 0");

        // Stored: profile ranks (after re-login) and rankings.
        var a2 = await ctx.ReloginAsync(a);
        var ranks = a2.LastLogin!.Value.Get("profile.ranks.badminton");
        Check.That(ranks is { ValueKind: JsonValueKind.Object }, "profile.ranks.badminton missing after match");
        Check.Equal(1L, ranks!.Value.Long("matches") ?? 0, "ranks.badminton.matches");
        var myEntry = entries.First(x => x.Long("userId") == a.UserId);
        Check.Equal(myEntry.Long("ratingAfter"), ranks.Value.Long("rating"), "stored rating = ratingAfter");
        ctx.Soft((ranks.Value.Long("wins") ?? 0) + (ranks.Value.Long("losses") ?? 0) == 1, "wins+losses != 1 (draw?)");
        var rk = Check.Ok(await a2.RequestAsync("rankings", new { sport = "badminton", limit = 100 }, null, ctx.Ct), "rankings");
        var rows = rk.Arr("rankings").ToList();
        ctx.Soft(rows.Any(r => r.Long("userId") == a.UserId) || rows.Count >= 100, "player missing from badminton rankings (limit 100)");
    }

    // AT-018 Progression
    private static async Task AT018(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("prog", "m1", "city_b");
        await ctx.EnterFacilityAsync(c, "b_gym");
        var p0 = Check.Ok(await c.RequestAsync("getProfile", null, null, ctx.Ct)).Get("profile")!.Value;
        long exp0 = p0.Long("exp") ?? 0;
        double str0 = p0.Num("skills.gym.strength") ?? 0;

        var t = Check.Ok(await c.RequestAsync("train", new { facilityId = "b_gym", training = "dumbbells" }, null, ctx.Ct), "train dumbbells");
        long gained = t.Long("expGained") ?? 0;
        Check.That(gained > 0, "expGained > 0");
        Check.That((t.Num("gains.strength") ?? 0) > 0, "gains.strength > 0");
        var p1 = Check.Ok(await c.RequestAsync("getProfile", null, null, ctx.Ct)).Get("profile")!.Value;
        Check.Equal(exp0 + gained, p1.Long("exp") ?? -1, "profile.exp after training");
        Check.That((p1.Num("skills.gym.strength") ?? 0) > str0, "profile skills.gym.strength did not increase");

        // Level formula floor(sqrt(exp/100)) and profileUpdate event
        long mark = c.EventMark;
        long target = 100 - (exp0 + gained);
        if (target > 0)
        {
            var g = Check.Ok(await c.RequestAsync("devGrantExp", new { exp = target }, null, ctx.Ct), "devGrantExp to 100");
            Check.Equal(1L, g.Long("profile.level") ?? -1, "level at 100 EXP");
            var g2 = Check.Ok(await c.RequestAsync("devGrantExp", new { exp = 299 }, null, ctx.Ct), "devGrantExp to 399");
            Check.Equal(1L, g2.Long("profile.level") ?? -1, "level at 399 EXP");
            var g3 = Check.Ok(await c.RequestAsync("devGrantExp", new { exp = 1 }, null, ctx.Ct), "devGrantExp to 400");
            Check.Equal(2L, g3.Long("profile.level") ?? -1, "level at 400 EXP");
            try
            {
                await c.WaitEventAsync("profileUpdate", null, TimeSpan.FromSeconds(3), mark, ctx.Ct);
            }
            catch (TimeoutException) { ctx.Note("WARN no profileUpdate event after level change"); }
        }
    }
}
