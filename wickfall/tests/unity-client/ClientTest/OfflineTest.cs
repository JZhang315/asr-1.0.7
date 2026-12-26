using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Wickfall;

static class OfflineTest
{
    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("failed: " + what);
    }

    private static void Finish(MatchClient match, Task task)
    {
        match.Poll();  // offline, everything is answered at once
        Check(task.IsCompleted, "answered in the next poll");
        task.GetAwaiter().GetResult();
    }

    // Plays one match as fast as it will go and returns a summary of all that happened.
    private static List<string> Play(ulong seed)
    {
        var log = new List<string>();
        using MatchClient match = MatchClient.StartOffline("Zoë", seed);
        MatchResult result = null;
        bool closed = false;
        var unwearable = new HashSet<int>();  // items for the whole crew
        int own = 0, watched = 0, settled = 0, acted = 0, worn = 0;
        match.StateChanged += s =>
        {
            log.Add($"{s.Round} {s.Phase} {s.You.Health} {s.You.Oil}");
            if (s.Phase != Phases.Preparation || s.Round == acted || s.Players[s.Seat].Place > 0) return;
            acted = s.Round;
            int slot = s.You.Shop.FindIndex(def => def.HasValue);
            if (slot >= 0) match.Buy(slot).ContinueWith(t => t.Exception);
            if (s.You.Choices.Count > 0) match.ChooseItem(0).ContinueWith(t => t.Exception);
            OwnedItem spare = s.You.Items.Find(i => i.On == null && !unwearable.Contains(i.Id));
            BoardUnit bare = s.You.Board.Find(u => s.You.ItemOf(u) == null);
            if (spare != null && bare != null) match.EquipItem(spare.Id, bare.Uid).ContinueWith(t => t.IsFaulted && unwearable.Add(spare.Id));
            worn = Math.Max(worn, s.You.Items.Count(i => i.On != null));
            match.SetReady(true);
        };
        match.BattleStarted += b => { own++; TestPlayer.CheckReplay(b, Check); };
        match.WatchedBattleStarted += b => { watched++; TestPlayer.CheckReplay(b, Check); };
        match.RoundSettled += s => settled++;
        match.Finished += r => result = r;
        match.Disconnected += () => closed = true;

        Check(match.IsOffline && match.State == null, "nothing starts before joining");
        Finish(match, match.Join());
        Check(match.State.Players[0].Name == "Zoë" && match.State.Players.Skip(1).All(p => p.Bot), "one player, seven bots");
        Finish(match, match.Watch(4));
        match.TimeScale = 2000;
        DateTime deadline = DateTime.UtcNow.AddSeconds(20);
        while (!closed)
        {
            match.Poll();
            Thread.Sleep(1);
            Check(DateTime.UtcNow < deadline, "the match ends");
        }
        Check(result != null && result.Standings.Select(s => s.Place).OrderBy(p => p).SequenceEqual(Enumerable.Range(1, 8)), "places");
        Check(own > 5 && watched > 5 && settled == own && result.Standings[0].LastRound == own, $"rounds: {own} {watched} {settled}");
        Check(!match.IsConnected && match.Buy(0).IsFaulted, "over is over");
        Check(worn > 0, "items are worn");
        log.Add(string.Join(",", result.Standings.Select(s => $"{s.Place}/{s.Won}/{s.Lost}/{s.Level}")));
        return log;
    }

    public static void Run()
    {
        using (MatchClient match = MatchClient.StartOffline("Ann"))
        {
            int changes = 0;
            match.StateChanged += s => changes++;
            Finish(match, match.Join());
            Check(match.PhaseLeftMs > 29000, "the usual time to prepare");
            Task<Catalog> catalog = match.GetCatalog();
            Finish(match, catalog);
            Check(catalog.Result.Units.Count(u => u.IsHero) == 60 && catalog.Result.Items.Count == 50, "catalog");
            Task bad = match.Sell(999);
            match.Poll();
            Check((bad.Exception?.InnerException as WickfallException)?.Code == "no_such_unit", "refusals look the same");

            match.TimeScale = 0;
            int before = changes;
            for (int i = 0; i < 20; i++)
            {
                match.Poll();
                Thread.Sleep(5);
            }
            Task snapshot = match.Buy(0);
            Finish(match, snapshot);
            int leftWhenPaused = match.PhaseLeftMs;
            Thread.Sleep(50);
            Finish(match, match.LockShop(true));
            Check(match.PhaseLeftMs == leftWhenPaused && changes == before + 2, "paused, but still taking orders");

            match.TimeScale = 1;
            match.Poll();
            Thread.Sleep(600);  // as if the app had been suspended
            match.Poll();
            Finish(match, match.LockShop(false));
            Check(leftWhenPaused - match.PhaseLeftMs <= 600, "a long gap does not count in full");
        }
        List<string> first = Play(42), second = Play(42), other = Play(43);
        Check(first.Last() == second.Last(), "same seed and play, same result");
        Check(first.Last() != other.Last(), "another seed, another match");
        Console.WriteLine($"offline ok: {first.Count} states, result {first.Last()}");
    }
}
