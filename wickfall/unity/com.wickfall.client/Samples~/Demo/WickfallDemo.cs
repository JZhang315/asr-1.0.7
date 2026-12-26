using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using UnityEngine;
using Wickfall;

/// <summary>
/// A complete match with a plain debug interface. Add this to an empty GameObject in an empty scene
/// and press Play; it creates everything it needs. Meant to be read and replaced.
/// </summary>
[RequireComponent(typeof(WickfallSession))]
public sealed class WickfallDemo : MonoBehaviour
{
    private const float WindUp = 0.2f;  // seconds a swing or shot starts before it lands
    private static readonly Color[] KinColors =
    {
        new Color(0.90f, 0.42f, 0.20f), new Color(0.40f, 0.66f, 0.30f), new Color(0.25f, 0.62f, 0.75f),
        new Color(0.80f, 0.66f, 0.28f), new Color(0.52f, 0.42f, 0.72f), new Color(0.62f, 0.82f, 0.86f), new Color(0.88f, 0.86f, 0.78f),
        new Color(0.55f, 0.52f, 0.48f), new Color(0.90f, 0.55f, 0.75f), new Color(0.35f, 0.45f, 0.85f),
    };

    private WickfallSession home;
    private Session session;
    private Camera view;
    private readonly Dictionary<string, GameObject> pawns = new Dictionary<string, GameObject>();
    private readonly HashSet<string> drawn = new HashSet<string>();
    private readonly Dictionary<int, Vector3> lunges = new Dictionary<int, Vector3>();
    private readonly List<(Vector3 at, string text, float health)> labels = new List<(Vector3, string, float)>();

    private Catalog catalog;
    private Snapshot state;
    private BattlePlayback battle;  // our own
    private BattlePlayback watched;  // the one we chose to look at instead
    private int? watchedSeat;
    private SpectatorClient spectator;  // someone else's match altogether
    private string spectateAccount = "";
    private MatchClient local;  // against bots, or a replay: nothing that needs a server
    private MatchClient Current => local ?? session.Match;
    private List<ReplayInfo> replays;  // on this device, while the list of them is open
    private Vector2 replayScroll;
    private float loading = -1;  // a replay that is being fetched, from 0 to 1
    private Settlement settlement;
    private MatchResult result;
    private ScoutReport scouted;
    private List<Region> regions = new List<Region>();
    private float phaseEnds;
    private int? selected;  // uid of the unit about to be moved or sold
    private string playerName = "Warden";
    private string code = "";
    private string message = "";

    private void Start()
    {
        BuildScene();
        home = GetComponent<WickfallSession>();
        session = home.Session;
        session.LoggedIn += OnLoggedIn;
        session.EnteringMatch += OnEnteringMatch;
        session.Stopped += reason => message =
            reason == "banned" ? Banned(session.Ban) :
            reason == "update_required" ? "There is a new version of the game. Please update." :
            reason == "encryption_required" ? "This server wants an encrypted connection: tick Encrypted on WickfallSession." : "Signed out: " + reason.Replace('_', ' ');
        if (session.HasAccount) session.Start(null);
    }

    private void OnLoggedIn(CoordinatorClient client)
    {
        message = "";
        client.MatchOver += over => message = $"You placed {over.Place}. Rating {over.Rating} ({over.RatingChange:+0;-0;0})\n" +
                                            $"+{over.Rewards.Xp} XP, +{over.Rewards.Wax} wax" +
                                            (over.Rewards.LevelsGained > 0 ? ". Level up!" : "");
        client.MatchVoid += ended => message = "Match cancelled: " + ended.Reason;
        Run(LoadRegions(client));
    }

    private static string Banned(BanNotice ban) =>
        "You are banned" + (ban?.UntilUnixSeconds is long until ? " until " + Day(until) : "") + (string.IsNullOrEmpty(ban?.Reason) ? "." : ": " + ban.Reason);

    private async Task LoadRegions(CoordinatorClient client) => regions = await client.GetRegions();

