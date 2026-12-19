using System.Buffers.Binary;

namespace VirtualCity.TestClient.Net;

public enum Anim : byte
{
    Idle = 0, Walk = 1, Run = 2, Jump = 3, Sit = 4, Stand = 5, Greet = 6, Wave = 7, Laugh = 8, Dance = 9, Sport = 10,
}

/// <summary>MOVE payload (type 20), 22 bytes, PROTOCOL.md §3.1.</summary>
public struct MoveInput
{
    public const int Size = 22;
    public uint Seq;
    public float X, Y, Z, Yaw;
    public byte Anim;
    public byte Flags;

    public MoveInput(float x, float y, float z, float yaw, byte anim, byte flags)
    {
        Seq = 0; X = x; Y = y; Z = z; Yaw = yaw; Anim = anim; Flags = flags;
    }

    public readonly void WriteTo(Span<byte> d)
    {
        BinaryPrimitives.WriteUInt32LittleEndian(d, Seq);
        BinaryPrimitives.WriteSingleLittleEndian(d[4..], X);
        BinaryPrimitives.WriteSingleLittleEndian(d[8..], Y);
        BinaryPrimitives.WriteSingleLittleEndian(d[12..], Z);
        BinaryPrimitives.WriteSingleLittleEndian(d[16..], Yaw);
        d[20] = Anim;
        d[21] = Flags;
    }

    public readonly byte[] ToBytes()
    {
        var b = new byte[Size];
        WriteTo(b);
        return b;
    }

    public static MoveInput Parse(ReadOnlySpan<byte> s)
    {
        if (s.Length < Size) throw new ProtocolException($"MOVE too short ({s.Length})");
        return new MoveInput
        {
            Seq = BinaryPrimitives.ReadUInt32LittleEndian(s),
            X = BinaryPrimitives.ReadSingleLittleEndian(s[4..]),
            Y = BinaryPrimitives.ReadSingleLittleEndian(s[8..]),
            Z = BinaryPrimitives.ReadSingleLittleEndian(s[12..]),
            Yaw = BinaryPrimitives.ReadSingleLittleEndian(s[16..]),
            Anim = s[20],
            Flags = s[21],
        };
    }

    /// <summary>Same content ignoring the sequence number.</summary>
    public readonly bool SameContent(in MoveInput o) =>
        X == o.X && Y == o.Y && Z == o.Z && Yaw == o.Yaw && Anim == o.Anim && Flags == o.Flags;
}

/// <summary>PING (S→C) / CPING (C→S) payload: u32 seq, u64 timeUs (12 bytes).</summary>
public readonly record struct PingPayload(uint Seq, ulong TimeUs)
{
    public const int Size = 12;

    public static PingPayload Parse(ReadOnlySpan<byte> s)
    {
        if (s.Length < Size) throw new ProtocolException($"PING payload too short ({s.Length})");
        return new PingPayload(BinaryPrimitives.ReadUInt32LittleEndian(s), BinaryPrimitives.ReadUInt64LittleEndian(s[4..]));
    }

    public byte[] ToBytes()
    {
        var b = new byte[Size];
        BinaryPrimitives.WriteUInt32LittleEndian(b, Seq);
        BinaryPrimitives.WriteUInt64LittleEndian(b.AsSpan(4), TimeUs);
        return b;
    }
}

/// <summary>CPONG (S→C): echo of CPING (u32 seq, u64 clientTimeUs) + u64 serverTimeUs = 20 bytes.</summary>
public readonly record struct CPongPayload(uint Seq, ulong ClientTimeUs, ulong ServerTimeUs)
{
    public const int Size = 20;

    public static CPongPayload Parse(ReadOnlySpan<byte> s)
    {
        if (s.Length < Size) throw new ProtocolException($"CPONG payload too short ({s.Length})");
        return new CPongPayload(
            BinaryPrimitives.ReadUInt32LittleEndian(s),
            BinaryPrimitives.ReadUInt64LittleEndian(s[4..]),
            BinaryPrimitives.ReadUInt64LittleEndian(s[12..]));
    }

    public byte[] ToBytes()
    {
        var b = new byte[Size];
        BinaryPrimitives.WriteUInt32LittleEndian(b, Seq);
        BinaryPrimitives.WriteUInt64LittleEndian(b.AsSpan(4), ClientTimeUs);
        BinaryPrimitives.WriteUInt64LittleEndian(b.AsSpan(12), ServerTimeUs);
        return b;
    }
}

public readonly record struct Pose(float X, float Y, float Z, float Yaw);

/// <summary>One SNAPSHOT entry (20 bytes).</summary>
public readonly record struct SnapshotEntry(uint PlayerId, float X, float Y, float Z, ushort YawQ, byte Anim, byte State)
{
    public const int Size = 20;
    public float Yaw => YawQ * 360f / 65536f;
    public bool InVehicle => (State & 1) != 0;
    public bool LinkDead => (State & 2) != 0;
    public bool Driver => (State & 4) != 0;

    public static ushort QuantizeYaw(float yawDeg)
    {
        double y = yawDeg % 360.0;
        if (y < 0) y += 360.0;
        return (ushort)((int)Math.Round(y * 65536.0 / 360.0) & 0xFFFF);
    }
}

