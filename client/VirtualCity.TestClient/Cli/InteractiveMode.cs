using System.Globalization;
using System.Text.Json;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;
using VirtualCity.TestClient.NetSim;

namespace VirtualCity.TestClient.Cli;

/// <summary>REPL for manual server testing.</summary>
public static class InteractiveMode
{
    private const string Help = @"commands:
  register <user> <pass> <nick>     login <user> <pass> [cityId] logout   (cityId: cluster/--gateway only)
  models                            select <modelId>             customize {json}
  cities                            enter <cityId>               leave
  tp <x> <z>                        walk <x> <z> [speed]         stop
  whereami                          players                      map [cityId]
  fac <facilityId>                  unfac                        profile [userId]
  chat <public|room:<id>> <text>    pm <userId> <text>           inv
  photo <title> <file>              takePhoto (current facility, default b_photo) + HTTPS PUT of the file
  photos [all|top]                  own photos (listPhotos mine:true) / exhibited photos in b_photo
  getphoto <id>                     download <id> <thumb|display> <outfile>
  op <opName> [{json}]              (raw request; e.g. op catalog {""facilityId"":""b_clothes""})
  stats                             snaps on|off                 drop (simulate connection loss)
  help                              quit";

    public static async Task<int> RunAsync(Args a, CancellationToken ct)
    {
        var common = CommonOptions.Parse(a, netsimInterruptsDefault: true);
        a.WarnUnused();
        NetSimProxy? proxy = null;
        if (common.ViaNetSim is { } prof)
            proxy = common.StartProxy(prof, common.NetSimInterrupts, m => Out.Warn(m));

        var conn = proxy != null ? common.Via(proxy, "repl") : common.Direct("repl");
        using var gateway = common.CreateGateway();
        await using var client = new GameClient(new GameClientOptions { Connection = conn, Gateway = gateway }, "repl");
        if (gateway != null) Out.Info($"cluster mode: register/login go through the gateway {gateway.BaseUrl}");
        bool showSnaps = false;
        client.Log += (_, m) => Out.Warn($"[client] {m}");
        client.EventReceived += (_, ev, e) => Out.Line($"<< {ev} {Json.Compact(e, 300)}", ConsoleColor.Cyan);
        client.SnapshotReceived += (_, s) =>
        {
            if (s.Correction is { } c)
                Out.Line($"<< CORRECTION → ({c.X:0.00},{c.Y:0.00},{c.Z:0.00}) yaw {c.Yaw:0}", ConsoleColor.Magenta);
            if (showSnaps && s.Entries.Count > 0)
                Out.Dim($"<< snapshot tick={s.ServerTick} ack={s.AckInputSeq} " +
                        string.Join(" ", s.Entries.Select(e => $"#{e.PlayerId}({e.X:0.0},{e.Z:0.0}){(e.LinkDead ? "LD" : "")}")));
        };
        client.Reconnected += (_, restored) => Out.Ok($"reconnected, restored={restored}");

        Out.Info($"connecting to {conn.Host}:{conn.Port} (TLS: {conn.Tls.Describe()}) …");
        try
        {
            var hello = await client.ConnectAsync(ct);
            Out.Ok($"connected: {client.Connection!.Protocol} {client.Connection.CipherSuite}, handshake {client.Connection.HandshakeTime.TotalMilliseconds:0} ms");
            Out.Ok($"hello: {Json.Compact(hello)}");
        }
        catch (Exception ex)
        {
            Out.Error($"connect failed: {ex.Message}");
            return 1;
        }
        Out.Raw(Help, ConsoleColor.DarkGray);

        using var media = new HttpsClient(common.Tls with { Sni = null }, common.MediaUrl);
        CancellationTokenSource? walkCts = null;
        while (!ct.IsCancellationRequested)
        {
            var line = await Task.Run(Console.ReadLine, ct);
            if (line == null) break;
            line = line.Trim();
            if (line.Length == 0) continue;
            var (cmd, rest) = SplitFirst(line);
            var parts = rest.Split(' ', StringSplitOptions.RemoveEmptyEntries);
            try
            {
                switch (cmd.ToLowerInvariant())
                {
                    case "help" or "?": Out.Raw(Help); break;
                    case "quit" or "exit": walkCts?.Cancel(); return 0;
                    case "register":
                        Need(parts, 3, "register <user> <pass> <nick>");
                        await Show(client.RegisterAsync(parts[0], parts[1], string.Join(' ', parts.Skip(2)), ct));
                        break;
                    case "login":
                        Need(parts, 2, "login <user> <pass> [cityId]");
                        if (client.UsesGateway)
                        {
                            await Show(client.LoginViaGatewayAsync(parts[0], parts[1], parts.Length > 2 ? parts[2] : null, ct));
                            Out.Info($"joined {client.ServerId} ({client.CurrentEndpoint.Host}:{client.CurrentEndpoint.Port}), city {client.CityId ?? "-"}");
                        }
                        else await Show(client.LoginAsync(parts[0], parts[1], ct));
                        break;
                    case "logout": await Show(client.RequestAsync("logout", null, null, ct)); break;
                    case "models": await Show(client.RequestAsync("listModels", null, null, ct)); break;
                    case "select": Need(parts, 1, "select <modelId>"); await Show(client.SelectCharacterAsync(parts[0], ct)); break;
                    case "customize": await Show(client.RequestAsync("customize", new { appearance = Json.Parse(rest) }, null, ct)); break;
                    case "cities": await Show(client.RequestAsync("listCities", null, null, ct)); break;
                    case "enter": Need(parts, 1, "enter <cityId>"); await Show(client.EnterCityAsync(parts[0], ct)); break;
                    case "leave": await Show(client.RequestAsync("leaveCity", null, null, ct)); break;
                    case "tp": Need(parts, 2, "tp <x> <z>"); await Show(client.TeleportAsync(D(parts[0]), D(parts[1]), ct)); break;
                    case "walk":
                    {
                        Need(parts, 2, "walk <x> <z> [speed]");
                        walkCts?.Cancel();
                        walkCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
                        double tx = D(parts[0]), tz = D(parts[1]), sp = parts.Length > 2 ? D(parts[2]) : 5.8;
                        var wct = walkCts.Token;
                        Out.Info($"walking from ({client.X:0.0},{client.Z:0.0}) to ({tx:0.0},{tz:0.0}) at {sp} m/s");
                        _ = Task.Run(async () =>
                        {
                            try
                            {
                                await client.WalkToAsync(tx, tz, sp, 10, wct);
                                Out.Ok($"arrived at ({client.X:0.0},{client.Z:0.0})");
                            }
                            catch (OperationCanceledException) { Out.Info("walk stopped"); }
                        }, wct);
                        break;
                    }
                    case "stop": walkCts?.Cancel(); break;
                    case "whereami": await Show(client.RequestAsync("whereAmI", null, null, ct)); break;
                    case "players":
                        Out.Info($"self: player #{client.PlayerId} at ({client.X:0.0},{client.Z:0.0}) city={client.CityId} facility={client.FacilityId}");
                        foreach (var p in client.Players.Values.OrderBy(p => p.PlayerId)) Out.Info("  " + p);
                        break;
                    case "map": await ShowMap(client, parts.FirstOrDefault(), ct); break;
                    case "fac": Need(parts, 1, "fac <facilityId>"); await Show(client.RequestAsync("enterFacility", new { facilityId = parts[0] }, null, ct)); break;
                    case "unfac": await Show(client.RequestAsync("leaveFacility", null, null, ct)); break;
                    case "profile":
                        await Show(client.RequestAsync("getProfile", parts.Length > 0 ? new { userId = long.Parse(parts[0], CultureInfo.InvariantCulture) } : null, null, ct));
                        break;
                    case "inv": await Show(client.RequestAsync("inventory", null, null, ct)); break;
                    case "chat":
                    {
                        var (chan, text) = SplitFirst(rest);
                        if (chan.StartsWith("room:", StringComparison.Ordinal))
                            await Show(client.ChatAsync("room", text, null, chan[5..], ct));
                        else
                            await Show(client.ChatAsync(chan, text, null, null, ct));
                        break;
                    }
                    case "pm":
                    {
                        var (to, text) = SplitFirst(rest);
                        await Show(client.ChatAsync("private", text, long.Parse(to, CultureInfo.InvariantCulture), null, ct));
                        break;
                    }
                    case "op":
                    {
                        var (op, json) = SplitFirst(rest);
                        if (op.Length == 0) throw new ArgumentException("op <opName> [{json}]");
                        object? fields = json.Length > 0 ? Json.Parse(json) : null;
                        await Show(client.RequestAsync(op, fields, null, ct));
                        break;
                    }
                    case "photo": await UploadPhoto(client, media, rest, ct); break;
                    case "photos":
                    {
                        var which = parts.FirstOrDefault();
                        object q = which is "all" or "top"
                            ? new { facilityId = "b_photo", sort = which == "top" ? "top" : "new", limit = 50 }
                            : new { mine = true, limit = 50 };
                        var r = await client.RequestAsync("listPhotos", q, null, ct);
                        if (!r.Ok) { await Show(Task.FromResult(r)); break; }
                        foreach (var ph in r.Root.Arr("photos"))
                            Out.Info($"  #{ph.Long("photoId"),-6} {ph.Str("status"),-10} {(ph.Bool("exhibited") == true ? "exhibited" : "private  ")} " +
                                     $"{ph.Long("width")}x{ph.Long("height")} ★{ph.Num("avgRating"):0.0}({ph.Long("ratingCount")}) by {ph.Str("nickname")}: {ph.Str("title")}");
                        Out.Ok($"{r.Root.Arr("photos").Count()} photo(s)");
                        break;
                    }
                    case "getphoto":
                        Need(parts, 1, "getphoto <photoId>");
                        await Show(client.RequestAsync("getPhoto", new { photoId = long.Parse(parts[0], CultureInfo.InvariantCulture) }, null, ct));
                        break;
                    case "download":
                    {
                        Need(parts, 3, "download <photoId> <thumb|display> <outfile>");
                        var g = await client.RequestAsync("getPhoto", new { photoId = long.Parse(parts[0], CultureInfo.InvariantCulture) }, null, ct);
                        if (!g.Ok) { await Show(Task.FromResult(g)); break; }
                        var url = parts[1] switch
                        {
                            "thumb" => g.Root.Str("photo.thumbUrl"),
                            "display" => g.Root.Str("photo.imageUrl"),
                            _ => throw new ArgumentException("variant must be thumb or display"),
                        };
                        if (url == null) { Out.Error($"no {parts[1]} URL (status {g.Root.Str("photo.status")})"); break; }
                        var res = await media.GetAsync(url, null, ct);
                        if (res.Code != 200) { Out.Error(res.Brief()); break; }
                        await File.WriteAllBytesAsync(parts[2], res.Body, ct);
                        Out.Ok($"{res.Body.Length} B {res.ContentType} → {parts[2]} ({res.Elapsed.TotalMilliseconds:0} ms); {JpegInfo.Parse(res.Body)}");
                        break;
                    }
                    case "stats": ShowStats(client); break;
                    case "snaps": showSnaps = parts.FirstOrDefault() != "off"; break;
                    case "drop": client.DropConnection(); break;
                    default: Out.Warn($"unknown command '{cmd}' (help)"); break;
                }
            }
            catch (JsonException ex) { Out.Error($"bad JSON: {ex.Message}"); }
            catch (FormatException ex) { Out.Error($"bad number: {ex.Message}"); }
            catch (ArgumentException ex) { Out.Error(ex.Message); }
            catch (Exception ex) when (ex is not OperationCanceledException || !ct.IsCancellationRequested)
            {
                Out.Error($"{ex.GetType().Name}: {ex.Message}");
            }
        }
        if (proxy != null) await proxy.DisposeAsync();
        return 0;
    }