    private void OnEnteringMatch(MatchClient match)
    {
        if (match != local) local?.Dispose();  // the server has found a match: that is more important
        if (!match.IsReturning)  // otherwise it is the same match on a new connection: leave everything as it is
        {
            StopSpectating();
            result = null;
            state = null;
            battle = null;
            watched = null;
            watchedSeat = null;
            scouted = null;
            selected = null;
        }
        match.StateChanged += next =>
        {
            state = next;
            int leftMs = next.Phase == Phases.Preparation ? match.TimeToActMs : match.PhaseLeftMs;
            phaseEnds = Time.realtimeSinceStartup + leftMs / 1000f;
            if (next.Phase == Phases.Preparation)
            {
                battle = null;
                watched = null;
                settlement = null;
            }
        };
        match.BattleStarted += started => battle = new BattlePlayback(started);
        match.WatchedBattleStarted += started => watched = new BattlePlayback(started);
        match.RoundSettled += settled => settlement = settled;
        match.Finished += finished =>
        {
            result = finished;
            if (match.Replay != null) return;  // it stays, and can be wound back
            state = null;
            battle = null;
        };
        match.Jumped += () =>  // only in replays
        {
            battle = watched = null;
            settlement = null;
            result = null;
            scouted = null;
        };
        Run(LoadCatalog(match));
    }

    private async Task LoadCatalog(MatchClient match) => catalog = await match.GetCatalog();

    /// <summary>Wait for a request and show why it failed, if it did.</summary>
    private async void Run(Task request)
    {
        try
        {
            await request;
        }
        catch (WickfallException e)
        {
            message = e.IsTemporary ? "That did not get through. Try again in a moment." :
                      e.Code == "too_late" ? "Too late: that round is over." :
                      e.Code == "offer_changed" ? "That offer has just changed." :
                      e.Code == "maintenance" ? "No new matches at the moment: the servers are being looked after." : e.Code.Replace('_', ' ');
        }
    }

    private void Update()
    {
        local?.Poll();
        spectator?.Poll();
        float step = Time.deltaTime * (local?.TimeScale ?? 1);
        battle?.Advance(step);
        watched?.Advance(step);
        drawn.Clear();
        labels.Clear();
        BattlePlayback shown = watchedSeat.HasValue || spectator != null ? watched : battle;
        if (catalog != null && shown != null) DrawBattle(shown);
        else if (catalog != null && state != null) DrawBoard();
        else if (catalog != null && spectator?.State != null) DrawCrew(spectator.State.Crew);
        foreach (string gone in pawns.Keys.Where(k => !drawn.Contains(k)).ToList())
        {
            Destroy(pawns[gone]);
            pawns.Remove(gone);
        }
    }

    // ---------------------------------------------------------------- board

    private static Vector3 World(float x, float y) => new Vector3(x, 0, -y);

    private static Vector3 World(int col, int row)
    {
        var (x, y) = BattlePlayback.Point(col, row);
        return World(x, y);
    }

    private void BuildScene()
    {
        view = Camera.main != null ? Camera.main : new GameObject("Camera").AddComponent<Camera>();
        view.transform.position = new Vector3(3.75f, 7.5f, -8.5f);
        view.transform.LookAt(new Vector3(3.75f, 0, -2.4f));
        view.clearFlags = CameraClearFlags.SolidColor;
        view.backgroundColor = new Color(0.08f, 0.09f, 0.12f);
        Light sun = new GameObject("Light").AddComponent<Light>();
        sun.type = LightType.Directional;
        sun.transform.rotation = Quaternion.Euler(50, -30, 0);
        for (int row = 0; row < BattlePlayback.Rows; row++)
            for (int col = 0; col < BattlePlayback.Columns; col++)
            {
                GameObject tile = GameObject.CreatePrimitive(PrimitiveType.Cylinder);
                tile.name = $"Tile {col},{row}";
                tile.transform.SetParent(transform);
                tile.transform.position = World(col, row) + Vector3.down * 0.1f;
                tile.transform.localScale = new Vector3(0.92f, 0.05f, 0.92f);
                tile.GetComponent<Renderer>().material.color =
                    row < BattlePlayback.Rows / 2 ? new Color(0.24f, 0.20f, 0.24f) : new Color(0.20f, 0.25f, 0.30f);
            }
    }

