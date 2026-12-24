using Arena.Client.Net;
using Arena.Client.Portal;
using Arena.Client.Protocol;

namespace Arena.TestClient;

/// <summary>
/// Offline checks: every message round-trips through Encode/Decode, the frame parser handles
/// split and merged frames, and a handful of byte patterns match the documented layout exactly.
/// </summary>
public static class SelfTest
{
    /// <summary>Matches the static Decode(ReadOnlySpan&lt;byte&gt;) methods so method groups convert directly.</summary>
    private delegate T? Decoder<T>(ReadOnlySpan<byte> body) where T : class;

    private static int _pass, _fail;

    public static int Run()
    {
        Console.WriteLine("== ArenaClient self test (no server needed) ==");

        Check("ByteWriter little-endian layout", () =>
        {
            var w = new ByteWriter();
            w.U8(0x11); w.U16(0x2233); w.U32(0x44556677); w.U64(0x8899AABBCCDDEEFF); w.I32(-2); w.F32(1.0f); w.Str("AB");
            var expected = new byte[]
            {
                0x11, 0x33, 0x22, 0x77, 0x66, 0x55, 0x44, 0xFF, 0xEE, 0xDD, 0xCC, 0xBB, 0xAA, 0x99, 0x88,
                0xFE, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x80, 0x3F, 0x02, 0x00, (byte)'A', (byte)'B'
            };
            return w.ToArray().SequenceEqual(expected);
        });

        Check("ByteReader detects truncation", () =>
        {
            var r = new ByteReader(new byte[] { 1, 2, 3 });
            r.U16(); r.U16();
            return !r.Ok;
        });

        Check("Frame header: len then id", () =>
        {
            var f = Frame.Build(MsgId.C2S_Ping, new byte[] { 1, 2, 3, 4 });
            return f.Length == 8 && f[0] == 4 && f[1] == 0 && f[2] == 1 && f[3] == 0 && f[4] == 1 && f[7] == 4;
        });

        Check("Frame header: id > 255 (Error=90, RoomEnter=30 ok; test 0x1234)", () =>
        {
            var f = Frame.Build((MsgId)0x1234, Array.Empty<byte>());
            return f[2] == 0x34 && f[3] == 0x12;
        });

        RoundTrip("PingMsg", new PingMsg { ClientTimeMs = 123456, LastRttMs = 150 }, PingMsg.Decode, (a, b) => a.ClientTimeMs == b.ClientTimeMs && a.LastRttMs == b.LastRttMs);

        Check("PingMsg: old 4-byte form decodes with lastRttMs = 0", () =>
        {
            var m = PingMsg.Decode(new byte[] { 0x78, 0x56, 0x34, 0x12 });
            return m != null && m.ClientTimeMs == 0x12345678 && m.LastRttMs == 0;
        });
        RoundTrip("PongMsg", new PongMsg { ClientTimeMs = 5, ServerTimeMs = 0x1122334455667788 }, PongMsg.Decode,
            (a, b) => a.ClientTimeMs == b.ClientTimeMs && a.ServerTimeMs == b.ServerTimeMs);
        RoundTrip("LoginReq", new LoginReq { Username = "héro_1", Password = "p@ss", ClientVersion = 7 }, LoginReq.Decode,
            (a, b) => a.Username == b.Username && a.Password == b.Password && a.ClientVersion == b.ClientVersion);
        RoundTrip("LoginRes", new LoginRes { Result = Result.Ok, AccountId = 42, SessionToken = "abcdef0123456789abcdef0123456789", State = PlayerState.InBattle, RoomId = 9, Wins = 3, Losses = 4 },
            LoginRes.Decode, (a, b) => a.Result == b.Result && a.AccountId == b.AccountId && a.SessionToken == b.SessionToken && a.State == b.State && a.RoomId == b.RoomId && a.Wins == b.Wins && a.Losses == b.Losses);
        RoundTrip("ReconnectReq", new ReconnectReq { AccountId = 77, SessionToken = "tok" }, ReconnectReq.Decode,
            (a, b) => a.AccountId == b.AccountId && a.SessionToken == b.SessionToken);
        RoundTrip("ReconnectRes", new ReconnectRes { Result = Result.TokenExpired, State = PlayerState.Lobby, RoomId = 0 }, ReconnectRes.Decode,
            (a, b) => a.Result == b.Result && a.State == b.State && a.RoomId == b.RoomId);
        RoundTrip("KickMsg", new KickMsg { Reason = KickReason.DuplicateLogin, Message = "bye" }, KickMsg.Decode,
            (a, b) => a.Reason == b.Reason && a.Message == b.Message);
        RoundTrip("SessionResetMsg", new SessionResetMsg { Message = "lobby restarted" }, SessionResetMsg.Decode, (a, b) => a.Message == b.Message);
        RoundTrip("MatchReq", new MatchReq { RoomSize = 8 }, MatchReq.Decode, (a, b) => a.RoomSize == b.RoomSize);
        RoundTrip("MatchRes", new MatchRes { Result = Result.InvalidParameter, RoomSize = 3, State = PlayerState.Lobby }, MatchRes.Decode,
            (a, b) => a.Result == b.Result && a.RoomSize == b.RoomSize && a.State == b.State);
        RoundTrip("RoomEnterMsg", new RoomEnterMsg
        {
            RoomId = 1001, RoomSize = 4, YourSlot = 2, YourTeam = 0, Phase = RoomPhase.Waiting,
            Players =
            {
                new RoomPlayerInfo { Slot = 0, Team = 0, AccountId = 1, Name = "a", IsBot = false, Connected = true, Ready = true },
                new RoomPlayerInfo { Slot = 1, Team = 1, AccountId = 2, Name = "b", IsBot = true, Connected = false, Ready = true },
                new RoomPlayerInfo { Slot = 2, Team = 0, AccountId = 3, Name = "c", IsBot = false, Connected = true, Ready = false },
                new RoomPlayerInfo { Slot = 3, Team = 1, AccountId = 4, Name = "d", IsBot = false, Connected = true, Ready = false },
            }
        }, RoomEnterMsg.Decode, (a, b) => a.RoomId == b.RoomId && a.RoomSize == b.RoomSize && a.YourSlot == b.YourSlot && a.YourTeam == b.YourTeam
                                         && a.Phase == b.Phase && a.Players.Count == b.Players.Count
                                         && a.Players.Zip(b.Players).All(p => p.First.Slot == p.Second.Slot && p.First.Team == p.Second.Team && p.First.AccountId == p.Second.AccountId
                                                                             && p.First.Name == p.Second.Name && p.First.IsBot == p.Second.IsBot && p.First.Connected == p.Second.Connected && p.First.Ready == p.Second.Ready));

        Check("RoomEnter layout: 9-byte header + 16-byte entry for a 1-char name (ready byte included)", () =>
        {
            var m = new RoomEnterMsg { RoomId = 1, RoomSize = 2, YourSlot = 0, YourTeam = 0, Phase = RoomPhase.Waiting };
            int empty = Frame.Body(m).Length;
            m.Players.Add(new RoomPlayerInfo { Slot = 0, Team = 0, AccountId = 1, Name = "a", Ready = true });
            var body = Frame.Body(m);
            return empty == 9 && body.Length == 25 && body[24] == 1;   // last byte = ready
        });
        RoundTrip("RoomReadyMsg", new RoomReadyMsg { RoomId = 77, Slot = 3, Ready = true, ReadyCount = 2, Needed = 4 }, RoomReadyMsg.Decode,
            (a, b) => a.RoomId == b.RoomId && a.Slot == b.Slot && a.Ready == b.Ready && a.ReadyCount == b.ReadyCount && a.Needed == b.Needed);
        RoundTrip("RoomPlayerStatusMsg", new RoomPlayerStatusMsg { RoomId = 5, Slot = 3, Connected = false }, RoomPlayerStatusMsg.Decode,
            (a, b) => a.RoomId == b.RoomId && a.Slot == b.Slot && a.Connected == b.Connected);
        RoundTrip("BattleStartMsg", new BattleStartMsg { RoomId = 5, StartInMs = 2900, MapW = 120, MapH = 60, BattleMaxSec = 600, TickMs = 100, Seed = 0xDEADBEEFCAFEBABE },
            BattleStartMsg.Decode, (a, b) => a.RoomId == b.RoomId && a.StartInMs == b.StartInMs && a.MapW == b.MapW && a.MapH == b.MapH && a.BattleMaxSec == b.BattleMaxSec && a.TickMs == b.TickMs && a.Seed == b.Seed);
        RoundTrip("BattleInputMsg", new BattleInputMsg { Cmd = InputCmd.Skill, X = 12.5f, Y = -3.25f, TargetUnitId = 1234 }, BattleInputMsg.Decode,
            (a, b) => a.Cmd == b.Cmd && a.X == b.X && a.Y == b.Y && a.TargetUnitId == b.TargetUnitId);
        RoundTrip("BattleSnapshotMsg", new BattleSnapshotMsg
        {
            Tick = 999, ElapsedMs = 99900, Phase = RoomPhase.Running,
            Units =
            {
                new UnitSnapshot { UnitId = 1, Type = UnitType.Hero, Team = 0, OwnerSlot = 0, X = 12.5f, Y = 30f, Hp = 600, MaxHp = 600, Level = 1, Flags = UnitFlags.Moving | UnitFlags.SkillReady, TargetId = 0, RespawnMs = 0 },
                new UnitSnapshot { UnitId = 2, Type = UnitType.Hero, Team = 1, OwnerSlot = 1, X = 107.5f, Y = 30f, Hp = 0, MaxHp = 660, Level = 2, Flags = UnitFlags.Dead | UnitFlags.Disconnected, TargetId = 0, RespawnMs = 7000 },
                new UnitSnapshot { UnitId = 100, Type = UnitType.Base, Team = 0, OwnerSlot = 255, X = 10f, Y = 30f, Hp = 3000, MaxHp = 3000, Level = 1, Flags = 0, TargetId = 0, RespawnMs = 0 },
                new UnitSnapshot { UnitId = 200, Type = UnitType.Creep, Team = 1, OwnerSlot = 255, X = 60f, Y = 31f, Hp = 150, MaxHp = 200, Level = 1, Flags = UnitFlags.Attacking, TargetId = 1, RespawnMs = 0 },
            }
        }, BattleSnapshotMsg.Decode, (a, b) => a.Tick == b.Tick && a.ElapsedMs == b.ElapsedMs && a.Phase == b.Phase && a.Units.Count == b.Units.Count
                                               && a.Units.Zip(b.Units).All(u => u.First.UnitId == u.Second.UnitId && u.First.Type == u.Second.Type && u.First.Team == u.Second.Team
                                                                               && u.First.OwnerSlot == u.Second.OwnerSlot && u.First.X == u.Second.X && u.First.Y == u.Second.Y
                                                                               && u.First.Hp == u.Second.Hp && u.First.MaxHp == u.Second.MaxHp && u.First.Level == u.Second.Level
                                                                               && u.First.Flags == u.Second.Flags && u.First.TargetId == u.Second.TargetId && u.First.RespawnMs == u.Second.RespawnMs));
        RoundTrip("BattleEventMsg", new BattleEventMsg { Tick = 10, Type = BattleEventType.BaseDamaged, UnitA = 100, UnitB = 1, Value = -5 }, BattleEventMsg.Decode,
            (a, b) => a.Tick == b.Tick && a.Type == b.Type && a.UnitA == b.UnitA && a.UnitB == b.UnitB && a.Value == b.Value);
        RoundTrip("BattleEndMsg", new BattleEndMsg
        {
            RoomId = 5, WinnerTeam = 1, Reason = BattleEndReason.TimeLimit, DurationSec = 600,
            Players =
            {
                new BattleEndPlayer { Slot = 0, Team = 0, AccountId = 1, Kills = 3, Deaths = 4, Won = false, Level = 4 },
                new BattleEndPlayer { Slot = 1, Team = 1, AccountId = 2, Kills = 4, Deaths = 3, Won = true, Level = 5 },
            }
        }, BattleEndMsg.Decode, (a, b) => a.RoomId == b.RoomId && a.WinnerTeam == b.WinnerTeam && a.Reason == b.Reason && a.DurationSec == b.DurationSec
                                          && a.Players.Count == b.Players.Count
                                          && a.Players.Zip(b.Players).All(p => p.First.Slot == p.Second.Slot && p.First.Team == p.Second.Team && p.First.AccountId == p.Second.AccountId
                                                                              && p.First.Kills == p.Second.Kills && p.First.Deaths == p.Second.Deaths && p.First.Won == p.Second.Won && p.First.Level == p.Second.Level));
        RoundTrip("PortalInfoMsg", new PortalInfoMsg { Port = 8090, Tls = true, PublicUrl = "https://play.example.com", Token = "tok" }, PortalInfoMsg.Decode,
            (a, b) => a.Port == b.Port && a.Tls == b.Tls && a.PublicUrl == b.PublicUrl && a.Token == b.Token);
        RoundTrip("RewardNoticeMsg", new RewardNoticeMsg { Kind = RewardKind.Streak, StreakDays = 30, Amount = 5_000_000_000, Balance = 7, Message = "30 days" }, RewardNoticeMsg.Decode,
            (a, b) => a.Kind == b.Kind && a.StreakDays == b.StreakDays && a.Amount == b.Amount && a.Balance == b.Balance && a.Message == b.Message);
        Check("Portal address: public url wins, otherwise the game host", () =>
            PortalClient.BaseAddress(new PortalInfoMsg { Port = 8090, Tls = true }, "10.0.0.5").ToString() == "https://10.0.0.5:8090/"
            && PortalClient.BaseAddress(new PortalInfoMsg { Port = 8090, PublicUrl = "https://play.example.com/arena" }, "x").ToString() == "https://play.example.com/arena/");
        Check("Download names cannot leave the target directory", () =>
            PortalClient.SafeFileName("../../etc/passwd") == "passwd" && PortalClient.SafeFileName("..") == "download" && PortalClient.SafeFileName("C:\\x\\a:b?.zip") == "a_b_.zip");
        RoundTrip("ErrorMsg", new ErrorMsg { Code = 10, Message = "not logged in" }, ErrorMsg.Decode, (a, b) => a.Code == b.Code && a.Message == b.Message);
        RoundTrip("RoomLeftMsg", new RoomLeftMsg { RoomId = 1234, Result = Result.InvalidState }, RoomLeftMsg.Decode, (a, b) => a.RoomId == b.RoomId && a.Result == b.Result);
        Check("RoomLeft body 5, id 45", () =>
        {
            var f = Frame.Build(new RoomLeftMsg { RoomId = 7 });
            return Frame.Body(new RoomLeftMsg()).Length == 5 && f[2] == 45 && f[3] == 0;
        });

        Check("Empty-body messages encode to 4-byte frames (Logout, MatchCancel, LeaveRoom, ReadyReq)", () =>
            Frame.Build(new LogoutReq()).Length == 4 && Frame.Build(new MatchCancel()).Length == 4 &&
            Frame.Build(new LeaveRoomMsg()).Length == 4 && Frame.Build(new ReadyReq()).Length == 4 &&
            Frame.Build(new ReadyReq())[2] == 33);

        Check("Documented sizes: Ping body 6, Pong body 12, RoomReady body 8, BattleInput body 11, BattleEvent body 13", () =>
            Frame.Body(new PingMsg()).Length == 6 && Frame.Body(new PongMsg()).Length == 12 && Frame.Body(new RoomReadyMsg()).Length == 8 &&
            Frame.Body(new BattleInputMsg()).Length == 11 && Frame.Body(new BattleEventMsg()).Length == 13);

        Check("Snapshot unit record is 23 bytes (header 11)", () =>
        {
            var s = new BattleSnapshotMsg();
            int empty = Frame.Body(s).Length;                 // 4 + 4 + 1 + 2 = 11
            s.Units.Add(new UnitSnapshot());
            return empty == 11 && Frame.Body(s).Length == 34;
        });

        Check("FrameParser: two frames in one chunk", () =>
        {
            var p = new FrameParser();
            var a = Frame.Build(new PingMsg { ClientTimeMs = 1 });
            var b = Frame.Build(new MatchReq { RoomSize = 4 });
            var both = a.Concat(b).ToArray();
            p.Append(both);
            bool ok = p.TryRead(out var id1, out var b1) && id1 == MsgId.C2S_Ping && b1.Length == 6;
            ok &= p.TryRead(out var id2, out var b2) && id2 == MsgId.C2S_MatchReq && b2.Length == 1 && b2[0] == 4;
            ok &= !p.TryRead(out _, out _);
            return ok;
        });

        Check("FrameParser: frame split byte by byte", () =>
        {
            var p = new FrameParser();
            var f = Frame.Build(new LoginReq { Username = "user", Password = "pw" });
            for (int i = 0; i < f.Length - 1; i++)
            {
                p.Append(f.AsSpan(i, 1));
                if (p.TryRead(out _, out _)) return false;
            }
            p.Append(f.AsSpan(f.Length - 1, 1));
            if (!p.TryRead(out var id, out var body)) return false;
            var m = LoginReq.Decode(body);
            return id == MsgId.C2S_LoginReq && m != null && m.Username == "user" && m.Password == "pw";
        });

        Check("FrameParser: header split across reads, then big snapshot", () =>
        {
            var snap = new BattleSnapshotMsg { Tick = 1 };
            for (int i = 0; i < 300; i++) snap.Units.Add(new UnitSnapshot { UnitId = (ushort)(i + 1), Type = UnitType.Creep });
            var f = Frame.Build(snap);
            var p = new FrameParser();
            p.Append(f.AsSpan(0, 3));
            if (p.TryRead(out _, out _)) return false;
            p.Append(f.AsSpan(3, 1000));
            if (p.TryRead(out _, out _)) return false;
            p.Append(f.AsSpan(1003));
            if (!p.TryRead(out var id, out var body)) return false;
            var m = BattleSnapshotMsg.Decode(body);
            return id == MsgId.S2C_BattleSnapshot && m != null && m.Units.Count == 300 && m.Units[299].UnitId == 300;
        });

        Check("FrameParser: msgId 0 is a protocol error", () =>
        {
            var p = new FrameParser();
            p.Append(new byte[] { 0, 0, 0, 0 });
            try { p.TryRead(out _, out _); return false; }
            catch (InvalidDataException) { return true; }
        });

        Check("Decode rejects truncated body", () =>
        {
            var body = Frame.Body(new LoginRes { SessionToken = "abc" });
            return LoginRes.Decode(body.AsSpan(0, body.Length - 1)) == null && LoginRes.Decode(body) != null;
        });

        Console.WriteLine($"== {_pass} passed, {_fail} failed ==");
        return _fail == 0 ? 0 : 1;
    }

    private static void Check(string name, Func<bool> test)
    {
        bool ok;
        string? err = null;
        try { ok = test(); }
        catch (Exception e) { ok = false; err = e.GetType().Name + ": " + e.Message; }
        Report(name, ok, err);
    }

    private static void RoundTrip<T>(string name, T msg, Decoder<T> decode, Func<T, T, bool> same) where T : class, IMessage
    {
        Check("round trip " + name, () =>
        {
            byte[] body = Frame.Body(msg);
            var back = decode(body);
            if (back == null) return false;
            if (!same(msg, back)) return false;
            // re-encode must be byte-identical
            return Frame.Body(back).SequenceEqual(body);
        });
    }

    private static void Report(string name, bool ok, string? err)
    {
        if (ok) _pass++; else _fail++;
        Console.WriteLine($"  [{(ok ? "PASS" : "FAIL")}] {name}{(err != null ? "  -- " + err : "")}");
    }
}
