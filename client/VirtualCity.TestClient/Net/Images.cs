using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;

namespace VirtualCity.TestClient.Net;

/// <summary>CRC-32 (IEEE 802.3, reflected 0xEDB88320) as used by PNG chunks.</summary>
public static class Crc32
{
    private static readonly uint[] Table = BuildTable();

    private static uint[] BuildTable()
    {
        var t = new uint[256];
        for (uint n = 0; n < 256; n++)
        {
            uint c = n;
            for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }

    public static uint Compute(ReadOnlySpan<byte> data, uint crc = 0)
    {
        crc ^= 0xFFFFFFFFu;
        foreach (byte b in data) crc = Table[(crc ^ b) & 0xFF] ^ (crc >> 8);
        return crc ^ 0xFFFFFFFFu;
    }
}

/// <summary>
/// Test image generators (BCL only): truecolour PNG (zlib via <see cref="ZLibStream"/>), a hand-built baseline JPEG
/// (DC-only blocks, custom Huffman tables) with an optional EXIF APP1 segment (orientation + GPS), and deliberately
/// broken images for the media-service negative tests.
/// </summary>
public static class Images
{
    public const string PngType = "image/png", JpegType = "image/jpeg", WebpType = "image/webp";

    /// <summary>ASCII marker written into the EXIF "Make" tag – must never appear in re-encoded output.</summary>
    public const string ExifMakeMarker = "VCTestCam-EXIF";

    private static readonly byte[] PngSignature = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };

    /// <summary>Content type detected from the magic bytes (null = unknown).</summary>
    public static string? Sniff(ReadOnlySpan<byte> b)
    {
        if (b.Length >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return JpegType;
        if (b.Length >= 8 && b[..8].SequenceEqual(PngSignature)) return PngType;
        if (b.Length >= 12 && b[..4].SequenceEqual("RIFF"u8) && b[8..12].SequenceEqual("WEBP"u8)) return WebpType;
        return null;
    }

    // ------------------------------------------------------------------------------------------------- PNG

    /// <summary>RGB8 PNG; <paramref name="pixel"/> returns (r,g,b) for (x,y).</summary>
    public static byte[] Png(int width, int height, Func<int, int, (byte r, byte g, byte b)> pixel)
    {
        var raw = new MemoryStream();
        using (var z = new ZLibStream(raw, CompressionLevel.Optimal, leaveOpen: true))
        {
            var row = new byte[1 + width * 3];
            for (int y = 0; y < height; y++)
            {
                row[0] = 0; // filter: none
                for (int x = 0; x < width; x++)
                {
                    var (r, g, b) = pixel(x, y);
                    row[1 + x * 3] = r;
                    row[2 + x * 3] = g;
                    row[3 + x * 3] = b;
                }
                z.Write(row);
            }
        }
        var ms = new MemoryStream();
        ms.Write(PngSignature);
        WriteChunk(ms, "IHDR", Ihdr(width, height));
        var idat = raw.ToArray();
        for (int off = 0; off < idat.Length; off += 65536)
            WriteChunk(ms, "IDAT", idat.AsSpan(off, Math.Min(65536, idat.Length - off)));
        WriteChunk(ms, "IEND", ReadOnlySpan<byte>.Empty);
        return ms.ToArray();
    }

    /// <summary>Smooth colour gradient (compresses well, so 1600×1200 stays far below 2 MiB).</summary>
    public static byte[] GradientPng(int width, int height, int seed = 0) =>
        Png(width, height, (x, y) => (
            (byte)(x * 255 / Math.Max(1, width - 1)),
            (byte)(y * 255 / Math.Max(1, height - 1)),
            (byte)((seed * 37 + (x + y) / 8) & 0xFF)));

    /// <summary>PNG signature + IHDR declaring <paramref name="w"/>×<paramref name="h"/> + a short truncated IDAT, no IEND.</summary>
    public static byte[] TruncatedPng(int w, int h)
    {
        var ms = new MemoryStream();
        ms.Write(PngSignature);
        WriteChunk(ms, "IHDR", Ihdr(w, h));
        // zlib header + the start of a stored block, then nothing: the declared IDAT length is a lie as well.
        var idat = new byte[] { 0x78, 0x9C, 0x62, 0x60, 0x18, 0x05, 0xA3, 0x60 };
        Span<byte> len = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(len, 1_000_000);
        ms.Write(len);
        ms.Write("IDAT"u8);
        ms.Write(idat);
        return ms.ToArray();
    }

    private static byte[] Ihdr(int w, int h)
    {
        var d = new byte[13];
        BinaryPrimitives.WriteUInt32BigEndian(d, (uint)w);
        BinaryPrimitives.WriteUInt32BigEndian(d.AsSpan(4), (uint)h);
        d[8] = 8; // bit depth
        d[9] = 2; // colour type: truecolour
        return d;  // compression/filter/interlace = 0
    }

    private static void WriteChunk(Stream s, string type, ReadOnlySpan<byte> data)
    {
        Span<byte> hdr = stackalloc byte[8];
        BinaryPrimitives.WriteUInt32BigEndian(hdr, (uint)data.Length);
        Encoding.ASCII.GetBytes(type, hdr[4..]);
        s.Write(hdr);
        s.Write(data);
        uint crc = Crc32.Compute(data, Crc32.Compute(hdr[4..]));
        Span<byte> c = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32BigEndian(c, crc);
        s.Write(c);
    }

    public sealed record PngChunk(string Type, int Offset, int Length, bool CrcOk);

    /// <summary>Parses PNG chunks (signature, lengths, CRCs). Returns null if the signature is missing.</summary>
    public static List<PngChunk>? ParsePngChunks(ReadOnlySpan<byte> b)
    {
        if (b.Length < 8 || !b[..8].SequenceEqual(PngSignature)) return null;
        var list = new List<PngChunk>();
        int p = 8;
        while (p + 12 <= b.Length)
        {
            int len = (int)BinaryPrimitives.ReadUInt32BigEndian(b[p..]);
            if (len < 0 || p + 12 + len > b.Length) break;
            string type = Encoding.ASCII.GetString(b.Slice(p + 4, 4));
            uint want = BinaryPrimitives.ReadUInt32BigEndian(b[(p + 8 + len)..]);
            bool ok = Crc32.Compute(b.Slice(p + 4, 4 + len)) == want;
            list.Add(new PngChunk(type, p + 8, len, ok));
            p += 12 + len;
            if (type == "IEND") break;
        }
        return list;
    }

    // ------------------------------------------------------------------------------------------------- JPEG

    /// <summary>
    /// Baseline JPEG (SOF0, 3 components 4:4:4, quant table of 1s), each 8×8 block flat (DC only) with the colour of the
    /// gradient at the block centre. Huffman tables are minimal custom tables (DC: 12 codes of length 4, AC: EOB only).
    /// With <paramref name="exifOrientation"/> an EXIF APP1 (Make marker, Orientation, GPS IFD) is written instead of JFIF.
    /// </summary>
    public static byte[] Jpeg(int width, int height, int? exifOrientation = null, bool gps = true,
        Func<int, int, (byte r, byte g, byte b)>? pixel = null)
    {
        pixel ??= (x, y) => ((byte)(x * 255 / Math.Max(1, width - 1)), (byte)(y * 255 / Math.Max(1, height - 1)), 96);
        var ms = new MemoryStream();
        ms.Write(new byte[] { 0xFF, 0xD8 });
        if (exifOrientation is { } o) WriteSegment(ms, 0xE1, ExifApp1(o, gps));
        else WriteSegment(ms, 0xE0, new byte[] { (byte)'J', (byte)'F', (byte)'I', (byte)'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0 });
        WriteJpegTables(ms, width, height);
        WriteSegment(ms, 0xDA, new byte[] { 3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0 });

        var bw = new JpegBitWriter(ms);
        int bx = (width + 7) / 8, by = (height + 7) / 8;
        var prev = new int[3];
        var comps = new double[3];
        for (int j = 0; j < by; j++)
        for (int i = 0; i < bx; i++)
        {
            int cx = Math.Min(width - 1, i * 8 + 4), cy = Math.Min(height - 1, j * 8 + 4);
            var (r, g, b) = pixel(cx, cy);
            double yy = 0.299 * r + 0.587 * g + 0.114 * b;
            double cb = 128 - 0.168736 * r - 0.331264 * g + 0.5 * b;
            double cr = 128 + 0.5 * r - 0.418688 * g - 0.081312 * b;
            comps[0] = yy; comps[1] = cb; comps[2] = cr;
            for (int c = 0; c < 3; c++)
            {
                // F(0,0) of a flat block = 8 × (value − 128); quant = 1.
                int dc = Math.Clamp((int)Math.Round(8 * (comps[c] - 128)), -1024, 1016);
                int diff = dc - prev[c];
                prev[c] = dc;
                int cat = Category(diff);
                bw.Write((uint)cat, 4);                         // DC code: symbol = category, 4-bit canonical code
                if (cat > 0) bw.Write((uint)(diff >= 0 ? diff : diff + (1 << cat) - 1), cat);
                bw.Write(0b00, 2);                              // AC: EOB (symbol 0x00, code "00")
            }
        }
        bw.Flush();
        ms.Write(new byte[] { 0xFF, 0xD9 });
        return ms.ToArray();
    }

    /// <summary>SOI + tables + SOF0 declaring <paramref name="w"/>×<paramref name="h"/> + SOS + a few entropy bytes, no EOI.</summary>
    public static byte[] TruncatedJpeg(int w, int h)
    {
        var ms = new MemoryStream();
        ms.Write(new byte[] { 0xFF, 0xD8 });
        WriteJpegTables(ms, w, h);
        WriteSegment(ms, 0xDA, new byte[] { 3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0 });
        ms.Write(new byte[] { 0x12, 0x34, 0x56, 0x78, 0x9A });
        return ms.ToArray();
    }

    private static void WriteJpegTables(Stream ms, int width, int height)
    {
        var dqt = new byte[65];
        dqt[0] = 0x00; // 8-bit, table 0
        Array.Fill(dqt, (byte)1, 1, 64);
        WriteSegment(ms, 0xDB, dqt);
        var sof = new byte[15];
        sof[0] = 8;
        BinaryPrimitives.WriteUInt16BigEndian(sof.AsSpan(1), (ushort)height);
        BinaryPrimitives.WriteUInt16BigEndian(sof.AsSpan(3), (ushort)width);
        sof[5] = 3;
        for (int c = 0; c < 3; c++)
        {
            sof[6 + c * 3] = (byte)(c + 1);
            sof[7 + c * 3] = 0x11;
            sof[8 + c * 3] = 0;
        }
        WriteSegment(ms, 0xC0, sof);
        // DHT: DC table 0 – 12 symbols (categories 0..11) all of length 4 → codes 0000..1011.
        var dht = new List<byte> { 0x00 };
        var counts = new byte[16];
        counts[3] = 12;
        dht.AddRange(counts);
        for (byte s = 0; s < 12; s++) dht.Add(s);
        // AC table 0 – EOB (0x00) and 0x01, both length 2 → codes 00, 01.
        dht.Add(0x10);
        counts = new byte[16];
        counts[1] = 2;
        dht.AddRange(counts);
        dht.Add(0x00);
        dht.Add(0x01);
        WriteSegment(ms, 0xC4, dht.ToArray());
    }

    private static int Category(int v)
    {
        v = Math.Abs(v);
        int c = 0;
        while (v > 0) { c++; v >>= 1; }
        return c;
    }

    private static void WriteSegment(Stream s, byte marker, ReadOnlySpan<byte> data)
    {
        Span<byte> h = stackalloc byte[4];
        h[0] = 0xFF;
        h[1] = marker;
        BinaryPrimitives.WriteUInt16BigEndian(h[2..], (ushort)(data.Length + 2));
        s.Write(h);
        s.Write(data);
    }

    private sealed class JpegBitWriter
    {
        private readonly Stream _s;
        private uint _acc;
        private int _n;
        public JpegBitWriter(Stream s) => _s = s;

        public void Write(uint bits, int count)
        {
            for (int i = count - 1; i >= 0; i--)
            {
                _acc = (_acc << 1) | ((bits >> i) & 1);
                if (++_n == 8) Emit();
            }
        }

        private void Emit()
        {
            byte b = (byte)_acc;
            _s.WriteByte(b);
            if (b == 0xFF) _s.WriteByte(0x00); // byte stuffing
            _acc = 0;
            _n = 0;
        }

        public void Flush()
        {
            while (_n != 0) Write(1, 1); // pad with 1-bits
        }
    }

    /// <summary>"Exif\0\0" + little-endian TIFF: IFD0 {Make, Orientation, GPS IFD pointer}, GPS IFD {lat/lon + refs}.</summary>
    private static byte[] ExifApp1(int orientation, bool gps)
    {
        var make = Encoding.ASCII.GetBytes(ExifMakeMarker + "\0");
        int ifd0Count = gps ? 3 : 2;
        int ifd0 = 8, ifd0End = ifd0 + 2 + ifd0Count * 12 + 4;
        int makeOff = ifd0End;
        int gpsIfd = makeOff + make.Length + (make.Length & 1);
        const int gpsCount = 4;
        int gpsEnd = gpsIfd + 2 + gpsCount * 12 + 4;
        int latOff = gpsEnd, lonOff = gpsEnd + 24;
        int total = gps ? lonOff + 24 : gpsIfd;
        var t = new byte[total];
        t[0] = (byte)'I'; t[1] = (byte)'I';
        BinaryPrimitives.WriteUInt16LittleEndian(t.AsSpan(2), 42);
        BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(4), (uint)ifd0);

        int p = ifd0;
        void Entry(ushort tag, ushort type, uint count, uint valueOrOffset)
        {
            BinaryPrimitives.WriteUInt16LittleEndian(t.AsSpan(p), tag);
            BinaryPrimitives.WriteUInt16LittleEndian(t.AsSpan(p + 2), type);
            BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(p + 4), count);
            BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(p + 8), valueOrOffset);
            p += 12;
        }
        BinaryPrimitives.WriteUInt16LittleEndian(t.AsSpan(p), (ushort)ifd0Count);
        p += 2;
        Entry(0x010F, 2, (uint)make.Length, (uint)makeOff);  // Make (ASCII)
        Entry(0x0112, 3, 1, (uint)orientation);              // Orientation (SHORT, left-justified in LE = low bytes)
        if (gps) Entry(0x8825, 4, 1, (uint)gpsIfd);          // GPSInfo IFD pointer
        p += 4;                                              // next IFD = 0
        make.CopyTo(t, makeOff);
        if (gps)
        {
            p = gpsIfd;
            BinaryPrimitives.WriteUInt16LittleEndian(t.AsSpan(p), gpsCount);
            p += 2;
            Entry(0x0001, 2, 2, 'N');                         // GPSLatitudeRef "N\0" inline
            Entry(0x0002, 5, 3, (uint)latOff);                // GPSLatitude
            Entry(0x0003, 2, 2, 'E');                         // GPSLongitudeRef "E\0"
            Entry(0x0004, 5, 3, (uint)lonOff);                // GPSLongitude
            void Rationals(int off, params (uint n, uint d)[] v)
            {
                for (int i = 0; i < v.Length; i++)
                {
                    BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(off + i * 8), v[i].n);
                    BinaryPrimitives.WriteUInt32LittleEndian(t.AsSpan(off + i * 8 + 4), v[i].d);
                }
            }
            Rationals(latOff, (47, 1), (30, 1), (1234, 100));
            Rationals(lonOff, (19, 1), (2, 1), (5678, 100));
        }
        var app1 = new byte[6 + t.Length];
        "Exif\0\0"u8.CopyTo(app1);
        t.CopyTo(app1, 6);
        return app1;
    }
}