    private void DrawBoard()
    {
        foreach (BoardUnit unit in state.You.Board)
        {
            var (col, row) = BattlePlayback.FromBoard(unit.Col, unit.Row);
            DrawUnit("own" + unit.Uid, unit.Def, unit.Star, true, World(col, row), 1, unit.Uid == selected, ItemName(state.You.ItemOf(unit)?.Def));
        }
        if (scouted == null) return;
        foreach (BoardUnit unit in scouted.Crew)  // facing us, on the far half
        {
            var (col, row) = BattlePlayback.FromBoard(unit.Col, unit.Row);
            DrawUnit($"scout{unit.Col},{unit.Row}", unit.Def, unit.Star, false, BattlePlayback.Columns - 1 - col,
                     BattlePlayback.Rows - 1 - row, 1, false);
        }
    }

    private void DrawCrew(List<BoardUnit> crew)
    {
        foreach (BoardUnit unit in crew)
        {
            var (col, row) = BattlePlayback.FromBoard(unit.Col, unit.Row);
            DrawUnit($"crew{unit.Col},{unit.Row}", unit.Def, unit.Star, true, col, row, 1, false);
        }
    }

    private void DrawBattle(BattlePlayback shown)
    {
        // Short-reach fighters lunge at whoever they are about to hit; the others send a shot that
        // arrives just as the damage does.
        lunges.Clear();
        foreach (var (what, progress) in shown.Upcoming(WindUp))
        {
            if (what.Type != BattleEventType.Attack) continue;
            BattlePlayback.Fighter from = shown.Fighters[what.Source], to = shown.Fighters[what.Target];
            Vector3 start = World(from.X, from.Y), end = World(to.X, to.Y);
            if (catalog.Units[from.Def].Range == 1) lunges[from.Index] = (end - start) * (0.3f * progress);
            else DrawShot("shot" + from.Index, Vector3.Lerp(start, end, progress) + Vector3.up * 0.5f);
        }
        foreach (BattlePlayback.Fighter f in shown.Fighters)
        {
            if (!f.Alive) continue;
            Vector3 at = World(f.X, f.Y) + Vector3.up * (1.5f * f.Lift) + (lunges.TryGetValue(f.Index, out Vector3 lunge) ? lunge : Vector3.zero);
            DrawUnit("fighter" + f.Index, f.Def, f.Star, f.Mine, at, Mathf.Clamp01(f.ShownHp / f.MaxHp),
                     shown.IsStunned(f), ItemName(f.Item) + string.Join(" ", shown.StatusesOf(f)));
        }
    }

    private string ItemName(int? item) => item is int def ? "[" + catalog.Items[def].Name + "] " : "";

    private void DrawShot(string key, Vector3 at)
    {
        drawn.Add(key);
        if (!pawns.TryGetValue(key, out GameObject shot))
        {
            shot = GameObject.CreatePrimitive(PrimitiveType.Sphere);
            Destroy(shot.GetComponent<Collider>());
            shot.transform.localScale = Vector3.one * 0.15f;
            pawns[key] = shot;
        }
        shot.transform.position = at;
    }

    private void DrawUnit(string key, int def, int star, bool mine, int col, int row, float health, bool raised) =>
        DrawUnit(key, def, star, mine, World(col, row), health, raised, "");

    private void DrawUnit(string key, int def, int star, bool mine, Vector3 at, float health, bool raised, string note)
    {
        UnitInfo info = catalog.Units[def];
        Vector3 target = at + Vector3.up * (raised ? 0.8f : 0.45f);
        drawn.Add(key);
        if (!pawns.TryGetValue(key, out GameObject pawn))
        {
            pawn = GameObject.CreatePrimitive(info.Range > 1 ? PrimitiveType.Capsule : PrimitiveType.Cube);
            Destroy(pawn.GetComponent<Collider>());
            pawns[key] = pawn;
        }
        int kin = info.IsHero ? catalog.Traits.FindIndex(t => t.Name == info.Traits[0]) : -1;
        Color color = kin < 0 ? new Color(0.45f, 0.45f, 0.45f) : KinColors[Mathf.Clamp(kin, 0, KinColors.Length - 1)];
        pawn.GetComponent<Renderer>().material.color = mine ? color : Color.Lerp(color, Color.black, 0.5f);
        pawn.transform.localScale = Vector3.one * (0.35f + 0.1f * star);
        pawn.transform.position = target;
        labels.Add((pawn.transform.position + Vector3.up * 0.6f, info.Name + " " + new string('*', star) + (note == "" ? "" : "\n" + note), health));
    }

