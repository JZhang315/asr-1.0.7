namespace Arena.Client.Protocol;

/// <summary>Every wire message implements this so generic send/receive helpers can work on them.</summary>
public interface IMessage
{
    MsgId Id { get; }
    void Encode(ByteWriter w);
}

/// <summary>Frame helpers: header is u16 bodyLen + u16 msgId, little-endian.</summary>
public static class Frame
{
    public static byte[] Build(MsgId id, ReadOnlySpan<byte> body)
    {
        int n = body.Length > ProtocolConstants.MaxBodySize ? ProtocolConstants.MaxBodySize : body.Length;
        var f = new byte[ProtocolConstants.FrameHeaderSize + n];
        f[0] = (byte)n;
        f[1] = (byte)(n >> 8);
        f[2] = (byte)(ushort)id;
        f[3] = (byte)((ushort)id >> 8);
        body.Slice(0, n).CopyTo(f.AsSpan(4));
        return f;
    }

    public static byte[] Build(IMessage m)
    {
        var w = new ByteWriter();
        m.Encode(w);
        return Build(m.Id, w.Span);
    }

    /// <summary>Encodes only the body (no header). Used by self tests.</summary>
    public static byte[] Body(IMessage m)
    {
        var w = new ByteWriter();
        m.Encode(w);
        return w.ToArray();
    }
}

// ---------------------------------------------------------------- heartbeat

public sealed class PingMsg : IMessage
{
    public uint ClientTimeMs;
    /// <summary>Client's last measured RTT in ms (0 = unknown). Optional on the wire: the server accepts the old 4-byte form.</summary>
    public ushort LastRttMs;
    public MsgId Id => MsgId.C2S_Ping;
    public void Encode(ByteWriter w) { w.U32(ClientTimeMs); w.U16(LastRttMs); }
    public static PingMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new PingMsg { ClientTimeMs = r.U32() };
        m.LastRttMs = r.Remaining >= 2 ? r.U16() : (ushort)0;
        return r.Ok ? m : null;
    }
}

public sealed class PongMsg : IMessage
{
    public uint ClientTimeMs;
    public ulong ServerTimeMs;
    public MsgId Id => MsgId.S2C_Pong;
    public void Encode(ByteWriter w) { w.U32(ClientTimeMs); w.U64(ServerTimeMs); }
    public static PongMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new PongMsg { ClientTimeMs = r.U32(), ServerTimeMs = r.U64() };
        return r.Ok ? m : null;
    }
}

// ---------------------------------------------------------------- session

public sealed class LoginReq : IMessage
{
    public string Username = "";
    public string Password = "";
    public ushort ClientVersion = ProtocolConstants.ClientVersion;
    public MsgId Id => MsgId.C2S_LoginReq;
    public void Encode(ByteWriter w) { w.Str(Username); w.Str(Password); w.U16(ClientVersion); }
    public static LoginReq? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new LoginReq { Username = r.Str(), Password = r.Str(), ClientVersion = r.U16() };
        return r.Ok ? m : null;
    }
}

public sealed class LoginRes : IMessage
{
    public Result Result;
    public ulong AccountId;
    public string SessionToken = "";
    public PlayerState State = PlayerState.Lobby;
    public uint RoomId;
    public uint Wins;
    public uint Losses;
    public MsgId Id => MsgId.S2C_LoginRes;
    public void Encode(ByteWriter w)
    {
        w.U8((byte)Result); w.U64(AccountId); w.Str(SessionToken); w.U8((byte)State);
        w.U32(RoomId); w.U32(Wins); w.U32(Losses);
    }
    public static LoginRes? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new LoginRes
        {
            Result = (Result)r.U8(), AccountId = r.U64(), SessionToken = r.Str(), State = (PlayerState)r.U8(),
            RoomId = r.U32(), Wins = r.U32(), Losses = r.U32()
        };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"LoginRes({Result}, acc={AccountId}, state={State}, room={RoomId}, w/l={Wins}/{Losses})";
}

public sealed class ReconnectReq : IMessage
{
    public ulong AccountId;
    public string SessionToken = "";
    public MsgId Id => MsgId.C2S_ReconnectReq;
    public void Encode(ByteWriter w) { w.U64(AccountId); w.Str(SessionToken); }
    public static ReconnectReq? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new ReconnectReq { AccountId = r.U64(), SessionToken = r.Str() };
        return r.Ok ? m : null;
    }
}

