using System.Diagnostics;
using Arena.Client;
using Arena.Client.Portal;
using Arena.Client.Util;

namespace Arena.TestClient;

/// <summary>
/// The player portal in the console: the start sequence after login (image advertisements, then
/// news, then the main page) and the commands of the main page.
/// </summary>
public sealed class PortalConsole
{
    private readonly GameClient _client;
    private readonly string _cache;
    private readonly bool _openImages;
    private readonly double _adSeconds;
    private readonly string _version;

    public const string Help =
        "  portal: ads | news [id] | rewards | stats | profile [nickname|email|birthday <value>] | feedback [<bug|suggestion|account|other> <title> | <message>]\n" +
        "          files [id] | update [download]";

    public PortalConsole(GameClient client, Options o)
    {
        _client = client;
        _cache = o.Get("cache-dir", Path.Combine(Path.GetTempPath(), "arena-client-cache"));
        _openImages = o.GetBool("open-ads", false);
        _adSeconds = o.GetDouble("ad-seconds", 3);
        _version = o.Get("app-version", "1.0.0");
    }

    /// <summary>Runs once after a successful login. Problems with the portal never keep a player out of the game.</summary>
    public async Task StartSequenceAsync()
    {
        try
        {
            var portal = await _client.WaitForPortalAsync();
            if (portal == null) { SimpleLog.Raw("(this server has no player portal)"); return; }
            var home = await portal.GetHomeAsync();
            for (int i = 0; i < home.ImageAds.Count; i++)
            {
                await ShowAd(portal, home.ImageAds[i], $"advertisement {i + 1}/{home.ImageAds.Count}");
                // Shown long enough to look at; when input is scripted there is nobody to wait for.
                if (!Console.IsInputRedirected) await Task.Delay(TimeSpan.FromSeconds(_adSeconds));
            }
            if (home.News.Count > 0)
            {
                SimpleLog.Raw("");
                SimpleLog.Raw("===== News =====");
                foreach (var n in home.News) PrintNews(n, full: false);
            }
            var me = await portal.GetMeAsync();
            var update = await portal.CheckUpdateAsync(_version);
            SimpleLog.Raw("");
            SimpleLog.Raw("===== Main page =====");
            SimpleLog.Raw($"{(me.Account.Nickname.Length > 0 ? me.Account.Nickname : me.Account.Username)}   {me.Account.Coins} coins   " +
                          $"{me.Account.Streak} day(s) in a row{(me.Offer.Streak ? $" (+{me.Offer.StreakAmount} coins every {me.Offer.StreakDays} days)" : "")}");
            foreach (var t in home.TextAds) SimpleLog.Raw($"* {t.Title}: {t.Text}");
            if (update is { UpdateAvailable: true, Release: { } r })
                SimpleLog.Raw($"! {(r.Mandatory ? "Required update" : "Update")}: version {r.Version} is available (type: update download)");
        }
        catch (Exception e)
        {
            SimpleLog.Raw($"(portal not available: {e.GetBaseException().Message})");
        }
    }

