using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>For moving about in a recorded match. Everything takes effect with the next Poll.</summary>
    public sealed class ReplayControls
    {
        private readonly ReplayChannel channel;
        private List<(int round, long at)> rounds;

        internal ReplayControls(ReplayChannel channel) => this.channel = channel;

        public Replay Replay => channel.Replay;
        public double PositionMs => channel.Position;
        public double LengthMs => channel.Length;
        public bool AtEnd => channel.Position >= channel.Length;
        /// <summary>Whose eyes to see it with. Any of the eight players, bots included.</summary>
        public int Seat
        {
            get => channel.Seat;
            set => channel.Seat = value;
        }

        public void JumpTo(double ms) => channel.JumpTo(ms);
        public void JumpToRound(int round)
        {
            rounds = rounds ?? channel.Rounds().ToList();
            channel.JumpTo(rounds[Math.Max(0, Math.Min(rounds.Count, round) - 1)].at);
        }
        /// <summary>For example from the end of the shopping to the battle.</summary>
        public void JumpToNextPhase() => channel.JumpTo(channel.NextPhaseAt(channel.Position));
    }

    /// <summary>
    /// Plays a recorded match as if a server sent it: the same messages, in the same order, seen from one
    /// of the seats. Unlike a server it can stop, hurry, jump, and change seats.
    /// </summary>
    internal sealed class ReplayChannel : IChannel, IHasTimeScale
    {
        private readonly Replay replay;
        private readonly List<Replay.Line> lines;
        private readonly List<int> phases = new List<int>();  // where they begin, in `lines`
        private readonly Queue<(TaskCompletionSource<JObject> reply, JObject answer, string error)> answers =
            new Queue<(TaskCompletionSource<JObject>, JObject, string)>();
        private readonly Stopwatch watch = Stopwatch.StartNew();
        private double position;
        private int next;  // the first line that has not been told
        private bool started;
        private double? jumpTo;
        private int seat;
        private int? watching;
        private string state;  // of the player in our seat, as text

        public event Action<JObject> Received;
        public event Action Closed;
        /// <summary>What follows does not continue what was before.</summary>
        public event Action Jumped;

        public bool IsOpen { get; private set; } = true;
        public double LatencyMs => 0;
        public float TimeScale { get; set; } = 1;
        public Replay Replay => replay;
        public double Position => jumpTo ?? position;
        public double Length => lines[lines.Count - 1].At;

        public int Seat
        {
            get => seat;
            set
            {
                if (value < 0 || value >= replay.Info.Players.Count) throw new ArgumentOutOfRangeException(nameof(value));
                if (value == seat) return;
                seat = value;
                if (started) JumpTo(Position);
            }
        }

        public ReplayChannel(Replay replay, int seat)
        {
            this.replay = replay;
            lines = replay.Lines;
            for (int i = 0; i < lines.Count; i++)
                if (lines[i].Kind == Replay.Kind.Phase) phases.Add(i);
            Seat = seat;
        }

        public void Probe() { }
        public void JumpTo(double ms) => jumpTo = Math.Max(0, Math.Min(Length, ms));  // with the next Poll

        /// <summary>When each round begins.</summary>
        public IEnumerable<(int round, long at)> Rounds()
        {
            int last = 0;
            foreach (int i in phases)
            {
                int round = (int)lines[i].Parse()["round"];
                if (round != last) yield return (round, lines[i].At);
                last = round;
            }
        }

        public long NextPhaseAt(double after)
        {
            foreach (int i in phases)
                if (lines[i].At > after) return lines[i].At;
            return (long)Length;
        }

        public Task<JObject> Request(string type, JObject fields = null)
        {
            var reply = new TaskCompletionSource<JObject>();
            JObject answer = null;
            string error = null;
            switch (type)
            {
                case Messages.JoinMatch:
                    answer = new JObject { ["match"] = replay.Info.Match, ["seat"] = seat };
                    if (!started) jumpTo = Position;
                    started = true;
                    break;
                case Messages.StateRequest:
                    JumpTo(Position);
                    break;
                case Messages.WatchPlayer:
                case Messages.StopWatching:
                    watching = (int?)fields?["seat"];
                    JumpTo(Position);
                    break;
                case Messages.ScoutPlayer:
                    answer = Crew((int)fields["seat"]);
                    break;
                default:
                    error = "replay";  // it has all happened already
                    break;
            }
            if (!IsOpen) error = "disconnected";
            answers.Enqueue((reply, answer ?? new JObject(), error));
            return reply.Task;  // completes in Poll, as it would with a server
        }

        public void Poll()
        {
            double passed = Math.Min(watch.Elapsed.TotalMilliseconds, OfflineChannel.LongestStepMs) * Math.Max(0, TimeScale);
            watch.Restart();
            while (answers.Count > 0)
            {
                var (reply, answer, error) = answers.Dequeue();
                if (error == null) reply.SetResult(answer);
                else reply.SetException(new WickfallException(error));
            }
            if (!IsOpen || !started) return;
            if (jumpTo is double target)
            {
                jumpTo = null;
                Land(target);
                return;
            }
            position = Math.Min(Length, position + passed);
            while (IsOpen && jumpTo == null && next < lines.Count && lines[next].At <= position) Tell();
        }

        public void Dispose()
        {
            if (!IsOpen) return;
            IsOpen = false;
            Closed?.Invoke();
        }

        // ------------------------------------------------------------ in order

        private void Tell()
        {
            Replay.Line line = lines[next];
            if (line.Kind == Replay.Kind.Phase)
            {
                TellPhase(next++);
                return;
            }
            next++;
            if (line.Kind == Replay.Kind.End) Send(Messages.MatchResult, (JObject)line.Parse()["end"]);
            if (line.Seat != seat) return;
            if (line.Kind == Replay.Kind.Player || line.Kind == Replay.Kind.Change) TellState(Apply(state, line));
            else if (line.Kind == Replay.Kind.Shop) Send(Messages.ShopState, (JObject)line.Parse()["shop"]);
        }

        // A phase, and everything that was recorded for our seat at the very moment it began.
        private void TellPhase(int index)
        {
            long began = lines[index].At, now = Math.Min((long)position, EndOf(index));  // a little later, more so in a hurry
            string before = state;
            JObject shop = null;
            var results = new List<JObject>();
            for (; next < lines.Count && lines[next].At == began && lines[next].Kind != Replay.Kind.Phase && lines[next].Kind != Replay.Kind.End; next++)
            {
                Replay.Line line = lines[next];
                if (line.Seat != seat) continue;
                if (line.Kind == Replay.Kind.Shop) shop = (JObject)line.Parse()["shop"];
                else if (line.Kind == Replay.Kind.Result) results.Add((JObject)line.Parse()["result"]);
                else state = Apply(state, line);
            }
            JObject phase = lines[index].Parse();
            SendPhase(index, phase, now, (state != before ? 1 : 0) + (shop != null ? 1 : 0));
            if (state != before) TellState(state);
            if (shop != null) Send(Messages.ShopState, shop);
            TellBattles(index, now - began);
            foreach (JObject result in results) Send(Messages.RoundResult, result);
        }

        // ------------------------------------------------------------ out of order

        private void Land(double target)
        {
            Jumped?.Invoke();
            position = target;
            int phase = 0;
            while (phase + 1 < phases.Count && lines[phases[phase + 1]].At <= target) phase++;
            int index = phases[phase];
            for (next = index; next < lines.Count && lines[next].At <= target; next++) { }
            bool atEnd = next == lines.Count;

            state = StateOf(seat, next);
            JObject shop = null, result = null;
            for (int i = next - 1; i >= 0 && shop == null; i--)
                if (lines[i].Seat == seat && lines[i].Kind == Replay.Kind.Shop) shop = (JObject)lines[i].Parse()["shop"];
            for (int i = index; i < next; i++)
                if (lines[i].Seat == seat && lines[i].Kind == Replay.Kind.Result) result = (JObject)lines[i].Parse()["result"];

            SendPhase(index, lines[index].Parse(), (long)target, 2);
            TellState(state);
            Send(Messages.ShopState, shop);
            TellBattles(index, (long)target - lines[index].At);
            if (result != null) Send(Messages.RoundResult, result);
            if (atEnd) Send(Messages.MatchResult, (JObject)lines[lines.Count - 1].Parse()["end"]);
        }

        /// <summary>What a player had just before a line, put together from the last full state and the changes since.</summary>
        private string StateOf(int whose, int before)
        {
            int from = before - 1;
            while (from >= 0 && !(lines[from].Seat == whose && lines[from].Kind == Replay.Kind.Player)) from--;
            string text = null;
            for (int i = Math.Max(0, from); i < before; i++)
                if (lines[i].Seat == whose && (lines[i].Kind == Replay.Kind.Player || lines[i].Kind == Replay.Kind.Change)) text = Apply(text, lines[i]);
            return text;
        }

        private static string Apply(string before, Replay.Line line)
        {
            if (line.Kind == Replay.Kind.Player)  // {"t":1,"seat":2,"player":{...}}
            {
                const string key = "\"player\":";
                int start = line.Text.IndexOf(key, StringComparison.Ordinal) + key.Length;
                return line.Text.Substring(start, line.Text.Length - 1 - start);
            }
            var change = (JArray)line.Parse()["change"];
            int front = (int)change[0], end = (int)change[1];
            return before.Substring(0, front) + (string)change[2] + before.Substring(before.Length - end);
        }

        // ------------------------------------------------------------ messages

        private void Send(string type, JObject message)
        {
            message["msg"] = type;
            Received?.Invoke(message);
        }

        private void TellState(string text)
        {
            state = text;
            Send(Messages.PlayerState, JObject.Parse(text));
        }

        private long EndOf(int phase)
        {
            int at = phases.BinarySearch(phase);
            return at + 1 < phases.Count ? lines[phases[at + 1]].At : lines[lines.Count - 1].At;
        }

        private void SendPhase(int index, JObject phase, long now, int follows)
        {
            int? opponent = null;
            foreach (JToken pair in phase["pairs"])
            {
                if ((int)pair[0] == seat && (int)pair[1] >= 0) opponent = (int)pair[1];
                if ((int)pair[1] == seat && !(bool)pair[2]) opponent = (int)pair[0];
            }
            Send(Messages.MatchState, new JObject
            {
                ["round"] = phase["round"], ["phase"] = phase["phase"], ["ends_in_ms"] = EndOf(index) - now, ["loot"] = phase["loot"],
                ["follows"] = follows, ["seat"] = seat, ["opponent"] = opponent, ["players"] = phase["players"],
            });
        }

        private void TellBattles(int phaseIndex, long elapsed)
        {
            foreach (int whose in new[] { seat, watching ?? seat }.Distinct())
                for (int i = phaseIndex + 1; i < lines.Count && lines[i].At == lines[phaseIndex].At && lines[i].Kind != Replay.Kind.Phase; i++)
                    if (lines[i].Kind == Replay.Kind.Battle && BattleOf(whose, (JObject)lines[i].Parse()["battle"]) is JObject battle)
                    {
                        battle["elapsed_ms"] = elapsed;
                        Send(Messages.CombatStart, battle);
                    }
        }

        // Recorded once for both sides, and with numbers for names.
        private JObject BattleOf(int whose, JObject battle)
        {
            int first = (int)battle["seat"], second = (int)battle["opponent"];
            bool isSecond = second == whose && !(bool)battle["echo"];
            if (first != whose && !isSecond) return null;
            if (isSecond) (battle["seat"], battle["side"], battle["opponent"]) = (second, 1, first);
            else if (second < 0) battle["opponent"] = null;

            var flat = (JArray)battle["events"];
            var events = new JArray();
            for (int i = 0, tick = 0; i < flat.Count;)
            {
                tick += (int)flat[i];
                int code = (int)flat[i + 1];
                string name = replay.EventNames[code / 2];
                var e = new JArray(tick, name, flat[i + 2], flat[i + 3], flat[i + 4], code % 2 == 1);
                i += 5;
                if (name == "status")
                {
                    e.Add(replay.StatusNames[(int)flat[i]]);
                    e.Add(flat[i + 1]);
                    i += 2;
                }
                events.Add(e);
            }
            battle["events"] = events;
            battle["known_ticks"] = battle["ticks"];
            battle["complete"] = true;
            return battle;
        }

        private JObject Crew(int whose)
        {
            var crew = new JArray();
            string text = StateOf(whose, next);
            JObject all = text == null ? null : JObject.Parse(text);
            foreach (JToken unit in all?["board"] ?? new JArray())
            {
                JToken worn = all["items"].FirstOrDefault(i => (int?)i["on"] == (int)unit["uid"]);
                crew.Add(new JObject { ["def"] = unit["def"], ["star"] = unit["star"], ["col"] = unit["col"], ["row"] = unit["row"], ["item"] = worn?["def"] });
            }
            return new JObject { ["seat"] = whose, ["crew"] = crew };
        }
    }
}
