// Plays real matches against real servers with the code the Unity package ships.
// Usage: ClientTest <coordinator port> <region> [steam ticket: only log in with it]
//        ClientTest offline   (needs the native plugin where the system finds it)
//        ClientTest network <host> <coordinator port> <region>   (with a bad network in between)
//        ClientTest service <coordinator port> <region> <monitor port> <admin key>
// With WICKFALL_FINGERPRINT everything is encrypted, and the coordinator has to have that certificate.
using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Wickfall;

if (args[0] == "offline")
{
    OfflineTest.Run();
    PlaybackTest.Run();
    ReplayTest.Run();
    return;
}
if (args[0] == "network")
{
    NetworkTest.Run(args[1], int.Parse(args[2]), args[3]);
    return;
}
if (args[0] == "service")
{
    ServiceTest.Run(int.Parse(args[1]), args[2], int.Parse(args[3]), args[4]);
    return;
}
int port = int.Parse(args[0]);
string region = args[1];
var players = new List<TestPlayer>();
TestPlayer cat = null;  // not in the match, only watching
SpectatorClient spectator = null;

void Check(bool condition, string what)
{
    if (!condition) throw new Exception("failed: " + what);
}

// Stands in for Unity's frame loop.
void Until(Func<bool> condition, string what, int seconds = 40)
{
    DateTime deadline = DateTime.UtcNow.AddSeconds(seconds);
    while (!condition())
    {
        Check(DateTime.UtcNow < deadline, "timed out: " + what);
        foreach (TestPlayer p in players) p.Session.Poll();
        cat?.Session.Poll();
        spectator?.Poll();
        Thread.Sleep(1);
    }
}

T Await<T>(Task<T> task, string what)
{
    Until(() => task.IsCompleted, what);
    return task.GetAwaiter().GetResult();
}

void Do(Task task, string what)
{
    Until(() => task.IsCompleted, what);
    task.GetAwaiter().GetResult();
}

void Fails(Task task, string code)
{
    Until(() => task.IsCompleted, "failure " + code);
    Check((task.Exception?.InnerException as WickfallException)?.Code == code, $"expected {code}, got {task.Exception?.InnerException}");
}

TestPlayer Add(string name)
{
    var p = new TestPlayer(name, port, Check);
    players.Add(p);
    p.Session.Start(name);
    Until(() => p.Session.Coordinator != null, name + " logs in");
    return p;
}

if (args.Length > 2)
{
    int released = 0;
    var login = new SteamLogin(() => Task.FromResult(args[2]), () => "Zoë *the* Great", () => released++);
    var steam = new TestPlayer("unused", port, Check, login);
    players.Add(steam);
    steam.Session.Start(null);
    Until(() => steam.Session.Coordinator != null || steam.StoppedBecause != null, "Steam login");
    Check(steam.StoppedBecause == null, "Steam login refused: " + steam.StoppedBecause);
    Check(released == 1 && steam.Token == null, "ticket released, nothing stored");
    Console.WriteLine("client ok: Steam account named " + steam.Session.Coordinator.Profile.Name);
    steam.Session.Dispose();
    return;
}

TestPlayer ann = Add("Ann"), ben = Add("Ben");
Check(ann.Token != null && ann.Session.Coordinator.Profile.Name == "Ann", "profile arrives with the login");
Until(() => Await(ann.Session.Coordinator.GetRegions(), "regions").Any(r => r.Name == region && r.Available), "region");

Do(ann.Session.Coordinator.CreateParty(), "party");
string partyCode = ann.Session.Coordinator.Party.Code;  // already there when the request completes
Fails(ben.Session.Coordinator.JoinParty("nope"), "no_such_party");
Do(ben.Session.Coordinator.JoinParty(partyCode), "join");
Until(() => ann.Session.Coordinator.Party.Members.Count == 2, "Ann sees Ben");
Do(ann.Session.Coordinator.EnterQueue(region), "queue");
Check(ann.Session.Coordinator.Queue != null, "queued");
Until(() => players.All(p => p.Session.Match?.State != null), "both are seated without asking");
Check(ann.Session.Coordinator.Match.Match == ben.Session.Coordinator.Match.Match, "same match");
Check(ann.Session.Coordinator.Lobby is { Matchmade: true, State: "playing", Members: { Count: 2 } }, "in one lobby");