    private bool TileAt(Vector2 guiPoint, out int col, out int row)
    {
        col = row = 0;
        Ray ray = view.ScreenPointToRay(new Vector3(guiPoint.x, Screen.height - guiPoint.y));
        if (!new Plane(Vector3.up, Vector3.zero).Raycast(ray, out float distance)) return false;
        Vector3 hit = ray.GetPoint(distance);
        float best = 0.55f;
        for (int r = 0; r < BattlePlayback.Rows; r++)
            for (int c = 0; c < BattlePlayback.Columns; c++)
            {
                float d = Vector3.Distance(hit, World(c, r));
                if (d >= best) continue;
                best = d;
                (col, row) = (c, r);
            }
        return best < 0.55f;
    }

    // ---------------------------------------------------------------- interface

    private void OnGUI()
    {
        foreach (var (at, text, health) in labels) DrawLabel(at, text, health);
        GUILayout.BeginArea(new Rect(10, 10, 260, Screen.height - 20));
        LinkSign();
        ServiceSign();
        if (Current != null && state != null) MatchPanel(Current);
        else if (spectator != null) SpectatorPanel();
        else if (session.Coordinator != null) HomePanel(session.Coordinator);
        else LoginPanel();
        GUILayout.Label(message);
        GUILayout.EndArea();
        if (Current != null && state != null && catalog != null)
        {
            if (Current.Replay != null) ReplayBar(Current);
            ShopBar(Current);
            HandleBoardClick(Current);
        }
    }

    private void DrawLabel(Vector3 at, string text, float health)
    {
        Vector3 p = view.WorldToScreenPoint(at);
        if (p.z < 0) return;
        float x = p.x - 50, y = Screen.height - p.y;
        GUI.Label(new Rect(x, y - 34, 160, 36), text);
        GUI.color = Color.black;
        GUI.DrawTexture(new Rect(x, y, 60, 5), Texture2D.whiteTexture);
        GUI.color = Color.Lerp(Color.red, Color.green, health);
        GUI.DrawTexture(new Rect(x, y, 60 * health, 5), Texture2D.whiteTexture);
        GUI.color = Color.white;
    }

    // On a bad connection, a player wants to know that the game has noticed, and that nothing is lost.
    private void LinkSign()
    {
        if (local != null) return;
        MatchClient match = session.Match;
        if (session.MatchLink == LinkState.Lost)
            GUILayout.Label("Connection lost. Returning to your match..." +
                            (match.UnansweredActions > 0 ? $"\n{match.UnansweredActions} actions will be carried out then." : ""));
        else if (match != null && match.LatencyMs > 800) GUILayout.Label($"Weak connection ({match.LatencyMs} ms)");
        else if (match == null && session.CoordinatorLink == LinkState.Lost) GUILayout.Label("Connection lost. Reconnecting...");
    }

    // What the people who run the servers want everyone to know.
    private void ServiceSign()
    {
        ServiceNotice service = session.Coordinator?.Service;
        if (service == null) return;
        if (service.Text != "") GUILayout.Label(service.Text);
        if (service.IsMaintenance) GUILayout.Label("Maintenance: no new matches at the moment.");
        else if (service.MaintenanceInSeconds is double left) GUILayout.Label($"Maintenance in {Mathf.Ceil((float)left / 60)} minutes. Matches that are running then go on.");
    }

    private void LoginPanel()
    {
        GUILayout.Label("Wickfall");
        if (GUILayout.Button("Play offline against bots")) StartOffline();
        if (ReplayList(null)) return;
        if (session.HasAccount)
        {
            GUILayout.Label(session.LastProblem == null ? "Connecting..." : "Cannot reach the server. Trying again...");
            if (GUILayout.Button("Try again")) session.Start(null);
            return;
        }
        playerName = GUILayout.TextField(playerName, 20);
        if (GUILayout.Button("Create account")) session.Start(playerName);
    }

    private void StartOffline()
    {
        MatchClient match;
        try
        {
            match = MatchClient.StartOffline(playerName);
        }
        catch (WickfallException e)
        {
            message = e.Code.Replace('_', ' ');
            return;
        }
        match.Finished += finished =>
        {
            message = $"You placed {finished.Standings.Find(s => s.Seat == 0).Place}.";
            session.Replays.Save(match.Recording);
        };
        StartLocal(match);
    }

