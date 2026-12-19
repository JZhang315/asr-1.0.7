using System.Text.Json;
using System.Text.RegularExpressions;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

public static partial class AcceptanceTests
{
    // AT-001 Registration
    private static async Task AT001(TestContext ctx)
    {
        var c = await ctx.ConnectAsync("reg");
        var u = ctx.NewUsername("reg");
        var r = await c.RegisterAsync(u, TestContext.Password, "Registrar", ctx.Ct);
        Check.Ok(r, "register");
        Check.That(r.Root.Long("userId") > 0, $"register: missing/invalid userId in {Json.Compact(r.Root)}");

        Check.Err(await c.RegisterAsync(u, TestContext.Password, "Other", ctx.Ct), "USERNAME_TAKEN", "duplicate register");
        Check.Err(await c.LoginAsync(u, "Wrong-password-1", ctx.Ct), "INVALID_CREDENTIALS", "login with wrong password");

        var unknown = await c.LoginAsync(ctx.NewUsername("nouser"), TestContext.Password, ctx.Ct);
        Check.That(!unknown.Ok, "login of a non-existent user succeeded");
        ctx.Soft(unknown.Err == "INVALID_CREDENTIALS", $"unknown user login returned {unknown.Err} (expected INVALID_CREDENTIALS, no user enumeration)");

        var badName = await c.RegisterAsync("a!", TestContext.Password, "x", ctx.Ct);
        Check.That(!badName.Ok, "register with invalid username 'a!' succeeded");
        ctx.Soft(badName.Err == "BAD_REQUEST", $"invalid username → {badName.Err} (expected BAD_REQUEST)");
        var shortPw = await c.RegisterAsync(ctx.NewUsername("shortpw"), "short", "x", ctx.Ct);
        Check.That(!shortPw.Ok, "register with a 5-char password succeeded (min 8)");

        Check.Ok(await c.LoginAsync(u, TestContext.Password, ctx.Ct), "login with correct password");
    }