Catalog catalog = Await(ann.Session.Match.GetCatalog(), "catalog");
Check(catalog.Units.Count(u => u.IsHero) == 60 && catalog.Units.Select((u, i) => u.Def == i).All(x => x), "catalog is indexed by def");
Check(catalog.Items.Count == 50 && catalog.Items.Select((x, i) => x.Def == i && x.Text.Length > 5).All(x => x), "items, too");
foreach (UnitInfo u in catalog.Units.Where(u => u.Ability != null))
    Check(Enumerable.Range(1, 3).All(star => u.Ability.Describe(star, catalog) is { Length: > 20 } text && !text.Contains(u.Ability.Kind + " ")), u.Name + ": " + u.Ability.Describe(1, catalog));
Check(ReferenceEquals(Await(ben.Session.Match.GetCatalog(), "catalog"), catalog), "downloaded only once");
Check(Await(ann.Session.Match.Scout(ben.Session.Match.State.Seat), "scout").Crew != null, "scouting");
Do(ann.Session.Match.Buy(0), "buy");
Check(ann.Session.Match.State.You.Shop[0] == null && ann.Session.Match.State.You.Bench[0] != null, "bought");
Fails(ann.Session.Match.Buy(0), "empty_slot");
Do(ann.Session.Match.MoveToBoard(ann.Session.Match.State.You.Bench[0].Uid, 6, 2), "move");
Check(ann.Session.Match.State.You.Board.Single() is { Col: 6, Row: 2 }, "moved");

// Cat watches from outside, Ann looks over Ben's shoulder.
cat = new TestPlayer("Cat", port, Check);
cat.Session.Start("Cat");
Until(() => cat.Session.Coordinator != null, "Cat logs in");
SpectatorPass pass = Await(cat.Session.Coordinator.Spectate(ann.Session.Coordinator.Account), "pass");
spectator = Await(SpectatorClient.Connect(pass), "spectator connection");
int spectated = 0, statuses = 0;
MatchResult spectatedResult = null;
Battle lastSpectated = null;
spectator.BattleStarted += b =>
{
    spectated++;
    Check(b.Seat == spectator.State.Watching, "the battle of whoever is being watched");
    if (lastSpectated != null) statuses += lastSpectated.Events.Count(e => e.Type == BattleEventType.Status && e.Status != StatusKind.Unknown && e.Strength > 0);
    Check(!b.Events.Any(e => e.Type == BattleEventType.Unknown || (e.Type == BattleEventType.Status && e.Status == StatusKind.Unknown)), "all events understood");
    if (lastSpectated != null) TestPlayer.CheckReplay(lastSpectated, Check);
    lastSpectated = b;
};
spectator.Finished += r => spectatedResult = r;
Do(spectator.Join(pass.Ticket), "spectator joins");
Do(spectator.Watch(ben.Session.Match.State.Seat), "watch Ben");
Check(spectator.State.Watching == ben.Session.Match.State.Seat && spectator.State.Players.Count == 8, "spectator view");
Check(catalog.Units.Any(u => u.Ability?.SideEffect?.IsBuff == true) && catalog.Units.Any(u => u.Ability?.CooldownSeconds > 0), "ability details");