    private void StartLocal(MatchClient match)
    {
        local?.Dispose();
        local = match;
        replays = null;
        OnEnteringMatch(match);
        match.Disconnected += () =>
        {
            if (local != match) return;
            local = null;
            state = null;
            battle = watched = null;
        };
        Run(match.Join());
    }

    // ---------------------------------------------------------------- replays

    /// <summary>Matches on this device, with or without a connection, and those that the server still has.</summary>
    private bool ReplayList(Profile me)
    {
        if (loading >= 0) GUILayout.Label($"Fetching the replay: {loading:P0}");
        if (GUILayout.Button(replays == null ? "Watch a recorded match" : "Close the list")) replays = replays == null ? session.Replays.List() : null;
        if (replays == null) return false;
        replayScroll = GUILayout.BeginScrollView(replayScroll);
        foreach (ReplayInfo info in replays)
        {
            GUILayout.BeginHorizontal();
            ReplayPlayer mine = info.Players[info.SeatOf(home.Account)];
            if (GUILayout.Button($"{Day(info.EndedAtUnixSeconds)}: {mine.Name}, place {mine.Place}, {info.Rounds} rounds")) Run(StartReplay(info.Match));
            bool delete = GUILayout.Button("Delete");
            GUILayout.EndHorizontal();
            if (!delete) continue;
            session.Replays.Delete(info.Match);
            replays = session.Replays.List();
            break;
        }
        foreach (RecentMatch match in me?.Recent.Where(m => m.HasReplay && replays.All(r => r.Match != m.Match)) ?? Enumerable.Empty<RecentMatch>())
            if (GUILayout.Button($"{Day(match.EndedAtUnixSeconds)}: place {match.Place} (download)")) Run(StartReplay(match.Match));
        GUILayout.EndScrollView();
        return true;
    }

    private static string Day(long unixSeconds) => DateTimeOffset.FromUnixTimeSeconds(unixSeconds).LocalDateTime.ToString("d MMM HH:mm");

    private async Task StartReplay(string match)
    {
        if (loading >= 0) return;
        loading = 0;
        Replay replay;
        try
        {
            replay = await session.GetReplay(match, progress => loading = progress);
        }
        finally
        {
            loading = -1;
        }
        if (Current != null || spectator != null) message = "The replay is on this device now.";  // something else has begun meanwhile
        else StartLocal(MatchClient.StartReplay(replay, replay.Info.SeatOf(home.Account)));
    }

    private void ReplayBar(MatchClient match)
    {
        ReplayControls replay = match.Replay;
        GUILayout.BeginArea(new Rect(280, 10, Screen.width - 290, 60));
        float at = (float)replay.PositionMs, to = GUILayout.HorizontalSlider(at, 0, (float)replay.LengthMs);
        if (Mathf.Abs(to - at) > 1) replay.JumpTo(to);
        GUILayout.BeginHorizontal();
        GUILayout.Label($"{TimeSpan.FromMilliseconds(at):m\\:ss} of {TimeSpan.FromMilliseconds(replay.LengthMs):m\\:ss}");
        if (GUILayout.Button("Round before")) replay.JumpToRound(state.Round - 1);
        if (GUILayout.Button("Next phase")) replay.JumpToNextPhase();
        if (GUILayout.Button("Next round")) replay.JumpToRound(state.Round + 1);
        GUILayout.EndHorizontal();
        GUILayout.EndArea();
    }

