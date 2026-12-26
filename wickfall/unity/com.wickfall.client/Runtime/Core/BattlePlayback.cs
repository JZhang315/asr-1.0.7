using System;
using System.Collections.Generic;

namespace Wickfall
{
    /// <summary>
    /// Shows a battle over time. The server says what happens and when; this fills in what lies
    /// between, so fighters glide instead of jumping, and keeps in step with the server when the
    /// network or the device stutters. Draw <see cref="Fighters"/> every frame, and use
    /// <see cref="Happened"/> for effects and sounds.
    /// </summary>
    public sealed class BattlePlayback
    {
        public const int Columns = 8;
        public const int Rows = 6;
        /// <summary>Distance between two rows when columns are 1 apart.</summary>
        public const float RowSpacing = 0.8660254f;

        // How it keeps in step: small differences are made up for by playing a little faster or slower,
        // which nobody notices; being far behind, by skipping ahead.
        private const double FastestCatchUp = 0.25;
        private const double SkipWhenBehindMs = 2000;
        private const float HealthEaseSeconds = 0.12f;

        public sealed class Fighter
        {
            public int Index { get; internal set; }
            public int Def { get; internal set; }
            public int Star { get; internal set; }
            public bool Mine { get; internal set; }
            public int? Item { get; internal set; }
            /// <summary>Called by somebody's ability: not there until then, and it may come more than once.</summary>
            public bool Creature { get; internal set; }

            /// <summary>
            /// Where to draw it, in columns to the right and downwards, both growing towards the player's
            /// own near right corner. Moves smoothly.
            /// </summary>
            public float X { get; internal set; }
            public float Y { get; internal set; }
            /// <summary>How high it is in a leap: 0 on the ground, 1 at the top.</summary>
            public float Lift { get; internal set; }
            /// <summary>Follows <see cref="Hp"/> smoothly, for health bars.</summary>
            public float ShownHp { get; internal set; }

            // The facts, which change from one moment to the next.
            public int Col { get; internal set; }  // seen from this player's side: own units start in rows 3-5
            public int Row { get; internal set; }
            public int MaxHp { get; internal set; }
            public int Hp { get; internal set; }
            public int Ward { get; internal set; }
            public bool Alive { get; internal set; } = true;

            internal readonly Dictionary<StatusKind, (int strength, int until)> Statuses =
                new Dictionary<StatusKind, (int, int)>();
            internal float FromX, FromY;
            internal int StartWard;
            internal bool Leaping;
            internal int MoveStarted = int.MinValue / 2;
        }

        private readonly Battle battle;
        private readonly Fighter[] fighters;
        private double clock;  // in ticks
        private double behind;  // ticks still to make up for; negative when ahead
        private int next;  // first event that has not happened yet
        private int seenRevision;

        public IReadOnlyList<Fighter> Fighters => fighters;
        public int Tick => (int)clock;
        public bool Done => battle.Complete && next >= battle.Events.Count && clock >= battle.Ticks.Value;
        public bool Won => Done && battle.Winner == battle.Side;
        public bool Drawn => Done && battle.Winner < 0;
        /// <summary>Out of news: the connection is slower than the server's head start. Time stands still.</summary>
        public bool Waiting => !battle.Complete && clock >= battle.KnownTicks;

        /// <summary>Raised after an event has been applied to the fighters.</summary>
        public event Action<BattleEvent> Happened;

        public BattlePlayback(Battle battle)
        {
            this.battle = battle;
            seenRevision = battle.Revision;
            fighters = new Fighter[battle.Fighters.Count];
            for (int i = 0; i < fighters.Length; i++)
            {
                FighterStart start = battle.Fighters[i];
                Fighter f = fighters[i] = new Fighter
                {
                    Index = i,
                    Def = start.Def,
                    Star = start.Star,
                    Mine = start.Side == battle.Side,
                    Item = start.Item,
                    Creature = start.Creature,
                    MaxHp = start.Hp,
                    Hp = start.Creature ? 0 : start.Hp,
                    Ward = start.Creature ? 0 : start.Ward,
                    StartWard = start.Ward,
                    Alive = !start.Creature,
                };
                f.ShownHp = f.Hp;
                (f.Col, f.Row) = Turn(start.Col, start.Row);
                (f.X, f.Y) = Point(f.Col, f.Row);
                (f.FromX, f.FromY) = (f.X, f.Y);
            }
            GoTo((double)battle.ElapsedMs / battle.TickMs);  // joining late: straight to where it is
            foreach (Fighter f in fighters) f.ShownHp = f.Hp;
        }

        /// <summary>Where the centre of a cell is drawn.</summary>
        public static (float x, float y) Point(int col, int row) => (col + (row % 2) * 0.5f, row * RowSpacing);

        /// <summary>
        /// Where a unit deployed at a board position stands in this view. Draw the preparation phase
        /// with it too, so units do not jump when the battle starts.
        /// </summary>
        public static (int col, int row) FromBoard(int col, int row) => (Columns - 1 - col, Rows / 2 + row);

        /// <summary>The inverse. Only rows 3-5 are the player's to deploy on.</summary>
        public static bool TryToBoard(int viewCol, int viewRow, out int col, out int row)
        {
            col = Columns - 1 - viewCol;
            row = viewRow - Rows / 2;
            return col >= 0 && col < Columns && row >= 0 && row < Rows / 2;
        }