// Lose both links mid-match. The session has to notice and come back by itself.
MatchClient before = ann.Session.Match;
CoordinatorClient beforeCoordinator = ann.Session.Coordinator;
before.Dispose();
beforeCoordinator.Dispose();
Until(() => ann.Session.Coordinator != null && ann.Session.Coordinator != beforeCoordinator, "coordinator reconnect");
Until(() => ann.Session.Match?.State != null && ann.Session.Match != before, "match reconnect");
Check(ann.Session.Match.State.You.Board.Single() is { Col: 6, Row: 2 }, "nothing was lost");
Check(ann.Session.Coordinator.Party.Members.Count == 2, "still in the party");

Do(ann.Session.Match.Watch(ben.Session.Match.State.Seat), "Ann watches Ben");
foreach (TestPlayer p in players) p.AutoPlay = true;
// Cut Ann off again in the middle of things. She must still hear how every single round went.
Until(() => ann.SettledRounds.Count >= 3, "some rounds");
MatchAssignment assigned = ann.Session.Coordinator.Match;
Check(assigned.Players.Count == 2 && assigned.Players.Any(m => m.Name == "Ben"), "knows who is in the match");
ann.Session.Match.Dispose();
Until(() => players.All(p => p.Over != null && p.Result != null), "the match finishes", 50);
foreach (TestPlayer p in players)
{
    CoordinatorClient c = p.Session.Coordinator;
    Check(p.Result.Standings.Count == 8, "standings");
    Check(p.Result.Standings.Single(s => s.Account == c.Account).Place == p.Over.Place, "place");
    Check(c.Profile.Games == 1 && c.Profile.Rating == p.Over.Rating && c.Profile.Recent[0].Place == p.Over.Place, "profile");
    Check(c.Match == null && c.Lobby == null && p.Session.Match == null, "back out of the match");
    Check(p.Over.Rewards.Xp >= 20 && c.Profile.Wax == p.Over.Rewards.Wax && c.Profile.Level >= 1 && c.Profile.XpNeeded >= 100, "rewards");
    Check(p.Battles > 5 && p.Settlements > 5, "saw the rounds");
    int last = p.Result.Standings.Single(s => s.Account == c.Account).LastRound;
    Check(p.SettledRounds.SequenceEqual(Enumerable.Range(1, last)), "every round result once, in order: " + string.Join(",", p.SettledRounds));
}
// The match has been recorded. Ann's device keeps it by itself; Ben fetches it when he wants to see it.
Until(() => ann.Replays.Has(assigned.Match), "the replay is saved");
Check(ann.Session.Coordinator.Profile.Recent[0].HasReplay && !ben.Replays.Has(assigned.Match), "and the profile says so");
float progress = 0;
foreach ((TestPlayer who, Replay replay) in new[] { (ann, Await(ann.Session.GetReplay(assigned.Match), "from the device")), (ben, Await(ben.Session.GetReplay(assigned.Match, x => progress = x), "from the server")) })
{
    Check(replay.Info.Match == assigned.Match && replay.Info.Players[replay.Info.SeatOf(who.Session.Coordinator.Account)].Place == who.Over.Place, "their own place");
    using MatchClient rerun = MatchClient.StartReplay(replay, replay.Info.SeatOf(who.Session.Coordinator.Account));
    MatchResult result = null;
    rerun.Finished += r => result = r;
    Task entering = rerun.Join();
    rerun.Replay.JumpTo(rerun.Replay.LengthMs);
    for (int i = 0; i < 100 && result == null; i++) rerun.Poll();
    Check(entering.IsCompletedSuccessfully && result.Standings.Select(s => s.Place).SequenceEqual(who.Result.Standings.Select(s => s.Place)), "the same end");
}
Check(progress == 1 && ben.Replays.Has(assigned.Match), "fetched once, kept from then on");
Fails(ben.Session.GetReplay("0123456789abcdef"), "no_such_replay");

