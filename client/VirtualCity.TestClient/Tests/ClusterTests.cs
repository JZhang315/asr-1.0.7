using System.Net;
using System.Text.Json;
using System.Text.RegularExpressions;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

/// <summary>
/// Cluster mode (PROTOCOL.md §9): gateway, join tickets, transfers, cross-server social/admin events.
/// Run only with <c>--gateway</c>. The topology (which server hosts which city) is discovered from
/// <c>GET /v1/cities</c>; the dev cluster is gs-01 {city_b, city_t}, gs-02 {city_b, city_a}.
/// </summary>
public static partial class AcceptanceTests
{
    /// <summary>City → ids of the game servers hosting an instance of it (gateway view).</summary>
    private sealed record Topology(Dictionary<string, HashSet<string>> Hosts, JsonElement Raw)
    {
        public HashSet<string> HostsOf(string city) => Hosts.TryGetValue(city, out var h) ? h : new HashSet<string>();
        public IEnumerable<string> Servers => Hosts.Values.SelectMany(h => h).Distinct();

        /// <summary>A city whose instances are all on servers satisfying <paramref name="ok"/> (preferring <paramref name="prefer"/>).</summary>
        public string? CityOnlyOn(Func<string, bool> ok, params string[] prefer) =>
            prefer.Concat(Hosts.Keys).FirstOrDefault(c => HostsOf(c).Count > 0 && HostsOf(c).All(ok));

        public override string ToString() =>
            string.Join("; ", Hosts.OrderBy(kv => kv.Key).Select(kv => $"{kv.Key}@{string.Join("+", kv.Value.OrderBy(x => x))}"));
    }

