using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Newtonsoft.Json;
using Wickfall;

// Plays a match, then watches its recording: it has to show the same, from any seat and any moment.
static class ReplayTest
{
    private static void Check(bool condition, string what)
    {
        if (!condition) throw new Exception("failed: " + what);
    }

    private static T Wait<T>(MatchClient match, Task<T> task)
    {
        Wait(match, (Task)task);
        return task.Result;
    }

    private static void Wait(MatchClient match, Task task)
    {
        for (int i = 0; !task.IsCompleted; i++)
        {
            Check(i < 5000, "an answer");
            match.Poll();
            Thread.Sleep(1);
        }
    }

    private static string CodeOf(Task task) => (task.Exception?.InnerException as WickfallException)?.Code;

    // Everything but the clock and the numbering.
    private static string Seen(Snapshot s) => JsonConvert.SerializeObject(new { s.Round, s.Phase, s.Loot, s.Opponent, s.Players, s.You, s.You.Shop, s.You.ShopLocked, s.You.FreeReroll });
    private static string Seen(Battle b) => JsonConvert.SerializeObject(new { b.Round, b.Seat, b.Side, b.Opponent, b.Loot, b.Echo, b.Fighters, b.Ticks, b.Winner, b.KnownTicks, b.Complete, b.Events });
    private static string Seen(Settlement s) => JsonConvert.SerializeObject(new { s.Round, s.Opponent, s.Loot, s.Echo, s.Outcome, s.Damage, s.Income, s.Place });

    private sealed class Log
    {
        public readonly Dictionary<(int, string), string> States = new Dictionary<(int, string), string>();  // as each phase begins
        public readonly List<string> Battles = new List<string>(), Settlements = new List<string>();
        public string Standings;

        public Log(MatchClient match)
        {
            match.StateChanged += s => States.TryAdd((s.Round, s.Phase), Seen(s));
            match.BattleStarted += b => Battles.Add(Seen(b));
            match.RoundSettled += s => Settlements.Add(Seen(s));
            match.Finished += r => Standings = JsonConvert.SerializeObject(r.Standings);
        }
    }

    private static (Log, byte[]) Play(ulong seed)
    {
        using MatchClient match = MatchClient.StartOffline("Zoë \"Z\" <b>", seed);
        var log = new Log(match);
        int acted = 0;
        match.StateChanged += s =>
        {
            if (s.Phase != Phases.Preparation || s.Round == acted || s.Players[s.Seat].Place > 0) return;
            acted = s.Round;
            for (int slot = 0; slot < 5; slot++) match.Buy(slot).ContinueWith(t => t.Exception);
            if (s.You.Choices.Count > 0) match.ChooseItem(0).ContinueWith(t => t.Exception);
            foreach (BoardUnit u in s.You.Board.Take(2)) match.MoveToBoard(u.Uid, s.Round % 8, u.Row).ContinueWith(t => t.Exception);
            match.LockShop(s.Round % 2 == 0);
            if (s.Round % 3 > 0) match.SetReady(true);
        };
        match.Join();
        match.TimeScale = 500;
        Check(match.Recording == null, "nothing before the end");
        while (match.IsConnected)
        {
            match.Poll();
            Thread.Sleep(1);
        }
        Check(match.Recording != null, "a recording");
        return (log, match.Recording);
    }

