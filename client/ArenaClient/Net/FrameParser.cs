using Arena.Client.Protocol;

namespace Arena.Client.Net;

/// <summary>
/// Incremental frame extractor. Append received bytes with <see cref="Append"/>, then call
/// <see cref="TryRead"/> until it returns false. Frames may be split or merged across TCP reads.
/// Not thread-safe: one instance per connection, used only by the receive loop.
/// </summary>
public sealed class FrameParser
{
    private byte[] _buf;
    private int _len;
    private int _pos;

    /// <summary>Caps buffered-but-unparsed bytes; a frame can never need more than header + 65535.</summary>
    public const int MaxBuffered = 4 * (ProtocolConstants.FrameHeaderSize + ProtocolConstants.MaxBodySize);

    public FrameParser(int initialCapacity = 16 * 1024)
    {
        _buf = new byte[initialCapacity];
    }

    public int Buffered => _len - _pos;

    public void Append(ReadOnlySpan<byte> data)
    {
        // Compact first if the consumed prefix is large.
        if (_pos > 0 && (_pos > _buf.Length / 2 || _len + data.Length > _buf.Length))
        {
            Buffer.BlockCopy(_buf, _pos, _buf, 0, _len - _pos);
            _len -= _pos;
            _pos = 0;
        }
        if (_len + data.Length > _buf.Length)
        {
            int n = _buf.Length * 2;
            while (n < _len + data.Length) n *= 2;
            if (n > MaxBuffered) throw new InvalidDataException("frame buffer overflow");
            Array.Resize(ref _buf, n);
        }
        data.CopyTo(_buf.AsSpan(_len));
        _len += data.Length;
    }

    /// <summary>
    /// Returns true and fills id/body when a full frame is available. Throws
    /// <see cref="InvalidDataException"/> for a frame with msgId 0 (protocol error).
    /// The returned body is a copy, so it stays valid after the next Append.
    /// </summary>
    public bool TryRead(out MsgId id, out byte[] body)
    {
        id = default;
        body = Array.Empty<byte>();
        int avail = _len - _pos;
        if (avail < ProtocolConstants.FrameHeaderSize) return false;
        int len = _buf[_pos] | (_buf[_pos + 1] << 8);
        ushort rawId = (ushort)(_buf[_pos + 2] | (_buf[_pos + 3] << 8));
        if (rawId == 0) throw new InvalidDataException("frame with msgId 0");
        if (avail - ProtocolConstants.FrameHeaderSize < len) return false;
        id = (MsgId)rawId;
        body = new byte[len];
        Buffer.BlockCopy(_buf, _pos + ProtocolConstants.FrameHeaderSize, body, 0, len);
        _pos += ProtocolConstants.FrameHeaderSize + len;
        if (_pos == _len) { _pos = 0; _len = 0; }
        return true;
    }

    public void Reset()
    {
        _pos = 0;
        _len = 0;
    }
}
