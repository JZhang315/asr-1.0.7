namespace Wickfall
{
    /// <summary>
    /// The name of every message, the same as in the servers' src/net/messages.hpp.
    /// </summary>
    public static class Messages
    {
        /// <summary>A server that speaks another version refuses with "wrong_version".</summary>
        public const int ProtocolVersion = 2;

        // Client -> game coordinator
        public const string LoginRequest = "LoginRequest";
        public const string MatchmakingRequest = "MatchmakingRequest";
        public const string CancelMatchmaking = "CancelMatchmaking";
        public const string CreateParty = "CreateParty";
        public const string JoinParty = "JoinParty";
        public const string LeaveParty = "LeaveParty";
        public const string KickFromParty = "KickFromParty";
        public const string CreateLobby = "CreateLobby";
        public const string JoinLobby = "JoinLobby";
        public const string LeaveLobby = "LeaveLobby";
        public const string StartLobby = "StartLobby";
        public const string SpectateRequest = "SpectateRequest";
        public const string MatchEndSeen = "MatchEndSeen";
        public const string ReplayRequest = "ReplayRequest";
        public const string ReportPlayer = "ReportPlayer";
        public const string RegionsRequest = "RegionsRequest";
        public const string ProfileRequest = "ProfileRequest";
        public const string LeaderboardRequest = "LeaderboardRequest";

        // Game coordinator -> client
        public const string SharedObjects = "SharedObjects";
        public const string SharedObjectChanged = "SharedObjectChanged";
        public const string SharedObjectRemoved = "SharedObjectRemoved";
        public const string MatchFound = "MatchFound";
        public const string ServerConnectionInfo = "ServerConnectionInfo";
        public const string MatchRewards = "MatchRewards";
        public const string ServiceNotice = "ServiceNotice";

        // Client -> dedicated (match) server
        public const string JoinMatch = "JoinMatch";
        public const string ReconnectRequest = "ReconnectRequest";
        public const string BuyHero = "BuyHero";
        public const string SellHero = "SellHero";
        public const string MoveHero = "MoveHero";
        public const string RerollShop = "RerollShop";
        public const string UpgradeLevel = "UpgradeLevel";
        public const string LockShop = "LockShop";
        public const string SetReady = "SetReady";
        public const string ChooseItem = "ChooseItem";
        public const string EquipItem = "EquipItem";
        public const string ScoutPlayer = "ScoutPlayer";
        public const string WatchPlayer = "WatchPlayer";
        public const string StopWatching = "StopWatching";
        public const string CatalogRequest = "CatalogRequest";
        public const string StateRequest = "StateRequest";

        // Dedicated (match) server -> client
        public const string MatchState = "MatchState";
        public const string PlayerState = "PlayerState";
        public const string ShopState = "ShopState";
        public const string SpectatorState = "SpectatorState";
        public const string CombatStart = "CombatStart";
        public const string CombatEvent = "CombatEvent";
        public const string RoundResult = "RoundResult";
        public const string MatchResult = "MatchResult";

        // Both servers
        public const string Ping = "Ping";
        public const string Ok = "Ok";
        public const string Error = "Error";
        public const string MatchCancelled = "MatchCancelled";
    }
}