    public static void Run()
    {
        var (live, file) = Play(11);
        Replay replay = Replay.Load(file);
        Check(replay.Info.Players.Count == 8 && replay.Info.Players[0].Name == "Zoë \"Z\" <b>" && replay.Info.Players.Count(p => p.Bot) == 7, "who was in it");

        // Phase by phase, it shows what there was to see.
        using (MatchClient watched = MatchClient.StartReplay(replay))
        {
            var log = new Log(watched);
            int jumps = 0, results = 0;
            watched.Jumped += () => jumps++;
            watched.Finished += r => results++;
            Task early = watched.GetCatalog();
            watched.TimeScale = 0;
            Wait(watched, watched.Join());
            watched.Poll();
            Check(((Task<Catalog>)early).Result.Items.Count == 50, "the catalog of that day");
            while (!watched.Replay.AtEnd)
            {
                watched.Replay.JumpToNextPhase();
                watched.Poll();
            }
            foreach (var phase in live.States)
                Check(log.States.TryGetValue(phase.Key, out string then) && then == phase.Value, $"{phase.Key}:\nlive   {phase.Value}\nreplay {then}");
            Check(log.Battles.SequenceEqual(live.Battles) && live.Battles.Count > 8, $"battles: {log.Battles.Count} of {live.Battles.Count}");
            Check(log.Settlements.SequenceEqual(live.Settlements), "round results");
            Check(log.Standings == live.Standings && results == 1, "the end");

            // Nothing can be changed any more, but looked at from everywhere.
            Task buy = watched.Buy(0);
            Wait(watched, buy);
            Check(CodeOf(buy) == "replay", "actions fail");
            var random = new Random(3);
            watched.Replay.JumpToRound(5);
            watched.Poll();
            Check(watched.State.Round == 5 && watched.State.Phase == Phases.Preparation && watched.Result == null, "round 5");
            for (int seat = 7; seat >= 0; seat--)
            {
                watched.Replay.Seat = seat;
                watched.Poll();
                Check(watched.State.Seat == seat && watched.State.Round == 5 && watched.State.You.Health == watched.State.Players[seat].Health && watched.State.You.Bench.Count == 8, "seat " + seat);
                ScoutReport crew = Wait(watched, watched.Scout(seat));
                Check(crew.Crew.Count == watched.State.You.Board.Count && crew.Crew.Count(u => u.Item != null) == watched.State.You.Items.Count(i => i.On is int on && watched.State.You.Board.Any(u => u.Uid == on)), "scouting");
            }

            // To jump somewhere is the same as to play until there.
            Battle battle = null;
            watched.BattleStarted += b => battle = b;
            for (int i = 0; i < 40; i++)
            {
                watched.TimeScale = 0;
                watched.Replay.Seat = random.Next(8);
                watched.Replay.JumpTo(random.NextDouble() * watched.Replay.LengthMs);
                watched.Poll();
                watched.TimeScale = 400;
                double until = watched.Replay.PositionMs + 25000;
                while (watched.Replay.PositionMs < until && !watched.Replay.AtEnd)
                {
                    watched.Poll();
                    Thread.Sleep(1);
                }
                watched.TimeScale = 0;
                watched.Poll();
                string played = Seen(watched.State);
                int left = watched.PhaseLeftMs;
                double at = watched.Replay.PositionMs;
                watched.Replay.JumpTo(1);
                watched.Poll();
                battle = null;
                watched.Replay.JumpTo(at);
                watched.Poll();
                Check(Seen(watched.State) == played, $"at {at}:\nplayed {played}\njumped {Seen(watched.State)}");
                Check(Math.Abs(watched.PhaseLeftMs - left) < 100, $"time left at {at}: {left}, {watched.PhaseLeftMs}");
                if (battle != null) Check(new BattlePlayback(battle).Tick <= battle.Ticks && watched.State.Phase == Phases.Combat, "in the middle of a battle");
            }
        }

        // And simply from the beginning to the end, with someone else's battles beside it.
        using (MatchClient watched = MatchClient.StartReplay(replay, 3))
        {
            var rounds = new List<int>();
            int others = 0;
            double last = 0;
            watched.RoundSettled += s => rounds.Add(s.Round);
            watched.WatchedBattleStarted += b => { others++; TestPlayer.CheckReplay(b, Check); };
            watched.BattleStarted += b => TestPlayer.CheckReplay(b, Check);
            Wait(watched, watched.Join());
            Wait(watched, watched.Watch(0));
            watched.TimeScale = 1500;
            for (int i = 0; watched.Result == null; i++)
            {
                Check(i < 20000, "it ends");
                watched.Poll();
                Check(watched.Replay.PositionMs >= last, "forwards");
                last = watched.Replay.PositionMs;
                Thread.Sleep(1);
            }
            Check(rounds.SequenceEqual(Enumerable.Range(1, watched.Result.Standings[3].LastRound)) && others > 5, "every round: " + string.Join(",", rounds));
            Check(watched.IsConnected, "it stays open, to be watched again");
        }

        // Damaged files are refused, whatever is wrong with them.
        var chance = new Random(5);
        int refused = 0;
        for (int i = 0; i < 300; i++)
        {
            byte[] bad = i % 3 == 0 ? file.Take(chance.Next(file.Length)).ToArray() : (byte[])file.Clone();
            if (i % 3 != 0) for (int k = chance.Next(1, 4); k > 0; k--) bad[chance.Next(i % 3 == 1 ? 2000 : bad.Length)] ^= (byte)chance.Next(1, 256);
            try
            {
                Replay.Load(bad);
            }
            catch (WickfallException)
            {
                refused++;
            }
        }
        Check(refused == 300, "all damage is noticed: " + refused);

        Library(file, replay.Info.Match);
        Console.WriteLine($"replay ok: {replay.Info.Rounds} rounds in {file.Length / 1024} KB; {refused} of 300 damaged files refused");
    }