// Someone who only comes back after the end still learns how it ended.
MatchClient late = Await(MatchClient.Connect(assigned), "late connection");
MatchResult lateResult = null;
late.Finished += r => lateResult = r;
Task lateJoin = late.Reconnect(assigned.Ticket, 5);
DateTime patience = DateTime.UtcNow.AddSeconds(5);
while (late.IsConnected && DateTime.UtcNow < patience)
{
    late.Poll();
    Thread.Sleep(1);
}
Check(lateJoin.IsCompletedSuccessfully && lateResult != null && lateResult.Standings.Count == 8, "result for latecomers");
Until(() => spectatedResult != null, "the spectator sees the end");
Check(players.Sum(p => p.Worn) > 0, "items are worn");
Check(spectated > 5 && statuses > 0 && ann.Watched > 5 && ben.Watched == 0, $"watching: {spectated}, {statuses}, {ann.Watched}");
Check(players.Sum(p => p.Partial) > 5, "battles were told in pieces");
Check(spectatedResult.Standings.All(s => s.Won + s.Lost + s.Drawn == s.LastRound && s.Crew.Count <= s.Level + 1), "records");  // one more with a City Charter
Check(Await(ann.Session.Coordinator.GetLeaderboard(), "leaderboard").Count == 2, "leaderboard");

// The saved token leads back to the same account, and the older session gives way for good.
var again = new TestPlayer("ignored", port, Check) { Token = ann.Token };
players.Add(again);
again.Session.Start("ignored");
Until(() => again.Session.Coordinator != null && ann.StoppedBecause != null, "resume");
Check(again.Session.Coordinator.Account == ann.Session.Coordinator?.Account || ann.Session.Coordinator == null, "same account");
Check(again.Session.Coordinator.Profile.Name == "Ann" && again.Session.Coordinator.Profile.Games == 1, "same profile");
Check(ann.StoppedBecause == "logged_in_elsewhere", "evicted, not fighting back");

foreach (TestPlayer p in players) p.Session.Dispose();
cat.Session.Dispose();
spectator.Dispose();
Console.WriteLine($"client ok: {players.Sum(p => p.Battles)} battles replayed");

sealed class TestPlayer
{
    public readonly Session Session;
    public readonly ReplayLibrary Replays = new ReplayLibrary(System.IO.Path.Combine(System.IO.Path.GetTempPath(), "wickfall-" + Guid.NewGuid().ToString("N")));
    public string Token;
    public string StoppedBecause;
    public bool AutoPlay;
    public MatchOver Over;
    public MatchResult Result;
    public int Battles, Settlements, Watched, Partial, Worn;
    public readonly List<int> SettledRounds = new List<int>();

    private readonly Action<bool, string> check;
    private int actedInRound;

    public static NetworkSettings Settings()
    {
        string fingerprint = Environment.GetEnvironmentVariable("WICKFALL_FINGERPRINT");
        return new NetworkSettings { Encrypted = fingerprint != null, TrustedCertificate = fingerprint };
    }

    public TestPlayer(string name, int port, Action<bool, string> check, ILogin login = null)
    {
        this.check = check;
        Session = new Session("127.0.0.1", port, login ?? new SavedTokenLogin(() => Token, t => Token = t), Settings(), Replays) { SavesReplays = name == "Ann" };
        Session.LoggedIn += c => c.MatchOver += over => Over = over;
        Session.Stopped += reason => StoppedBecause = reason;
        Session.EnteringMatch += match =>
        {
            long seq = -1;
            match.StateChanged += s =>
            {
                check(s.Seq > seq, "snapshots arrive in order");
                seq = s.Seq;
                Act(match, s);
            };
            Battle own = null, watched = null;
            match.BattleStarted += b =>
            {
                own = b;
                Replay(match, b);
            };
            match.WatchedBattleStarted += b =>
            {
                Watched++;
                if (watched != null) CheckReplay(watched, check);
                watched = b;
            };
            match.RoundSettled += s =>
            {
                Settlements++;
                SettledRounds.Add(s.Round);
                if (own == null || own.Round != s.Round) return;  // away for the battle
                CheckReplay(own, check);  // told completely by now, and leading to what the settlement says
                check((s.Outcome == "win") == (own.Winner == own.Side) && (s.Outcome == "draw") == (own.Winner < 0), "outcome");
                own = null;
            };
            match.Finished += r => Result = r;
        };
    }

