using System;
using System.Collections.Generic;
using Newtonsoft.Json;

namespace Wickfall
{
    public static class Phases
    {
        public const string Preparation = "preparation";
        public const string CombatInit = "combat_init";
        public const string Combat = "combat";
        public const string Settlement = "settlement";
        public const string Finished = "finished";
    }

    /// <summary>The round and what everyone can see: MatchState.</summary>
    public sealed class MatchState
    {
        [JsonProperty("round")] public int Round;
        [JsonProperty("phase")] public string Phase;
        [JsonProperty("ends_in_ms")] public int EndsInMs;
        [JsonProperty("loot")] public bool Loot;
        [JsonProperty("follows")] public int Follows;  // how many messages belong to it: OwnState, ShopState, both or none
        [JsonProperty("seat")] public int Seat;
        [JsonProperty("opponent")] public int? Opponent;
        [JsonProperty("players")] public List<PublicState> Players;
    }

    /// <summary>What only this player can see: ShopState.</summary>
    public sealed class ShopState
    {
        [JsonProperty("offers")] public List<int?> Offers;
        [JsonProperty("locked")] public bool Locked;
        [JsonProperty("free_reroll")] public bool FreeReroll;
    }

    /// <summary>
    /// Everything this player can see, put together from the latest MatchState, PlayerState and ShopState.
    /// Replaces the previous one entirely.
    /// </summary>
    public sealed class Snapshot
    {
        public long Seq;
        public int Round;
        public string Phase;
        /// <summary>Counted from when the phase was announced; see <see cref="MatchClient.PhaseLeftMs"/>.</summary>
        public int EndsInMs;
        /// <summary>A round against creatures, with an item to choose afterwards.</summary>
        public bool Loot;
        public int Seat;
        public int? Opponent;  // once opponents are drawn; never in a loot round
        public OwnState You;
        public List<PublicState> Players;
    }

    public sealed class OwnState
    {
        [JsonProperty("health")] public int Health;
        [JsonProperty("oil")] public int Oil;
        [JsonProperty("level")] public int Level;
        [JsonProperty("places")] public int Places;  // how many heroes may stand on the board
        [JsonProperty("xp")] public int Xp;
        [JsonProperty("xp_needed")] public int XpNeeded;  // 0 at the highest level
        [JsonProperty("ready")] public bool Ready;
        [JsonIgnore] public bool FreeReroll;
        [JsonIgnore] public bool ShopLocked;
        [JsonIgnore] public List<int?> Shop;  // unit definitions, null where bought
        [JsonProperty("bench")] public List<Unit> Bench;  // null where empty
        [JsonProperty("board")] public List<BoardUnit> Board;
        [JsonProperty("traits")] public Dictionary<string, int> Traits;  // active ones, level 1 to 3
        [JsonProperty("items")] public List<OwnedItem> Items;
        /// <summary>Items to choose one from, see <see cref="MatchClient.ChooseItem"/>. Usually empty.</summary>
        [JsonProperty("choices")] public List<int> Choices;

        /// <summary>What a hero wears, or null.</summary>
        public OwnedItem ItemOf(Unit hero) => Items.Find(i => i.On == hero.Uid);
    }

    public sealed class OwnedItem
    {
        [JsonProperty("id")] public int Id;  // this one, for EquipItem
        [JsonProperty("def")] public int Def;  // what kind it is, see Catalog.Items
        [JsonProperty("on")] public int? On;  // uid of the hero who wears it
    }

    public class Unit
    {
        [JsonProperty("uid")] public int Uid;
        [JsonProperty("def")] public int Def;
        [JsonProperty("star")] public int Star;
    }

    public sealed class BoardUnit : Unit
    {
        [JsonProperty("col")] public int Col;
        [JsonProperty("row")] public int Row;  // 0 is the front line
        /// <summary>What it wears. Only for other players' crews; for your own, see <see cref="OwnState.ItemOf"/>.</summary>
        [JsonProperty("item")] public int? Item;
    }

    public sealed class PublicState
    {
        [JsonProperty("seat")] public int Seat;
        [JsonProperty("name")] public string Name;
        [JsonProperty("bot")] public bool Bot;
        [JsonProperty("health")] public int Health;
        [JsonProperty("level")] public int Level;
        [JsonProperty("streak")] public int Streak;  // positive for wins, negative for losses
        [JsonProperty("place")] public int Place;  // 0 while still playing
    }