    /// <summary>Handles a main page command. False when it is not one of ours.</summary>
    public async Task<bool> HandleAsync(string line)
    {
        var p = line.Split(' ', 2, StringSplitOptions.RemoveEmptyEntries);
        string rest = p.Length > 1 ? p[1].Trim() : "";
        string cmd = p[0].ToLowerInvariant();
        if (cmd is not ("ads" or "news" or "rewards" or "stats" or "profile" or "feedback" or "files" or "update")) return false;
        var portal = _client.Portal ?? throw new InvalidOperationException("no portal: log in first");
        switch (cmd)
        {
            case "ads":
            {
                var home = await portal.GetHomeAsync();
                foreach (var a in home.ImageAds) await ShowAd(portal, a, "advertisement");
                foreach (var a in home.TextAds) SimpleLog.Raw($"* {a.Title}: {a.Text}");
                if (home.ImageAds.Count + home.TextAds.Count == 0) SimpleLog.Raw("no advertisements");
                break;
            }
            case "news":
            {
                var page = await portal.GetNewsAsync();
                if (rest.Length == 0) { foreach (var n in page.Items) PrintNews(n, full: false); if (page.Total == 0) SimpleLog.Raw("no news"); break; }
                var one = page.Items.Find(n => n.Id.ToString() == rest);
                if (one == null) SimpleLog.Raw("no such news"); else PrintNews(one, full: true);
                break;
            }
            case "rewards":
            {
                var me = await portal.GetMeAsync();
                var page = await portal.GetRewardsAsync();
                SimpleLog.Raw($"{me.Account.Coins} coins from {page.Total} rewards");
                foreach (var r in page.Items) SimpleLog.Raw($"  {Time(r.AtMs)}  {KindName(r.Kind),-18} +{r.Amount}  (balance {r.Balance})");
                break;
            }
            case "stats":
            {
                var me = await portal.GetMeAsync();
                var a = me.Account;
                SimpleLog.Raw($"logins {a.Logins}, {a.Streak} day(s) in a row (best {a.BestStreak})");
                SimpleLog.Raw($"battles {a.Battles}, won {a.Wins}, lost {a.Losses}, kills {a.Kills}, deaths {a.Deaths}");
                foreach (var kv in me.RewardsByKind) SimpleLog.Raw($"  {KindName(kv.Key),-18} {kv.Value} coins");
                break;
            }
            case "profile":
            {
                var f = rest.Split(' ', 2, StringSplitOptions.RemoveEmptyEntries);
                var me = f.Length < 2 ? await portal.GetMeAsync() : f[0] switch
                {
                    "nickname" => await portal.UpdateProfileAsync(nickname: f[1]),
                    "email" => await portal.UpdateProfileAsync(email: f[1]),
                    "birthday" => await portal.UpdateProfileAsync(birthday: f[1]),
                    _ => throw new ArgumentException("profile nickname|email|birthday <value>"),
                };
                SimpleLog.Raw($"{me.Account.Username}: nickname '{me.Account.Nickname}', email '{me.Account.Email}', birthday '{me.Account.Birthday}'");
                break;
            }
            case "feedback":
            {
                if (rest.Length == 0)
                {
                    foreach (var f in (await portal.GetFeedbackAsync()).Items)
                        SimpleLog.Raw($"  {Time(f.CreatedMs)}  [{f.Status}] {f.Title}{(f.Reply.Length > 0 ? $"\n      answer: {f.Reply}" : "")}");
                    break;
                }
                int space = rest.IndexOf(' '), bar = rest.IndexOf('|');
                if (space < 0 || bar < space) throw new ArgumentException("feedback <bug|suggestion|account|other> <title> | <message>");
                var sent = await portal.SendFeedbackAsync(rest[..space], rest[(space + 1)..bar].Trim(), rest[(bar + 1)..].Trim());
                SimpleLog.Raw($"thank you, your feedback was sent (#{sent.Id})");
                break;
            }
            case "files":
            {
                var files = await portal.GetFilesAsync();
                if (rest.Length == 0) { foreach (var f in files) SimpleLog.Raw($"  {f.Id}  {f.Name}  ({f.Size} bytes)"); if (files.Count == 0) SimpleLog.Raw("no files"); break; }
                var file = files.Find(f => f.Id.ToString() == rest) ?? throw new ArgumentException("no such file");
                SimpleLog.Raw($"saved {await portal.DownloadAsync(file, Path.Combine(_cache, "downloads"), Percent(file.Size))}");
                break;
            }
            case "update":
            {
                var u = await portal.CheckUpdateAsync(_version);
                if (u is not { UpdateAvailable: true, Release: { } r }) { SimpleLog.Raw($"version {_version} is up to date"); break; }
                SimpleLog.Raw($"version {r.Version} ({r.Size} bytes){(r.Mandatory ? ", required" : "")}\n{r.Notes}");
                if (rest == "download") SimpleLog.Raw($"saved {await portal.DownloadAsync(r, Path.Combine(_cache, "downloads"), Percent(r.Size))} (checksum ok)");
                break;
            }
        }
        return true;
    }

    // A console cannot draw pictures: the image is downloaded and, with --open-ads, handed to the system's viewer.
    private async Task ShowAd(PortalClient portal, PortalAd ad, string label)
    {
        string? file = null;
        try { file = await portal.GetImageAsync(ad.Image, _cache); }
        catch (Exception e) { SimpleLog.Debug($"ad image: {e.Message}"); }
        SimpleLog.Raw("");
        SimpleLog.Raw($"===== {label}: {ad.Title} =====");
        if (ad.Text.Length > 0) SimpleLog.Raw(ad.Text);
        SimpleLog.Raw(file == null ? "(image not available)" : $"[image] {file}");
        if (file == null || !_openImages) return;
        try { Process.Start(new ProcessStartInfo(file) { UseShellExecute = true })?.Dispose(); }
        catch (Exception e) { SimpleLog.Raw($"(cannot open the image: {e.Message})"); }
    }

    private static void PrintNews(PortalNews n, bool full)
    {
        string body = n.Body.Replace("\r", "");
        if (!full && body.IndexOf('\n') is var cut and >= 0) body = body[..cut] + " ...";
        SimpleLog.Raw($"#{n.Id} {(n.Pinned ? "[pinned] " : "")}{n.Title}  ({Time(n.PublishMs)})\n    {body.Replace("\n", "\n    ")}");
    }

    private static IProgress<long> Percent(long size)
    {
        int last = -1;
        return new SyncProgress(done =>
        {
            int pct = size > 0 ? (int)(done * 100 / size) : 100;
            if (pct / 25 != last / 25 || last < 0) SimpleLog.Raw($"  {pct}%");
            last = pct;
        });
    }
    private sealed class SyncProgress(Action<long> report) : IProgress<long> { public void Report(long value) => report(value); }

    private static string Time(long ms) => DateTimeOffset.FromUnixTimeMilliseconds(ms).LocalDateTime.ToString("yyyy-MM-dd HH:mm");
    private static string KindName(string kind) => kind switch
    {
        "random_login" => "daily login", "birthday" => "birthday", "winner" => "victory", "streak" => "days in a row", _ => kind
    };
}
