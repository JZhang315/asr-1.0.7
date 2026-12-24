using System.Net;
using System.Net.Http.Headers;
using System.Net.Http.Json;
using System.Security.Cryptography;
using System.Text.Json;
using Arena.Client;
using Arena.Client.Portal;
using Arena.Client.Protocol;
using static Arena.TestClient.ScenarioCommand;

namespace Arena.TestClient;

/// <summary>
/// Portal cases of the scenario suite, end to end: game login, rewards announced over the game
/// connection, HTTP as the player and, with --admin-pass, as the administrator. The battle case
/// needs a server that fills rooms with bots (match_bot_fill_sec).
/// </summary>
public static class PortalScenario
{
    private static readonly TimeSpan Short = TimeSpan.FromSeconds(10);

    public static async Task Run(Options o, string stamp, Func<string, bool, GameClient> newClient, Func<string, Func<Task>, Task<bool>> test)
    {
        string pass = "portal-" + stamp;
        GameClient New(string name) => newClient(name, true);

        await test("portal_daily_reward_after_login", async () =>
        {
            await using var c = New("reward");
            var log = new FrameLog(c);
            var res = await c.LoginAsync($"sc_pr_{stamp}", pass);
            Expect(res.Result == Result.Ok, $"login {res.Result}");
            var portal = await c.WaitForPortalAsync();
            if (portal == null) Skip("the server has no portal");
            var before = (await portal!.GetMeAsync()).Offer;
            if (!before.RandomLogin) Skip("the daily reward is switched off");
            var notice = await log.WaitAsync(MsgId.S2C_RewardNotice, b => RewardNoticeMsg.Decode(b), Short);
            Expect(notice.Kind == RewardKind.RandomLogin, $"kind {notice.Kind}");
            Expect((long)notice.Amount >= before.RandomLoginMin && (long)notice.Amount <= before.RandomLoginMax, $"amount {notice.Amount} outside {before.RandomLoginMin}..{before.RandomLoginMax}");
            var me = await portal.GetMeAsync();
            Expect(me.Account.Coins == (long)notice.Balance && me.Account.Streak == 1 && me.Account.Logins == 1, $"account {me.Account}");
            // The second login of the day is counted but not paid.
            await using var again = New("reward2");
            await again.LoginAsync($"sc_pr_{stamp}", pass);
            var p2 = await again.WaitForPortalAsync();
            await Eventually(async () => (await p2!.GetMeAsync()).Account.Logins == 2, "second login not counted");
            Expect((await p2!.GetMeAsync()).Account.Coins == (long)notice.Balance, "paid twice");
        });

        await test("portal_profile_and_feedback", async () =>
        {
            await using var c = New("profile");
            await c.LoginAsync($"sc_pf_{stamp}", pass);
            var portal = await c.WaitForPortalAsync();
            if (portal == null) Skip("the server has no portal");
            var today = DateTime.Now;
            var me = await portal!.UpdateProfileAsync(nickname: "Zoë 🎮", birthday: $"2000-{today:MM-dd}");
            Expect(me.Account.Nickname == "Zoë 🎮", $"nickname {me.Account.Nickname}");
            if (me.Offer.Birthday) Expect(me.RewardsByKind["birthday"] == me.Offer.BirthdayAmount, $"birthday reward {me.RewardsByKind["birthday"]}");
            await ExpectError(HttpStatusCode.Conflict, () => portal.UpdateProfileAsync(birthday: "2000-01-01"));
            await ExpectError(HttpStatusCode.BadRequest, () => portal.UpdateProfileAsync(email: "nope"));
            var sent = await portal.SendFeedbackAsync("bug", "Title", "line 1\nline 2");
            var list = await portal.GetFeedbackAsync();
            Expect(list.Total == 1 && list.Items[0].Id == sent.Id && list.Items[0].Message == "line 1\nline 2" && list.Items[0].Status == "open", "feedback not stored");
            // Reconnecting refreshes the token of the same PortalClient.
            string token = c.SessionToken!; ulong id = c.AccountId;
            c.HardDrop();
            await Task.Delay(300);
            var rr = await c.ReconnectAsync(id, token);
            Expect(rr.Result == Result.Ok, $"reconnect {rr.Result}");
            Expect((await portal.GetMeAsync()).Account.Id == (long)id, "portal after reconnect");
        });

        await test("portal_winner_reward", async () =>
        {
            await using var c = New("winner");
            var log = new FrameLog(c);
            await c.LoginAsync($"sc_pw_{stamp}", pass);
            var portal = await c.WaitForPortalAsync();
            if (portal == null) Skip("the server has no portal");
            var offer = (await portal!.GetMeAsync()).Offer;
            if (!offer.Winner) Skip("the victory reward is switched off");
            var entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            var ended = new TaskCompletionSource<BattleEndMsg>(TaskCreationOptions.RunContinuationsAsynchronously);
            c.RoomEntered += _ => entered.TrySetResult();
            c.BattleEnded += m => ended.TrySetResult(m);
            await c.MatchAsync(2);
            try { await entered.Task.WaitAsync(Short); }
            catch (TimeoutException) { await c.CancelMatchAsync(); Skip("no opponent: start the server with --match_bot_fill_sec=1"); }
            // Fight the bot, then its base.
            while (!ended.Task.IsCompleted)
            {
                var s = c.LastSnapshot;
                if (s != null && c.State == ClientState.InBattle)
                {
                    var foeBase = s.BaseOfTeam((byte)(1 - c.MyTeam));
                    if (foeBase != null) c.Attack(foeBase.Value.UnitId);
                }
                await Task.WhenAny(ended.Task, Task.Delay(500));
            }
            var end = await ended.Task;
            bool won = end.Players.Exists(p => p.AccountId == c.AccountId && p.Won);
            await Eventually(async () => (await portal.GetMeAsync()).Account.Battles == 1, "battle not recorded");
            var me = await portal.GetMeAsync();
            Expect(me.Account.Wins == (won ? 1 : 0), $"wins {me.Account.Wins}, won={won}");
            if (won)
            {
                await Eventually(async () => (await portal.GetMeAsync()).RewardsByKind["winner"] == offer.WinnerAmount, "victory reward missing");
                await log.WaitAsync(MsgId.S2C_RewardNotice, b => RewardNoticeMsg.Decode(b), Short, n => n.Kind == RewardKind.Winner);
            }
            else Expect(me.RewardsByKind["winner"] == 0, "the loser was paid");
            Console.WriteLine($"        {(won ? "won" : "lost")}, victory coins {me.RewardsByKind["winner"]}");
        });

        if (!o.Has("admin-pass")) return;
        await test("portal_admin_ban_rewards_releases", async () =>
        {
            await using var c = New("banned");
            var log = new FrameLog(c);
            string user = $"sc_pb_{stamp}";
            await c.LoginAsync(user, pass);
            var portal = await c.WaitForPortalAsync();
            if (portal == null) Skip("the server has no portal");
            using var admin = new AdminWeb(portal!.Base);
            await admin.SignIn(o.Get("admin-user", "admin"), o.Get("admin-pass", ""));

            // Upload a release, then update as a player: check, download, checksum.
            byte[] package = RandomNumberGenerator.GetBytes(3_000_000);
            string version = $"{DateTime.UtcNow:yyyyMMdd}.{DateTime.UtcNow:HHmmss}";
            var file = await admin.Upload("app", "arena setup.zip", package);
            await admin.Json(HttpMethod.Post, "api/admin/releases", new { platform = "linux", version, fileId = file.GetProperty("id").GetInt64(), notes = "faster", mandatory = true });
            var update = await portal.CheckUpdateAsync("1.0.0", "linux");
            Expect(update.UpdateAvailable && update.Release!.Version == version && update.Release.Mandatory, $"update {update}");
            string dir = Path.Combine(Path.GetTempPath(), "arena-scenario-" + stamp);
            try
            {
                string path = await portal.DownloadAsync(update.Release!, dir);
                Expect((await File.ReadAllBytesAsync(path)).AsSpan().SequenceEqual(package), "download differs");
                // A download that stopped halfway continues.
                await File.WriteAllBytesAsync($"{path}.{update.Release!.Sha256[..8]}.part", package[..1_000_000]);
                long first = 0;
                await portal.DownloadAsync(update.Release, dir, new First(v => first = first == 0 ? v : first));
                Expect(first > 1_000_000 && (await File.ReadAllBytesAsync(path)).AsSpan().SequenceEqual(package), $"resume: first progress {first}");
            }
            finally { if (Directory.Exists(dir)) Directory.Delete(dir, true); }
            Expect((await portal.CheckUpdateAsync(version, "linux")).UpdateAvailable == false, "same version offered again");

            // A ban ends the session at once and blocks token and password.
            ulong id = c.AccountId; string token = c.SessionToken!;
            await admin.Json(HttpMethod.Put, $"api/admin/accounts/{id}", new { banned = true, banReason = "test" });
            var kick = await log.WaitAsync(MsgId.S2C_Kick, b => KickMsg.Decode(b), Short);
            Expect(kick.Reason == KickReason.Admin && kick.Message.Contains("test"), $"kick {kick.Reason} {kick.Message}");
            await ExpectError(HttpStatusCode.Unauthorized, () => portal.GetMeAsync());
            await using var d = New("banned2");
            Expect((await d.ReconnectAsync(id, token)).Result != Result.Ok, "token still works");
            Expect((await d.LoginAsync(user, pass)).Result == Result.AccountBanned, "login still works");
            await admin.Json(HttpMethod.Put, $"api/admin/accounts/{id}", new { banned = false });
            Expect((await d.LoginAsync(user, pass)).Result == Result.Ok, "login after unban");
        });
    }