public sealed class ReconnectRes : IMessage
{
    public Result Result;
    public PlayerState State = PlayerState.Lobby;
    public uint RoomId;
    public MsgId Id => MsgId.S2C_ReconnectRes;
    public void Encode(ByteWriter w) { w.U8((byte)Result); w.U8((byte)State); w.U32(RoomId); }
    public static ReconnectRes? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new ReconnectRes { Result = (Result)r.U8(), State = (PlayerState)r.U8(), RoomId = r.U32() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"ReconnectRes({Result}, state={State}, room={RoomId})";
}

public sealed class LogoutReq : IMessage
{
    public MsgId Id => MsgId.C2S_LogoutReq;
    public void Encode(ByteWriter w) { }
}

public sealed class KickMsg : IMessage
{
    public KickReason Reason = KickReason.Admin;
    public string Message = "";
    public MsgId Id => MsgId.S2C_Kick;
    public void Encode(ByteWriter w) { w.U8((byte)Reason); w.Str(Message); }
    public static KickMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new KickMsg { Reason = (KickReason)r.U8(), Message = r.Str() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"Kick({Reason}, \"{Message}\")";
}

/// <summary>
/// Sent by a gateway after the lobby restarted. The socket stays open; the client must send
/// ReconnectReq (token) or LoginReq on it to continue. Battles keep running meanwhile.
/// </summary>
public sealed class SessionResetMsg : IMessage
{
    public string Message = "";
    public MsgId Id => MsgId.S2C_SessionReset;
    public void Encode(ByteWriter w) { w.Str(Message); }
    public static SessionResetMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new SessionResetMsg { Message = r.Str() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"SessionReset(\"{Message}\")";
}

// ---------------------------------------------------------------- matchmaking

public sealed class MatchReq : IMessage
{
    public byte RoomSize = 2;
    public MsgId Id => MsgId.C2S_MatchReq;
    public void Encode(ByteWriter w) => w.U8(RoomSize);
    public static MatchReq? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new MatchReq { RoomSize = r.U8() };
        return r.Ok ? m : null;
    }
}

public sealed class MatchRes : IMessage
{
    public Result Result;
    public byte RoomSize;
    public PlayerState State = PlayerState.Lobby;
    public MsgId Id => MsgId.S2C_MatchRes;
    public void Encode(ByteWriter w) { w.U8((byte)Result); w.U8(RoomSize); w.U8((byte)State); }
    public static MatchRes? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new MatchRes { Result = (Result)r.U8(), RoomSize = r.U8(), State = (PlayerState)r.U8() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"MatchRes({Result}, size={RoomSize}, state={State})";
}

public sealed class MatchCancel : IMessage
{
    public MsgId Id => MsgId.C2S_MatchCancel;
    public void Encode(ByteWriter w) { }
}

// ---------------------------------------------------------------- room

public sealed class RoomPlayerInfo
{
    public byte Slot;
    public byte Team;
    public ulong AccountId;
    public string Name = "";
    public bool IsBot;
    public bool Connected = true;
    public bool Ready;
    public override string ToString() => $"[slot {Slot} team {Team} {Name}#{AccountId}{(IsBot ? " bot" : "")}{(Connected ? "" : " offline")}{(Ready ? " ready" : "")}]";
}

public sealed class RoomEnterMsg : IMessage
{
    public uint RoomId;
    public byte RoomSize;
    public byte YourSlot;
    public byte YourTeam;
    public RoomPhase Phase = RoomPhase.Waiting;
    public List<RoomPlayerInfo> Players = new();
    public MsgId Id => MsgId.S2C_RoomEnter;
    public void Encode(ByteWriter w)
    {
        w.U32(RoomId); w.U8(RoomSize); w.U8(YourSlot); w.U8(YourTeam); w.U8((byte)Phase);
        w.U8((byte)Players.Count);
        foreach (var p in Players)
        {
            w.U8(p.Slot); w.U8(p.Team); w.U64(p.AccountId); w.Str(p.Name); w.U8(p.IsBot); w.U8(p.Connected); w.U8(p.Ready);
        }
    }
    public static RoomEnterMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new RoomEnterMsg
        {
            RoomId = r.U32(), RoomSize = r.U8(), YourSlot = r.U8(), YourTeam = r.U8(), Phase = (RoomPhase)r.U8()
        };
        byte n = r.U8();
        for (int i = 0; i < n && r.Ok; i++)
        {
            m.Players.Add(new RoomPlayerInfo
            {
                Slot = r.U8(), Team = r.U8(), AccountId = r.U64(), Name = r.Str(), IsBot = r.Bool(), Connected = r.Bool(), Ready = r.Bool()
            });
        }
        return r.Ok ? m : null;
    }
    public override string ToString() => $"RoomEnter(room={RoomId}, size={RoomSize}, me=slot{YourSlot}/team{YourTeam}, phase={Phase}, players={string.Join(" ", Players)})";
}

public sealed class RoomPlayerStatusMsg : IMessage
{
    public uint RoomId;
    public byte Slot;
    public bool Connected = true;
    public MsgId Id => MsgId.S2C_RoomPlayerStatus;
    public void Encode(ByteWriter w) { w.U32(RoomId); w.U8(Slot); w.U8(Connected); }
    public static RoomPlayerStatusMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new RoomPlayerStatusMsg { RoomId = r.U32(), Slot = r.U8(), Connected = r.Bool() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"RoomPlayerStatus(room={RoomId}, slot={Slot}, connected={Connected})";
}

/// <summary>"I am ready" (empty body). Sent once the client has seen RoomEnter with phase Waiting.</summary>
public sealed class ReadyReq : IMessage
{
    public MsgId Id => MsgId.C2S_ReadyReq;
    public void Encode(ByteWriter w) { }
}

public sealed class RoomReadyMsg : IMessage
{
    public uint RoomId;
    public byte Slot;
    public bool Ready = true;
    public byte ReadyCount;
    public byte Needed;
    public MsgId Id => MsgId.S2C_RoomReady;
    public void Encode(ByteWriter w) { w.U32(RoomId); w.U8(Slot); w.U8(Ready); w.U8(ReadyCount); w.U8(Needed); }
    public static RoomReadyMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new RoomReadyMsg { RoomId = r.U32(), Slot = r.U8(), Ready = r.Bool(), ReadyCount = r.U8(), Needed = r.U8() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"RoomReady(room={RoomId}, slot={Slot}, ready={Ready}, {ReadyCount}/{Needed})";
}

public sealed class BattleStartMsg : IMessage
{
    public uint RoomId;
    public uint StartInMs;
    public ushort MapW;
    public ushort MapH;
    public uint BattleMaxSec;
    public uint TickMs;
    public ulong Seed;
    public MsgId Id => MsgId.S2C_BattleStart;
    public void Encode(ByteWriter w)
    {
        w.U32(RoomId); w.U32(StartInMs); w.U16(MapW); w.U16(MapH); w.U32(BattleMaxSec); w.U32(TickMs); w.U64(Seed);
    }
    public static BattleStartMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new BattleStartMsg
        {
            RoomId = r.U32(), StartInMs = r.U32(), MapW = r.U16(), MapH = r.U16(),
            BattleMaxSec = r.U32(), TickMs = r.U32(), Seed = r.U64()
        };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"BattleStart(room={RoomId}, startIn={StartInMs}ms, map={MapW}x{MapH}, max={BattleMaxSec}s, tick={TickMs}ms, seed={Seed})";
}

// ---------------------------------------------------------------- battle

public sealed class BattleInputMsg : IMessage
{
    public InputCmd Cmd = InputCmd.None;
    public float X, Y;
    public ushort TargetUnitId;
    public MsgId Id => MsgId.C2S_BattleInput;
    public void Encode(ByteWriter w) { w.U8((byte)Cmd); w.F32(X); w.F32(Y); w.U16(TargetUnitId); }
    public static BattleInputMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new BattleInputMsg { Cmd = (InputCmd)r.U8(), X = r.F32(), Y = r.F32(), TargetUnitId = r.U16() };
        return r.Ok ? m : null;
    }
}

public struct UnitSnapshot
{
    public ushort UnitId;
    public UnitType Type;
    public byte Team;
    public byte OwnerSlot;
    public float X, Y;
    public ushort Hp, MaxHp;
    public byte Level;
    public byte Flags;
    public ushort TargetId;
    public ushort RespawnMs;

