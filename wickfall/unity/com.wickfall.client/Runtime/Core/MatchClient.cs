using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>
    /// One seat in one running match, on a server or offline. The match decides everything: requests either change
    /// <see cref="State"/> or fail with a <see cref="WickfallException"/>.
    ///
    /// If the connection drops, a <see cref="Session"/> makes a new one, and a new MatchClient for it.
    /// Actions that were not answered yet move there, and are carried out exactly once; whoever awaits
    /// them just waits a little longer. Without a Session, connect again with the same assignment.
    /// </summary>
    public sealed class MatchClient : IDisposable
    {
        private readonly IChannel connection;
        private readonly Stopwatch sincePoll = Stopwatch.StartNew();
        private double phaseMs;  // how long the current phase has been running
        private MatchState match;
        private OwnState player;
        private ShopState shop;
        private Snapshot snapshot;  // put together on demand
        private bool changed;
        private int awaited;  // parts of a new state that are still under way
        private (MatchState match, OwnState player, ShopState shop) arriving;
        private readonly Stopwatch sinceArriving = new Stopwatch();
        private Battle ownBattle;
        private Battle watchedBattle;

        private sealed class PendingAction
        {
            public string Type;
            public JObject Fields;
            public long Number;  // 0 until it is sent for the first time
            public readonly TaskCompletionSource<JObject> Done = new TaskCompletionSource<JObject>();
        }

        private readonly List<PendingAction> unanswered = new List<PendingAction>();  // in the order they were taken
        private long lastNumber;
        private bool entered;
        private int settledRound;  // the last one we were told about
        private readonly List<Action> questions = new List<Action>();  // asked before we were in
        private MatchClient successor;
        private string gaveUp;  // why nothing can be done here any more
        private static Catalog knownCatalog;  // it rarely changes, and is long for a slow connection
        private Catalog catalog;

        /// <summary>All that is known right now, or null until the match starts.</summary>
        public Snapshot State
        {
            get
            {
                if (snapshot == null && match != null && player != null && shop != null) snapshot = PutTogether();
                return snapshot;
            }
        }

        /// <summary>Time left in the phase, by this device's clock.</summary>
        public int PhaseLeftMs => match == null ? 0 : (int)Math.Max(0, match.EndsInMs - phaseMs);

        /// <summary>
        /// Time left to act: less than <see cref="PhaseLeftMs"/>, because a request takes a while to reach
        /// the server. Show this one during preparation, or slow connections lose their last moves.
        /// </summary>
        public int TimeToActMs => (int)Math.Max(0, PhaseLeftMs - connection.LatencyMs / 2);

        /// <summary>How long a request and its reply take at the moment, 0 while unknown.</summary>
        public int LatencyMs => (int)connection.LatencyMs;

        /// <summary>Whether this takes up a match again after a lost connection.</summary>
        public bool IsReturning { get; private set; }

        /// <summary>Actions that wait for their answer, or for the connection to come back.</summary>
        public int UnansweredActions => successor?.UnansweredActions ?? unanswered.Count;

        /// <summary>The last message received. Give it to <see cref="Reconnect"/> to be sent what came after.</summary>
        public long LastSeq { get; private set; }
        public MatchResult Result { get; private set; }

        public event Action<Snapshot> StateChanged;
        /// <summary>The battle grows by itself while it runs; no need to listen for more.</summary>
        public event Action<Battle> BattleStarted;
        /// <summary>The battle of the player chosen with <see cref="Watch"/>.</summary>
        public event Action<Battle> WatchedBattleStarted;
        /// <summary>
        /// Once per round. After a reconnect, also for rounds that ended meanwhile: compare its Round
        /// with <see cref="State"/>.
        /// </summary>
        public event Action<Settlement> RoundSettled;
        public event Action<MatchResult> Finished;
        /// <summary>Also raised after <see cref="Finished"/>. If Result is null, reconnect.</summary>
        public event Action Disconnected;

        public bool IsConnected => connection.IsOpen;

        private MatchClient(IChannel connection)
        {
            this.connection = connection;
            connection.Received += OnReceived;
            connection.Closed += () =>
            {
                AskQuestions();  // they fail right away
                if (!KeepsUnanswered) GiveUp("disconnected");
                Disconnected?.Invoke();
            };
        }

        public static async Task<MatchClient> Connect(MatchAssignment match, NetworkSettings settings = null) =>
            await Connect(match, settings, 0);

        internal static async Task<MatchClient> Connect(MatchAssignment match, NetworkSettings settings, double patienceSeconds) =>
            new MatchClient(await Connection.Open(match.Host, match.Port, match.Fingerprint != null, match.Fingerprint, settings, patienceSeconds));

        /// <summary>
        /// A match against bots on this device: no server, no account, no rewards. Everything else
        /// works as usual, starting with <see cref="Join"/>, whose ticket can then be null.
        /// Needs the native plugin; see the package's README.
        /// </summary>
        /// <param name="seed">The same seed and the same play give the same match. 0 picks one.</param>
        public static MatchClient StartOffline(string playerName, ulong seed = 0) =>
            new MatchClient(new OfflineChannel(playerName, seed));

        /// <summary>
        /// Watch a recorded match, seen from one of its seats. It raises the same events as a live one, starting
        /// with <see cref="Join"/>, so everything that draws a match can draw a replay. Actions fail with "replay".
        /// Stop, jump and change seats with <see cref="Replay"/> and <see cref="TimeScale"/>.
        /// </summary>
        public static MatchClient StartReplay(Replay replay, int seat = 0)
        {
            var channel = new ReplayChannel(replay, seat);
            var client = new MatchClient(channel);
            client.Replay = new ReplayControls(channel);
            channel.Jumped += client.ForgetForJump;
            return client;
        }

        public bool IsOffline => connection is OfflineChannel;
        /// <summary>For moving about in a replay; null in a match that is being played.</summary>
        public ReplayControls Replay { get; private set; }
        /// <summary>
        /// A replay jumped to another moment or seat: drop battles and results that are on the screen. What
        /// there is to see now follows at once.
        /// </summary>
        public event Action Jumped;
        /// <summary>The replay of an offline match, once it is <see cref="Finished"/>. Keep it with <see cref="ReplayLibrary.Save"/>.</summary>
        public byte[] Recording => (connection as OfflineChannel)?.Recording;

        /// <summary>How fast an offline match or a replay runs: 0 pauses it, 2 is double speed. Online it is always 1.</summary>
        public float TimeScale
        {
            get => connection is IHasTimeScale local ? local.TimeScale : 1;
            set
            {
                if (!(connection is IHasTimeScale local)) throw new InvalidOperationException("only offline matches and replays can change speed");
                local.TimeScale = value;
            }
        }

        private void ForgetForJump()
        {
            ownBattle = watchedBattle = null;
            Result = null;
            settledRound = 0;
            Jumped?.Invoke();
        }

        /// <summary>Take the seat. Subscribe to the events first: the state follows immediately.</summary>
        public Task Join(string ticket = null) => Enter(
            Messages.JoinMatch, new JObject { ["version"] = Messages.ProtocolVersion, ["ticket"] = ticket });

        /// <summary>
        /// Take the seat again after losing the connection. Round results from after <paramref name="lastSeq"/>
        /// are sent again, and for a few minutes after the match so is its result.
        /// </summary>
        public Task Reconnect(string ticket, long lastSeq) => Enter(
            Messages.ReconnectRequest,
            new JObject { ["version"] = Messages.ProtocolVersion, ["ticket"] = ticket, ["last_seq"] = lastSeq });

        // Continuations run at once, inside Poll, on the thread that calls it.
        private Task Enter(string type, JObject fields)
        {
            if (ClientId != null) (fields["client"], fields["attempt"]) = (ClientId, Attempt);
            return connection.Request(type, fields).ContinueWith(reply =>
            {
                JObject answer = reply.GetAwaiter().GetResult();  // throws if we were refused
                entered = true;
                if ((bool?)answer["over"] == true) GiveUp("match_over");
                lastNumber = Math.Max(lastNumber, (long?)answer["last_n"] ?? 0);
                foreach (PendingAction action in unanswered.ToArray()) Send(action);
                AskQuestions();
            }, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
        }

        // Lets the server tell a connection we have given up, but which it hears from only now, from
        // the one that came after it.
        internal string ClientId;
        internal long Attempt;

        // The server wants to see a ticket before anything else, so what is asked earlier has to wait.
        private Task<JObject> Ask(string type, JObject fields = null)
        {
            if (entered || !IsConnected) return connection.Request(type, fields);
            var answer = new TaskCompletionSource<JObject>();
            questions.Add(() => connection.Request(type, fields).ContinueWith(
                reply =>
                {
                    if (reply.IsFaulted) answer.TrySetException(reply.Exception.InnerException);
                    else answer.TrySetResult(reply.Result);
                }, CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default));
            return answer.Task;
        }

        private void AskQuestions()
        {
            Action[] waiting = questions.ToArray();
            questions.Clear();
            foreach (Action question in waiting) question();
        }

        // ------------------------------------------------------------ actions

        /// <summary>Set by a Session: it will make another connection and <see cref="TakeOver"/>.</summary>
        internal bool KeepsUnanswered;

        // Every action has a number, by which the server recognises it if it has to be sent again, and
        // the round it is meant for, so that it is not carried out in a later one.
        private Task Act(string type, JObject fields = null)
        {
            if (successor != null) return successor.Act(type, fields);
            var action = new PendingAction { Type = type, Fields = fields ?? new JObject() };
            if (match != null) action.Fields["round"] = match.Round;
            if (gaveUp != null)
            {
                action.Done.SetException(new WickfallException(gaveUp));
                return action.Done.Task;
            }
            unanswered.Add(action);
            if (entered) Send(action);
            return action.Done.Task;
        }

        private void Send(PendingAction action)
        {
            if (action.Number == 0) action.Fields["n"] = action.Number = ++lastNumber;
            connection.Request(action.Type, (JObject)action.Fields.DeepClone()).ContinueWith(
                reply => Settle(action, reply), CancellationToken.None, TaskContinuationOptions.ExecuteSynchronously, TaskScheduler.Default);
        }

        private void Settle(PendingAction action, Task<JObject> reply)
        {
            Exception problem = reply.Exception?.InnerException;
            if (KeepsUnanswered && problem is WickfallException { Code: "disconnected" }) return;  // to be sent again
            unanswered.Remove(action);
            if (problem == null) action.Done.TrySetResult(reply.Result);
            else action.Done.TrySetException(problem);
        }

        internal void TakeOver(MatchClient earlier)
        {
            IsReturning = true;
            lastNumber = earlier.lastNumber;
            settledRound = earlier.settledRound;
            catalog = earlier.catalog;
            unanswered.AddRange(earlier.unanswered);
            earlier.unanswered.Clear();
            earlier.successor = this;
        }

        /// <summary>What is still unanswered will not be carried out any more, for this reason.</summary>
        internal void GiveUp(string code)
        {
            gaveUp = code;
            PendingAction[] lost = unanswered.ToArray();
            unanswered.Clear();
            foreach (PendingAction action in lost)
            {
                Connection.Ignore(action.Done.Task);
                action.Done.TrySetException(new WickfallException(code));
            }
        }

        internal void Probe() => connection.Probe();

        /// <summary>Call every frame. All events are raised in here.</summary>
        public void Poll()
        {
            double passed = sincePoll.Elapsed.TotalMilliseconds;
            sincePoll.Restart();
            phaseMs += connection is IHasTimeScale ? Math.Min(passed, OfflineChannel.LongestStepMs) * Math.Max(0, TimeScale) : passed;
            connection.Poll();
            Announce();
        }

        /// <summary>Ask for everything again. Only needed if you suspect to have missed something.</summary>
        public Task Refresh() => Ask(Messages.StateRequest);

        public void Dispose() => connection.Dispose();

        /// <summary>
        /// Buys what <see cref="State"/> shows in this slot. If something else is there by now, it fails
        /// with "offer_changed" instead of buying that.
        /// </summary>
        public Task Buy(int shopSlot) => Act(Messages.BuyHero, Meaning(shopSlot, shop?.Offers));
        public Task Sell(int uid) => Act(Messages.SellHero, new JObject { ["uid"] = uid });
        public Task MoveToBoard(int uid, int col, int row) =>
            Act(Messages.MoveHero, new JObject { ["uid"] = uid, ["col"] = col, ["row"] = row });
        public Task MoveToBench(int uid, int slot) =>
            Act(Messages.MoveHero, new JObject { ["uid"] = uid, ["bench"] = slot });
        public Task Reroll() => Act(Messages.RerollShop);
        /// <summary>Take one of <see cref="OwnState.Choices"/>. Whoever does not gets the first.</summary>
        public Task ChooseItem(int slot) => Act(Messages.ChooseItem, Meaning(slot, player?.Choices?.ConvertAll(def => (int?)def)));

        private static JObject Meaning(int slot, List<int?> offers)
        {
            var fields = new JObject { ["slot"] = slot };
            if (offers != null && slot >= 0 && slot < offers.Count && offers[slot] is int def) fields["def"] = def;
            return fields;
        }

        /// <summary>Give an item to a hero. What the hero has worn before is put away.</summary>
        public Task EquipItem(int itemId, int heroUid) => Act(Messages.EquipItem, new JObject { ["item"] = itemId, ["uid"] = heroUid });
        public Task TakeOffItem(int itemId) => Act(Messages.EquipItem, new JObject { ["item"] = itemId });
        public Task BuyXp() => Act(Messages.UpgradeLevel);
        public Task LockShop(bool on) => Act(Messages.LockShop, new JObject { ["on"] = on });
        public Task SetReady(bool on) => Act(Messages.SetReady, new JObject { ["on"] = on });

        /// <summary>
        /// Follow another player's battles, from now on. When they are out, the view moves to the leader.
        /// </summary>
        public Task Watch(int seat) => Ask(Messages.WatchPlayer, new JObject { ["seat"] = seat });
        public Task StopWatching() => Ask(Messages.StopWatching);

        public async Task<ScoutReport> Scout(int seat) =>
            (await Ask(Messages.ScoutPlayer, new JObject { ["seat"] = seat })).ToObject<ScoutReport>();
        /// <summary>Downloaded only if it is not the one from the last match.</summary>
        public async Task<Catalog> GetCatalog()
        {
            if (Replay != null) return Replay.Replay.Catalog;  // the one of that day
            if (catalog != null) return catalog;
            var fields = new JObject();
            if (knownCatalog != null) fields["known"] = knownCatalog.Version;
            Catalog answer = (await Ask(Messages.CatalogRequest, fields)).ToObject<Catalog>();
            if (!answer.Same) knownCatalog = answer;
            return catalog = knownCatalog;
        }

        private void OnReceived(JObject message)
        {
            LastSeq = (long?)message["seq"] ?? LastSeq;
            switch ((string)message["msg"])
            {
                case Messages.MatchState:
                    arriving = (message.ToObject<MatchState>(), player, shop);
                    awaited = arriving.match.Follows;
                    sinceArriving.Restart();
                    if (awaited == 0) Arrived();
                    return;
                case Messages.PlayerState:
                    if (awaited > 0) arriving.player = message.ToObject<OwnState>();
                    else player = message.ToObject<OwnState>();
                    PartArrived();
                    return;
                case Messages.ShopState:
                    if (awaited > 0) arriving.shop = message.ToObject<ShopState>();
                    else shop = message.ToObject<ShopState>();
                    PartArrived();
                    return;
            }
            Announce();  // whoever hears of a battle should already have heard that its phase began
            switch ((string)message["msg"])
            {
                case Messages.CombatStart:
                    Battle battle = message.ToObject<Battle>();
                    if (battle.Seat == match?.Seat)
                    {
                        ownBattle = battle;
                        BattleStarted?.Invoke(battle);
                    }
                    else
                    {
                        watchedBattle = battle;
                        WatchedBattleStarted?.Invoke(battle);
                    }
                    break;
                case Messages.CombatEvent:  // more of a battle that has already started
                    BattleNews news = message.ToObject<BattleNews>();
                    if (ownBattle == null || !ownBattle.Add(news)) watchedBattle?.Add(news);
                    break;
                case Messages.RoundResult:
                    Settlement settlement = message.ToObject<Settlement>();
                    if (settlement.Round <= settledRound) break;
                    settledRound = settlement.Round;
                    RoundSettled?.Invoke(settlement);
                    break;
                case Messages.MatchResult:
                    Result = message.ToObject<MatchResult>();
                    Finished?.Invoke(Result);
                    break;
            }
        }

        // On a slow connection the parts of a new state can come one by one. Until all are here the old one
        // stays, complete: a new round with the shop of the last would make players buy what is gone.
        private void PartArrived()
        {
            if (awaited == 0) (snapshot, changed) = (null, true);
            else if (--awaited == 0) Arrived();
        }

        private void Arrived()
        {
            (match, player, shop) = arriving;
            phaseMs = connection.LatencyMs / 2 + sinceArriving.Elapsed.TotalMilliseconds;  // it was sent a moment ago
            (snapshot, changed) = (null, true);
        }

        // The parts of one change arrive together, so tell the game once, when all of them are in.
        private void Announce()
        {
            if (!changed || State == null) return;
            changed = false;
            StateChanged?.Invoke(State);
        }

        private Snapshot PutTogether() => new Snapshot
        {
            Seq = LastSeq,
            Round = match.Round,
            Phase = match.Phase,
            EndsInMs = match.EndsInMs,
            Loot = match.Loot,
            Seat = match.Seat,
            Opponent = match.Opponent,
            Players = match.Players,
            You = new OwnState
            {
                Health = player.Health, Oil = player.Oil, Level = player.Level, Places = player.Places, Xp = player.Xp, XpNeeded = player.XpNeeded,
                Ready = player.Ready, Bench = player.Bench, Board = player.Board, Traits = player.Traits,
                Items = player.Items, Choices = player.Choices,
                Shop = shop.Offers, ShopLocked = shop.Locked, FreeReroll = shop.FreeReroll,
            },
        };
    }
}
