using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Wickfall;

// Plays a whole match while the network between client and servers stalls, breaks and vanishes. What the
// player wants has to happen exactly once, and nothing the server says may be missed.
static class NetworkTest
{
    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("failed: " + what);
    }

    private sealed class Player
    {
        public readonly string Name;
        public readonly Session Session;
        public string StoppedBecause, Wrong;
        public int Overs, Lost, Reentries, Resent, Settled, Late, Checked;
        public MatchOver Over;
        public MatchResult Result;
        public readonly List<int> Rounds = new List<int>();
        public int FirstSeen;  // round; not always 1, because the match does not wait for long
        public readonly List<Task> Actions = new List<Task>();

        private readonly Random random;
        private Catalog catalog;
        private MatchClient match;
        private int actedInRound, sawRound;
        private DateTime actAt;
        private DateTime? lostAt;
        private double away;
        public double Longest;
        public string Story => (Result == null ? "no result! " : "") + (Over == null ? "no reward! " : "") + $"{Name} came back {Reentries} times, away for {away:0.0} s, {Longest:0.0} at once, {Settled} actions done, {Resent} sent again, {Late} too late, " +
                               $"{Checked} bills compared, {Rounds.Count} rounds";

        public Player(string name, string host, int port, NetworkSettings settings)
        {
            Name = name;
            random = new Random(name.GetHashCode());
            string token = null;
            Session = new Session(host, port, new SavedTokenLogin(() => token, t => token = t), settings);
            Session.LoggedIn += c => c.MatchOver += over =>
            {
                Overs++;
                Over = over;
            };
            Session.Stopped += code => StoppedBecause = code;
            Session.LinksChanged += () =>
            {
                if (Session.MatchLink == LinkState.Lost)
                {
                    Lost++;
                    lostAt = DateTime.UtcNow;
                }
                else if (lostAt != null)
                {
                    double gone = (DateTime.UtcNow - lostAt.Value).TotalSeconds;
                    lostAt = null;
                    away += gone;
                    Longest = Math.Max(Longest, gone);
                }
            };
            Session.EnteringMatch += entered =>
            {
                Check(entered.IsReturning == (match != null), "knows whether it is a return");
                if (entered.IsReturning)
                {
                    Reentries++;
                    Resent += entered.UnansweredActions;
                }
                match = entered;
                entered.StateChanged += s => FirstSeen = FirstSeen == 0 ? s.Round : FirstSeen;
                entered.RoundSettled += s => Rounds.Add(s.Round);
                entered.Finished += r => Result = r;
                Load(entered);
            };
        }

        private async void Load(MatchClient from)
        {
            try
            {
                catalog = await from.GetCatalog();
            }
            catch (WickfallException)
            {
                // The next connection asks again.
            }
        }

        // Some time in every round, and best of all while the connection is down.
        public void Tick()
        {
            Session.Poll();
            Snapshot s = Session.Match?.State;
            if (s == null || catalog == null || s.Phase != Phases.Preparation || s.Round == actedInRound || s.Players[s.Seat].Place > 0) return;
            if (s.Round != sawRound) (sawRound, actAt) = (s.Round, DateTime.UtcNow.AddMilliseconds(random.Next(1000)));
            if (DateTime.UtcNow >= actAt || Session.MatchLink == LinkState.Lost) Act(s);
        }

        // Spend in every possible way, and compare the bill with what succeeded.
        private async void Act(Snapshot s)
        {
            actedInRound = s.Round;
            int oil = s.You.Oil, bill = 0;
            bool free = s.You.FreeReroll, all = true;
            var bought = new List<Task>();
            async Task Pay(Task action, int price)
            {
                Actions.Add(action);
                try
                {
                    await action;
                    bill += price;
                    Settled++;
                }
                catch (WickfallException e)
                {
                    if (e.Code == "disconnected") Wrong = "a session never bothers the game with that";
                    if (e.Code == "too_late") Late++;
                    if (e.Code == "too_late" || e.Code == "eliminated" || e.Code == "match_over") all = false;
                    else if (e.Code != "not_enough_oil" && e.Code != "bench_full" && e.Code != "offer_changed") Wrong ??= $"{Name}, round {s.Round}: " + e.Code;
                }
            }
            int slot = s.You.Shop.FindIndex(def => def.HasValue);
            if (slot >= 0) bought.Add(Pay(match.Buy(slot), catalog.Units[s.You.Shop[slot].Value].Tier));
            bought.Add(Pay(match.Reroll(), free ? 0 : 2));
            if (s.Round % 3 == 0) bought.Add(Pay(match.BuyXp(), 4));
            await Task.WhenAll(bought);
            Snapshot now = match.State;
            if (all && now.Round == s.Round && now.Phase != Phases.Settlement)  // later, income has changed the sum
            {
                if (now.You.Oil != oil - bill) Wrong = $"{Name}, round {s.Round}: had {oil}, spent {bill}, but has {now.You.Oil}";
                Checked++;
            }
            Actions.Add(Swallow(match.SetReady(true)));
        }

        private static async Task Swallow(Task task)
        {
            try
            {
                await task;
            }
            catch (WickfallException)
            {
                // Too late for this round: then it has gone on without.
            }
        }
    }

    // The match ends in the very moment in which the player logs in again: all of it arrives at once.
    private static void EndingDuringLogin()
    {
        var listener = new System.Net.Sockets.TcpListener(System.Net.IPAddress.Loopback, 0);
        listener.Start();
        var heard = new System.Collections.Concurrent.ConcurrentQueue<string>();
        Task.Run(() =>
        {
            using System.Net.Sockets.TcpClient client = listener.AcceptTcpClient();
            var reader = new System.IO.StreamReader(client.GetStream());
            reader.ReadLine();
            const string how = "\"match\":\"m1\",\"place\":3,\"rating\":1010,\"delta\":10,\"rewards\":{\"xp\":5,\"wax\":1,\"levels_gained\":0}";
            byte[] all = System.Text.Encoding.UTF8.GetBytes(
                "{\"msg\":\"SharedObjects\",\"objects\":[]}\n{\"msg\":\"Ok\",\"id\":1,\"account\":7,\"name\":\"Ann\"}\n" +
                "{\"msg\":\"SharedObjectChanged\",\"type\":\"last_match\",\"id\":\"7\",\"version\":1,\"data\":{" + how + "}}\n{\"msg\":\"MatchRewards\"," + how + "}\n");
            client.GetStream().Write(all, 0, all.Length);
            for (string line; (line = reader.ReadLine()) != null;) heard.Enqueue(line);
        });
        var session = new Session("127.0.0.1", ((System.Net.IPEndPoint)listener.LocalEndpoint).Port, new SavedTokenLogin(() => "token", t => { }));
        var overs = new List<MatchOver>();
        session.LoggedIn += c => c.MatchOver += overs.Add;
        session.Start(null);
        DateTime deadline = DateTime.UtcNow.AddSeconds(10);
        while (!heard.Any(line => line.Contains("MatchEndSeen")) && DateTime.UtcNow < deadline)
        {
            session.Poll();
            Thread.Sleep(20);  // so that everything is there at once
        }
        Check(overs.Count == 1 && overs[0].Place == 3 && heard.Count(line => line.Contains("MatchEndSeen")) == 1, $"an ending during the login is told {overs.Count} times");
        session.Dispose();
        listener.Stop();
    }

    public static void Run(string host, int port, string region)
    {
        EndingDuringLogin();
        // About eight times faster than for a real 3G network, and so is the network in e2e.py.
        NetworkSettings plain = TestPlayer.Settings();
        var settings = new NetworkSettings
        {
            Encrypted = plain.Encrypted, TrustedCertificate = plain.TrustedCertificate,
            AskAfterSeconds = 0.5, LostAfterSeconds = 1.5, LostAfterChangeSeconds = 0.4, FirstAnswerSeconds = 0.6,
            FirstRetrySeconds = 0.07, LongestRetrySeconds = 1.2, LongestMatchRetrySeconds = 0.4,
        };
        var players = new List<Player> { new Player("Ann", host, port, settings), new Player("Ben", host, port, settings) };
        void Until(Func<bool> condition, string what, int seconds)
        {
            DateTime deadline = DateTime.UtcNow.AddSeconds(seconds);
            while (!condition())
            {
                Check(DateTime.UtcNow < deadline, "timed out: " + what + "; " + string.Join("; ", players.Select(p =>
                    $"{p.Name}: {p.Session.CoordinatorLink}, {p.Session.MatchLink}, {p.Session.LastProblem}, " +
                    $"round {p.Session.Match?.State?.Round} {p.Session.Match?.State?.Phase}, ready {p.Session.Match?.State?.You.Ready}, {p.Story}")));
                foreach (Player p in players)
                {
                    p.Tick();
                    Check(p.StoppedBecause == null, p.Name + " was stopped: " + p.StoppedBecause);
                    Check(p.Wrong == null, p.Wrong);
                }
                Thread.Sleep(1);
            }
        }

        foreach (Player p in players) p.Session.Start(p.Name);
        // Whatever goes wrong on the way into the match, look at what is true now, and ask again if need be.
        var asking = new Dictionary<Player, Task>();
        Until(() =>
        {
            foreach (Player p in players)
            {
                CoordinatorClient c = p.Session.Coordinator;
                if (c == null || c.Queue != null || c.Match != null || p.Session.Match != null) continue;
                if (asking.TryGetValue(p, out Task last) && !last.IsCompleted) continue;
                (asking[p] = c.EnterQueue(region)).ContinueWith(t => t.Exception);
            }
            return players.All(p => p.Session.Match?.State != null);
        }, "both are in a match", 20);
        DateTime began = DateTime.UtcNow;
        Until(() => players.All(p => p.Result != null && p.Over != null), "the match ends for both", 85);
        double took = (DateTime.UtcNow - began).TotalSeconds;
        Until(() => players.All(p => p.Actions.All(a => a.IsCompleted)), "no action is left hanging", 5);
        // The replay comes through as well, in however many attempts.
        var replays = players.Select(p => p.Session.GetReplay(p.Over.Match)).ToList();
        Until(() => replays.All(r => r.IsCompleted), "the replays are fetched", 30);
        // Each their own: who gets through to the queue much later ends up in another match.
        foreach (var (p, r) in players.Zip(replays, (p, r) => (p, r.Result.Info)))
            Check(r.Rounds == p.Result.Rounds && r.Match == p.Over.Match, $"and complete: {r.Rounds} of {p.Result.Rounds} rounds");
        foreach (Player p in players)
        {
            Check(p.Overs == 1, $"told once how it ended, not {p.Overs} times");
            Check(p.Result.Standings.Single(s => s.Name == p.Name).Place == p.Over.Place, "place");
            int last = p.Result.Standings.Single(s => s.Name == p.Name).LastRound;
            // From the first thing they saw; or earlier, if they had their seat already but the news of it got lost.
            Check(p.Rounds.Count > 0 && p.Rounds[0] <= p.FirstSeen && p.Rounds.SequenceEqual(Enumerable.Range(p.Rounds[0], last - p.Rounds[0] + 1)),
                  $"every round result once, in order, from {p.FirstSeen} to {last}: " + string.Join(",", p.Rounds));
            Check(p.Session.Match == null && p.Session.MatchLink == LinkState.Off, "out of the match");
            Check(p.Checked > 0, "nothing to compare: " + p.Story);
            p.Session.Dispose();
        }
        Check(players.Sum(p => p.Reentries) > 3 && players.Sum(p => p.Resent) > 0, "it was a bad network");
        Console.WriteLine($"network ok, {took:0} s: " + string.Join("; ", players.Select(p => p.Story)));
    }
}