    /// <summary>What an outside spectator sees: public facts, and one player's board.</summary>
    public sealed class SpectatorSnapshot
    {
        [JsonProperty("seq")] public long Seq;
        [JsonProperty("round")] public int Round;
        [JsonProperty("phase")] public string Phase;
        [JsonProperty("ends_in_ms")] public int EndsInMs;
        [JsonProperty("loot")] public bool Loot;
        [JsonProperty("watching")] public int Watching;  // seat; moves on when that player is out
        [JsonProperty("opponent")] public int? Opponent;
        [JsonProperty("crew")] public List<BoardUnit> Crew;  // Uid is not revealed
        [JsonProperty("players")] public List<PublicState> Players;
    }

    /// <summary>
    /// A battle, as far as it has been told. The server decides it all at the start but sends it a few
    /// seconds at a time, so more is added while it runs. Show it with <see cref="BattlePlayback"/>.
    /// </summary>
    public sealed class Battle
    {
        [JsonProperty("seq")] public long Seq;
        [JsonProperty("round")] public int Round;
        [JsonProperty("seat")] public int Seat;  // whose battle it is; not always the player's own
        [JsonProperty("side")] public int Side;  // which of the two sides that seat is on
        [JsonProperty("opponent")] public int? Opponent;  // null when fighting creatures
        [JsonProperty("loot")] public bool Loot;
        [JsonProperty("echo")] public bool Echo;
        [JsonProperty("tick_ms")] public int TickMs;
        [JsonProperty("move_ticks")] public int MoveTicks;  // how long a step from cell to cell takes
        [JsonProperty("elapsed_ms")] public int ElapsedMs;  // where the server was when it last sent something
        [JsonProperty("fighters")] public List<FighterStart> Fighters;
        [JsonProperty("events")] public List<BattleEvent> Events;
        [JsonProperty("known_ticks")] public int KnownTicks;  // nothing is known beyond this tick
        [JsonProperty("complete")] public bool Complete;  // from here on it is all known
        [JsonProperty("ticks")] public int? Ticks;  // these two only once complete
        [JsonProperty("winner")] public int? Winner;  // side, or -1 for a draw

        /// <summary>Goes up whenever something is added.</summary>
        [JsonIgnore] public int Revision { get; private set; }

        /// <summary>The clients do this by themselves. Returns false if the news is about another battle.</summary>
        public bool Add(BattleNews news)
        {
            if (Complete || news.Round != Round || news.Seat != Seat) return false;
            Events.AddRange(news.Events);
            ElapsedMs = news.ElapsedMs;
            KnownTicks = news.KnownTicks;
            Complete = news.Complete;
            Ticks = news.Ticks;
            Winner = news.Winner;
            Revision++;
            return true;
        }
    }

    /// <summary>The next piece of a battle.</summary>
    public sealed class BattleNews
    {
        [JsonProperty("round")] public int Round;
        [JsonProperty("seat")] public int Seat;
        [JsonProperty("elapsed_ms")] public int ElapsedMs;
        [JsonProperty("events")] public List<BattleEvent> Events;
        [JsonProperty("known_ticks")] public int KnownTicks;
        [JsonProperty("complete")] public bool Complete;
        [JsonProperty("ticks")] public int? Ticks;
        [JsonProperty("winner")] public int? Winner;
    }

    public sealed class FighterStart
    {
        [JsonProperty("side")] public int Side;
        [JsonProperty("def")] public int Def;
        [JsonProperty("star")] public int Star;
        [JsonProperty("col")] public int Col;
        [JsonProperty("row")] public int Row;
        [JsonProperty("hp")] public int Hp;
        [JsonProperty("ward")] public int Ward;
        [JsonProperty("item")] public int? Item;
        [JsonProperty("creature")] public bool Creature;  // appears only when it is summoned
    }

    public enum BattleEventType { Unknown, Move, Leap, Attack, Cast, Damage, Heal, Ward, Status, Death, Summon, Revive, Item }

    public enum StatusKind
    {
        Unknown,
        Haste, Might, Guard, Renew,  // buffs: attack speed, attack damage, armor, healing every second
        Slow, Weaken, Sunder, Expose,  // debuffs: the first three reduced, and less resistance to abilities
        Silence, Disarm, Stun, Venom,  // cannot cast, attack, or act at all; damage every second
    }