/// <summary>SNAPSHOT payload (type 21), PROTOCOL.md §3.2.</summary>
public sealed class Snapshot
{
    public uint ServerTick { get; init; }
    public uint AckInputSeq { get; init; }
    public byte Flags { get; init; }
    public bool HasCorrection => (Flags & 1) != 0;
    public Pose? Correction { get; init; }
    public IReadOnlyList<SnapshotEntry> Entries { get; init; } = Array.Empty<SnapshotEntry>();
    /// <summary>Bytes after the declared entries (tolerated for forward compatibility).</summary>
    public int TrailingBytes { get; init; }

    public static Snapshot Parse(ReadOnlySpan<byte> s)
    {
        const int fixedHead = 9;
        if (s.Length < fixedHead) throw new ProtocolException($"SNAPSHOT too short ({s.Length})");
        uint tick = BinaryPrimitives.ReadUInt32LittleEndian(s);
        uint ack = BinaryPrimitives.ReadUInt32LittleEndian(s[4..]);
        byte flags = s[8];
        int off = fixedHead;
        Pose? corr = null;
        if ((flags & 1) != 0)
        {
            if (s.Length < off + 16) throw new ProtocolException("SNAPSHOT correction truncated");
            corr = new Pose(
                BinaryPrimitives.ReadSingleLittleEndian(s[off..]),
                BinaryPrimitives.ReadSingleLittleEndian(s[(off + 4)..]),
                BinaryPrimitives.ReadSingleLittleEndian(s[(off + 8)..]),
                BinaryPrimitives.ReadSingleLittleEndian(s[(off + 12)..]));
            off += 16;
        }
        if (s.Length < off + 2) throw new ProtocolException("SNAPSHOT count truncated");
        int count = BinaryPrimitives.ReadUInt16LittleEndian(s[off..]);
        off += 2;
        if (s.Length < off + count * SnapshotEntry.Size)
            throw new ProtocolException($"SNAPSHOT entries truncated (count={count}, bytes={s.Length - off})");
        var list = new SnapshotEntry[count];
        for (int i = 0; i < count; i++)
        {
            var e = s.Slice(off, SnapshotEntry.Size);
            list[i] = new SnapshotEntry(
                BinaryPrimitives.ReadUInt32LittleEndian(e),
                BinaryPrimitives.ReadSingleLittleEndian(e[4..]),
                BinaryPrimitives.ReadSingleLittleEndian(e[8..]),
                BinaryPrimitives.ReadSingleLittleEndian(e[12..]),
                BinaryPrimitives.ReadUInt16LittleEndian(e[16..]),
                e[18], e[19]);
            off += SnapshotEntry.Size;
        }
        return new Snapshot
        {
            ServerTick = tick, AckInputSeq = ack, Flags = flags, Correction = corr, Entries = list,
            TrailingBytes = s.Length - off,
        };
    }

    /// <summary>Encoder (used by the self-check fake server).</summary>
    public static byte[] Encode(uint tick, uint ack, Pose? correction, IReadOnlyList<SnapshotEntry> entries)
    {
        int size = 9 + (correction.HasValue ? 16 : 0) + 2 + entries.Count * SnapshotEntry.Size;
        var b = new byte[size];
        var s = b.AsSpan();
        BinaryPrimitives.WriteUInt32LittleEndian(s, tick);
        BinaryPrimitives.WriteUInt32LittleEndian(s[4..], ack);
        s[8] = (byte)(correction.HasValue ? 1 : 0);
        int off = 9;
        if (correction is { } c)
        {
            BinaryPrimitives.WriteSingleLittleEndian(s[off..], c.X);
            BinaryPrimitives.WriteSingleLittleEndian(s[(off + 4)..], c.Y);
            BinaryPrimitives.WriteSingleLittleEndian(s[(off + 8)..], c.Z);
            BinaryPrimitives.WriteSingleLittleEndian(s[(off + 12)..], c.Yaw);
            off += 16;
        }
        BinaryPrimitives.WriteUInt16LittleEndian(s[off..], (ushort)entries.Count);
        off += 2;
        foreach (var e in entries)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(s[off..], e.PlayerId);
            BinaryPrimitives.WriteSingleLittleEndian(s[(off + 4)..], e.X);
            BinaryPrimitives.WriteSingleLittleEndian(s[(off + 8)..], e.Y);
            BinaryPrimitives.WriteSingleLittleEndian(s[(off + 12)..], e.Z);
            BinaryPrimitives.WriteUInt16LittleEndian(s[(off + 16)..], e.YawQ);
            s[off + 18] = e.Anim;
            s[off + 19] = e.State;
            off += SnapshotEntry.Size;
        }
        return b;
    }
}
