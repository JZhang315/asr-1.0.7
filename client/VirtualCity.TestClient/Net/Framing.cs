using System.Buffers.Binary;

namespace VirtualCity.TestClient.Net;

/// <summary>Frame types, PROTOCOL.md §1.</summary>
public enum FrameType : ushort
{
    Ping = 1,
    Pong = 2,
    CPing = 3,
    CPong = 4,
    Request = 10,
    Response = 11,
    Event = 12,
    Move = 20,
    Snapshot = 21,
}

public readonly record struct Frame(FrameType Type, ReadOnlyMemory<byte> Payload)
{
    /// <summary>Total size on the wire (length prefix + type + payload).</summary>
    public int WireSize => FrameCodec.HeaderSize + Payload.Length;
}

public class ProtocolException : Exception
{
    public ProtocolException(string message) : base(message) { }
}

/// <summary>
/// u32 length (LE, = 2 + payload) | u16 type (LE) | payload.
/// </summary>
public static class FrameCodec
{
    public const int HeaderSize = 6;
    public const int MaxLength = 262_144;

    public static byte[] Encode(FrameType type, ReadOnlySpan<byte> payload)
    {
        int len = 2 + payload.Length;
        if (len > MaxLength)
            throw new ArgumentException($"frame too large ({len} > {MaxLength})", nameof(payload));
        var buf = new byte[4 + len];
        BinaryPrimitives.WriteUInt32LittleEndian(buf, (uint)len);
        BinaryPrimitives.WriteUInt16LittleEndian(buf.AsSpan(4), (ushort)type);
        payload.CopyTo(buf.AsSpan(HeaderSize));
        return buf;
    }

    /// <summary>
    /// Reads one frame. Returns null on a clean EOF at a frame boundary; throws
    /// <see cref="EndOfStreamException"/> on EOF inside a frame and <see cref="ProtocolException"/>
    /// on an invalid length.
    /// </summary>
    public static async ValueTask<Frame?> ReadAsync(Stream stream, byte[] header4, CancellationToken ct)
    {
        int n = 0;
        while (n < 4)
        {
            int r = await stream.ReadAsync(header4.AsMemory(n, 4 - n), ct).ConfigureAwait(false);
            if (r == 0)
            {
                if (n == 0) return null;
                throw new EndOfStreamException("EOF inside frame header");
            }
            n += r;
        }
        uint len = BinaryPrimitives.ReadUInt32LittleEndian(header4);
        if (len < 2 || len > MaxLength)
            throw new ProtocolException($"invalid frame length {len}");
        var body = new byte[len];
        await stream.ReadExactlyAsync(body, ct).ConfigureAwait(false);
        var type = (FrameType)BinaryPrimitives.ReadUInt16LittleEndian(body);
        return new Frame(type, body.AsMemory(2));
    }
}