    /// <summary>
    /// Travels as [tick, type, source, target, amount, crit], and for a Status also [kind, strength],
    /// to keep long battles small.
    /// </summary>
    [JsonConverter(typeof(BattleEventConverter))]
    public struct BattleEvent
    {
        public int Tick;
        public BattleEventType Type;
        public int Source;  // fighter index, or -1 when the lanterns gutter late in a battle
        public int Target;  // fighter index; for Move and Leap the destination, row * 8 + column
        /// <summary>
        /// Damage, healing, ward, or ticks a status lasts. An Attack of 0 was dodged. For Summon the cell,
        /// for Revive the health, for Item which one has just worked.
        /// </summary>
        public int Amount;
        public bool Crit;
        public StatusKind Status;  // these two for Status only
        public int Strength;
    }

    public sealed class Settlement
    {
        [JsonProperty("seq")] public long Seq;
        [JsonProperty("round")] public int Round;
        [JsonProperty("opponent")] public int? Opponent;  // null after a loot round
        [JsonProperty("loot")] public bool Loot;  // costs no health; there is something in OwnState.Choices
        [JsonProperty("echo")] public bool Echo;
        [JsonProperty("outcome")] public string Outcome;  // "win", "loss" or "draw"
        [JsonProperty("damage")] public int Damage;
        [JsonProperty("income")] public Income Income;
        [JsonProperty("place")] public int Place;  // 0 while still playing
    }

    public sealed class Income
    {
        [JsonProperty("base")] public int Base;
        [JsonProperty("interest")] public int Interest;
        [JsonProperty("streak")] public int Streak;
        [JsonProperty("victory")] public int Victory;
        [JsonProperty("items")] public int Items;
        [JsonProperty("total")] public int Total;
    }