    /// <summary><c>photo &lt;title&gt; &lt;file&gt;</c>: takePhoto + PUT the file to the signed upload URL.</summary>
    private static async Task UploadPhoto(GameClient client, HttpsClient media, string rest, CancellationToken ct)
    {
        int sp = rest.LastIndexOf(' ');
        if (sp <= 0) throw new ArgumentException("usage: photo <title> <file>");
        string title = rest[..sp].Trim(), file = rest[(sp + 1)..];
        var bytes = await File.ReadAllBytesAsync(file, ct);
        string type = Images.Sniff(bytes) ?? "application/octet-stream";
        var tp = await client.RequestAsync("takePhoto",
            new { facilityId = client.FacilityId ?? "b_photo", title, category = "general", exhibit = true }, null, ct);
        await Show(Task.FromResult(tp));
        if (!tp.Ok || tp.Root.Str("upload.url") is not { } url) return;
        Out.Info($"PUT {bytes.Length} B ({type}) → {media.Resolve(url).GetLeftPart(UriPartial.Path)}");
        var r = await media.PutAsync(url, bytes, type, ct);
        if (r.Code == 200) Out.Ok(r.Brief(400)); else Out.Error(r.Brief(400));
    }

    private static async Task Show(Task<GameResponse> t)
    {
        var r = await t;
        var text = $"{(r.Ok ? "OK " : "ERR")} {r.Op} ({r.Elapsed.TotalMilliseconds:0} ms) {Json.Compact(r.Root, 2000)}";
        if (r.Ok) Out.Ok(text); else Out.Error(text);
    }

