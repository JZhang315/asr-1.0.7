using System.Collections.Generic;
using Newtonsoft.Json;

namespace Wickfall
{
    /// <summary>A player's record. Shared object "profile".</summary>
    public sealed class Profile
    {
        [JsonProperty("account")] public long Account;
        [JsonProperty("name")] public string Name;
        [JsonProperty("rating")] public int Rating;
        [JsonProperty("rank")] public string Rank;
        [JsonProperty("peak")] public int Peak;
        [JsonProperty("games")] public int Games;
        [JsonProperty("wins")] public int Wins;
        [JsonProperty("top_fours")] public int TopFours;
        [JsonProperty("level")] public int Level;
        [JsonProperty("xp")] public int Xp;  // into this level
        [JsonProperty("xp_needed")] public int XpNeeded;  // for the next one
        [JsonProperty("wax")] public int Wax;  // currency
        [JsonProperty("recent")] public List<RecentMatch> Recent;
    }

    public sealed class RecentMatch
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("place")] public int Place;
        [JsonProperty("delta")] public int RatingChange;
        [JsonProperty("ended_at")] public long EndedAtUnixSeconds;
        [JsonProperty("replay")] public bool HasReplay;  // see Session.GetReplay
    }

    public sealed class Member
    {
        [JsonProperty("account")] public long Account;
        [JsonProperty("name")] public string Name;
        [JsonProperty("rating")] public int Rating;
        [JsonProperty("rank")] public string Rank;
    }

    /// <summary>A party or a lobby. Shared objects "party" and "lobby".</summary>
    public sealed class Group
    {
        [JsonProperty("code")] public string Code;
        [JsonProperty("region")] public string Region;  // these three for lobbies only
        [JsonProperty("state")] public string State;  // "open", "starting" or "playing"
        [JsonProperty("matchmade")] public bool Matchmade;  // by the queue, not by a player
        [JsonProperty("leader")] public long Leader;
        [JsonProperty("members")] public List<Member> Members;
    }

    /// <summary>Present while waiting for a match. Shared object "queue".</summary>
    public sealed class QueueStatus
    {
        [JsonProperty("region")] public string Region;
        [JsonProperty("members")] public List<long> Members;
    }

    /// <summary>The match this player belongs in: MatchFound, completed by ServerConnectionInfo.</summary>
    public sealed class MatchAssignment
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("region")] public string Region;
        [JsonProperty("players")] public List<Member> Players;  // the people in it; bots fill the rest
        [JsonProperty("host")] public string Host;  // from here on once there is a server
        [JsonProperty("port")] public int Port;
        [JsonProperty("ticket")] public string Ticket;
        [JsonProperty("fingerprint")] public string Fingerprint;  // of the server's certificate; without it nothing is encrypted
        public bool IsRunning => !string.IsNullOrEmpty(Ticket);
    }

    /// <summary>Admits a <see cref="SpectatorClient"/> to a match.</summary>
    public sealed class SpectatorPass
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("host")] public string Host;
        [JsonProperty("port")] public int Port;
        [JsonProperty("ticket")] public string Ticket;
        [JsonProperty("fingerprint")] public string Fingerprint;
    }

    public sealed class Region
    {
        [JsonProperty("region")] public string Name;
        [JsonProperty("available")] public bool Available;
    }

    public sealed class LeaderboardEntry
    {
        [JsonProperty("account")] public long Account;
        [JsonProperty("name")] public string Name;
        [JsonProperty("rating")] public int Rating;
        [JsonProperty("rank")] public string Rank;
        [JsonProperty("games")] public int Games;
    }

    /// <summary>What the people who run the servers want everyone to know. See CoordinatorClient.Service.</summary>
    public sealed class ServiceNotice
    {
        private readonly System.Diagnostics.Stopwatch age = System.Diagnostics.Stopwatch.StartNew();
        [JsonProperty("maintenance_in_s")] private readonly long? inSeconds = null;

        /// <summary>Show it as it is; empty if there is nothing to say.</summary>
        [JsonProperty("text")] public string Text = "";
        /// <summary>From then on no new matches can start; those that are running go on. Null if none is planned.</summary>
        [JsonIgnore] public double? MaintenanceInSeconds => inSeconds is long s ? System.Math.Max(0, s - age.Elapsed.TotalSeconds) : (double?)null;
        [JsonIgnore] public bool IsMaintenance => MaintenanceInSeconds <= 0;
    }

    /// <summary>Why someone may not play.</summary>
    public sealed class BanNotice
    {
        [JsonProperty("until")] public long? UntilUnixSeconds;  // null: for good
        [JsonProperty("reason")] public string Reason;          // null: Steam did not say
    }

    /// <summary>For <see cref="CoordinatorClient.Report"/>.</summary>
    public static class ReportReasons
    {
        public const string Cheating = "cheating";
        public const string Teaming = "teaming";  // players who help each other in secret
        public const string Name = "name";
        public const string Other = "other";
    }

    public sealed class MatchOver
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("place")] public int Place;
        [JsonProperty("rating")] public int Rating;
        [JsonProperty("delta")] public int RatingChange;
        [JsonProperty("rewards")] public Rewards Rewards;
    }

    /// <summary>Already added to the profile when it arrives.</summary>
    public sealed class Rewards
    {
        [JsonProperty("xp")] public int Xp;
        [JsonProperty("wax")] public int Wax;
        [JsonProperty("levels_gained")] public int LevelsGained;
    }

    public sealed class MatchVoid
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("reason")] public string Reason;
    }
}