    public sealed class MatchResult
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("rounds")] public int Rounds;
        [JsonProperty("standings")] public List<Standing> Standings;
    }

    public sealed class Standing
    {
        [JsonProperty("seat")] public int Seat;
        [JsonProperty("name")] public string Name;
        [JsonProperty("place")] public int Place;
        [JsonProperty("account")] public long? Account;  // null for bots
        [JsonProperty("won")] public int Won;
        [JsonProperty("lost")] public int Lost;
        [JsonProperty("drawn")] public int Drawn;
        [JsonProperty("last_round")] public int LastRound;
        [JsonProperty("level")] public int Level;
        [JsonProperty("crew")] public List<BoardUnit> Crew;  // as it stood at the end
    }

    /// <summary>Everything there is to know about heroes, creatures, traits and items.</summary>
    public sealed class Catalog
    {
        [JsonProperty("version")] public string Version;
        [JsonProperty("same")] public bool Same { get; set; }  // the server says that we have it already
        [JsonProperty("units")] public List<UnitInfo> Units;  // index equals Def; heroes first, then creatures
        [JsonProperty("traits")] public List<TraitInfo> Traits;
        [JsonProperty("items")] public List<ItemInfo> Items;  // index equals Def
    }

    public sealed class UnitInfo
    {
        [JsonProperty("def")] public int Def;
        [JsonProperty("name")] public string Name;
        [JsonProperty("traits")] public List<string> Traits;
        [JsonProperty("tier")] public int Tier;  // also the price in oil; 0 for creatures
        [JsonProperty("hp")] public int Hp;
        [JsonProperty("attack")] public int Attack;
        [JsonProperty("armor")] public int Armor;
        [JsonProperty("resist")] public int Resist;  // against abilities, percent
        [JsonProperty("attack_ticks")] public int AttackTicks;
        [JsonProperty("range")] public int Range;
        [JsonProperty("mana")] public int Mana;
        [JsonProperty("ability")] public AbilityInfo Ability;  // null for some creatures
        public bool IsHero => Tier > 0;
    }

    public sealed class AbilityInfo
    {
        [JsonProperty("name")] public string Name;
        [JsonProperty("kind")] public string Kind;
        [JsonProperty("power")] public int[] Power;  // with one, two and three stars
        [JsonProperty("radius")] public int Radius;
        [JsonProperty("count")] public int Count;
        [JsonProperty("seconds")] public int Seconds;
        [JsonProperty("cooldown")] public int CooldownSeconds;
        [JsonProperty("creature")] public int? Creature;  // whom it summons
        [JsonProperty("side_effect")] public SideEffect SideEffect;  // null for many

        /// <summary>What it does, in plain English. Write your own for other languages.</summary>
        public string Describe(int star, Catalog catalog)
        {
            int power = Power[Math.Max(1, Math.Min(3, star)) - 1];
            string text;
            switch (Kind)
            {
                case "strike": text = $"Deals {power} damage to its target"; break;
                case "burst": text = $"Deals {power} damage to all enemies within {Radius} of its target"; break;
                case "quake": text = $"Deals {power} damage to all enemies within {Radius}"; break;
                case "chain": text = $"Deals {power} damage, and a little less to {Count} more enemies in turn"; break;
                case "barrage": text = $"Deals {power} damage to {Count} random enemies"; break;
                case "leap": text = $"Leaps to the most wounded enemy and deals {power} damage"; break;
                case "hook": text = $"Pulls the farthest enemy close, deals {power} damage and stuns for {Seconds} s"; break;
                case "drain": text = $"Deals {power} damage to its target and heals for as much"; break;
                case "execute": text = $"Deals {power} damage to its target, and finishes it below {Count}% health"; break;
                case "mend": text = $"Heals the most wounded ally by {power}"; break;
                case "ward": text = Radius > 0 ? $"Shields allies within {Radius} for {power}" : $"Shields itself for {power}"; break;
                case "daze": text = $"Stuns its target for {Seconds} s and deals {power} damage"; break;
                case "venom": text = $"Poisons its target for {power} damage over {Seconds} s"; break;
                case "rally": text = $"Inspires allies within {Radius}"; break;
                case "summon": text = $"Calls {(Count > 1 ? $"up to {Count} of " : "")}{catalog.Units[Creature ?? 0].Name}, at {power}% strength"; break;
                default: text = Name; break;
            }
            return SideEffect == null ? text + "." : $"{text}. {SideEffect.Describe()}.";
        }
    }

    /// <summary>A status an ability leaves on everyone it touches.</summary>
    public sealed class SideEffect
    {
        [JsonProperty("kind")] public string Kind;
        [JsonProperty("buff")] public bool IsBuff;
        [JsonProperty("strength")] public int Strength;
        [JsonProperty("seconds")] public int Seconds;

        public string Describe()
        {
            string s = $"for {Seconds} s";
            switch (Kind)
            {
                case "haste": return $"They attack {Strength}% faster {s}";
                case "might": return $"They hit {Strength}% harder {s}";
                case "guard": return $"They gain {Strength} armor {s}";
                case "renew": return $"They heal by {Strength} a second {s}";
                case "slow": return $"They attack {Strength}% slower {s}";
                case "weaken": return $"They hit {Strength}% softer {s}";
                case "sunder": return $"They lose {Strength} armor {s}";
                case "expose": return $"They resist {Strength}% less ability damage {s}";
                case "silence": return $"They cannot cast {s}";
                case "disarm": return $"They cannot attack {s}";
                case "stun": return $"They are stunned {s}";
                case "venom": return $"They lose {Strength} health a second {s}";
                default: return Kind + " " + s;
            }
        }
    }

    public sealed class TraitInfo
    {
        [JsonProperty("name")] public string Name;
        [JsonProperty("effect")] public string Effect;  // "{}" stands for the value
        [JsonProperty("units")] public int[] UnitsNeeded;  // for each level; two or three of them
        [JsonProperty("values")] public int[] Values;
    }

    public sealed class ItemInfo
    {
        [JsonProperty("def")] public int Def;
        [JsonProperty("name")] public string Name;
        [JsonProperty("kind")] public string Kind;  // "offense", "defense", "support" or "crew"
        [JsonProperty("tier")] public int Tier;
        [JsonProperty("text")] public string Text;
        /// <summary>Works by being owned; nobody can wear it.</summary>
        public bool IsForCrew => Kind == "crew";
    }

    public sealed class ScoutReport
    {
        [JsonProperty("seat")] public int Seat;
        [JsonProperty("crew")] public List<BoardUnit> Crew;  // Uid is not revealed
    }
}