    public bool Dead => (Flags & UnitFlags.Dead) != 0;
    public bool Moving => (Flags & UnitFlags.Moving) != 0;
    public bool Attacking => (Flags & UnitFlags.Attacking) != 0;
    public bool OwnerDisconnected => (Flags & UnitFlags.Disconnected) != 0;
    public bool SkillReady => (Flags & UnitFlags.SkillReady) != 0;

    public float DistanceTo(in UnitSnapshot o) => MathF.Sqrt((X - o.X) * (X - o.X) + (Y - o.Y) * (Y - o.Y));

    public override string ToString() =>
        $"#{UnitId} {Type} t{Team}{(OwnerSlot == ProtocolConstants.NoSlot ? "" : $" s{OwnerSlot}")} ({X:F1},{Y:F1}) hp {Hp}/{MaxHp} lv{Level}" +
        $"{(Dead ? " DEAD" : "")}{(Moving ? " mv" : "")}{(Attacking ? $" atk>{TargetId}" : "")}{(OwnerDisconnected ? " DC" : "")}{(SkillReady ? " skill" : "")}" +
        $"{(RespawnMs > 0 ? $" respawn {RespawnMs}ms" : "")}";
}

public sealed class BattleSnapshotMsg : IMessage
{
    public uint Tick;
    public uint ElapsedMs;
    public RoomPhase Phase = RoomPhase.Running;
    public List<UnitSnapshot> Units = new();
    public MsgId Id => MsgId.S2C_BattleSnapshot;
    public void Encode(ByteWriter w)
    {
        w.U32(Tick); w.U32(ElapsedMs); w.U8((byte)Phase);
        w.U16((ushort)Units.Count);
        foreach (var u in Units)
        {
            w.U16(u.UnitId); w.U8((byte)u.Type); w.U8(u.Team); w.U8(u.OwnerSlot);
            w.F32(u.X); w.F32(u.Y); w.U16(u.Hp); w.U16(u.MaxHp); w.U8(u.Level); w.U8(u.Flags);
            w.U16(u.TargetId); w.U16(u.RespawnMs);
        }
    }
    public static BattleSnapshotMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new BattleSnapshotMsg { Tick = r.U32(), ElapsedMs = r.U32(), Phase = (RoomPhase)r.U8() };
        ushort n = r.U16();
        m.Units.Capacity = n;
        for (int i = 0; i < n && r.Ok; i++)
        {
            m.Units.Add(new UnitSnapshot
            {
                UnitId = r.U16(), Type = (UnitType)r.U8(), Team = r.U8(), OwnerSlot = r.U8(),
                X = r.F32(), Y = r.F32(), Hp = r.U16(), MaxHp = r.U16(), Level = r.U8(), Flags = r.U8(),
                TargetId = r.U16(), RespawnMs = r.U16()
            });
        }
        return r.Ok ? m : null;
    }

