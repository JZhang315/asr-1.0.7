using System;
using System.Collections.Generic;
using System.Linq;
using Wickfall;

// Shows real battles through an imperfect connection, frame by frame, and checks what a player would see.
static class PlaybackTest
{
    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("failed: " + what);
    }

    private static List<Battle> SomeBattles()
    {
        var battles = new List<Battle>();
        using MatchClient match = MatchClient.StartOffline("Ann", 5);
        int acted = 0;
        match.StateChanged += s =>
        {
            if (s.Phase != Phases.Preparation || s.Round == acted || s.Players[s.Seat].Place > 0) return;
            acted = s.Round;
            for (int slot = 0; slot < 5; slot++) match.Buy(slot).ContinueWith(t => t.Exception);
            match.SetReady(true);
        };
        match.BattleStarted += battles.Add;
        match.Join();
        match.TimeScale = 5000;
        while (match.IsConnected)
        {
            match.Poll();
            System.Threading.Thread.Sleep(1);
        }
        return battles;
    }

    private static Battle Beginning(Battle whole, int until) => new Battle
    {
        Round = whole.Round, Seat = whole.Seat, Side = whole.Side, TickMs = whole.TickMs, MoveTicks = whole.MoveTicks,
        Fighters = whole.Fighters, Events = whole.Events.Where(e => e.Tick <= until).ToList(), KnownTicks = until,
    };

    // Runs one battle on a simulated connection. Returns the longest it had to stand still, in ms.
    private static double Show(Battle whole, Random random, int chunkMs, int leadMs, int delayMs, int jitterMs, int hitchMs)
    {
        const double serverSpeed = 1;
        int chunk = chunkMs / whole.TickMs, told = (chunkMs + leadMs) / whole.TickMs;
        var shown = Beginning(whole, Math.Min(told, whole.Ticks.Value));
        if (told >= whole.Ticks.Value) (shown.Complete, shown.Ticks, shown.Winner) = (true, whole.Ticks, whole.Winner);
        var news = new Queue<(double at, BattleNews piece)>();
        double arrived = 0;
        for (int from = told; from < whole.Ticks.Value; from += chunk)
        {
            int until = Math.Min(from + chunk, whole.Ticks.Value);
            double sent = from * whole.TickMs - leadMs;
            arrived = Math.Max(arrived, sent * serverSpeed + delayMs + random.NextDouble() * jitterMs);  // TCP keeps the order
            bool end = until == whole.Ticks.Value;
            news.Enqueue((arrived, new BattleNews
            {
                Round = whole.Round, Seat = whole.Seat, ElapsedMs = (int)sent, KnownTicks = until, Complete = end,
                Events = whole.Events.Where(e => e.Tick > from && e.Tick <= until).ToList(),
                Ticks = end ? whole.Ticks : null, Winner = end ? whole.Winner : null,
            }));
        }

        var playback = new BattlePlayback(shown);
        double now = delayMs, stood = 0, longest = 0;  // the first message took a while as well
        int lastTick = 0;
        var leapt = new Dictionary<int, int>();  // when
        playback.Happened += e =>
        {
            if (e.Type == BattleEventType.Leap) leapt[e.Source] = e.Tick;
        };
        for (int frame = 0; !playback.Done; frame++)
        {
            double dt = hitchMs > 0 && frame % 300 == 299 ? hitchMs : 10 + random.NextDouble() * 15;
            now += dt;
            while (news.Count > 0 && news.Peek().at <= now) Check(shown.Add(news.Dequeue().piece), "news fits the battle");
            var before = playback.Fighters.Select(f => (f.X, f.Y, f.ShownHp, f.Alive)).ToArray();
            double clockBefore = playback.Tick;
            playback.Advance(dt / 1000);

            Check(playback.Tick >= lastTick, "time never runs backwards");
            Check(playback.Tick <= shown.KnownTicks, "nothing is shown that is not known");
            Check(shown.Complete || (!playback.Won && !playback.Drawn && shown.Winner == null), "no early verdict");
            double ticks = playback.Tick - clockBefore + 1;  // at most, given whole ticks
            foreach (BattlePlayback.Fighter f in playback.Fighters)
            {
                var b = before[f.Index];
                double moved = Math.Sqrt((f.X - b.X) * (f.X - b.X) + (f.Y - b.Y) * (f.Y - b.Y));
                // Steps are one cell long; a leap crosses the whole grid in the same time.
                bool leaping = leapt.TryGetValue(f.Index, out int since) && playback.Tick - since <= whole.MoveTicks + ticks;
                Check(!b.Alive || moved <= ticks / whole.MoveTicks * (leaping ? 9 : 1.001) + 0.001, $"no jumps: {moved:0.00} cells in {ticks} ticks");
                Check(f.Lift >= 0 && f.Lift <= 1 && (leaping || f.Lift == 0), "only those who leap leave the ground");
                Check(f.ShownHp <= f.MaxHp + 0.01f, "health bar stays in its frame");
            }
            stood = playback.Waiting ? stood + dt : 0;
            longest = Math.Max(longest, stood);
            lastTick = playback.Tick;
            Check(frame < 20000, "it ends");
        }
        foreach (BattlePlayback.Fighter f in playback.Fighters) Check(f.Alive == f.Hp > 0, "the end is as it should be");
        Check(playback.Won == (whole.Winner == whole.Side), "the right winner");
        double serverEnd = whole.Ticks.Value * whole.TickMs;
        Check(now - serverEnd < delayMs + jitterMs + hitchMs + 700, $"in step with the server: {now - serverEnd:0} ms late");
        return longest;
    }

    public static void Run()
    {
        List<Battle> battles = SomeBattles();
        Check(battles.Count > 5 && battles.All(b => b.Complete), "battles to show");
        Check(battles.Sum(b => b.Events.Count(e => e.Type == BattleEventType.Move)) > 50, "with movement in them");
        var random = new Random(1);
        double good = 0, poor = 0, broken = 0;
        foreach (Battle b in battles)
        {
            good = Math.Max(good, Show(b, random, 3000, 1000, 40, 20, 0));
            poor = Math.Max(poor, Show(b, random, 3000, 1000, 250, 600, 300));
            broken = Math.Max(broken, Show(b, random, 3000, 1000, 500, 4000, 0));
        }
        Check(good == 0, $"a good connection never stands still: {good}");
        Check(poor == 0, $"nor does a poor one, thanks to the head start: {poor}");
        Check(broken > 0, "a broken one does, and still ends right");

        // Seen ahead of time, attacks can be animated so that they land on the moment.
        var playback = new BattlePlayback(battles.Last());
        var landing = new Dictionary<(int, int), float>();
        int attacks = 0;
        playback.Happened += e =>
        {
            if (e.Type != BattleEventType.Attack || e.Tick < 10) return;
            attacks++;
            Check(landing.TryGetValue((e.Source, e.Tick), out float progress) && progress > 0.85f, $"swing was at {progress}");
        };
        while (!playback.Done)
        {
            foreach (var (what, progress) in playback.Upcoming(0.2f)) landing[(what.Source, what.Tick)] = progress;
            playback.Advance(0.016);
        }
        Check(attacks > 20, "attacks to look at");
        Console.WriteLine($"playback ok: {battles.Count} battles over three connections; the worst stood still for {broken / 1000:0.0} s");
    }
}