    private static async Task ShowMap(GameClient c, string? city, CancellationToken ct)
    {
        var r = await c.RequestAsync("mapStatus", city != null ? new { cityId = city } : null, null, ct);
        if (!r.Ok) { Out.Error($"mapStatus: {r.Err} {r.Msg}"); return; }
        var m = r.Root.Get("map") ?? r.Root;
        Out.Info($"city {m.Str("city.id")} '{m.Str("city.name")}' status={m.Str("city.status")} users={m.Long("city.users")}/{m.Long("city.capacity")} minLevel={m.Long("city.minLevel")}");
        foreach (var z in m.Arr("zones"))
            Out.Info($"  zone {z.Str("id"),-12} interaction={z.Bool("interaction")} rect=({z.Num("rect.x0")},{z.Num("rect.z0")})-({z.Num("rect.x1")},{z.Num("rect.z1")})");
        foreach (var f in m.Arr("facilities"))
        {
            var parent = f.Str("parent");
            Out.Info($"  {(parent != null ? "    " : "")}{f.Str("id"),-14} {f.Str("type"),-16} {f.Str("status"),-9} {f.Long("occupancy")}/{f.Long("capacity")} minLv={f.Long("minLevel")} entrance=({f.Num("entrance.x")},{f.Num("entrance.z")})");
            foreach (var s in f.Arr("sections"))
                Out.Dim($"        section {s.Str("id")} {s.Str("kind")} {s.Str("status")} {s.Long("occupancy")}/{s.Long("capacity")}");
            foreach (var act in f.Arr("activities"))
                Out.Dim($"        match {act.Long("matchId")} {act.Str("mode")} {act.Str("state")}");
        }
        if (m.Get("self") is { ValueKind: JsonValueKind.Object } self)
            Out.Info($"  self at ({self.Num("x")},{self.Num("z")}) facility={self.Str("facilityId")}");
    }