    /// <summary>Hero owned by the given room slot, or null.</summary>
    public UnitSnapshot? HeroOfSlot(byte slot)
    {
        foreach (var u in Units) if (u.Type == UnitType.Hero && u.OwnerSlot == slot) return u;
        return null;
    }

    public UnitSnapshot? BaseOfTeam(byte team)
    {
        foreach (var u in Units) if (u.Type == UnitType.Base && u.Team == team) return u;
        return null;
    }

    public override string ToString() => $"Snapshot(tick={Tick}, t={ElapsedMs}ms, phase={Phase}, units={Units.Count})";
}

public sealed class BattleEventMsg : IMessage
{
    public uint Tick;
    public BattleEventType Type = BattleEventType.Kill;
    public ushort UnitA, UnitB;
    public int Value;
    public MsgId Id => MsgId.S2C_BattleEvent;
    public void Encode(ByteWriter w) { w.U32(Tick); w.U8((byte)Type); w.U16(UnitA); w.U16(UnitB); w.I32(Value); }
    public static BattleEventMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new BattleEventMsg { Tick = r.U32(), Type = (BattleEventType)r.U8(), UnitA = r.U16(), UnitB = r.U16(), Value = r.I32() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"Event(tick={Tick}, {Type}, A={UnitA}, B={UnitB}, value={Value})";
}

public sealed class BattleEndPlayer
{
    public byte Slot;
    public byte Team;
    public ulong AccountId;
    public ushort Kills, Deaths;
    public bool Won;
    public ushort Level = 1;
    public override string ToString() => $"[slot {Slot} team {Team} acc {AccountId} k/d {Kills}/{Deaths} lv{Level}{(Won ? " WIN" : "")}]";
}

public sealed class BattleEndMsg : IMessage
{
    public uint RoomId;
    public byte WinnerTeam = ProtocolConstants.NoTeam;
    public BattleEndReason Reason = BattleEndReason.BaseDestroyed;
    public uint DurationSec;
    public List<BattleEndPlayer> Players = new();
    public MsgId Id => MsgId.S2C_BattleEnd;
    public void Encode(ByteWriter w)
    {
        w.U32(RoomId); w.U8(WinnerTeam); w.U8((byte)Reason); w.U32(DurationSec);
        w.U8((byte)Players.Count);
        foreach (var p in Players)
        {
            w.U8(p.Slot); w.U8(p.Team); w.U64(p.AccountId); w.U16(p.Kills); w.U16(p.Deaths); w.U8(p.Won); w.U16(p.Level);
        }
    }
    public static BattleEndMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new BattleEndMsg { RoomId = r.U32(), WinnerTeam = r.U8(), Reason = (BattleEndReason)r.U8(), DurationSec = r.U32() };
        byte n = r.U8();
        for (int i = 0; i < n && r.Ok; i++)
        {
            m.Players.Add(new BattleEndPlayer
            {
                Slot = r.U8(), Team = r.U8(), AccountId = r.U64(), Kills = r.U16(), Deaths = r.U16(), Won = r.Bool(), Level = r.U16()
            });
        }
        return r.Ok ? m : null;
    }
    public override string ToString() =>
        $"BattleEnd(room={RoomId}, winner={(WinnerTeam == ProtocolConstants.NoTeam ? "draw" : "team " + WinnerTeam)}, reason={Reason}, {DurationSec}s, {string.Join(" ", Players)})";
}

public sealed class LeaveRoomMsg : IMessage
{
    public MsgId Id => MsgId.C2S_LeaveRoom;
    public void Encode(ByteWriter w) { }
}

/// <summary>Reply to LeaveRoom: Ok, or InvalidState when the player was not in a room.</summary>
public sealed class RoomLeftMsg : IMessage
{
    public uint RoomId;
    public Result Result = Result.Ok;
    public MsgId Id => MsgId.S2C_RoomLeft;
    public void Encode(ByteWriter w) { w.U32(RoomId); w.U8((byte)Result); }
    public static RoomLeftMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new RoomLeftMsg { RoomId = r.U32(), Result = (Result)r.U8() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"RoomLeft(room={RoomId}, {Result})";
}

// ---------------------------------------------------------------- player portal

/// <summary>
/// Sent after every successful login or reconnect. Base address: PublicUrl when set, otherwise
/// http(s)://&lt;game host&gt;:Port. See <see cref="Arena.Client.Portal.PortalClient"/>.
/// </summary>
public sealed class PortalInfoMsg : IMessage
{
    public ushort Port;
    public bool Tls;
    public string PublicUrl = "";
    public string Token = "";
    public MsgId Id => MsgId.S2C_PortalInfo;
    public void Encode(ByteWriter w) { w.U16(Port); w.U8(Tls); w.Str(PublicUrl); w.Str(Token); }
    public static PortalInfoMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new PortalInfoMsg { Port = r.U16(), Tls = r.Bool(), PublicUrl = r.Str(), Token = r.Str() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"PortalInfo(port={Port}, tls={Tls}, url=\"{PublicUrl}\")";   // never print the token
}

/// <summary>The account received coins.</summary>
public sealed class RewardNoticeMsg : IMessage
{
    public RewardKind Kind;
    public uint StreakDays;
    public ulong Amount;
    public ulong Balance;
    public string Message = "";
    public MsgId Id => MsgId.S2C_RewardNotice;
    public void Encode(ByteWriter w) { w.U8((byte)Kind); w.U32(StreakDays); w.U64(Amount); w.U64(Balance); w.Str(Message); }
    public static RewardNoticeMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new RewardNoticeMsg { Kind = (RewardKind)r.U8(), StreakDays = r.U32(), Amount = r.U64(), Balance = r.U64(), Message = r.Str() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"Reward({Message}: +{Amount} coins, balance {Balance})";
}

public sealed class ErrorMsg : IMessage
{
    public ushort Code;
    public string Message = "";
    public MsgId Id => MsgId.S2C_Error;
    public void Encode(ByteWriter w) { w.U16(Code); w.Str(Message); }
    public static ErrorMsg? Decode(ReadOnlySpan<byte> b)
    {
        var r = new ByteReader(b);
        var m = new ErrorMsg { Code = r.U16(), Message = r.Str() };
        return r.Ok ? m : null;
    }
    public override string ToString() => $"Error({(Result)Code}/{Code}, \"{Message}\")";
}