    private void HomePanel(CoordinatorClient client)
    {
        if (GUILayout.Button("Play offline against bots")) StartOffline();
        Profile me = client.Profile;
        if (ReplayList(me)) return;
        GUILayout.Label($"{me.Name}: {me.Rank}, rating {me.Rating}\n{me.Games} games, {me.Wins} wins\n" +
                        $"Level {me.Level} ({me.Xp}/{me.XpNeeded} XP), {me.Wax} wax");
        if (result != null)
            foreach (Standing s in result.Standings.OrderBy(s => s.Place)) GUILayout.Label($"{s.Place}. {s.Name}");
        if (client.Match != null)
        {
            GUILayout.Label(client.Match.IsRunning ? "Joining your match..." : "Match found! Preparing a server...");
            foreach (Member m in client.Match.Players) GUILayout.Label($"{m.Name} ({m.Rank}, {m.Rating})");
            return;
        }

        if (client.Party == null)
        {
            if (GUILayout.Button("Create party")) Run(client.CreateParty());
        }
        else
        {
            GroupInfo("Party", client.Party);
            if (GUILayout.Button("Leave party")) Run(client.LeaveParty());
        }

        if (client.Queue != null)
        {
            GUILayout.Label("Looking for a match...");
            if (GUILayout.Button("Stop looking")) Run(client.LeaveQueue());
        }
        else if (client.Lobby != null)
        {
            GroupInfo("Lobby", client.Lobby);
            if (client.Lobby.Leader == client.Account && GUILayout.Button("Start match")) Run(client.StartLobby());
            if (GUILayout.Button("Leave lobby")) Run(client.LeaveLobby());
        }
        else
        {
            foreach (Region region in regions)
            {
                if (GUILayout.Button("Find match: " + region.Name)) Run(client.EnterQueue(region.Name));
                if (GUILayout.Button("Create lobby: " + region.Name)) Run(client.CreateLobby(region.Name));
            }
            if (GUILayout.Button("Refresh regions")) Run(LoadRegions(client));
            GUILayout.Label("Code from a friend:");
            code = GUILayout.TextField(code, 16);
            if (GUILayout.Button("Join party")) Run(client.JoinParty(code));
            if (GUILayout.Button("Join lobby")) Run(client.JoinLobby(code));
            GUILayout.Label("Watch a player by account number (yours is " + client.Account + "):");
            spectateAccount = GUILayout.TextField(spectateAccount, 12);
            if (GUILayout.Button("Watch") && long.TryParse(spectateAccount, out long account))
                Run(StartSpectating(client, account));
        }
    }

    private static void GroupInfo(string title, Group group)
    {
        GUILayout.BeginHorizontal();
        GUILayout.Label(title + " code:");
        GUILayout.TextField(group.Code);  // selectable, for copying
        GUILayout.EndHorizontal();
        foreach (Member m in group.Members)
            GUILayout.Label((m.Account == group.Leader ? "> " : "   ") + $"{m.Name} ({m.Rating})");
    }

    private void MatchPanel(MatchClient match)
    {
        float left = Mathf.Max(0, phaseEnds - Time.realtimeSinceStartup);
        if (local == null) GUILayout.Label($"Round {state.Round}: {state.Phase.Replace('_', ' ')} {left:0}s");
        else
        {
            GUILayout.Label($"Round {state.Round}: {state.Phase.Replace('_', ' ')}");
            GUILayout.BeginHorizontal();
            foreach (int speed in new[] { 0, 1, 2, 4 })
                if (GUILayout.Button((speed == (int)match.TimeScale ? "> " : "") + (speed == 0 ? "Pause" : speed + "x")))
                    match.TimeScale = speed;
            if (GUILayout.Button("Quit")) match.Dispose();
            GUILayout.EndHorizontal();
            if (local == null) return;
        }
        if (match.Replay != null && result != null)
            foreach (Standing s in result.Standings.OrderBy(s => s.Place)) GUILayout.Label($"{s.Place}. {s.Name}");
        if (state.Opponent is int opponent) GUILayout.Label("Against " + state.Players[opponent].Name);
        else if (state.Loot) GUILayout.Label("Loot round: win for a better choice of items");
        GUI.enabled = match.Replay == null;
        if (catalog != null) ItemPanel(match);
        GUI.enabled = true;
        if (battle != null && battle.Done) GUILayout.Label(battle.Drawn ? "Draw" : battle.Won ? "Victory" : "Defeat");
        if (settlement != null)
            GUILayout.Label(settlement.Loot ? $"Loot round: {settlement.Outcome}, income {settlement.Income.Total}"
                                            : $"Damage taken {settlement.Damage}, income {settlement.Income.Total}");
        foreach (KeyValuePair<string, int> trait in state.You.Traits)
        {
            TraitInfo info = catalog?.Traits.Find(t => t.Name == trait.Key);
            if (info != null) GUILayout.Label(info.Effect.Replace("{}", info.Values[trait.Value - 1].ToString()));
        }
        GUILayout.Space(10);
        foreach (PublicState p in state.Players.OrderByDescending(p => p.Place == 0).ThenByDescending(p => p.Health))
        {
            string text = p.Place > 0 ? $"{p.Name}: placed {p.Place}" : $"{p.Name}: {p.Health} health, level {p.Level}";
            GUILayout.BeginHorizontal();
            if (p.Seat == state.Seat) GUILayout.Label("> " + text);
            else if (GUILayout.Button(text)) Run(Scout(match, p.Seat));
            if (match.Replay != null)
            {
                if (p.Seat != state.Seat && GUILayout.Button("Their view")) match.Replay.Seat = p.Seat;
            }
            else if (p.Seat != state.Seat && p.Place == 0 && GUILayout.Button("Watch")) Run(Watch(match, p.Seat));
            GUILayout.EndHorizontal();
        }
        if (local == null && session.Coordinator?.Match is MatchAssignment here && here.Players != null)  // people only, bots have no account
            foreach (Member m in here.Players.Where(m => m.Account != session.Coordinator.Account))
                if (GUILayout.Button("Report " + m.Name)) Run(Report(session.Coordinator, m, here.Match));
        if (watchedSeat.HasValue && GUILayout.Button("Back to my battles")) Run(Watch(match, null));
        if (scouted != null && GUILayout.Button("Stop scouting")) scouted = null;
    }