    private static async Task<Topology> TopologyAsync(TestContext ctx)
    {
        var gw = ctx.RequireCluster();
        var r = await gw.CitiesAsync(ctx.Ct);
        Check.That(r.Status == 200, $"GET /v1/cities: {r.Brief()}");
        var body = Check.NotNull(r.Body, "/v1/cities JSON");
        var hosts = new Dictionary<string, HashSet<string>>();
        foreach (var c in body.Arr("cities"))
        {
            if (c.Str("id") is not { } id) continue;
            var set = hosts[id] = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var i in c.Arr("instances"))
                if (i.Str("serverId") is { } sid && (i.Str("status") ?? "online") != "closed") set.Add(sid);
        }
        return new Topology(hosts, body);
    }

    /// <summary>
    /// Registers a user and logs in via the gateway with <c>cityId = loginCity</c> (which pins the server: the ticket goes
    /// to a server hosting that city), selects a model, optionally grants EXP, then enters <paramref name="enterCity"/>
    /// (unless the join already entered it).
    /// </summary>
    private static async Task<GameClient> ClusterUserAsync(TestContext ctx, string tag, string? loginCity, string? enterCity,
        int exp = 0, string model = "m1", bool autoReconnect = true)
    {
        ctx.RequireCluster();
        var u = ctx.NewUsername(tag);
        var c = await ctx.ConnectAsync(tag, autoReconnect: autoReconnect);
        Check.Ok(await c.RegisterAsync(u, TestContext.Password, $"{tag}{ctx.Settings.RunId}", ctx.Ct), $"gateway register {u}");
        Check.Ok(await c.LoginViaGatewayAsync(u, TestContext.Password, loginCity, ctx.Ct), $"gateway login {u} (cityId={loginCity ?? "-"}) + join");
        Check.Ok(await c.SelectCharacterAsync(model, ctx.Ct), $"{tag}: selectCharacter");
        if (exp > 0)
        {
            ctx.RequireDev();
            Check.Ok(await c.RequestAsync("devGrantExp", new { exp }, null, ctx.Ct), $"{tag}: devGrantExp {exp}");
        }
        if (enterCity != null && c.CityId != enterCity)
            Check.Ok(await c.EnterCityAsync(enterCity, ctx.Ct), $"{tag}: enterCity {enterCity}");
        ctx.Note($"{tag}: user {c.UserId} on {c.ServerId}, city {c.CityId ?? "-"}");
        return c;
    }

    /// <summary>Two cities that pin users to two different servers: (city only on servers without city_a, city_a).</summary>
    private static (string cityOn1, string cityOn2) TwoServerCities(Topology top)
    {
        var aHosts = top.HostsOf("city_a");
        if (aHosts.Count == 0) throw new SkipException($"topology: no server hosts city_a ({top})");
        var other = top.CityOnlyOn(s => !aHosts.Contains(s), "city_t")
                    ?? throw new SkipException($"topology: every city shares a server with city_a – cannot pin users to two servers ({top})");
        return (other, "city_a");
    }

    private static JsonElement? FindCity(JsonElement listCities, string id) =>
        listCities.Arr("cities").Where(c => c.Str("id") == id).Cast<JsonElement?>().FirstOrDefault();

    // CL-001 gateway basics: health, cities, register/login/join, errors, USE_GATEWAY
    private static async Task CL001(TestContext ctx)
    {
        var gw = ctx.RequireCluster();
        var h = await gw.HealthAsync(ctx.Ct);
        Check.Equal(200, h.Status, "GET /v1/health status");
        Check.Equal(true, h.Body?.Bool("ok"), "health.ok");
        ctx.Soft(h.Body?.Bool("redis") == true, $"health.redis: {h.Brief()}");
        ctx.Soft(h.Body?.Bool("db") == true, $"health.db: {h.Brief()}");
        Check.That((h.Body?.Long("servers") ?? 0) >= 1, $"health.servers ≥ 1: {h.Brief()}");
        ctx.Note($"gateway {h.Body?.Str("gatewayId")}: servers={h.Body?.Long("servers")}");

        var top = await TopologyAsync(ctx);
        Check.That(top.Hosts.Count > 0, "GET /v1/cities: no cities");
        Check.That(top.HostsOf("city_b").Count >= 1, $"/v1/cities: city_b has no instances ({top})");
        foreach (var gc in top.Raw.Arr("cities"))
        {
            Check.That(gc.Get("instances") is { ValueKind: JsonValueKind.Array }, $"/v1/cities: {gc.Str("id")} lacks instances[]");
            ctx.Soft(gc.Long("capacity") == gc.Arr("instances").Sum(i => i.Long("capacity") ?? 0),
                $"/v1/cities: {gc.Str("id")} capacity {gc.Long("capacity")} ≠ sum of instance capacities");
        }
        ctx.Note($"topology: {top}");

        var s1 = (await gw.ServersAsync(null, ctx.Ct)).Status;
        Check.That(s1 is 401 or 403, $"GET /v1/servers without token → {s1} (expected 401/403)");
        var s2 = (await gw.ServersAsync("wrong-" + Guid.NewGuid().ToString("N"), ctx.Ct)).Status;
        Check.That(s2 is 401 or 403, $"GET /v1/servers with a wrong token → {s2} (expected 401/403)");
        if (ctx.Settings.GatewayAdminToken is { } gat)
        {
            var sv = await gw.ServersAsync(gat, ctx.Ct);
            Check.Equal(200, sv.Status, "GET /v1/servers with the gateway admin token");
            Check.That(sv.Body?.Arr("servers").Any() == true, $"/v1/servers lists no server: {sv.Brief()}");
        }
        else ctx.Note("no --gateway-admin-token: GET /v1/servers (authorized) not checked");

        // Register / duplicate / bad input
        var u = ctx.NewUsername("gw");
        var reg = await gw.RegisterAsync(u, TestContext.Password, "Gateway", ctx.Ct);
        Check.Equal(200, reg.Status, $"POST /v1/register: {reg.Brief()}");
        long uid = Check.NotNull(reg.Body?.Long("userId"), "register.userId");
        var dup = await gw.RegisterAsync(u, TestContext.Password, "Gateway2", ctx.Ct);
        Check.Equal(409, dup.Status, $"duplicate register: {dup.Brief()}");
        Check.Equal("USERNAME_TAKEN", dup.Error, "duplicate register error");
        Check.Equal(false, dup.Body?.Bool("ok"), "error body ok:false");
        var bad = await gw.RegisterAsync("a!", TestContext.Password, "x", ctx.Ct);
        Check.That(bad.Status == 400, $"register with invalid username → {bad.Brief()} (expected 400 BAD_REQUEST)");

        // Login errors
        var wrong = await gw.LoginAsync(u, "Wrong-password-1", null, ctx.Ct);
        Check.Equal(401, wrong.Status, $"login with wrong password: {wrong.Brief()}");
        Check.Equal("INVALID_CREDENTIALS", wrong.Error, "wrong password error");
        var unknown = await gw.LoginAsync(ctx.NewUsername("nouser"), TestContext.Password, null, ctx.Ct);
        Check.That(!unknown.Ok, "gateway login of a non-existent user succeeded");
        ctx.Soft(unknown.Error == "INVALID_CREDENTIALS", $"unknown user → {unknown.Error} (expected INVALID_CREDENTIALS)");

        // Login → join
        var c = await ctx.ConnectAsync("gwlogin");
        string firstHop = c.ServerId ?? "?";
        var join = Check.Ok(await c.LoginViaGatewayAsync(u, TestContext.Password, null, ctx.Ct), "gateway login + join");
        var gl = Check.NotNull(c.LastGatewayLogin, "gateway login result").Body!.Value;
        Check.Equal(uid, gl.Long("userId") ?? -1, "gateway login userId");
        string? gsid = gl.Str("serverId");
        Check.That(!string.IsNullOrEmpty(gl.Str("ticket")), "gateway login ticket");
        Check.That(!string.IsNullOrEmpty(gl.Str("host")) && gl.Long("port") > 0, "gateway login host/port");
        long now = DateTimeOffset.UtcNow.ToUnixTimeMilliseconds();
        var exp = gl.Long("expiresAtMs") ?? 0;
        Check.That(exp > now - 5000, $"expiresAtMs {exp} is in the past (now {now})");
        ctx.Soft(exp <= now + 65_000, $"ticket expiresAtMs {exp - now} ms ahead (ticketTtlSec 30 expected)");
        Check.Equal(gsid, c.ServerId, "gateway serverId = hello serverId of the server we joined");
        Check.Equal(gsid, join.Str("serverId"), "join.serverId = gateway serverId");
        Check.Equal(uid, join.Long("userId") ?? -1, "join.userId");
        Check.Equal(true, join.Bool("needCharacter"), "join.needCharacter for a fresh account");
        var token = join.Str("resumeToken");
        Check.That(token != null && Regex.IsMatch(token, "^[0-9a-fA-F]{64}$"), $"join resumeToken must be 64 hex chars, got '{token}'");
        Check.Equal(u, join.Str("profile.username"), "join profile.username");
        if (ClusterProtocol.DecodeTicket(gl.Str("ticket")!) is { } tp)
        {
            ctx.Soft(tp.Uid == uid && tp.Sid == gsid && tp.Reason == "login", $"ticket payload {tp} does not match uid/sid/r=login");
        }
        else ctx.Note("WARN ticket is not in the vt1.<payload>.<hmac> format of §9.2");
        ctx.Note($"first hop {firstHop}, gateway placed user on {gsid}{(c.Counters.ServerSwitches > 0 ? " (reconnected)" : " (same connection)")}");
        Check.Ok(await c.RequestAsync("listCities", null, null, ctx.Ct), "listCities after join");

        // Direct register/login on a game server
        var direct = await ctx.ConnectAsync("direct", autoReconnect: false);
        Check.Err(await direct.RequestAsync("login", new { username = u, password = TestContext.Password }, null, ctx.Ct),
            "USE_GATEWAY", "direct login on a game server");
        Check.Err(await direct.RequestAsync("register", new { username = ctx.NewUsername("dreg"), password = TestContext.Password, nickname = "x" }, null, ctx.Ct),
            "USE_GATEWAY", "direct register on a game server");
    }

    // CL-002 transfer: enterCity of a city hosted elsewhere → reconnect + join, state identical
    private static async Task CL002(TestContext ctx)
    {
        ctx.RequireCluster();
        ctx.RequireDev();
        var top = await TopologyAsync(ctx);
        var aHosts = top.HostsOf("city_a");
        var (pin, _) = TwoServerCities(top);
        var bHostsNoA = top.HostsOf("city_b").Where(s => !aHosts.Contains(s)).ToList();
        if (bHostsNoA.Count == 0) throw new SkipException($"topology: city_b only on servers that also host city_a – no transfer possible ({top})");

        // Pin the user to a server without city_a, enter city_b there, buy something.
        var c = await ClusterUserAsync(ctx, "xfer", pin, "city_b", exp: 900);
        string from = Check.NotNull(c.ServerId, "serverId before transfer");
        Check.That(!aHosts.Contains(from), $"user landed on {from} which hosts city_a – cannot test a transfer");
        Check.Equal(0L, c.Counters.Transfers, "no transfer while entering city_b on its own server");
        await ctx.EnterFacilityAsync(c, "b_dept");
        Check.Ok(await c.RequestAsync("purchase",
            new { facilityId = "b_dept", productId = "acc_glasses", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "purchase acc_glasses");
        Check.Ok(await c.RequestAsync("leaveFacility", null, null, ctx.Ct), "leaveFacility");
        var before = Check.Ok(await c.RequestAsync("getProfile", null, null, ctx.Ct), "getProfile before").Get("profile")!.Value;
        long uid = c.UserId;
        Check.Ok(await c.RequestAsync("leaveCity", null, null, ctx.Ct), "leaveCity");

        var oldConn = c.Connection!;
        long mark = c.EventMark;
        var enterResp = await c.EnterCityAsync("city_a", ctx.Ct);
        var enter = Check.Ok(enterResp, "enterCity city_a (with transfer)");
        var t = Check.NotNull(c.LastTransfer, "enterCity city_a returned no transfer");
        ctx.Note($"transfer {from} → {t} in {enterResp.Elapsed.TotalMilliseconds:0} ms");
        Check.That(aHosts.Contains(t.ServerId), $"transfer target {t.ServerId} does not host city_a ({top})");
        Check.That(t.CityId is null or "city_a", $"transfer.cityId = {t.CityId}");
        Check.That(!oldConn.IsOpen, "old connection must be closed after the transfer");
        Check.That(!ReferenceEquals(oldConn, c.Connection) && c.IsConnected, "client reconnected to the target server");
        Check.Equal(t.ServerId, c.ServerId, "hello serverId of the new connection = transfer.serverId");
        Check.Equal(t.ServerId, c.LastJoin?.Str("serverId"), "join.serverId after the transfer");
        Check.Equal(uid, c.UserId, "same userId after the transfer");
        Check.Equal("city_a", enter.Str("cityId"), "city from the join response (enterCity result)");
        Check.That(enter.Long("playerId") > 0, "enterCity result playerId");
        Check.Equal("city_a", c.CityId, "client state cityId after the transfer");
        if (t.Ticket != null && ClusterProtocol.DecodeTicket(t.Ticket) is { } tp)
            ctx.Soft(tp.Sid == t.ServerId && tp.City == "city_a" && tp.Reason == "transfer" && tp.Uid == uid,
                $"transfer ticket payload {tp}");

        var where = Check.Ok(await c.RequestAsync("whereAmI", null, null, ctx.Ct), "whereAmI after the transfer");
        Check.Equal("city_a", where.Str("cityId"), "whereAmI.cityId");
        var after = Check.Ok(await c.RequestAsync("getProfile", null, null, ctx.Ct), "getProfile after").Get("profile")!.Value;
        Check.Equal(before.Long("currency"), after.Long("currency"), "currency identical after the transfer");
        Check.Equal(before.Long("exp"), after.Long("exp"), "exp identical after the transfer");
        Check.Equal(before.Long("level"), after.Long("level"), "level identical after the transfer");
        Check.Equal(before.Str("modelId"), after.Str("modelId"), "modelId identical after the transfer");
        Check.Equal(ItemQty(before.Arr("inventory"), "acc_glasses"), ItemQty(after.Arr("inventory"), "acc_glasses"),
            "inventory acc_glasses qty identical after the transfer");
        Check.That(ItemQty(after.Arr("inventory"), "acc_glasses") >= 1, "bought item missing after the transfer");
        Check.That(c.EventMark >= mark, "event log continues");
        Check.Ok(await c.ChatAsync("public", "hello from the other server", ct: ctx.Ct), "chat after the transfer");
    }

    // CL-003 friends across servers
    private static async Task CL003(TestContext ctx)
    {
        ctx.RequireCluster();
        ctx.RequireDev();
        var top = await TopologyAsync(ctx);
        var (pin1, pinA) = TwoServerCities(top);
        var a = await ClusterUserAsync(ctx, "frA", pin1, "city_b");
        var b = await ClusterUserAsync(ctx, "frB", pinA, "city_a", exp: 900, model: "f1");
        Check.That(a.ServerId != b.ServerId, $"placement: A and B are both on {a.ServerId} – not a cross-server test");

        long ma = a.EventMark, mb = b.EventMark;
        Check.Ok(await a.RequestAsync("friendRequest", new { userId = b.UserId }, null, ctx.Ct), "A friendRequest B");
        var fr = await b.WaitEventAsync("friendRequest", e => e.Long("fromUserId") == a.UserId, ctx.EventTimeout, mb, ctx.Ct);
        ctx.Soft(fr.Str("nickname") == a.Nickname, $"friendRequest.nickname = {fr.Str("nickname")}");
        var inc = Check.Ok(await b.RequestAsync("friends", null, null, ctx.Ct), "B friends");
        ctx.Soft(inc.Arr("incoming").Any(i => i.Long("userId") == a.UserId), "B friends.incoming lacks A");

        Check.Ok(await b.RequestAsync("friendRespond", new { userId = a.UserId, accept = true }, null, ctx.Ct), "B friendRespond accept");
        var resp = await a.WaitEventAsync("friendResponse", e => e.Long("userId") == b.UserId, ctx.EventTimeout, ma, ctx.Ct);
        Check.Equal(true, resp.Bool("accepted"), "friendResponse.accepted");

        // friends is a request (no event to wait for): poll briefly until presence has propagated.
        JsonElement entry = default;
        var deadline = DateTime.UtcNow + ctx.EventTimeout;
        while (true)
        {
            var fl = Check.Ok(await a.RequestAsync("friends", null, null, ctx.Ct), "A friends");
            entry = fl.Arr("friends").FirstOrDefault(f => f.Long("userId") == b.UserId);
            if (entry.ValueKind == JsonValueKind.Object && entry.Bool("online") == true && entry.Str("serverId") != null) break;
            if (DateTime.UtcNow > deadline) break;
            await Task.Delay(300, ctx.Ct);
        }
        Check.That(entry.ValueKind == JsonValueKind.Object, "A's friends list lacks B");
        Check.Equal(true, entry.Bool("online"), "friends: B online (cluster-wide)");
        Check.Equal(b.ServerId, entry.Str("serverId"), "friends: B serverId");
        Check.Equal("city_a", entry.Str("cityId"), "friends: B cityId");

        // Presence across servers
        long m2 = a.EventMark;
        await b.ShutdownAsync(logout: true);
        var pres = await a.WaitEventAsync("presence", e => e.Long("userId") == b.UserId && e.Bool("online") == false,
            ctx.EventTimeout, m2, ctx.Ct);
        ctx.Soft(pres.Str("nickname") is not null, "presence event lacks nickname (§9.3)");
        var fl2 = Check.Ok(await a.RequestAsync("friends", null, null, ctx.Ct), "A friends after B logout");
        var e2 = fl2.Arr("friends").FirstOrDefault(f => f.Long("userId") == b.UserId);
        ctx.Soft(e2.ValueKind == JsonValueKind.Object && e2.Bool("online") == false && e2.IsNull("serverId"),
            $"friends after logout: {(e2.ValueKind == JsonValueKind.Object ? Json.Compact(e2, 200) : "missing")} (expected online:false, serverId:null)");
    }

    // CL-004 cluster-wide announcement
    private static async Task CL004(TestContext ctx)
    {
        ctx.RequireCluster();
        if (ctx.Settings.AdminToken == null) throw new SkipException("needs --admin-token and --server-admin/--admin-url");
        var top = await TopologyAsync(ctx);
        var (pin1, pinA) = TwoServerCities(top);
        var a = await ClusterUserAsync(ctx, "anA", pin1, null);
        var b = await ClusterUserAsync(ctx, "anB", pinA, null);
        Check.That(a.ServerId != b.ServerId, $"placement: both users on {a.ServerId}");
        using var api = Admin(ctx, a.ServerId);
        long ma = a.EventMark, mb = b.EventMark;
        string text = $"cluster announcement {Guid.NewGuid():N}";
        var (st, body) = await api.SendAsync(HttpMethod.Post, "/api/v1/admin/announce", ctx.Settings.AdminToken,
            new { text, scope = "cluster" }, ctx.Ct);
        Check.Equal(HttpStatusCode.OK, st, $"POST /api/v1/admin/announce scope=cluster on {a.ServerId}");
        Check.Equal(true, body?.Bool("ok"), "announce response ok");
        await a.WaitEventAsync("announcement", e => e.Str("text") == text, ctx.EventTimeout, ma, ctx.Ct);
        await b.WaitEventAsync("announcement", e => e.Str("text") == text, ctx.EventTimeout, mb, ctx.Ct);
        ctx.Note($"announcement from {a.ServerId}'s admin API reached users on {a.ServerId} and {b.ServerId}");
    }

    // CL-005 takeover across the cluster
    private static async Task CL005(TestContext ctx)
    {
        var top = await TopologyAsync(ctx);
        var (pin1, pinA) = TwoServerCities(top);
        var c1 = await ClusterUserAsync(ctx, "tko", pinA, null);
        string where = Check.NotNull(c1.ServerId, "first session serverId");
        long mark = c1.EventMark;
        // Second login asks for a city that is NOT on c1's server: the gateway must still route to c1's server.
        var c2 = await ctx.ConnectAsync("tko2");
        Check.Ok(await c2.LoginViaGatewayAsync(c1.Username!, TestContext.Password, pin1, ctx.Ct), $"second gateway login (cityId={pin1})");
        Check.Equal(where, c2.LastGatewayLogin?.Body?.Str("serverId"), "gateway routes the second login to the server the user is on");
        Check.Equal(where, c2.ServerId, "second session joined that server");
        var kicked = await c1.WaitEventAsync("kicked", null, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal("LOGGED_IN_ELSEWHERE", kicked.Str("reason"), "kicked.reason");
        await c1.WaitForAsync(() => !c1.IsConnected, ctx.EventTimeout, "old connection closed after kick", ctx.Ct);
        Check.Equal(c1.UserId, c2.UserId, "same userId");
        Check.Ok(await c2.RequestAsync("getProfile", null, null, ctx.Ct), "getProfile on the new session");
    }

    // CL-006 ticket security
    private static async Task CL006(TestContext ctx)
    {
        var gw = ctx.RequireCluster();
        var top = await TopologyAsync(ctx);
        var u = ctx.NewUsername("tkt");
        Check.Equal(200, (await gw.RegisterAsync(u, TestContext.Password, "Ticket", ctx.Ct)).Status, "register");

        async Task<ServerEndpoint> TicketFor(string? city)
        {
            var r = await gw.LoginAsync(u, TestContext.Password, city, ctx.Ct);
            Check.Equal(200, r.Status, $"gateway login: {r.Brief()}");
            var ep = Check.NotNull(ClusterProtocol.ParseEndpoint(r.Body!.Value), "gateway login endpoint");
            Check.NotNull(ep.Ticket, "ticket");
            return ep;
        }
        async Task<GameClient> Hop(string name, ServerEndpoint ep) =>
            await ctx.ConnectAsync(name, ctx.DefaultConnection(name).ForServer(ep.Host, ep.Port), autoReconnect: false);

        // 1) tampered payload (signature kept) and a flipped signature
        var ep1 = await TicketFor(null);
        var c1 = await Hop("tkt1", ep1);
        Check.Equal(ep1.ServerId, c1.ServerId, "connected to the ticket's server");
        Check.Err(await c1.JoinAsync(ClusterProtocol.TamperTicket(ep1.Ticket!), ctx.Ct), "TICKET_INVALID", "join with a tampered payload");
        var flipped = ep1.Ticket![..^1] + (ep1.Ticket[^1] == '0' ? '1' : '0');
        Check.Err(await c1.JoinAsync(flipped, ctx.Ct), "TICKET_INVALID", "join with a modified signature");
        var garbage = await c1.JoinAsync("not-a-ticket", ctx.Ct);
        Check.That(!garbage.Ok, "join with garbage succeeded");
        ctx.Soft(garbage.Err == "TICKET_INVALID", $"garbage ticket → {garbage.Err} (expected TICKET_INVALID)");

        // 2) the genuine ticket works once …
        Check.Ok(await c1.JoinAsync(ep1.Ticket, ctx.Ct), "join with the genuine ticket (after failed attempts)");
        // … and is rejected when reused
        var c2 = await Hop("tkt2", ep1);
        Check.Err(await c2.JoinAsync(ep1.Ticket, ctx.Ct), "TICKET_INVALID", "join with a reused ticket");

        // 3) ticket for server X presented to server Y
        var first = Check.NotNull(c2.ServerId, "serverId");
        var others = top.Servers.Where(s => !s.Equals(first, StringComparison.OrdinalIgnoreCase)).ToHashSet();
        string? cityElsewhere = top.CityOnlyOn(s => others.Contains(s), "city_a", "city_t");
        if (cityElsewhere == null)
        {
            ctx.Note($"WARN topology: no city hosted only on servers other than {first} – wrong-server check skipped ({top})");
            return;
        }
        await c1.ShutdownAsync(logout: true); // user offline → placement follows cityId
        await Task.Delay(300, ctx.Ct);
        var ep2 = await TicketFor(cityElsewhere);
        if (ep2.ServerId.Equals(first, StringComparison.OrdinalIgnoreCase))
        {
            ctx.Note($"WARN gateway placed cityId={cityElsewhere} on {first} – wrong-server check skipped");
            return;
        }
        Check.Err(await c2.JoinAsync(ep2.Ticket!, ctx.Ct), "TICKET_INVALID", $"ticket for {ep2.ServerId} presented to {first}");
        ctx.Note($"ticket for {ep2.ServerId} rejected by {first}");
        // The legitimate holder can still use it on the right server (rejection elsewhere must not burn it).
        var c3 = await Hop("tkt3", ep2);
        var ok = await c3.JoinAsync(ep2.Ticket!, ctx.Ct);
        ctx.Soft(ok.Ok, $"ticket rejected by the wrong server could not be used on {ep2.ServerId} any more: {ok.Err}");
    }

    // CL-007 resume via the gateway after an abrupt disconnect
    private static async Task CL007(TestContext ctx)
    {
        var gw = ctx.RequireCluster();
        var c = await ClusterUserAsync(ctx, "rsm", "city_b", "city_b");
        string server = c.ServerId!;
        string oldToken = c.ResumeToken!;
        long pid = Check.NotNull(c.PlayerId, "playerId");

        var look = await gw.ResumeAsync(oldToken, ctx.Ct);
        Check.Equal(200, look.Status, $"POST /v1/resume while connected: {look.Brief()}");
        Check.Equal(server, look.Body?.Str("serverId"), "gateway /v1/resume serverId (connected)");
        var bogus = await gw.ResumeAsync(new string('0', 64), ctx.Ct);
        Check.Equal(401, bogus.Status, $"/v1/resume with a bogus token: {bogus.Brief()}");
        Check.Equal("RESUME_INVALID", bogus.Error, "/v1/resume bogus token error");

        c.HoldReconnects = true;
        c.DropConnection();
        await Task.Delay(800, ctx.Ct);
        c.HoldReconnects = false;
        await c.WaitForAsync(() => c.IsConnected && !c.IsReconnecting && c.Counters.ReconnectSucceeded > 0,
            TimeSpan.FromSeconds(20), "reconnect via gateway /v1/resume + resume", ctx.Ct);
        var gr = Check.NotNull(c.LastGatewayResume, "gateway /v1/resume was not called by the reconnect");
        Check.Equal(200, gr.Status, $"/v1/resume during reconnect: {gr.Brief()}");
        Check.Equal(server, gr.Body?.Str("serverId"), "/v1/resume → the server the user is still on");
        Check.Equal(server, c.ServerId, "reconnected to the same server");
        var res = Check.NotNull(c.LastResume, "resume response");
        Check.Equal(true, res.Bool("restored"), "resume.restored");
        Check.Equal("city_b", res.Str("state.cityId"), "resume state.cityId");
        Check.Equal(pid, res.Long("state.playerId") ?? -1, "same playerId after resume");
        Check.That(c.ResumeToken != null && c.ResumeToken != oldToken, "resumeToken rotated");
        Check.Ok(await c.RequestAsync("whereAmI", null, null, ctx.Ct), "request after resume");
    }

    // CL-008 listCities in cluster mode: cluster totals, instances, local flags
    private static async Task CL008(TestContext ctx)
    {
        var top = await TopologyAsync(ctx);
        var (pin1, _) = TwoServerCities(top);
        var c = await ClusterUserAsync(ctx, "lc", pin1, null);
        string me = c.ServerId!;
        var lc = Check.Ok(await c.RequestAsync("listCities", null, null, ctx.Ct), "listCities");
        foreach (var city in lc.Arr("cities"))
        {
            string id = city.Str("id") ?? "?";
            Check.That(city.Get("instances") is { ValueKind: JsonValueKind.Array }, $"listCities: {id} lacks instances[]");
            Check.That(city.Bool("local") != null, $"listCities: {id} lacks local:bool");
            bool hostedHere = city.Arr("instances").Any(i => i.Str("serverId") == me);
            Check.Equal(hostedHere, city.Bool("local") == true, $"listCities: {id}.local on {me}");
            if (top.Hosts.ContainsKey(id))
                Check.Equal(top.HostsOf(id).Contains(me), city.Bool("local") == true, $"listCities {id}.local vs gateway topology");
            long sumCap = city.Arr("instances").Sum(i => i.Long("capacity") ?? 0);
            long sumUsers = city.Arr("instances").Sum(i => i.Long("users") ?? 0);
            Check.Equal(sumCap, city.Long("capacity") ?? -1, $"listCities: {id}.capacity = cluster total of its instances");
            ctx.Soft(city.Long("users") == sumUsers, $"listCities: {id}.users {city.Long("users")} ≠ Σ instances {sumUsers} (may race)");
        }
        var a = Check.NotNull(FindCity(lc, "city_a"), "listCities lacks city_a");
        Check.Equal(false, a.Bool("local"), $"city_a must not be local on {me}");
        Check.That(a.Arr("instances").Any(), "city_a has no instances");
        var b = Check.NotNull(FindCity(lc, "city_b"), "listCities lacks city_b");
        Check.Equal(top.HostsOf("city_b").Contains(me), b.Bool("local") == true, "city_b local flag");
        ctx.Soft(b.Arr("instances").Count() == top.HostsOf("city_b").Count,
            $"city_b instances {b.Arr("instances").Count()} vs gateway {top.HostsOf("city_b").Count}");
        var gwCity = top.Raw.Arr("cities").FirstOrDefault(x => x.Str("id") == "city_b");
        if (gwCity.ValueKind == JsonValueKind.Object)
            Check.Equal(gwCity.Long("capacity"), b.Long("capacity"), "city_b capacity: game server vs gateway");
        ctx.Note($"{me}: {string.Join(", ", lc.Arr("cities").Select(x => $"{x.Str("id")}{(x.Bool("local") == true ? "*" : "")} {x.Long("users")}/{x.Long("capacity")}"))}");
    }
}
