using System.Buffers.Binary;
using System.Text;

namespace Arena.Client.Protocol;

/// <summary>
/// Little-endian binary writer. Mirrors <c>server/src/proto/ByteStream.h</c> (ByteWriter).
/// Grows an internal byte array; call <see cref="ToArray"/> when done.
/// </summary>
public sealed class ByteWriter
{
    private byte[] _buf;
    private int _len;

    public ByteWriter(int capacity = 256)
    {
        _buf = new byte[capacity < 16 ? 16 : capacity];
    }

    public int Length => _len;

    private void Ensure(int extra)
    {
        if (_len + extra <= _buf.Length) return;
        int n = _buf.Length * 2;
        while (n < _len + extra) n *= 2;
        Array.Resize(ref _buf, n);
    }

    public void U8(byte v) { Ensure(1); _buf[_len++] = v; }
    public void U8(bool v) => U8(v ? (byte)1 : (byte)0);

    public void U16(ushort v)
    {
        Ensure(2);
        BinaryPrimitives.WriteUInt16LittleEndian(_buf.AsSpan(_len), v);
        _len += 2;
    }

    public void U32(uint v)
    {
        Ensure(4);
        BinaryPrimitives.WriteUInt32LittleEndian(_buf.AsSpan(_len), v);
        _len += 4;
    }

    public void U64(ulong v)
    {
        Ensure(8);
        BinaryPrimitives.WriteUInt64LittleEndian(_buf.AsSpan(_len), v);
        _len += 8;
    }

    public void I32(int v) => U32((uint)v);

    public void F32(float v)
    {
        Ensure(4);
        BinaryPrimitives.WriteSingleLittleEndian(_buf.AsSpan(_len), v);
        _len += 4;
    }

    /// <summary>u16 byte length + UTF-8 bytes (truncated to 65535 bytes, same as the server).</summary>
    public void Str(string? s)
    {
        s ??= string.Empty;
        byte[] bytes = Encoding.UTF8.GetBytes(s);
        int n = bytes.Length > 65535 ? 65535 : bytes.Length;
        U16((ushort)n);
        Ensure(n);
        Buffer.BlockCopy(bytes, 0, _buf, _len, n);
        _len += n;
    }

    public void Bytes(ReadOnlySpan<byte> data)
    {
        Ensure(data.Length);
        data.CopyTo(_buf.AsSpan(_len));
        _len += data.Length;
    }

    /// <summary>Overwrite a u16 that was written earlier (for length prefixes).</summary>
    public void PatchU16(int at, ushort v) => BinaryPrimitives.WriteUInt16LittleEndian(_buf.AsSpan(at), v);

    public byte[] ToArray()
    {
        var out_ = new byte[_len];
        Buffer.BlockCopy(_buf, 0, out_, 0, _len);
        return out_;
    }

    public ReadOnlySpan<byte> Span => _buf.AsSpan(0, _len);
}