    private void Act(MatchClient match, Snapshot s)
    {
        if (!AutoPlay || s.Phase != Phases.Preparation || s.Round == actedInRound || s.Players[s.Seat].Place > 0) return;
        actedInRound = s.Round;
        int slot = s.You.Shop.FindIndex(def => def.HasValue);
        if (slot >= 0) Forget(match.Buy(slot));
        if (s.You.Choices.Count > 0) Forget(match.ChooseItem(s.You.Choices.Count - 1));
        // Whatever we have goes to whoever stands there without anything.
        var bare = new Queue<BoardUnit>(s.You.Board.Where(u => s.You.ItemOf(u) == null));
        foreach (OwnedItem item in s.You.Items.Where(i => i.On == null))
            if (bare.Count > 0) Forget(match.EquipItem(item.Id, bare.Dequeue().Uid));
        Worn = Math.Max(Worn, s.You.Items.Count(i => i.On != null));
        Forget(match.SetReady(true));
    }

    private static void Forget(Task t) => t.ContinueWith(x => x.Exception, TaskContinuationOptions.OnlyOnFaulted);

    // Playing a battle through must reproduce the server's outcome exactly.
    private void Replay(MatchClient match, Battle b)
    {
        Battles++;
        check(match.State.Phase == Phases.Combat, "battles come with the combat phase");
        check(match.State.Opponent == b.Opponent, "opponent");
        check(b.Complete == b.Winner.HasValue && b.Complete == b.Ticks.HasValue, "the end is a secret until it is told");
        if (!b.Complete) Partial++;
        if (b.ElapsedMs < 100)  // before anyone moves or leaps, our own crew stands where we put it
        {
            int elapsed = b.ElapsedMs;
            b.ElapsedMs = 0;
            var playback = new BattlePlayback(b);
            b.ElapsedMs = elapsed;
            var expected = match.State.You.Board.Select(u => (BattlePlayback.FromBoard(u.Col, u.Row), u.Def)).OrderBy(x => x);
            var actual = playback.Fighters.Where(f => f.Mine && !f.Creature).Select(f => ((f.Col, f.Row), f.Def)).OrderBy(x => x);
            check(expected.SequenceEqual(actual), "own crew is where the board shows it");
        }
    }

    public static void CheckReplay(Battle b, Action<bool, string> check)
    {
        check(b.Complete, "a battle is told completely before the next thing happens");
        b.ElapsedMs = 0;
        var playback = new BattlePlayback(b);
        int guard = 0;
        while (!playback.Done)
        {
            playback.Advance(0.016);
            check(guard++ < 10000, "playback ends");
        }
        foreach (BattlePlayback.Fighter f in playback.Fighters)
        {
            check(f.Hp <= f.MaxHp && f.Alive == f.Hp > 0, $"health and survival agree: {f.Hp} of {f.MaxHp}, creature {f.Creature}");
            check(f.Col >= 0 && f.Col < 8 && f.Row >= 0 && f.Row < 6, "on the board");
        }
        bool mine = playback.Fighters.Any(f => f.Alive && f.Mine), theirs = playback.Fighters.Any(f => f.Alive && !f.Mine);
        check(playback.Won == (mine && !theirs), "winner");

        // Starting partway in ends up in the same place.
        b.ElapsedMs = b.Ticks.Value * b.TickMs / 2;
        var resumed = new BattlePlayback(b);
        resumed.Advance(1000);
        check(resumed.Fighters.Select(f => f.Hp).SequenceEqual(playback.Fighters.Select(f => f.Hp)), "joining late");
    }
}