    // Choose one after a loot round; then pick a hero, on the board or the bench, and click an item to hand it over.
    private void ItemPanel(MatchClient match)
    {
        OwnState you = state.You;
        for (int slot = 0; slot < you.Choices.Count; slot++)
        {
            ItemInfo offer = catalog.Items[you.Choices[slot]];
            if (GUILayout.Button($"Take {offer.Name} ({offer.Kind} {offer.Tier})\n{offer.Text}")) Run(match.ChooseItem(slot));
        }
        foreach (OwnedItem item in you.Items)
        {
            ItemInfo info = catalog.Items[item.Def];
            Unit wearer = item.On is int on ? you.Bench.Find(u => u?.Uid == on) ?? you.Board.Find(u => u.Uid == on) : null;
            string text = info.Name + (info.IsForCrew ? " (everyone)" : wearer != null ? " (" + catalog.Units[wearer.Def].Name + ")" : "");
            if (!GUILayout.Button(text + "\n" + info.Text) || info.IsForCrew) continue;
            if (selected is int hero) Run(match.EquipItem(item.Id, hero));
            else if (wearer != null) Run(match.TakeOffItem(item.Id));
            else message = "Pick a hero first, then the item.";
        }
        if (selected is int uid && (you.Bench.Find(u => u?.Uid == uid) ?? you.Board.Find(u => u.Uid == uid)) is Unit chosen &&
            catalog.Units[chosen.Def].Ability is AbilityInfo ability)
            GUILayout.Label($"{ability.Name}: {ability.Describe(chosen.Star, catalog)}");
    }

    private async Task Watch(MatchClient match, int? seat)
    {
        watchedSeat = seat;
        watched = null;
        if (seat is int other) await match.Watch(other);
        else await match.StopWatching();
    }

    private async Task StartSpectating(CoordinatorClient client, long account)
    {
        SpectatorPass pass = await client.Spectate(account);
        SpectatorClient next = await SpectatorClient.Connect(pass);
        StopSpectating();
        spectator = next;
        next.StateChanged += view =>
        {
            phaseEnds = Time.realtimeSinceStartup + view.EndsInMs / 1000f;
            if (view.Phase == Phases.Preparation) watched = null;
        };
        next.BattleStarted += started => watched = new BattlePlayback(started);
        next.Finished += finished => result = finished;
        next.Disconnected += () =>
        {
            if (spectator == next) StopSpectating();
        };
        Task joined = next.Join(pass.Ticket);
        catalog = await next.GetCatalog();
        await joined;
    }

    private void StopSpectating()
    {
        SpectatorClient old = spectator;
        spectator = null;
        watched = null;
        old?.Dispose();
    }

    private void SpectatorPanel()
    {
        SpectatorSnapshot view = spectator.State;
        if (view == null) GUILayout.Label("Waiting for the match to start...");
        else
        {
            float left = Mathf.Max(0, phaseEnds - Time.realtimeSinceStartup);
            GUILayout.Label($"Round {view.Round}: {view.Phase.Replace('_', ' ')} {left:0}s");
            foreach (PublicState p in view.Players)
            {
                string text = p.Place > 0 ? $"{p.Name}: placed {p.Place}" : $"{p.Name}: {p.Health} health";
                if (p.Seat == view.Watching) GUILayout.Label("> " + text);
                else if (p.Place > 0) GUILayout.Label(text);
                else if (GUILayout.Button(text)) Run(spectator.Watch(p.Seat));
            }
        }
        if (GUILayout.Button("Stop watching")) StopSpectating();
    }

