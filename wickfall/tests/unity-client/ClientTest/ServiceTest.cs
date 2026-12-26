using System;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;
using Wickfall;

// What happens to players while operators do their work: updates, notices, maintenance, reports, bans.
static class ServiceTest
{
    private static readonly HttpClient Http = new HttpClient();
    private static readonly List<TestPlayer> Players = new List<TestPlayer>();
    private static readonly List<Session> Others = new List<Session>();

    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("failed: " + what);
    }

    private static void Until(Func<bool> condition, string what)
    {
        DateTime deadline = DateTime.UtcNow.AddSeconds(20);
        while (!condition())
        {
            Check(DateTime.UtcNow < deadline, "timed out: " + what);
            foreach (TestPlayer p in Players) p.Session.Poll();
            foreach (Session s in Others) s.Poll();
            Thread.Sleep(1);
        }
    }

    private static string CodeOf(Task task, string what)
    {
        Until(() => task.IsCompleted, what);
        return (task.Exception?.InnerException as WickfallException)?.Code;
    }

    private static Session Try(int port, string name, NetworkSettings settings, List<string> stopped)
    {
        string token = null;
        var session = new Session("127.0.0.1", port, new SavedTokenLogin(() => token, t => token = t), settings);
        session.Stopped += stopped.Add;
        session.Start(name);
        Others.Add(session);
        return session;
    }

    public static void Run(int port, string region, int monitorPort, string key)
    {
        JObject Act(object order)
        {
            var request = new HttpRequestMessage(HttpMethod.Post, $"http://127.0.0.1:{monitorPort}/api/act")
            {
                Content = new StringContent(JObject.FromObject(order).ToString(), Encoding.UTF8, "application/json"),
            };
            request.Headers.Add("Authorization", "Bearer " + key);
            HttpResponseMessage answer = Http.SendAsync(request).Result;
            string body = answer.Content.ReadAsStringAsync().Result;
            Check(answer.IsSuccessStatusCode, body);
            return JObject.Parse(body);
        }

        // Who does not encrypt hears why; who meets the wrong server does not say a word to it, but keeps trying.
        var stopped = new List<string>();
        Try(port, "Plain", new NetworkSettings(), stopped);
        Until(() => stopped.Count == 1, "plain text is refused");
        Check(stopped[0] == "encryption_required", stopped[0]);
        Session wary = Try(port, "Wary", new NetworkSettings { Encrypted = true, TrustedCertificate = new string('0', 64) }, stopped);
        Until(() => wary.LastProblem != null, "the wrong certificate");
        Check(wary.LastProblem == "untrusted_server", wary.LastProblem);
        Session unsigned = Try(port, "Unsigned", new NetworkSettings { Encrypted = true }, stopped);
        Until(() => unsigned.LastProblem != null, "a certificate nobody has signed");
        Check(unsigned.LastProblem == "untrusted_server" && stopped.Count == 1, unsigned.LastProblem);

        // An old game.
        Act(new { @do = "min_build", build = 2, by = "tester" });
        NetworkSettings old = TestPlayer.Settings(), current = TestPlayer.Settings();
        (old.Build, current.Build) = (1, 2);
        Try(port, "Old", old, stopped);
        Until(() => stopped.Count == 2, "an old game is stopped");
        Check(stopped[1] == "update_required", stopped[1]);
        Session updated = Try(port, "Updated", current, stopped);
        Until(() => updated.Coordinator != null, "a new one gets in");
        Act(new { @do = "min_build", build = 0, by = "tester" });
        foreach (Session s in Others) s.Dispose();
        Others.Clear();

        TestPlayer Add(string name)
        {
            var p = new TestPlayer(name, port, Check);
            Players.Add(p);
            p.Session.Start(name);
            Until(() => p.Session.Coordinator != null, name + " logs in");
            return p;
        }

        // Notices reach those who are here and those who come later.
        TestPlayer ann = Add("Ann");
        CoordinatorClient her = ann.Session.Coordinator;
        Check(her.Service.Text == "" && her.Service.MaintenanceInSeconds == null && !her.Service.IsMaintenance, "nothing to say at first");
        int changes = 0;
        her.ServiceChanged += () => changes++;
        Act(new { @do = "notice", text = "Tournament tonight! \"Bring oil\" – 20:00", by = "tester" });
        Until(() => changes == 1, "a notice");
        Check(her.Service.Text == "Tournament tonight! \"Bring oil\" – 20:00", her.Service.Text);
        TestPlayer ben = Add("Ben");
        Until(() => ben.Session.Coordinator.Service.Text != "", "the same for those who come later");

        // Maintenance: nobody waits for a match that would not start.
        Check(CodeOf(her.EnterQueue(region), "queueing") == null && her.Queue != null, "in the queue");
        Act(new { @do = "maintenance", on = true, in_minutes = 5, by = "tester" });
        Until(() => changes == 2, "it is announced");
        Check(her.Service.MaintenanceInSeconds > 290 && her.Service.MaintenanceInSeconds <= 300 && her.Queue != null && her.Service.Text != "", "but has not begun");
        Act(new { @do = "maintenance", on = true, in_minutes = 0, by = "tester" });
        Until(() => her.Service.IsMaintenance && her.Queue == null, "it begins");
        Check(CodeOf(her.EnterQueue(region), "queueing") == "maintenance", "no new matches");
        Act(new { @do = "maintenance", on = false, by = "tester" });
        Act(new { @do = "notice", text = "", by = "tester" });
        Until(() => !her.Service.IsMaintenance && her.Service.MaintenanceInSeconds == null && her.Service.Text == "", "it is over");

        // Someone is reported, and banned in the middle of the match.
        Check(CodeOf(her.CreateLobby(region), "a lobby") == null, "a lobby");
        Check(CodeOf(ben.Session.Coordinator.JoinLobby(her.Lobby.Code), "joining it") == null, "both in it");
        Check(CodeOf(her.StartLobby(), "starting") == null, "it starts");
        Until(() => ann.Session.Match?.State != null && ben.Session.Match?.State != null, "both play");
        long he = ben.Session.Coordinator.Account;
        string match = her.Match.Match;
        for (int i = 0; i < 2; i++) Check(CodeOf(her.Report(he, match, ReportReasons.Teaming, "with the bots"), "a report") == null, "the same twice is once");
        Check(CodeOf(her.Report(he, "0123", ReportReasons.Name), "a report") == "not_a_member", "only about a match with them");
        Check(CodeOf(her.Report(her.Account, match, ReportReasons.Name), "a report") == "bad_request", "not about oneself");
        JToken found = Act(new { @do = "find", text = "ben" })["players"].Single();
        Check((long)found["account"] == he && (int)found["reports"] == 1 && (string)found["match"] == match, found.ToString());
        MatchClient his = ben.Session.Match;
        Act(new { @do = "ban", account = he, hours = 2, reason = "Playing together with bots", by = "tester" });
        Until(() => ben.StoppedBecause != null && !his.IsConnected, "he is out, of the match as well");
        long inTwoHours = DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 7200;
        Check(ben.StoppedBecause == "banned" && ben.Session.Ban.Reason == "Playing together with bots" && Math.Abs(ben.Session.Ban.UntilUnixSeconds.Value - inTwoHours) < 10, "and knows why");
        ben.StoppedBecause = null;
        ben.Session.Start(null);
        Until(() => ben.StoppedBecause == "banned", "he cannot come back");
        Check(ben.Session.Ban.Reason == "Playing together with bots", "and is told again");
        Check(ann.Session.Match != null && ann.Session.Match.IsConnected, "she plays on");
        Act(new { @do = "unban", account = he, by = "tester" });
        ben.Session.Start(null);
        Until(() => ben.Session.Coordinator != null, "forgiven");
        Act(new { @do = "rename", account = her.Account, name = "Anna", by = "tester" });
        Until(() => her.Profile.Name == "Anna", "another name");
        foreach (TestPlayer p in Players) p.Session.Dispose();
        Console.WriteLine("service ok");
    }
}