        public bool IsStunned(Fighter fighter) => StrengthOf(fighter, StatusKind.Stun) > 0;

        /// <summary>How strong a buff or debuff is right now, 0 if the fighter does not have it.</summary>
        public int StrengthOf(Fighter fighter, StatusKind kind) =>
            fighter.Alive && fighter.Statuses.TryGetValue(kind, out var status) && Tick < status.until ? status.strength : 0;

        /// <summary>The buffs and debuffs a fighter has right now.</summary>
        public IEnumerable<StatusKind> StatusesOf(Fighter fighter)
        {
            foreach (StatusKind kind in fighter.Statuses.Keys)
                if (StrengthOf(fighter, kind) > 0) yield return kind;
        }

        /// <summary>
        /// What is about to happen within this time, and how far along the way there we are, from 0 to 1.
        /// For anything that has to start before it lands: a swing, or a shot in flight.
        /// </summary>
        public IEnumerable<(BattleEvent what, float progress)> Upcoming(float seconds)
        {
            double ticks = seconds * 1000 / battle.TickMs;
            for (int i = next; i < battle.Events.Count && battle.Events[i].Tick <= clock + ticks; i++)
                yield return (battle.Events[i], (float)Math.Max(0, 1 - (battle.Events[i].Tick - clock) / ticks));
        }

        /// <summary>Move time forward. Call every frame.</summary>
        public void Advance(double seconds)
        {
            double step = seconds * 1000 / battle.TickMs;
            if (battle.Revision != seenRevision)
            {
                seenRevision = battle.Revision;
                behind = (double)battle.ElapsedMs / battle.TickMs - clock;
            }
            if (behind * battle.TickMs > SkipWhenBehindMs)
            {
                step += behind;
                behind = 0;
            }
            else
            {
                double extra = Math.Max(-FastestCatchUp * step, Math.Min(FastestCatchUp * step, behind));
                step += extra;
                behind -= extra;
            }
            GoTo(clock + step);
            float ease = 1 - (float)Math.Exp(-seconds / HealthEaseSeconds);
            foreach (Fighter f in fighters) f.ShownHp += (f.Hp - f.ShownHp) * ease;
        }

        // Never past what is known: better to wait a moment than to show something that did not happen.
        private void GoTo(double tick)
        {
            clock = Math.Min(tick, battle.Complete ? battle.Ticks.Value : battle.KnownTicks);
            while (next < battle.Events.Count && battle.Events[next].Tick <= clock) Apply(battle.Events[next++]);
            foreach (Fighter f in fighters)
            {
                float t = (float)Math.Max(0, Math.Min(1, (clock - f.MoveStarted) / battle.MoveTicks));
                (float x, float y) = Point(f.Col, f.Row);
                f.X = f.FromX + (x - f.FromX) * t;
                f.Y = f.FromY + (y - f.FromY) * t;
                f.Lift = f.Leaping ? 4 * t * (1 - t) : 0;
            }
        }

        private void Apply(BattleEvent e)
        {
            switch (e.Type)
            {
                case BattleEventType.Move:
                case BattleEventType.Leap:  // the same, only farther
                    Fighter mover = fighters[e.Source];
                    (mover.FromX, mover.FromY) = Point(mover.Col, mover.Row);
                    (mover.Col, mover.Row) = Turn(e.Target % Columns, e.Target / Columns);
                    mover.MoveStarted = e.Tick;
                    mover.Leaping = e.Type == BattleEventType.Leap;
                    break;
                case BattleEventType.Attack:
                case BattleEventType.Damage:
                    Fighter hit = fighters[e.Target];
                    int absorbed = e.Source < 0 ? 0 : Math.Min(hit.Ward, e.Amount);  // the dark ignores wards
                    hit.Ward -= absorbed;
                    hit.Hp -= e.Amount - absorbed;
                    break;
                case BattleEventType.Heal:
                    fighters[e.Target].Hp += e.Amount;
                    break;
                case BattleEventType.Ward:
                    fighters[e.Target].Ward += e.Amount;
                    break;
                case BattleEventType.Status:  // replaces an earlier one of its kind
                    fighters[e.Target].Statuses[e.Status] = (e.Strength, e.Tick + e.Amount);
                    break;
                case BattleEventType.Death:
                    fighters[e.Target].Alive = false;
                    break;
                case BattleEventType.Summon:
                    Fighter called = fighters[e.Target];
                    called.Alive = true;
                    called.Hp = called.MaxHp;
                    called.ShownHp = called.MaxHp;
                    called.Ward = called.StartWard;
                    called.Statuses.Clear();
                    (called.Col, called.Row) = Turn(e.Amount % Columns, e.Amount / Columns);
                    (called.FromX, called.FromY) = Point(called.Col, called.Row);
                    called.MoveStarted = int.MinValue / 2;
                    called.Leaping = false;
                    break;
                case BattleEventType.Revive:
                    fighters[e.Target].Hp = e.Amount;
                    fighters[e.Target].Ward = 0;
                    fighters[e.Target].Statuses.Clear();
                    break;
            }
            Happened?.Invoke(e);
        }

        // Side 0 starts in rows 0-2 of the server's grid. Turn the board so that every player
        // sees their own crew at the near edge.
        private (int col, int row) Turn(int col, int row) =>
            battle.Side == 0 ? (Columns - 1 - col, Rows - 1 - row) : (col, row);
    }
}
