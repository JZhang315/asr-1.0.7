using System.Buffers.Binary;
using System.Text;

namespace Arena.Client.Protocol;

/// <summary>
/// Little-endian binary reader over a byte span. Mirrors <c>ByteStream.h</c> (ByteReader).
/// Reads past the end never throw: they return 0 / "" and clear <see cref="Ok"/>,
/// so a decoder can read everything and check <see cref="Ok"/> once at the end.
/// </summary>
public ref struct ByteReader
{
    private readonly ReadOnlySpan<byte> _data;
    private int _pos;

    public ByteReader(ReadOnlySpan<byte> data)
    {
        _data = data;
        _pos = 0;
        Ok = true;
    }

    public bool Ok { get; private set; }
    public int Position => _pos;
    public int Remaining => _data.Length - _pos;

    private bool Need(int n)
    {
        if (!Ok) return false;
        if (_pos + n > _data.Length) { Ok = false; return false; }
        return true;
    }

    public byte U8()
    {
        if (!Need(1)) return 0;
        return _data[_pos++];
    }

    public bool Bool() => U8() != 0;

    public ushort U16()
    {
        if (!Need(2)) return 0;
        ushort v = BinaryPrimitives.ReadUInt16LittleEndian(_data.Slice(_pos));
        _pos += 2;
        return v;
    }

    public uint U32()
    {
        if (!Need(4)) return 0;
        uint v = BinaryPrimitives.ReadUInt32LittleEndian(_data.Slice(_pos));
        _pos += 4;
        return v;
    }

    public ulong U64()
    {
        if (!Need(8)) return 0;
        ulong v = BinaryPrimitives.ReadUInt64LittleEndian(_data.Slice(_pos));
        _pos += 8;
        return v;
    }

    public int I32() => (int)U32();

    public float F32()
    {
        if (!Need(4)) return 0f;
        float v = BinaryPrimitives.ReadSingleLittleEndian(_data.Slice(_pos));
        _pos += 4;
        return v;
    }

    public string Str()
    {
        ushort n = U16();
        if (!Need(n)) return string.Empty;
        string s = Encoding.UTF8.GetString(_data.Slice(_pos, n));
        _pos += n;
        return s;
    }
}