    private static void Library(byte[] file, string match)
    {
        string folder = Path.Combine(Path.GetTempPath(), "wickfall-" + Guid.NewGuid().ToString("N"));
        try
        {
            var library = new ReplayLibrary(folder, 3);
            Check(library.List().Count == 0 && !library.Has(match), "empty at first");
            Check(library.Save(file) && library.Has(match) && library.List().Single().Match == match, "saved");
            Check(library.Load(match).Info.Rounds > 10, "loaded");
            File.WriteAllText(Path.Combine(folder, "abc.wfr"), "nonsense");
            Check(library.List().Count == 1 && !library.Save(new byte[] { 1, 2, 3 }), "nonsense is left out");
            foreach (string name in new[] { "", null, "../x", "a/b", "A", "nobody" }) Check(!library.Has(name), "not a name: " + name);
            for (int i = 0; i < 5; i++)
            {
                Check(library.Save(Rename(file, match, "00" + i)) && library.Has("00" + i), "another, even if the others are from the future");
                File.SetLastWriteTimeUtc(Path.Combine(folder, "00" + i + ".wfr"), DateTime.UtcNow.AddMinutes(i + 1));
            }
            Check(Directory.GetFiles(folder).Length == 3 && library.Has("004") && library.Has("002") && !library.Has(match), "the oldest make room");
            Directory.CreateDirectory(Path.Combine(folder, "005.wfr"));  // nothing can be written there
            Check(!library.Save(Rename(file, match, "005")) && !File.Exists(Path.Combine(folder, "005.wfr.new")), "trouble with the disk");
            library.Delete("004");
            Check(!library.Has("004"), "deleted");
        }
        finally
        {
            if (Directory.Exists(folder)) Directory.Delete(folder, true);
        }
    }

    private static byte[] Rename(byte[] file, string from, string to)
    {
        int size = BitConverter.ToInt32(file, 4);
        byte[] header = System.Text.Encoding.UTF8.GetBytes(System.Text.Encoding.UTF8.GetString(file, 8, size).Replace(from, to));
        byte[] renamed = file.Take(4).Concat(BitConverter.GetBytes(header.Length)).Concat(header).Concat(file.Skip(8 + size)).ToArray();
        uint sum = ~0u;
        foreach (byte b in renamed.Take(renamed.Length - 4))
        {
            sum ^= b;
            for (int bit = 0; bit < 8; bit++) sum = (sum & 1) != 0 ? 0xEDB88320 ^ sum >> 1 : sum >> 1;
        }
        BitConverter.GetBytes(~sum).CopyTo(renamed, renamed.Length - 4);
        return renamed;
    }
}