    private sealed class First(Action<long> report) : IProgress<long> { public void Report(long value) => report(value); }

    private static async Task Eventually(Func<Task<bool>> condition, string what)
    {
        for (int i = 0; i < 50; i++) { if (await condition()) return; await Task.Delay(100); }
        Expect(false, what);
    }

    private static async Task ExpectError(HttpStatusCode status, Func<Task> call)
    {
        try { await call(); }
        catch (PortalException e) { Expect(e.Status == status, $"status {e.Status}, expected {status}"); return; }
        Expect(false, $"no error, expected {status}");
    }

    /// <summary>The administrator's browser: cookie session plus the X-Arena-Portal header.</summary>
    private sealed class AdminWeb : IDisposable
    {
        private readonly HttpClient _http;
        public AdminWeb(Uri baseAddress)
        {
            _http = new HttpClient(new HttpClientHandler { ServerCertificateCustomValidationCallback = (_, _, _, _) => true }) { BaseAddress = baseAddress };
            _http.DefaultRequestHeaders.Add("X-Arena-Portal", "1");
        }
        public Task SignIn(string username, string password) => Json(HttpMethod.Post, "api/auth/login", new { username, password });
        public Task<JsonElement> Json(HttpMethod method, string path, object body) =>
            Send(new HttpRequestMessage(method, path) { Content = new StringContent(JsonSerializer.Serialize(body), System.Text.Encoding.UTF8, "application/json") });
        public Task<JsonElement> Upload(string kind, string name, byte[] data)
        {
            var content = new ByteArrayContent(data);
            content.Headers.ContentType = new MediaTypeHeaderValue("application/octet-stream");
            return Send(new HttpRequestMessage(HttpMethod.Post, $"api/admin/files?kind={kind}&name={Uri.EscapeDataString(name)}") { Content = content });
        }
        private async Task<JsonElement> Send(HttpRequestMessage m)
        {
            using var res = await _http.SendAsync(m);
            Expect(res.IsSuccessStatusCode, $"{m.Method} {m.RequestUri}: {(int)res.StatusCode} {await res.Content.ReadAsStringAsync()}");
            return await res.Content.ReadFromJsonAsync<JsonElement>();
        }
        public void Dispose() => _http.Dispose();
    }
}