    private static void ShowStats(GameClient c)
    {
        var conn = c.Connection;
        Out.Info($"RTT (CPING, all connections): {c.Rtt.Summary()}");
        if (conn != null)
        {
            var k = conn.Counters;
            Out.Info($"connection: open={conn.IsOpen} {conn.Protocol} tcp={conn.TcpConnectTime.TotalMilliseconds:0}ms tls={conn.HandshakeTime.TotalMilliseconds:0}ms lastFrame={conn.MsSinceLastFrame:0}ms ago");
            Out.Info($"frames in={k.FramesIn} out={k.FramesOut} wire in={k.WireBytesIn}B out={k.WireBytesOut}B requests={k.Requests} ok={k.ResponsesOk} err={k.ResponsesErr} timeouts={k.Timeouts}");
            Out.Info($"events={k.Events} snapshots={k.Snapshots} corrections={k.Corrections} moves sent={k.MovesSent} coalesced={k.MovesCoalesced} pings answered={k.PingsAnswered} protocolWarnings={k.ProtocolErrors}");
        }
        var cc = c.Counters;
        Out.Info($"reconnects attempts={cc.ReconnectAttempts} ok={cc.ReconnectSucceeded} restored={cc.ReconnectRestored} failed={cc.ReconnectFailed} linkDead={cc.LinkDeadDetections}");
    }

    private static (string, string) SplitFirst(string s)
    {
        s = s.Trim();
        int i = s.IndexOf(' ');
        return i < 0 ? (s, "") : (s[..i], s[(i + 1)..].Trim());
    }

    private static void Need(string[] p, int n, string usage)
    {
        if (p.Length < n) throw new ArgumentException($"usage: {usage}");
    }

    private static double D(string s) => double.Parse(s, NumberStyles.Float, CultureInfo.InvariantCulture);
}
