#pragma once
#include <string_view>

// The names of every message between a client and the servers, under the key "msg".
// Messages.cs in the Unity package holds the same list; tests/protocol_names.py
// keeps the two, and docs/protocol.md, from drifting apart.
namespace wf::wire {

// Sent with LoginRequest, JoinMatch and ReconnectRequest. Raise it whenever an older
// client could no longer cope; it is then turned away with "wrong_version".
inline constexpr int kProtocolVersion = 2;

// Client -> game coordinator
inline constexpr std::string_view LoginRequest = "LoginRequest";
inline constexpr std::string_view MatchmakingRequest = "MatchmakingRequest";
inline constexpr std::string_view CancelMatchmaking = "CancelMatchmaking";
inline constexpr std::string_view CreateParty = "CreateParty";
inline constexpr std::string_view JoinParty = "JoinParty";
inline constexpr std::string_view LeaveParty = "LeaveParty";
inline constexpr std::string_view KickFromParty = "KickFromParty";
inline constexpr std::string_view CreateLobby = "CreateLobby";
inline constexpr std::string_view JoinLobby = "JoinLobby";
inline constexpr std::string_view LeaveLobby = "LeaveLobby";
inline constexpr std::string_view StartLobby = "StartLobby";
inline constexpr std::string_view SpectateRequest = "SpectateRequest";
inline constexpr std::string_view MatchEndSeen = "MatchEndSeen";
inline constexpr std::string_view ReplayRequest = "ReplayRequest";
inline constexpr std::string_view ReportPlayer = "ReportPlayer";
inline constexpr std::string_view RegionsRequest = "RegionsRequest";
inline constexpr std::string_view ProfileRequest = "ProfileRequest";
inline constexpr std::string_view LeaderboardRequest = "LeaderboardRequest";

// Game coordinator -> client
inline constexpr std::string_view SharedObjects = "SharedObjects";
inline constexpr std::string_view SharedObjectChanged = "SharedObjectChanged";
inline constexpr std::string_view SharedObjectRemoved = "SharedObjectRemoved";
inline constexpr std::string_view MatchFound = "MatchFound";
inline constexpr std::string_view ServerConnectionInfo = "ServerConnectionInfo";
inline constexpr std::string_view MatchRewards = "MatchRewards";
inline constexpr std::string_view ServiceNotice = "ServiceNotice";

// Client -> dedicated (match) server
inline constexpr std::string_view JoinMatch = "JoinMatch";
inline constexpr std::string_view ReconnectRequest = "ReconnectRequest";
inline constexpr std::string_view BuyHero = "BuyHero";
inline constexpr std::string_view SellHero = "SellHero";
inline constexpr std::string_view MoveHero = "MoveHero";
inline constexpr std::string_view RerollShop = "RerollShop";
inline constexpr std::string_view UpgradeLevel = "UpgradeLevel";
inline constexpr std::string_view LockShop = "LockShop";
inline constexpr std::string_view SetReady = "SetReady";
inline constexpr std::string_view ChooseItem = "ChooseItem";
inline constexpr std::string_view EquipItem = "EquipItem";
inline constexpr std::string_view ScoutPlayer = "ScoutPlayer";
inline constexpr std::string_view WatchPlayer = "WatchPlayer";
inline constexpr std::string_view StopWatching = "StopWatching";
inline constexpr std::string_view CatalogRequest = "CatalogRequest";
inline constexpr std::string_view StateRequest = "StateRequest";

// Dedicated (match) server -> client
inline constexpr std::string_view MatchState = "MatchState";
inline constexpr std::string_view PlayerState = "PlayerState";
inline constexpr std::string_view ShopState = "ShopState";
inline constexpr std::string_view SpectatorState = "SpectatorState";
inline constexpr std::string_view CombatStart = "CombatStart";
inline constexpr std::string_view CombatEvent = "CombatEvent";
inline constexpr std::string_view RoundResult = "RoundResult";
inline constexpr std::string_view MatchResult = "MatchResult";

// Both servers
inline constexpr std::string_view Ping = "Ping";
inline constexpr std::string_view Ok = "Ok";
inline constexpr std::string_view Error = "Error";
inline constexpr std::string_view MatchCancelled = "MatchCancelled";

}  // namespace wf::wire
