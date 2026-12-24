namespace Arena.Client.Protocol;

/// <summary>
/// Wire identifiers. Must stay identical to <c>server/src/proto/MsgId.h</c> and docs/protocol.md.
/// Frame = u16 bodyLen | u16 msgId | body (little-endian).
/// </summary>
public enum MsgId : ushort
{
    // heartbeat
    C2S_Ping = 1,
    S2C_Pong = 2,
    // account / session
    C2S_LoginReq = 10,
    S2C_LoginRes = 11,
    C2S_ReconnectReq = 12,
    S2C_ReconnectRes = 13,
    C2S_LogoutReq = 14,
    S2C_Kick = 15,
    S2C_SessionReset = 16,   // gateway: the lobby restarted; re-authenticate on this connection
    // matchmaking
    C2S_MatchReq = 20,
    S2C_MatchRes = 21,
    C2S_MatchCancel = 22,
    // room
    S2C_RoomEnter = 30,
    S2C_RoomPlayerStatus = 31,
    S2C_BattleStart = 32,
    C2S_ReadyReq = 33,
    S2C_RoomReady = 34,
    // battle
    C2S_BattleInput = 40,
    S2C_BattleSnapshot = 41,
    S2C_BattleEvent = 42,
    S2C_BattleEnd = 43,
    C2S_LeaveRoom = 44,
    S2C_RoomLeft = 45,
    // player portal
    S2C_PortalInfo = 50,     // after LoginRes/ReconnectRes: where the portal is and a token for it
    S2C_RewardNotice = 51,   // coins were credited
    // misc
    S2C_Error = 90,
}

public enum Result : byte
{
    Ok = 0,
    InvalidCredentials = 1,
    AccountNotFound = 2,
    AlreadyLoggedIn = 3,
    InvalidToken = 4,
    TokenExpired = 5,
    InvalidState = 6,
    InvalidParameter = 7,
    ServerFull = 8,
    VersionMismatch = 9,
    NotLoggedIn = 10,
    InternalError = 11,
    AccountBanned = 12,
}

public enum PlayerState : byte
{
    Offline = 0,
    Lobby = 1,
    Matching = 2,
    InRoom = 3,   // matched, countdown running
    InBattle = 4,
}

public enum KickReason : byte
{
    DuplicateLogin = 1,
    ServerShutdown = 2,
    ProtocolError = 3,
    Timeout = 4,
    Admin = 5,
}

public enum RoomPhase : byte
{
    Waiting = 0,   // waiting for ready-up, then countdown
    Running = 1,
    Finished = 2,
}

public enum InputCmd : byte
{
    None = 0,
    Move = 1,    // x, y
    Attack = 2,  // targetUnitId
    Skill = 3,   // targetUnitId, or x,y when target == 0
    Stop = 4,
}

public enum UnitType : byte
{
    Hero = 1,
    Creep = 2,
    Base = 3,
}

/// <summary>Bit flags of <see cref="UnitSnapshot.Flags"/>.</summary>
public static class UnitFlags
{
    public const byte Dead = 1 << 0;
    public const byte Moving = 1 << 1;
    public const byte Attacking = 1 << 2;
    public const byte Disconnected = 1 << 3;
    public const byte SkillReady = 1 << 4;
}

public enum BattleEventType : byte
{
    Kill = 1,         // unitA killed unitB, value = killer level after
    Respawn = 2,      // unitA respawned
    SkillCast = 3,    // unitA cast on unitB, value = damage
    BaseDamaged = 4,  // unitA (base) hp now = value
    LevelUp = 5,      // unitA reached value
    CreepWave = 6,    // value = creeps spawned per team
}

public enum BattleEndReason : byte
{
    BaseDestroyed = 1,
    TimeLimit = 2,
    Abandoned = 3,    // nobody connected for room_idle_close_sec
    ServerStop = 4,
}

public enum RewardKind : byte
{
    RandomLogin = 1,   // first sign-in of the day
    Birthday = 2,
    Winner = 3,        // battle won
    Streak = 4,        // n days in a row
}

public static class ProtocolConstants
{
    public const int FrameHeaderSize = 4;
    public const int MaxBodySize = 65535;
    public const byte NoTeam = 255;
    public const byte NoSlot = 255;
    public const ushort NoUnit = 0;
    public const ushort ClientVersion = 1;

    // Map geometry (documented in protocol.md, used by bots to find "the center").
    public const float MapWidth = 120f;
    public const float MapHeight = 60f;
}