    // AT-002 Login → character selection
    private static async Task AT002(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("login", model: null);
        var login = c.LastLogin!.Value;
        Check.Equal(true, login.Bool("needCharacter"), "login.needCharacter for a fresh account");
        var token = login.Str("resumeToken");
        Check.That(token != null && Regex.IsMatch(token, "^[0-9a-fA-F]{64}$"), $"resumeToken must be 64 hex chars, got '{token}'");
        Check.Equal(c.Username, login.Str("profile.username"), "profile.username");
        Check.Equal(0L, login.Long("profile.level"), "profile.level");
        Check.That(login.IsNull("profile.modelId"), "profile.modelId should be null before selection");
        ctx.Soft(login.Long("profile.currency") == 1000, $"start currency {login.Long("profile.currency")} (world.json startCurrency 1000)");

        // Op that needs authentication on a fresh, unauthenticated connection.
        var anon = await ctx.ConnectAsync("anon");
        Check.Err(await anon.RequestAsync("listCities", null, null, ctx.Ct), "NOT_AUTHENTICATED", "listCities without login");

        // Second login of the same account takes over the session.
        long mark = c.EventMark;
        var c2 = await ctx.ConnectAsync("login2");
        Check.Ok(await c2.LoginAsync(c.Username!, TestContext.Password, ctx.Ct), "second login");
        var kicked = await c.WaitEventAsync("kicked", null, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal("LOGGED_IN_ELSEWHERE", kicked.Str("reason"), "kicked.reason");
    }

    // AT-003 Character selection
    private static async Task AT003(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("model", model: null);
        var models = (await c.CallAsync("listModels", null, null, ctx.Ct)).Arr("models").ToList();
        Check.Equal(6, models.Count, "number of models");
        var ids = models.Select(m => m.Str("id")).OrderBy(x => x).ToList();
        Check.Equal("f1,f2,f3,m1,m2,m3", string.Join(",", ids), "model ids");
        Check.Equal(3, models.Count(m => m.Str("gender") == "male"), "male models");
        Check.Equal(3, models.Count(m => m.Str("gender") == "female"), "female models");

        Check.Err(await c.SelectCharacterAsync("x9", ctx.Ct), "INVALID_MODEL", "select unknown model");
        var sel = Check.Ok(await c.SelectCharacterAsync("f2", ctx.Ct));
        Check.Equal("f2", sel.Str("profile.modelId"), "profile.modelId after select");

        var c2 = await ctx.ReloginAsync(c);
        Check.Equal(false, c2.LastLogin!.Value.Bool("needCharacter"), "needCharacter after selection");
        Check.Equal("f2", c2.LastLogin.Value.Str("profile.modelId"), "persisted modelId");
    }

    // AT-004 Character customization
    private static async Task AT004(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("cust", model: "f1");
        var want = new { face = "face3", hair = "hair5", hairColor = "blue", body = "body2" };
        var r = Check.Ok(await c.RequestAsync("customize", new { appearance = want }, null, ctx.Ct));
        var ap = Check.NotNull(r.Get("appearance"), "customize response appearance");
        Check.Equal("face3", ap.Str("face"), "appearance.face");
        Check.Equal("hair5", ap.Str("hair"), "appearance.hair");
        Check.Equal("blue", ap.Str("hairColor"), "appearance.hairColor");
        Check.Equal("body2", ap.Str("body"), "appearance.body");
        Check.Equal("top_default", ap.Str("top"), "appearance.top unchanged (partial update)");

        Check.Err(await c.RequestAsync("customize", new { appearance = new { top = "top_jacket" } }, null, ctx.Ct),
            "ITEM_NOT_OWNED", "customize with clothing not owned");
        Check.Err(await c.RequestAsync("customize", new { appearance = new { face = "face_does_not_exist" } }, null, ctx.Ct),
            "INVALID_APPEARANCE", "customize with invalid face id");

        var c2 = await ctx.ReloginAsync(c);
        var pa = c2.LastLogin!.Value.Get("profile.appearance")!.Value;
        Check.Equal("face3", pa.Str("face"), "persisted face");
        Check.Equal("hair5", pa.Str("hair"), "persisted hair");
        Check.Equal("blue", pa.Str("hairColor"), "persisted hairColor");
        Check.Equal("body2", pa.Str("body"), "persisted body");
    }

    // AT-005 Character switching inside a city
    private static async Task AT005(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("sw1", "m1", "city_b", (205, 200));
        var b = await ctx.NewUserAsync("sw2", "f1", "city_b", (207, 200));
        long aPid = Check.NotNull(a.PlayerId, "a.playerId");
        await b.WaitForAsync(() => b.Players.ContainsKey(aPid), ctx.EventTimeout, "b knows player a", ctx.Ct);

        var before = await a.CallAsync("whereAmI", null, null, ctx.Ct);
        long level = a.Profile?.Long("level") ?? 0;
        long mark = b.EventMark;
        var sel = Check.Ok(await a.SelectCharacterAsync("m3", ctx.Ct), "selectCharacter inside city");
        Check.Equal("m3", sel.Str("profile.modelId"), "new modelId");
        Check.Equal(level, sel.Long("profile.level") ?? -1, "level kept after switch");

        var ev = await b.WaitEventAsync("appearance", e => e.Long("playerId") == aPid, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal("m3", ev.Str("modelId"), "appearance event modelId");

        var after = await a.CallAsync("whereAmI", null, null, ctx.Ct);
        Check.Equal("city_b", after.Str("cityId"), "still in city_b after switch");
        Check.Near(before.Num("pos.x") ?? 0, after.Num("pos.x") ?? -1, 0.01, "pos.x preserved");
        Check.Near(before.Num("pos.z") ?? 0, after.Num("pos.z") ?? -1, 0.01, "pos.z preserved");
    }

    // AT-019 Inventory persists
    private static async Task AT019(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("inv", "m2", "city_b");
        await ctx.EnterFacilityAsync(c, "b_dept");
        var p1 = Check.Ok(await c.RequestAsync("purchase",
            new { facilityId = "b_dept", productId = "acc_glasses", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "purchase acc_glasses");
        Check.Equal("acc_glasses", p1.Str("item.productId"), "purchase item.productId");
        Check.Ok(await c.RequestAsync("purchase",
            new { facilityId = "b_dept", productId = "cos_perfume", qty = 2, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "purchase cos_perfume x2");

        var inv = Check.Ok(await c.RequestAsync("inventory", null, null, ctx.Ct));
        Check.That(HasItem(inv.Arr("items"), "acc_glasses", 1), "inventory lacks acc_glasses");
        Check.That(HasItem(inv.Arr("items"), "cos_perfume", 2), "inventory lacks cos_perfume x2");

        var eq = Check.Ok(await c.RequestAsync("equip", new { itemId = "acc_glasses" }, null, ctx.Ct), "equip acc_glasses");
        Check.That(eq.Arr("appearance.accessories").Any(x => x.GetString() == "acc_glasses"), "equipped accessory missing in appearance");

        var c2 = await ctx.ReloginAsync(c);
        var prof = c2.LastLogin!.Value.Get("profile")!.Value;
        Check.That(HasItem(prof.Arr("inventory"), "acc_glasses", 1), "profile.inventory lacks acc_glasses after re-login");
        Check.That(HasItem(prof.Arr("inventory"), "cos_perfume", 2), "profile.inventory lacks cos_perfume x2 after re-login");
        Check.That(prof.Arr("appearance.accessories").Any(x => x.GetString() == "acc_glasses"), "equipped acc_glasses not persisted");
        var inv2 = Check.Ok(await c2.RequestAsync("inventory", null, null, ctx.Ct));
        Check.That(HasItem(inv2.Arr("items"), "acc_glasses", 1), "inventory op lacks acc_glasses after re-login");
    }

    private static bool HasItem(IEnumerable<JsonElement> items, string productId, long minQty) =>
        items.Any(i => i.Str("productId") == productId && (i.Long("qty") ?? 1) >= minQty);

    private static long? ItemQty(IEnumerable<JsonElement> items, string productId) =>
        items.Where(i => i.Str("productId") == productId).Select(i => i.Long("qty") ?? 1).Cast<long?>().FirstOrDefault();
}