    private void OnDestroy()
    {
        StopSpectating();
        local?.Dispose();
    }

    private async Task Report(CoordinatorClient client, Member who, string match)
    {
        await client.Report(who.Account, match, ReportReasons.Cheating);  // your game should let the player choose, and add a few words
        message = "Thank you. Someone will look at it.";
    }

    private async Task Scout(MatchClient match, int seat) => scouted = await match.Scout(seat);

    private void ShopBar(MatchClient match)
    {
        OwnState you = state.You;
        bool playing = match.Replay == null;  // otherwise everything has been decided already
        GUILayout.BeginArea(new Rect(280, Screen.height - 150, Screen.width - 290, 140));

        GUI.enabled = playing;
        GUILayout.BeginHorizontal();
        for (int slot = 0; slot < you.Bench.Count; slot++)
        {
            Unit unit = you.Bench[slot];
            bool chosen = unit != null && unit.Uid == selected;
            string text = unit == null ? "-" : catalog.Units[unit.Def].Name + " " + new string('*', unit.Star);
            if (!GUILayout.Button((chosen ? "> " : "") + text, GUILayout.Height(36))) continue;
            if (selected is int moving && !chosen)
            {
                Run(match.MoveToBench(moving, slot));
                selected = null;
            }
            else
            {
                selected = chosen ? null : unit?.Uid;
            }
        }
        GUILayout.EndHorizontal();

        GUILayout.BeginHorizontal();
        for (int slot = 0; slot < you.Shop.Count; slot++)
        {
            UnitInfo offer = you.Shop[slot] is int def ? catalog.Units[def] : null;
            GUI.enabled = playing && offer != null && you.Oil >= offer.Tier;
            string text = offer == null ? "sold" : $"{offer.Name} ({offer.Tier})\n{string.Join(", ", offer.Traits)}";
            if (GUILayout.Button(text, GUILayout.Height(44))) Run(match.Buy(slot));
        }
        GUI.enabled = playing;
        GUILayout.EndHorizontal();

        GUILayout.BeginHorizontal();
        string xp = you.XpNeeded > 0 ? $"{you.Xp}/{you.XpNeeded}" : "max";
        GUILayout.Label($"Health {you.Health}  Oil {you.Oil}  Level {you.Level} ({xp})  Crew {you.Board.Count}/{you.Places}");
        if (GUILayout.Button(you.FreeReroll ? "Reroll (free)" : "Reroll (2)")) Run(match.Reroll());
        if (GUILayout.Button("Buy 4 XP (4)")) Run(match.BuyXp());
        if (GUILayout.Button(you.ShopLocked ? "Unlock shop" : "Lock shop")) Run(match.LockShop(!you.ShopLocked));
        GUI.enabled = playing && selected.HasValue;
        if (GUILayout.Button("Sell") && selected is int uid)
        {
            Run(match.Sell(uid));
            selected = null;
        }
        GUI.enabled = playing && state.Phase == Phases.Preparation;
        if (GUILayout.Button(you.Ready ? "Not ready" : "Ready")) Run(match.SetReady(!you.Ready));
        GUI.enabled = true;
        GUILayout.EndHorizontal();
        GUILayout.EndArea();
    }

    // Uses GUI events, so it works with either of Unity's input systems. Buttons have consumed
    // their own clicks by the time this runs.
    private void HandleBoardClick(MatchClient match)
    {
        Event e = Event.current;
        if (e.type != EventType.MouseDown || state.Phase != Phases.Preparation || match.Replay != null) return;
        if (!TileAt(e.mousePosition, out int viewCol, out int viewRow)) return;
        if (!BattlePlayback.TryToBoard(viewCol, viewRow, out int col, out int row)) return;
        if (selected is int uid)
        {
            Run(match.MoveToBoard(uid, col, row));
            selected = null;
        }
        else
        {
            selected = state.You.Board.Find(u => u.Col == col && u.Row == row)?.Uid;
        }
        e.Use();
    }
}