/// <summary>Result of <see cref="JpegInfo.Parse"/>: marker walk up to EOI.</summary>
public sealed class JpegInfo
{
    public bool IsJpeg { get; private set; }
    public int Width { get; private set; }
    public int Height { get; private set; }
    public int? SofMarker { get; private set; }
    public bool Progressive => SofMarker == 0xC2;
    public bool HasExif { get; private set; }
    public int? ExifOrientation { get; private set; }
    public bool ExifHasGps { get; private set; }
    public bool HasEoi { get; private set; }
    public int Scans { get; private set; }
    public List<(byte marker, int length)> Segments { get; } = new();
    public string? Error { get; private set; }

    public override string ToString() =>
        !IsJpeg ? $"not a JPEG ({Error})" :
        $"{Width}x{Height} SOF{(SofMarker ?? 0) - 0xC0} scans={Scans} exif={HasExif}{(ExifOrientation is { } o ? $" orient={o}" : "")}{(ExifHasGps ? " gps" : "")} eoi={HasEoi}{(Error != null ? " err=" + Error : "")}";

    public static JpegInfo Parse(ReadOnlySpan<byte> b)
    {
        var info = new JpegInfo();
        if (b.Length < 4 || b[0] != 0xFF || b[1] != 0xD8)
        {
            info.Error = "no SOI";
            return info;
        }
        info.IsJpeg = true;
        int p = 2;
        while (p < b.Length)
        {
            if (b[p] != 0xFF) { info.Error = $"expected marker at {p}"; return info; }
            while (p < b.Length && b[p] == 0xFF) p++;
            if (p >= b.Length) break;
            byte m = b[p++];
            if (m == 0xD9) { info.HasEoi = true; return info; }
            if (m is 0x01 or (>= 0xD0 and <= 0xD7)) continue;
            if (p + 2 > b.Length) { info.Error = "truncated segment length"; return info; }
            int len = BinaryPrimitives.ReadUInt16BigEndian(b[p..]);
            if (len < 2 || p + len > b.Length) { info.Error = $"truncated segment FF{m:X2}"; info.Segments.Add((m, len)); return info; }
            var data = b.Slice(p + 2, len - 2);
            info.Segments.Add((m, len));
            if (m is >= 0xC0 and <= 0xCF and not 0xC4 and not 0xC8 and not 0xCC && data.Length >= 5)
            {
                info.SofMarker = m;
                info.Height = BinaryPrimitives.ReadUInt16BigEndian(data[1..]);
                info.Width = BinaryPrimitives.ReadUInt16BigEndian(data[3..]);
            }
            else if (m == 0xE1 && data.Length >= 6 && data[..6].SequenceEqual("Exif\0\0"u8))
            {
                info.HasExif = true;
                ParseExif(data[6..], info);
            }
            p += len;
            if (m == 0xDA)
            {
                info.Scans++;
                // skip entropy-coded data: stop at a marker that is not stuffing (FF00) or RSTn
                while (p + 1 < b.Length)
                {
                    if (b[p] == 0xFF && b[p + 1] != 0x00 && b[p + 1] is not (>= 0xD0 and <= 0xD7) && b[p + 1] != 0xFF) break;
                    p++;
                }
                if (p + 1 >= b.Length) { info.Error = "entropy data runs to end of file (no EOI)"; return info; }
            }
        }
        info.Error ??= "no EOI";
        return info;
    }

    private static void ParseExif(ReadOnlySpan<byte> t, JpegInfo info)
    {
        if (t.Length < 8) return;
        bool le = t[0] == 'I' && t[1] == 'I';
        ushort U16(ReadOnlySpan<byte> s) => le ? BinaryPrimitives.ReadUInt16LittleEndian(s) : BinaryPrimitives.ReadUInt16BigEndian(s);
        uint U32(ReadOnlySpan<byte> s) => le ? BinaryPrimitives.ReadUInt32LittleEndian(s) : BinaryPrimitives.ReadUInt32BigEndian(s);
        uint ifd = U32(t[4..]);
        if (ifd + 2 > t.Length) return;
        int n = U16(t[(int)ifd..]);
        for (int i = 0; i < n; i++)
        {
            int e = (int)ifd + 2 + i * 12;
            if (e + 12 > t.Length) return;
            ushort tag = U16(t[e..]);
            if (tag == 0x0112) info.ExifOrientation = U16(t[(e + 8)..]);
            if (tag == 0x8825) info.ExifHasGps = true;
        }
    }
}
