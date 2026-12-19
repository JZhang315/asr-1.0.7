using System.Buffers.Binary;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using VirtualCity.TestClient.Cli;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;
using VirtualCity.TestClient.NetSim;

namespace VirtualCity.TestClient.Tests;

/// <summary><c>selfcheck</c>: offline unit checks of the client library (no game server needed).</summary>
public static class SelfCheck
{
    private static int _pass, _fail;

    public static async Task<int> RunAsync(Args a, CancellationToken ct)
    {
        bool skipNet = a.Flag("no-netsim");
        string? dumpDir = a.Str("dump-images");
        string? parseFile = a.Str("parse-image");
        a.WarnUnused();
        if (parseFile != null)
        {
            var bytes = await File.ReadAllBytesAsync(parseFile, ct);
            Out.Info($"{parseFile}: {bytes.Length} B, sniffed {Images.Sniff(bytes) ?? "unknown"}; JPEG: {JpegInfo.Parse(bytes)}");
            return 0;
        }
        _pass = _fail = 0;

        await Run("framing: encode/decode round-trip", FramingRoundTrip);
        await Run("framing: 1-byte trickle reads", FramingTrickle);
        await Run("framing: invalid length / EOF handling", FramingErrors);
        await Run("json: request building (rid/op first, fields top-level, nulls omitted)", RequestJson);
        await Run("binary: MOVE layout (22 bytes LE)", MoveLayout);
        await Run("binary: SNAPSHOT parse (correction, entries, truncation)", SnapshotParse);
        await Run("binary: PING/CPONG", PingPong);
        await Run("stats: RTT percentiles/jitter", RttStatsCheck);
        await Run("cluster: gateway error/success mapping, endpoint/transfer/join-city parsing, tickets, ForServer", ClusterParsing);
        await Run("images: CRC-32 vector, PNG generator (chunks, CRCs, IDAT inflates to h×(1+3w)), sniffing", PngChecks);
        await Run("images: JPEG generator + SOF/APP1 parser (dims, EXIF orientation 6 + GPS, EOI, truncated/huge headers)", JpegChecks);
        if (dumpDir != null) DumpImages(dumpDir);

        using var ca = CertUtil.CreateSelfSignedCa("VC Selfcheck CA");
        using var leaf = CertUtil.CreateServerCert(ca, "localhost", new[] { "localhost" }, new[] { IPAddress.Loopback });
        var caFile = Path.Combine(Path.GetTempPath(), $"vc-selfcheck-ca-{Guid.NewGuid():N}.crt");
        await File.WriteAllTextAsync(caFile, CertUtil.ToPem(ca), ct);
        await using var server = new FakeGameServer(leaf);
        server.Start();
        var tls = new TlsSettings { CaFile = caFile };
        try
        {
            await Run("tls: trusted CA + IP host / SNI name accepted, wrong name / rogue CA / OS store rejected", () => TlsChecks(server.Port, caFile));
            await Run("https: media client PUT/GET, 413 on Expect: 100-continue, 411 chunked; rogue CA / wrong name rejected",
                () => HttpsChecks(ca, leaf, caFile));
            await Run("client: hello/login/requests/errors/timeouts against fake server", () => ClientBasics(server, tls));
            await Run("client: PING→PONG echo, CPING RTT samples", () => PingChecks(server, tls));
            await Run("client: MOVE coalescing ≤10 Hz, newest wins, seq increasing", () => MoveCoalescing(server, tls));
            await Run("client: SNAPSHOT correction + entries + spawn tracking", () => SnapshotHandling(server, tls));
            await Run("client: drop → auto reconnect → resume (restored state applied)", () => ReconnectResume(server, tls));
            await Run("client: link-dead detection (silent server) → reconnect", () => LinkDead(server, tls));
            await Run("cluster: enterCity → transfer → reconnect + join (state, event log, reconnect target)", () => TransferFlow(leaf, tls));
            await Run("cluster: gateway HTTPS register/login → join on the assigned server, errors, reconnect via /v1/resume", () => GatewayFlow(leaf, tls));
            if (!skipNet)
            {
                await Run("netsim: added RTT ≈ profile RTT", NetSimLatency);
                await Run("netsim: bandwidth limit (512 kbps up)", NetSimBandwidth);
                await Run("netsim: byte order/integrity under 'poor' (loss+jitter)", NetSimIntegrity);
                await Run("netsim: manual stall and drop", NetSimStallDrop);
                await Run("netsim: TLS game connection through 'poor' proxy", () => NetSimTls(server, tls));
            }
        }
        finally
        {
            try { File.Delete(caFile); } catch { /* ignore */ }
        }

        Out.Raw($"\nselfcheck: {_pass} passed, {_fail} failed", _fail == 0 ? ConsoleColor.Green : ConsoleColor.Red);
        return _fail == 0 ? 0 : 1;
    }

    private static async Task Run(string name, Func<Task> f)
    {
        var sw = Stopwatch.StartNew();
        try
        {
            var t = f();
            if (await Task.WhenAny(t, Task.Delay(TimeSpan.FromSeconds(60))) != t) throw new TimeoutException("check timed out");
            await t;
            _pass++;
            Out.Line($"PASS {name} ({sw.ElapsedMilliseconds} ms)", ConsoleColor.Green);
        }
        catch (Exception ex)
        {
            _fail++;
            Out.Line($"FAIL {name}: {ex.GetType().Name}: {ex.Message}", ConsoleColor.Red);
        }
    }

    private static Task Run(string name, Action f) => Run(name, () => { f(); return Task.CompletedTask; });

    private static void Assert(bool c, string msg)
    {
        if (!c) throw new CheckFailedException(msg);
    }

    // ---------------------------------------------------------------------------------------

    private static void PngChecks()
    {
        Assert(Crc32.Compute("123456789"u8) == 0xCBF43926u, "CRC-32 check value");
        foreach (var (w, h) in new[] { (1, 1), (17, 5), (1600, 1200) })
        {
            var png = Images.GradientPng(w, h);
            Assert(Images.Sniff(png) == Images.PngType, "sniff png");
            var chunks = Images.ParsePngChunks(png) ?? throw new CheckFailedException("png signature");
            Assert(chunks.Count >= 3 && chunks[0].Type == "IHDR" && chunks[^1].Type == "IEND", $"chunk order {string.Join(",", chunks.Select(c => c.Type))}");
            Assert(chunks.All(c => c.CrcOk), "chunk CRC");
            Assert(System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(png.AsSpan(chunks[0].Offset)) == w &&
                   System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(png.AsSpan(chunks[0].Offset + 4)) == h, "IHDR size");
            var idat = new MemoryStream();
            foreach (var c in chunks.Where(c => c.Type == "IDAT")) idat.Write(png, c.Offset, c.Length);
            idat.Position = 0;
            using var z = new System.IO.Compression.ZLibStream(idat, System.IO.Compression.CompressionMode.Decompress);
            var raw = new MemoryStream();
            z.CopyTo(raw);
            Assert(raw.Length == (long)h * (1 + 3 * w), $"inflated IDAT {raw.Length} != {h * (1 + 3 * w)}");
            if (w == 1600) Assert(png.Length < 2 * 1024 * 1024, $"1600x1200 PNG is {png.Length} B (must stay < 2 MiB)");
        }
        var bomb = Images.TruncatedPng(20000, 20000);
        var bc = Images.ParsePngChunks(bomb)!;
        Assert(bc.Count == 1 && bc[0].Type == "IHDR" && bc[0].CrcOk, "truncated PNG: only a valid IHDR");
        Assert(Images.Sniff(new byte[] { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 }) == null, "sniff random");
        Assert(Images.Sniff("RIFF\0\0\0\0WEBPVP8 "u8) == Images.WebpType, "sniff webp");
    }

    private static void JpegChecks()
    {
        var plain = Images.Jpeg(64, 32);
        var pi = JpegInfo.Parse(plain);
        Assert(pi.IsJpeg && pi.Width == 64 && pi.Height == 32 && pi.SofMarker == 0xC0 && pi.HasEoi && pi.Scans == 1 && !pi.HasExif,
            $"plain JPEG: {pi}");
        Assert(Images.Sniff(plain) == Images.JpegType, "sniff jpeg");
        var ex = Images.Jpeg(480, 240, exifOrientation: 6, gps: true);
        var ei = JpegInfo.Parse(ex);
        Assert(ei.Width == 480 && ei.Height == 240 && ei.HasExif && ei.ExifOrientation == 6 && ei.ExifHasGps && ei.HasEoi, $"EXIF JPEG: {ei}");
        Assert(ei.Segments[0].marker == 0xE1, "APP1 must be the first segment");
        Assert(ex.AsSpan().IndexOf(System.Text.Encoding.ASCII.GetBytes(Images.ExifMakeMarker)) > 0, "Make marker present");
        var noGps = JpegInfo.Parse(Images.Jpeg(16, 16, exifOrientation: 3, gps: false));
        Assert(noGps.ExifOrientation == 3 && !noGps.ExifHasGps && noGps.HasEoi, $"EXIF w/o GPS: {noGps}");
        // byte stuffing: a white image produces FF bytes in the entropy data – the parser must still find EOI
        var white = JpegInfo.Parse(Images.Jpeg(256, 256, pixel: (_, _) => (255, 255, 255)));
        Assert(white.HasEoi && white.Width == 256, $"white JPEG: {white}");
        var bomb = JpegInfo.Parse(Images.TruncatedJpeg(30000, 30000));
        Assert(bomb.IsJpeg && bomb.Width == 30000 && bomb.Height == 30000 && !bomb.HasEoi && bomb.Error != null, $"truncated JPEG: {bomb}");
        // progressive SOF2 + big-endian EXIF hand-built
        var prog = new byte[] { 0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x22, (byte)'E', (byte)'x', (byte)'i', (byte)'f', 0, 0,
            (byte)'M', (byte)'M', 0, 42, 0, 0, 0, 8, 0, 1, 0x01, 0x12, 0, 3, 0, 0, 0, 1, 0, 8, 0, 0, 0, 0, 0, 0,
            0xFF, 0xC2, 0x00, 0x0B, 8, 0x01, 0x40, 0x02, 0x80, 1, 1, 0x11, 0, 0xFF, 0xD9 };
        var pp = JpegInfo.Parse(prog);
        Assert(pp.Progressive && pp.Width == 640 && pp.Height == 320 && pp.ExifOrientation == 8 && pp.HasEoi, $"SOF2/MM EXIF: {pp}");
        Assert(!JpegInfo.Parse(new byte[] { 0x89, 0x50, 0x4E, 0x47 }).IsJpeg, "PNG is not a JPEG");
        Assert(JpegInfo.Parse(new byte[] { 0xFF, 0xD8, 0xFF, 0xC0, 0x00 }).Error != null, "truncated header");
    }

    private static void DumpImages(string dir)
    {
        Directory.CreateDirectory(dir);
        File.WriteAllBytes(Path.Combine(dir, "gradient-1600x1200.png"), Images.GradientPng(1600, 1200));
        File.WriteAllBytes(Path.Combine(dir, "exif-orient6-480x240.jpg"), Images.Jpeg(480, 240, exifOrientation: 6));
        File.WriteAllBytes(Path.Combine(dir, "plain-64x32.jpg"), Images.Jpeg(64, 32));
        File.WriteAllBytes(Path.Combine(dir, "white-256.jpg"), Images.Jpeg(256, 256, pixel: (_, _) => (255, 255, 255)));
        File.WriteAllBytes(Path.Combine(dir, "wide-9000x16.png"), Images.Png(9000, 16, (x, y) => ((byte)(x & 0xFF), (byte)y, 0)));
        File.WriteAllBytes(Path.Combine(dir, "bomb-20000.png"), Images.TruncatedPng(20000, 20000));
        File.WriteAllBytes(Path.Combine(dir, "bomb-30000.jpg"), Images.TruncatedJpeg(30000, 30000));
        Out.Info($"test images written to {dir}");
    }

    private static async Task HttpsChecks(System.Security.Cryptography.X509Certificates.X509Certificate2 ca,
        System.Security.Cryptography.X509Certificates.X509Certificate2 leaf, string caFile)
    {
        await using var srv = new FakeMediaServer(leaf) { MaxBytes = 64 * 1024 };
        srv.Start();
        var tls = new TlsSettings { CaFile = caFile, Sni = "ignored-for-https.example" };
        using var m = new HttpsClient(tls);
        var png = Images.GradientPng(100, 50);
        foreach (var host in new[] { "127.0.0.1", "localhost" })
        {
            string url = $"https://{host}:{srv.Port}/v1/photos/1?uid=7&exp=1&sig=ab";
            var r = await m.PutAsync(url, png, Images.PngType);
            Assert(r.Code == 200 && r.Json?.Long("bytes") == png.Length && r.Json?.Str("type") == Images.PngType, $"PUT via {host}: {r.Brief()}");
            Assert(srv.LastBody!.AsSpan().SequenceEqual(png) && srv.LastContentType == Images.PngType, "server received the exact bytes");
        }
        var big = await m.SendAsync(HttpMethod.Put, $"https://127.0.0.1:{srv.Port}/v1/photos/1", new ByteArrayContent(new byte[200_000]), null,
            configure: q => q.Headers.ExpectContinue = true);
        Assert(big.Code == 413, $"oversize PUT: {big.Brief()}");
        var get = await m.GetAsync($"https://127.0.0.1:{srv.Port}/v1/photos/1/thumb?exp=1&sig=ab");
        var gi = JpegInfo.Parse(get.Body);
        Assert(get.Code == 200 && get.ContentType == "image/jpeg" && gi.Width == 64 && get.Header("ETag").Length > 0, $"GET: {get.Brief()} {gi}");

        // --media-url override + query helpers
        using var o = new HttpsClient(tls, $"https://localhost:{srv.Port}");
        Assert(o.Resolve("https://media:9444/v1/photos/1?exp=5&sig=x").AbsoluteUri == $"https://localhost:{srv.Port}/v1/photos/1?exp=5&sig=x", "override");
        Assert((await o.GetAsync("https://media.invalid:1/v1/photos/1/thumb")).Code == 200, "override GET");
        string u2 = HttpsClient.WithQuery("https://h/p?a=1&sig=ff&b=2", "sig", "00");
        Assert(HttpsClient.QueryValue(u2, "sig") == "00" && HttpsClient.QueryValue(u2, "a") == "1" && HttpsClient.QueryValue(u2, "b") == "2", $"WithQuery {u2}");
        Assert(HttpsClient.QueryValue(HttpsClient.WithQuery(u2, "sig", null), "sig") == null, "WithQuery remove");

        async Task MustFail(string what, HttpsClient c, string url)
        {
            try { await c.GetAsync(url); }
            catch (TlsValidationException) { return; }
            throw new CheckFailedException($"{what}: accepted");
        }
        using var rogue = CertUtil.CreateSelfSignedCa("Rogue");
        var rogueFile = Path.GetTempFileName();
        await File.WriteAllTextAsync(rogueFile, CertUtil.ToPem(rogue));
        try
        {
            using var rc = new HttpsClient(new TlsSettings { CaFile = rogueFile });
            await MustFail("rogue CA", rc, $"https://127.0.0.1:{srv.Port}/v1/health");
        }
        finally { File.Delete(rogueFile); }
        using var osStore = new HttpsClient(new TlsSettings());
        await MustFail("OS store", osStore, $"https://127.0.0.1:{srv.Port}/v1/health");
        using var other = CertUtil.CreateServerCert(ca, "other", new[] { "other.example" }, Array.Empty<IPAddress>());
        await using var srv2 = new FakeMediaServer(other);
        srv2.Start();
        await MustFail("wrong host name", m, $"https://127.0.0.1:{srv2.Port}/v1/health");
    }


    private static async Task FramingRoundTrip()
    {
        var ms = new MemoryStream();
        var payloads = new (FrameType, byte[])[]
        {
            (FrameType.Request, Encoding.UTF8.GetBytes("{\"rid\":1,\"op\":\"hello\"}")),
            (FrameType.Pong, new byte[12]),
            (FrameType.Move, new byte[22]),
            (FrameType.Event, Array.Empty<byte>()),
            (FrameType.Snapshot, RandomNumberGenerator.GetBytes(5000)),
        };
        foreach (var (t, p) in payloads) ms.Write(FrameCodec.Encode(t, p));
        var raw = ms.ToArray();
        Assert(BinaryPrimitives.ReadUInt32LittleEndian(raw) == 2 + payloads[0].Item2.Length, "length field = 2 + payload");
        Assert(BinaryPrimitives.ReadUInt16LittleEndian(raw.AsSpan(4)) == 10, "type field LE");
        ms.Position = 0;
        var hdr = new byte[4];
        foreach (var (t, p) in payloads)
        {
            var f = await FrameCodec.ReadAsync(ms, hdr, CancellationToken.None);
            Assert(f is not null && f.Value.Type == t && f.Value.Payload.Span.SequenceEqual(p), $"round-trip {t}");
        }
        Assert(await FrameCodec.ReadAsync(ms, hdr, CancellationToken.None) is null, "clean EOF → null");
    }

    private sealed class TrickleStream : MemoryStream
    {
        public TrickleStream(byte[] b) : base(b) { }
        public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken ct = default) =>
            base.ReadAsync(buffer[..Math.Min(1, buffer.Length)], ct);
        public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken ct) =>
            base.ReadAsync(buffer, offset, Math.Min(1, count), ct);
    }

    private static async Task FramingTrickle()
    {
        var p = RandomNumberGenerator.GetBytes(1000);
        var raw = FrameCodec.Encode(FrameType.Snapshot, p).Concat(FrameCodec.Encode(FrameType.Ping, new byte[12])).ToArray();
        var s = new TrickleStream(raw);
        var hdr = new byte[4];
        var f1 = await FrameCodec.ReadAsync(s, hdr, CancellationToken.None);
        var f2 = await FrameCodec.ReadAsync(s, hdr, CancellationToken.None);
        Assert(f1!.Value.Payload.Span.SequenceEqual(p), "trickle frame 1");
        Assert(f2!.Value.Type == FrameType.Ping && f2.Value.Payload.Length == 12, "trickle frame 2");
    }

    private static async Task FramingErrors()
    {
        var hdr = new byte[4];
        async Task<Exception?> Try(byte[] b)
        {
            try { await FrameCodec.ReadAsync(new MemoryStream(b), hdr, CancellationToken.None); return null; }
            catch (Exception ex) { return ex; }
        }
        var big = new byte[6];
        BinaryPrimitives.WriteUInt32LittleEndian(big, FrameCodec.MaxLength + 1);
        Assert(await Try(big) is ProtocolException, "length > 262144 → ProtocolException");
        var small = new byte[6];
        BinaryPrimitives.WriteUInt32LittleEndian(small, 1);
        Assert(await Try(small) is ProtocolException, "length < 2 → ProtocolException");
        var truncated = FrameCodec.Encode(FrameType.Event, new byte[50]).AsSpan(0, 30).ToArray();
        Assert(await Try(truncated) is EndOfStreamException, "EOF inside frame body → EndOfStreamException");
        Assert(await Try(new byte[] { 1, 0 }) is EndOfStreamException, "EOF inside header → EndOfStreamException");
        bool threw = false;
        try { FrameCodec.Encode(FrameType.Event, new byte[FrameCodec.MaxLength]); } catch (ArgumentException) { threw = true; }
        Assert(threw, "encoding oversize frame throws");
    }

    private static void RequestJson()
    {
        var fields = Json.ToElement(new { facilityId = "b_clothes", qty = 2, roomId = (string?)null, rid = 999, nested = new { a = 1 } });
        var body = Json.BuildRequest(5, "purchase", fields);
        var text = Encoding.UTF8.GetString(body);
        Assert(text.StartsWith("{\"rid\":5,\"op\":\"purchase\"", StringComparison.Ordinal), $"rid/op first: {text}");
        var e = Json.Parse(text);
        Assert(e.Long("rid") == 5 && e.Str("op") == "purchase", "rid/op values");
        Assert(e.Str("facilityId") == "b_clothes" && e.Long("qty") == 2 && e.Long("nested.a") == 1, "fields at top level");
        Assert(!e.TryGetProperty("roomId", out _), "null fields omitted");
        Assert(text.Split("\"rid\"").Length == 2, "user 'rid' field must not override/duplicate");
        var raw = Json.BuildRequest(6, "catalog", Json.Parse("{\"facilityId\":\"b_shoes\",\"search\":\"ü\"}"));
        Assert(Json.Parse(raw).Str("search") == "ü", "JsonElement passthrough + UTF-8");
        Assert(Encoding.UTF8.GetString(Json.BuildRequest(7, "logout", null)) == "{\"rid\":7,\"op\":\"logout\"}", "no fields");
    }

    private static void MoveLayout()
    {
        var m = new MoveInput(1.5f, -2f, 300.25f, 90f, (byte)Anim.Run, 1) { Seq = 0x01020304 };
        var b = m.ToBytes();
        Assert(b.Length == 22, "MOVE is 22 bytes");
        Assert(b[0] == 4 && b[1] == 3 && b[2] == 2 && b[3] == 1, "inputSeq little-endian");
        Assert(b.AsSpan(4, 4).SequenceEqual(new byte[] { 0x00, 0x00, 0xC0, 0x3F }), "x=1.5f LE IEEE754");
        Assert(BinaryPrimitives.ReadSingleLittleEndian(b.AsSpan(8)) == -2f, "y");
        Assert(BinaryPrimitives.ReadSingleLittleEndian(b.AsSpan(12)) == 300.25f, "z");
        Assert(BinaryPrimitives.ReadSingleLittleEndian(b.AsSpan(16)) == 90f, "yaw");
        Assert(b[20] == 2 && b[21] == 1, "anim, flags");
        var back = MoveInput.Parse(b);
        Assert(back.Seq == m.Seq && back.SameContent(m), "parse back");
    }

    private static void SnapshotParse()
    {
        // Hand-built bytes (not using the encoder) for an independent check.
        var b = new List<byte>();
        void U32(uint v) { var t = new byte[4]; BinaryPrimitives.WriteUInt32LittleEndian(t, v); b.AddRange(t); }
        void U16(ushort v) { var t = new byte[2]; BinaryPrimitives.WriteUInt16LittleEndian(t, v); b.AddRange(t); }
        void F32(float v) { var t = new byte[4]; BinaryPrimitives.WriteSingleLittleEndian(t, v); b.AddRange(t); }
        U32(1234); U32(77); b.Add(1);
        F32(10f); F32(0f); F32(20f); F32(45f);
        U16(2);
        U32(5); F32(1f); F32(2f); F32(3f); U16(16384); b.Add(2); b.Add(0b011);
        U32(6); F32(4f); F32(5f); F32(6f); U16(32768); b.Add(9); b.Add(0b100);
        var s = Snapshot.Parse(b.ToArray());
        Assert(s.ServerTick == 1234 && s.AckInputSeq == 77, "tick/ack");
        Assert(s.HasCorrection && s.Correction == new Pose(10, 0, 20, 45), "correction");
        Assert(s.Entries.Count == 2, "count");
        var e0 = s.Entries[0];
        Assert(e0.PlayerId == 5 && e0.X == 1 && e0.Y == 2 && e0.Z == 3 && Math.Abs(e0.Yaw - 90) < 0.001, "entry 0 values, yawQ 16384 → 90°");
        Assert(e0.InVehicle && e0.LinkDead && !e0.Driver && e0.Anim == 2, "entry 0 state bits");
        var e1 = s.Entries[1];
        Assert(Math.Abs(e1.Yaw - 180) < 0.001 && e1.Driver && !e1.LinkDead && e1.Anim == 9, "entry 1");

        var noCorr = new List<byte>();
        noCorr.AddRange(new byte[] { 1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0 });
        var s2 = Snapshot.Parse(noCorr.ToArray());
        Assert(!s2.HasCorrection && s2.Correction == null && s2.Entries.Count == 0 && s2.AckInputSeq == 2, "no correction, empty");

        bool threw = false;
        try { Snapshot.Parse(b.Take(b.Count - 1).ToArray()); } catch (ProtocolException) { threw = true; }
        Assert(threw, "truncated entries → ProtocolException");
        threw = false;
        try { Snapshot.Parse(new byte[] { 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 }); } catch (ProtocolException) { threw = true; }
        Assert(threw, "truncated correction → ProtocolException");

        var enc = Snapshot.Encode(1234, 77, new Pose(10, 0, 20, 45), s.Entries);
        Assert(enc.AsSpan().SequenceEqual(b.ToArray()), "encoder matches hand-built bytes");
        Assert(SnapshotEntry.QuantizeYaw(90) == 16384 && SnapshotEntry.QuantizeYaw(-90) == 49152, "yaw quantization");
    }

    private static void PingPong()
    {
        var p = new PingPayload(3, 0x1122334455667788);
        var b = p.ToBytes();
        Assert(b.Length == 12 && b[0] == 3 && b[4] == 0x88 && b[11] == 0x11, "PING LE layout");
        Assert(PingPayload.Parse(b) == p, "PING round-trip");
        var c = new CPongPayload(9, 1000, 2000);
        Assert(c.ToBytes().Length == 20 && CPongPayload.Parse(c.ToBytes()) == c, "CPONG 20 bytes round-trip");
    }

    private static void RttStatsCheck()
    {
        var r = new RttStats();
        for (int i = 1; i <= 100; i++) r.Add(i);
        var s = r.Summary();
        Assert(s.Count == 100 && s.Min == 1 && s.Max == 100 && Math.Abs(s.Mean - 50.5) < 1e-9, "min/max/mean");
        Assert(s.P50 == 50 && s.P95 == 95 && s.P99 == 99, $"percentiles {s}");
        Assert(Math.Abs(s.Jitter - 1) < 1e-9, "jitter = mean |Δ|");
        var w = r.DrainWindow();
        Assert(w.Count == 100, "window 1");
        r.Add(500);
        Assert(r.DrainWindow().Count == 1 && r.Summary().Count == 101, "window 2");
    }

    // ---------------------------------------------------------------------------------------

    private static ConnectionOptions Opt(int port, TlsSettings tls, string name = "sc") => new()
    {
        Host = "127.0.0.1", Port = port, Tls = tls, Name = name, ConnectTimeout = TimeSpan.FromSeconds(5),
        RequestTimeout = TimeSpan.FromSeconds(5), CPingInterval = TimeSpan.FromMilliseconds(200),
    };

    private static async Task TlsChecks(int port, string caFile)
    {
        var tls = new TlsSettings { CaFile = caFile };
        await (await GameConnection.ConnectAsync(Opt(port, tls))).DisposeAsync();
        await (await GameConnection.ConnectAsync(Opt(port, tls with { Sni = "localhost" }))).DisposeAsync();

        async Task MustFail(string what, TlsSettings t)
        {
            try
            {
                await (await GameConnection.ConnectAsync(Opt(port, t))).DisposeAsync();
            }
            catch (TlsValidationException) { return; }
            throw new CheckFailedException($"{what}: accepted");
        }
        await MustFail("wrong name", tls with { Sni = "evil.example" });
        using var rogue = CertUtil.CreateSelfSignedCa("Rogue");
        var rogueFile = Path.GetTempFileName();
        await File.WriteAllTextAsync(rogueFile, CertUtil.ToPem(rogue));
        try { await MustFail("rogue CA", tls with { CaFile = rogueFile }); }
        finally { File.Delete(rogueFile); }
        await MustFail("OS store (dev CA not installed)", tls with { CaFile = null });
    }

    private static async Task<GameClient> NewClient(FakeGameServer srv, TlsSettings tls, Action<ConnectionOptions>? tweak = null)
    {
        var o = Opt(srv.Port, tls);
        tweak?.Invoke(o);
        var c = new GameClient(new GameClientOptions
        {
            Connection = o, BackoffInitial = TimeSpan.FromMilliseconds(100), BackoffMax = TimeSpan.FromMilliseconds(500),
        }, "sc");
        await c.ConnectAsync();
        return c;
    }

    private static async Task ClientBasics(FakeGameServer srv, TlsSettings tls)
    {
        await using var c = await NewClient(srv, tls);
        Assert(c.DevMode && c.Hello?.Long("pingIntervalMs") == 300, "hello");
        var login = await c.LoginAsync("fake", "pw123456");
        Assert(login.Ok && c.ResumeToken?.Length == 64 && c.UserId == 7, "login state");
        var echo = await c.CallAsync("echo", new { a = 1, s = "x" });
        Assert(echo.Long("echo.a") == 1 && echo.Str("echo.op") == "echo" && echo.Long("echo.rid") == echo.Long("rid"), "echo/rid correlation");
        // Concurrent requests correlate correctly.
        var tasks = Enumerable.Range(0, 50).Select(i => c.CallAsync("echo", new { i })).ToArray();
        await Task.WhenAll(tasks);
        for (int i = 0; i < 50; i++) Assert(tasks[i].Result.Long("echo.i") == i, $"concurrent echo {i}");
        var err = await c.RequestAsync("nope");
        Assert(!err.Ok && err.Err == "UNKNOWN_OP", "error response");
        bool threw = false;
        try { await c.CallAsync("nope"); } catch (GameErrorException ge) { threw = ge.Err == "UNKNOWN_OP"; }
        Assert(threw, "CallAsync throws GameErrorException");
        threw = false;
        try { await c.RequestAsync("slow", null, TimeSpan.FromMilliseconds(300)); } catch (TimeoutException) { threw = true; }
        Assert(threw, "request timeout");
        var enter = await c.EnterCityAsync("city_b");
        Assert(enter.Ok && c.CityId == "city_b" && c.PlayerId == 5 && c.X == 200 && c.Players.ContainsKey(9), "enterCity state");
    }

    private static async Task PingChecks(FakeGameServer srv, TlsSettings tls)
    {
        await using var c = await NewClient(srv, tls);
        var sess = srv.Last!;
        await c.WaitForAsync(() => Interlocked.Read(ref sess.PongsOk) >= 3 && c.Rtt.Count >= 3, TimeSpan.FromSeconds(5), "pongs + rtt samples");
        Assert(Interlocked.Read(ref sess.PongsBad) == 0, "PONG echoes exact PING payload");
        var r = c.Rtt.Summary();
        Assert(r.Max < 500 && r.Min >= 0, $"local RTT sane: {r}");
    }

    private static async Task MoveCoalescing(FakeGameServer srv, TlsSettings tls)
    {
        await using var c = await NewClient(srv, tls);
        var sess = srv.Last!;
        var sw = Stopwatch.StartNew();
        int queued = 0;
        while (sw.ElapsedMilliseconds < 1000)
        {
            c.Move(queued * 0.01f, 0, 0, 0, Anim.Walk);
            queued++;
            await Task.Delay(2);
        }
        c.Move(99, 0, 99, 0, Anim.Idle);
        await Task.Delay(400);
        var moves = sess.Moves.ToArray();
        Assert(moves.Length is >= 8 and <= 13, $"{moves.Length} MOVEs for {queued} inputs in ~1.2 s (expect ≈10 Hz)");
        for (int i = 1; i < moves.Length; i++)
        {
            Assert(moves[i].move.Seq == moves[i - 1].move.Seq + 1, "seq increasing by 1");
            Assert(moves[i].atMs - moves[i - 1].atMs >= 85, $"interval {moves[i].atMs - moves[i - 1].atMs:0} ms < 100 ms");
        }
        Assert(moves[^1].move.X == 99 && moves[^1].move.Anim == 0, "newest input wins");
        int n = moves.Length;
        c.Move(99, 0, 99, 0, Anim.Idle); // unchanged → not sent
        await Task.Delay(300);
        Assert(sess.Moves.Count == n, "unchanged input not re-sent");
    }

    private static async Task SnapshotHandling(FakeGameServer srv, TlsSettings tls)
    {
        await using var c = await NewClient(srv, tls);
        await c.LoginAsync("fake", "pw123456");
        await c.EnterCityAsync("city_b");
        var sess = srv.Last!;
        long mark = c.EventMark;
        await sess.SendJsonAsync(FrameType.Event, new { ev = "spawn", player = new { playerId = 11, userId = 110, nickname = "New", x = 1, y = 0, z = 2 } });
        await c.WaitEventAsync("spawn", null, TimeSpan.FromSeconds(3), mark);
        Assert(c.Players.TryGetValue(11, out var np) && np.Nickname == "New", "spawn tracked");
        await sess.SendAsync(FrameType.Snapshot, Snapshot.Encode(1, 0, new Pose(50, 0, 60, 180),
            new[] { new SnapshotEntry(11, 5, 0, 6, 0, 1, 2), new SnapshotEntry(5, 0, 0, 0, 0, 0, 0) }));
        await c.WaitForAsync(() => c.Counters.Corrections == 1, TimeSpan.FromSeconds(3), "correction");
        Assert(c.X == 50 && c.Z == 60 && c.Yaw == 180, "client snapped to correction");
        Assert(c.Players[11].X == 5 && c.Players[11].LinkDead, "entry applied (link-dead bit)");
        Assert(!c.Players.ContainsKey(5), "own playerId not tracked as remote");
        await sess.SendJsonAsync(FrameType.Event, new { ev = "despawn", playerId = 11, reason = "left" });
        await c.WaitForAsync(() => !c.Players.ContainsKey(11), TimeSpan.FromSeconds(3), "despawn");
    }

    private static async Task ReconnectResume(FakeGameServer srv, TlsSettings tls)
    {
        await using var c = await NewClient(srv, tls);
        await c.LoginAsync("fake", "pw123456");
        await c.EnterCityAsync("city_b");
        string oldToken = c.ResumeToken!;
        int resumes = srv.ResumeCount;
        int reconnectedEvent = 0;
        c.Reconnected += (_, restored) => Volatile.Write(ref reconnectedEvent, restored ? 1 : 2);
        c.DropConnection();
        await c.WaitForAsync(() => c.Counters.ReconnectSucceeded == 1 && c.IsConnected && Volatile.Read(ref reconnectedEvent) != 0,
            TimeSpan.FromSeconds(10), "reconnect");
        Assert(srv.ResumeCount == resumes + 1, "resume op sent");
        Assert(c.ResumeToken != oldToken && c.ResumeToken!.Length == 64, "token rotated");
        Assert(c.CityId == "city_b" && c.FacilityId == "b_photo" && c.X == 210 && c.Players.ContainsKey(9), "state applied from resume");
        Assert(reconnectedEvent == 1 && c.Counters.ReconnectRestored == 1, "Reconnected(restored=true) raised");
        var e = await c.CallAsync("echo", new { after = true });
        Assert(e.Bool("echo.after") == true, "requests work after reconnect");
    }

    private static async Task LinkDead(FakeGameServer srv, TlsSettings tls)
    {
        await using var c = await NewClient(srv, tls, o => o.LinkDeadTimeout = TimeSpan.FromMilliseconds(1500));
        await c.LoginAsync("fake", "pw123456");
        var sess = srv.Last!;
        var sw = Stopwatch.StartNew();
        sess.Silent = true;
        await c.WaitForAsync(() => c.Counters.LinkDeadDetections == 1, TimeSpan.FromSeconds(5), "link-dead detection");
        Assert(sw.ElapsedMilliseconds is >= 1200 and < 3500, $"detected after {sw.ElapsedMilliseconds} ms (timeout 1500)");
        await c.WaitForAsync(() => c.Counters.ReconnectSucceeded == 1 && c.IsConnected, TimeSpan.FromSeconds(10), "reconnect after link-dead");
    }

    // ---------------------------------------------------------------------------------------

    private static void ClusterParsing()
    {
        // Gateway → game-style response
        var err = ClusterProtocol.GatewayToResponse(401, Json.Parse("{\"ok\":false,\"error\":\"INVALID_CREDENTIALS\",\"message\":\"nope\"}"), "");
        var er = new GameResponse("login", err, TimeSpan.Zero);
        Assert(!er.Ok && er.Err == "INVALID_CREDENTIALS" && er.Msg == "nope" && err.Long("httpStatus") == 401, $"gateway error mapping: {Json.Compact(err)}");
        var html = ClusterProtocol.GatewayToResponse(502, null, "<html>bad gateway</html>");
        Assert(html.Bool("ok") == false && html.Str("err") == "HTTP_502" && html.Str("msg")!.Contains("bad gateway"), "non-JSON error mapping");
        var ok = ClusterProtocol.GatewayToResponse(200, Json.Parse("{\"ok\":true,\"userId\":12}"), "");
        Assert(ok.Bool("ok") == true && ok.Long("userId") == 12 && ok.Str("err") == null, "gateway success mapping");
        var okNoFlag = ClusterProtocol.GatewayToResponse(200, Json.Parse("{\"userId\":3}"), "");
        Assert(okNoFlag.Bool("ok") == true, "200 without ok field counts as success");

        // Endpoints / transfer
        var login = Json.Parse("{\"ok\":true,\"userId\":12,\"serverId\":\"gs-02\",\"host\":\"127.0.0.1\",\"port\":7778,\"ticket\":\"vt1.x.y\",\"expiresAtMs\":99}");
        var ep = ClusterProtocol.ParseEndpoint(login);
        Assert(ep is { ServerId: "gs-02", Host: "127.0.0.1", Port: 7778, Ticket: "vt1.x.y", ExpiresAtMs: 99 }, $"login endpoint: {ep}");
        Assert(ClusterProtocol.ParseEndpoint(Json.Parse("{\"serverId\":\"x\",\"host\":\"h\"}")) == null, "endpoint without port → null");
        Assert(ClusterProtocol.ParseEndpoint(Json.Parse("{\"host\":\"h\",\"port\":\"7779\"}"))?.Port == 7779, "string port accepted");
        var tr = ClusterProtocol.ParseTransfer(Json.Parse(
            "{\"rid\":3,\"ok\":true,\"transfer\":{\"serverId\":\"gs-02\",\"host\":\"localhost\",\"port\":7778,\"ticket\":\"t\",\"cityId\":\"city_a\"}}"));
        Assert(tr is { ServerId: "gs-02", Port: 7778, Ticket: "t", CityId: "city_a" }, $"transfer: {tr}");
        Assert(ClusterProtocol.ParseTransfer(Json.Parse("{\"rid\":3,\"ok\":true,\"cityId\":\"city_b\",\"playerId\":4}")) == null, "normal enterCity is not a transfer");

        // join → enterCity result
        var j1 = ClusterProtocol.CityResultFromJoin(Json.Parse("{\"ok\":true,\"rid\":9,\"userId\":1,\"city\":{\"cityId\":\"city_a\",\"playerId\":8,\"players\":[]}}"))!.Value;
        Assert(j1.Bool("ok") == true && j1.Str("cityId") == "city_a" && j1.Long("playerId") == 8 && j1.Long("rid") == null && j1.Long("userId") == null, $"join city: {Json.Compact(j1)}");
        var j2 = ClusterProtocol.CityResultFromJoin(Json.Parse("{\"ok\":true,\"cityError\":{\"code\":\"CITY_FULL\",\"message\":\"full\"}}"))!.Value;
        Assert(j2.Bool("ok") == false && j2.Str("err") == "CITY_FULL" && j2.Str("msg") == "full", $"join cityError: {Json.Compact(j2)}");
        Assert(ClusterProtocol.CityResultFromJoin(Json.Parse("{\"ok\":true,\"city\":null}")) == null, "join without city → null");

        // Tickets (§9.2 format)
        var payload = "{\"uid\":12,\"sid\":\"gs-02\",\"city\":\"city_a\",\"exp\":1700000000000,\"n\":\"0123456789abcdef\",\"r\":\"transfer\"}";
        var ticket = $"vt1.{ClusterProtocol.Base64UrlEncode(Encoding.UTF8.GetBytes(payload))}.{new string('a', 64)}";
        var tp = ClusterProtocol.DecodeTicket(ticket);
        Assert(tp is { Uid: 12, Sid: "gs-02", City: "city_a", Exp: 1700000000000, Reason: "transfer" }, $"ticket decode: {tp}");
        var forged = ClusterProtocol.TamperTicket(ticket);
        var fp = ClusterProtocol.DecodeTicket(forged);
        Assert(forged != ticket && fp != null && fp.Uid != 12 && forged.EndsWith(new string('a', 64), StringComparison.Ordinal), $"tampered ticket keeps signature, changes uid: {fp}");
        Assert(ClusterProtocol.DecodeTicket("garbage") == null && ClusterProtocol.TamperTicket("abc") != "abc", "non-vt1 tickets");
        var bin = new byte[] { 0xfb, 0xff, 0x00, 0x10 };
        Assert(ClusterProtocol.Base64UrlDecode(ClusterProtocol.Base64UrlEncode(bin)).SequenceEqual(bin) && !ClusterProtocol.Base64UrlEncode(bin).Contains('+'), "base64url round trip");

        // Endpoint identity + ForServer (direct and through a proxy)
        Assert(ClusterProtocol.SameEndpoint("localhost", 7777, "127.0.0.1", 7777) && !ClusterProtocol.SameEndpoint("127.0.0.1", 7777, "127.0.0.1", 7778), "SameEndpoint");
        var common = new CommonOptions { Host = "127.0.0.1", Port = 7777, Tls = new TlsSettings { CaFile = "ca.crt" } };
        var direct = common.Direct("d");
        var o2 = direct.ForServer("127.0.0.1", 7778);
        Assert(o2.Port == 7778 && o2.Tls.CaFile == "ca.crt" && direct.Port == 7777, "ForServer (direct) changes port, keeps trust, leaves original");
        var via = new ConnectionOptions { Host = "127.0.0.1", Port = 17777, Tls = new TlsSettings { CaFile = "ca.crt", Sni = "127.0.0.1" },
            TargetHost = "127.0.0.1", TargetPort = 7777, DirectTls = new TlsSettings { CaFile = "ca.crt" } };
        var same = via.ForServer("localhost", 7777);
        Assert(same.Port == 17777 && same.Tls.Sni == "127.0.0.1", "ForServer to the proxied server stays on the proxy");
        var other = via.ForServer("127.0.0.1", 7778);
        Assert(other.Port == 7778 && other.Tls.Sni == null && other.TargetHost == null, "ForServer to another server goes direct with direct TLS");
    }

    private static async Task TransferFlow(System.Security.Cryptography.X509Certificates.X509Certificate2 leaf, TlsSettings tls)
    {
        await using var s1 = new FakeGameServer(leaf) { ServerId = "fake-1" };
        await using var s2 = new FakeGameServer(leaf) { ServerId = "fake-2" };
        s1.Start();
        s2.Start();
        s1.TransferTo["city_x"] = s2;
        await using var c = await NewClient(s1, tls);
        Assert(c.ServerId == "fake-1", "hello serverId");
        await c.LoginAsync("fake", "pw123456");
        var first = c.Connection!;
        long mark = c.EventMark;
        var r = await c.EnterCityAsync("city_x");
        Assert(r.Ok && r.Op == "enterCity" && r.Root.Str("cityId") == "city_x" && r.Root.Long("playerId") == 6, $"transfer result: {Json.Compact(r.Root)}");
        Assert(c.ServerId == "fake-2" && c.CityId == "city_x" && c.PlayerId == 6 && c.X == 50 && c.Players.ContainsKey(12), "state after transfer");
        Assert(c.LastTransfer is { ServerId: "fake-2", CityId: "city_x" } && c.Counters.Transfers == 1 && s2.JoinCount == 1, "transfer bookkeeping");
        Assert(!first.IsOpen && c.IsConnected && !ReferenceEquals(first, c.Connection) && ReferenceEquals(first, c.PreviousConnection), "old connection closed");
        await Task.Delay(200);
        Assert(c.Counters.ConnectionsLost == 0 && c.Counters.ReconnectAttempts == 0, "closing the old connection is not a connection loss");
        await s2.Last!.SendJsonAsync(FrameType.Event, new { ev = "announcement", text = "hi", ts = 1 });
        await c.WaitEventAsync("announcement", e => e.Str("text") == "hi", TimeSpan.FromSeconds(3), mark);
        // Bad ticket → TICKET_INVALID propagated
        var bad = await c.JoinAsync(FakeGameServer.FakeTicket("fake-1", ""));
        Assert(!bad.Ok && bad.Err == "TICKET_INVALID", "join with a ticket for another server");
        // Reconnect goes to the server we were transferred to.
        int r2 = s2.ResumeCount, r1 = s1.ResumeCount;
        c.DropConnection();
        await c.WaitForAsync(() => c.Counters.ReconnectSucceeded == 1 && c.IsConnected, TimeSpan.FromSeconds(10), "reconnect after transfer");
        Assert(s2.ResumeCount == r2 + 1 && s1.ResumeCount == r1 && c.ServerId == "fake-2", "resume sent to the transfer target");
        // Transfers can be disabled: the raw transfer response is returned.
        c.Options.FollowTransfers = false;
        await c.RequestAsync("leaveCity"); // UNKNOWN_OP on the fake server – irrelevant here
        s2.TransferTo["city_y"] = s1;
        var raw = await c.EnterCityAsync("city_y");
        Assert(raw.Ok && ClusterProtocol.ParseTransfer(raw.Root)?.ServerId == "fake-1" && c.ServerId == "fake-2", "FollowTransfers=false returns the transfer");
    }

    private static async Task GatewayFlow(System.Security.Cryptography.X509Certificates.X509Certificate2 leaf, TlsSettings tls)
    {
        await using var s1 = new FakeGameServer(leaf) { ServerId = "fake-1" };
        await using var s2 = new FakeGameServer(leaf) { ServerId = "fake-2" };
        s1.Start();
        s2.Start();
        int resumes = 0;
        var paths = new System.Collections.Concurrent.ConcurrentQueue<string>();
        await using var gw = new FakeMediaServer(leaf)
        {
            JsonHandler = (method, path, body) =>
            {
                paths.Enqueue($"{method} {path}");
                if (path == "/v1/resume") Interlocked.Increment(ref resumes);
                var j = body.Length > 0 ? Json.Parse(body) : default;
                return path switch
                {
                    "/v1/register" => (200, "{\"ok\":true,\"userId\":7}"),
                    "/v1/login" when j.Str("password") != "pw123456" =>
                        (401, "{\"ok\":false,\"error\":\"INVALID_CREDENTIALS\",\"message\":\"wrong\"}"),
                    "/v1/login" => (200, $"{{\"ok\":true,\"userId\":7,\"serverId\":\"fake-2\",\"host\":\"127.0.0.1\",\"port\":{s2.Port}," +
                                         $"\"ticket\":\"{FakeGameServer.FakeTicket("fake-2", j.Str("cityId") ?? "")}\",\"expiresAtMs\":1}}"),
                    "/v1/resume" => (200, $"{{\"ok\":true,\"userId\":7,\"serverId\":\"fake-2\",\"host\":\"localhost\",\"port\":{s2.Port}}}"),
                    _ => (404, "{\"ok\":false,\"error\":\"NOT_FOUND\"}"),
                };
            },
        };
        gw.Start();
        using var gateway = new GatewayClient($"https://127.0.0.1:{gw.Port}", tls);
        var o = Opt(s1.Port, tls);
        await using var c = new GameClient(new GameClientOptions
        {
            Connection = o, Gateway = gateway, BackoffInitial = TimeSpan.FromMilliseconds(100), BackoffMax = TimeSpan.FromMilliseconds(500),
        }, "gw");
        await c.ConnectAsync();
        Assert(c.ServerId == "fake-1", "first hop");
        var reg = await c.RegisterAsync("fake", "pw123456", "Fake");
        Assert(reg.Ok && reg.Root.Long("userId") == 7 && !s1.Last!.Ops.Contains("register"), "register goes to the gateway");
        var bad = await c.LoginAsync("fake", "wrong-pass");
        Assert(!bad.Ok && bad.Err == "INVALID_CREDENTIALS" && bad.Root.Long("httpStatus") == 401 && c.ServerId == "fake-1", "gateway login error");
        var login = await c.LoginAsync("fake", "pw123456");
        Assert(login.Ok && login.Op == "join" && c.ServerId == "fake-2" && c.UserId == 7 && c.ResumeToken?.Length == 64 && c.LastJoin != null && c.LastLogin != null,
            $"login → join on fake-2: {login}");
        Assert(c.Counters.ServerSwitches == 1 && s2.JoinCount == 1 && c.Username == "fake", "switched once");
        // Second login with a city: already authenticated → fresh connection to the same server, city entered by join.
        var withCity = await c.LoginViaGatewayAsync("fake", "pw123456", "city_b");
        Assert(withCity.Ok && c.CityId == "city_b" && c.PlayerId == 6 && c.Counters.ServerSwitches == 2, "login with cityId enters the city");
        // Reconnect asks the gateway where to resume.
        c.DropConnection();
        await c.WaitForAsync(() => c.Counters.ReconnectSucceeded == 1 && c.IsConnected, TimeSpan.FromSeconds(10), "reconnect via gateway");
        Assert(Volatile.Read(ref resumes) >= 1 && c.LastGatewayResume?.Ok == true && s2.ResumeCount == 1 && c.ServerId == "fake-2", "reconnect used /v1/resume");
        Assert(paths.Contains("POST /v1/register") && paths.Contains("POST /v1/login") && paths.Contains("POST /v1/resume"), "gateway paths");
        var health = await gateway.HealthAsync();
        Assert(health.Status == 404 && !health.Ok && health.Error == "NOT_FOUND", "gateway GET error mapping");
    }

    private static async Task<(TcpListener l, Task t)> EchoServer(CancellationToken ct)
    {
        var l = new TcpListener(IPAddress.Loopback, 0);
        l.Start();
        var t = Task.Run(async () =>
        {
            while (!ct.IsCancellationRequested)
            {
                Socket s;
                try { s = await l.AcceptSocketAsync(ct); } catch { return; }
                _ = Task.Run(async () =>
                {
                    var buf = new byte[65536];
                    try
                    {
                        while (true)
                        {
                            int n = await s.ReceiveAsync(buf, SocketFlags.None);
                            if (n == 0) break;
                            await s.SendAsync(buf.AsMemory(0, n), SocketFlags.None);
                        }
                    }
                    catch { /* ignore */ }
                    finally { s.Dispose(); }
                });
            }
        });
        await Task.Yield();
        return (l, t);
    }

    private static async Task<NetSimProxy> Proxy(int target, NetProfile p)
    {
        var px = new NetSimProxy(new NetSimOptions { TargetHost = "127.0.0.1", TargetPort = target, Profile = p, Seed = 42, Interruptions = false });
        px.Start();
        await Task.Yield();
        return px;
    }

    private static async Task<Socket> Dial(int port)
    {
        var s = new Socket(SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
        await s.ConnectAsync(IPAddress.Loopback, port);
        return s;
    }

    private static async Task ReadExactly(Socket s, byte[] buf, TimeSpan timeout)
    {
        using var cts = new CancellationTokenSource(timeout);
        int got = 0;
        while (got < buf.Length)
        {
            int n = await s.ReceiveAsync(buf.AsMemory(got), SocketFlags.None, cts.Token);
            if (n == 0) throw new EndOfStreamException($"EOF after {got}/{buf.Length}");
            got += n;
        }
    }

    private static async Task NetSimLatency()
    {
        using var cts = new CancellationTokenSource();
        var (l, _) = await EchoServer(cts.Token);
        await using var px = await Proxy(((IPEndPoint)l.LocalEndpoint).Port, new NetProfile("t", 0, 0, 200, 0, 0, 0, 0));
        using var s = await Dial(px.LocalPort);
        var buf = new byte[1];
        var samples = new List<double>();
        for (int i = 0; i < 5; i++)
        {
            var sw = Stopwatch.StartNew();
            await s.SendAsync(new byte[] { (byte)i }, SocketFlags.None);
            await ReadExactly(s, buf, TimeSpan.FromSeconds(3));
            samples.Add(sw.Elapsed.TotalMilliseconds);
            Assert(buf[0] == i, "echo byte");
        }
        cts.Cancel();
        l.Stop();
        Assert(samples.All(x => x is >= 190 and < 320), $"RTTs {string.Join(",", samples.Select(x => x.ToString("0")))} ms (expect ≈200)");
    }

    private static async Task NetSimBandwidth()
    {
        using var cts = new CancellationTokenSource();
        var (l, _) = await EchoServer(cts.Token);
        await using var px = await Proxy(((IPEndPoint)l.LocalEndpoint).Port, new NetProfile("t", 0, 512, 0, 0, 0, 0, 0));
        using var s = await Dial(px.LocalPort);
        var data = RandomNumberGenerator.GetBytes(64_000);
        var sw = Stopwatch.StartNew();
        var send = s.SendAsync(data, SocketFlags.None);
        var back = new byte[data.Length];
        await ReadExactly(s, back, TimeSpan.FromSeconds(10));
        await send;
        double secs = sw.Elapsed.TotalSeconds;
        cts.Cancel();
        l.Stop();
        Assert(back.AsSpan().SequenceEqual(data), "data intact");
        Assert(secs is >= 0.85 and < 1.6, $"64 kB at 512 kbps took {secs:0.00} s (expect ≈1.0)");
    }

    private static async Task NetSimIntegrity()
    {
        using var cts = new CancellationTokenSource();
        var (l, _) = await EchoServer(cts.Token);
        var prof = NetProfile.Poor with { DownKbps = 0, UpKbps = 0, RttMs = 40, JitterMs = 30, LossPercent = 5 };
        await using var px = await Proxy(((IPEndPoint)l.LocalEndpoint).Port, prof);
        using var s = await Dial(px.LocalPort);
        var data = RandomNumberGenerator.GetBytes(300_000);
        var send = Task.Run(async () =>
        {
            for (int off = 0; off < data.Length; off += 7000)
                await s.SendAsync(data.AsMemory(off, Math.Min(7000, data.Length - off)), SocketFlags.None);
        });
        var back = new byte[data.Length];
        await ReadExactly(s, back, TimeSpan.FromSeconds(30));
        await send;
        cts.Cancel();
        l.Stop();
        Assert(back.AsSpan().SequenceEqual(data), "byte order/integrity preserved");
        Assert(px.Stats.LossEventsUp + px.Stats.LossEventsDown > 0, "loss emulation triggered");
    }

    private static async Task NetSimStallDrop()
    {
        using var cts = new CancellationTokenSource();
        var (l, _) = await EchoServer(cts.Token);
        await using var px = await Proxy(((IPEndPoint)l.LocalEndpoint).Port, NetProfile.None);
        using var s = await Dial(px.LocalPort);
        px.SetStalled(true);
        await s.SendAsync(new byte[] { 1, 2, 3 }, SocketFlags.None);
        var buf = new byte[3];
        var read = ReadExactly(s, buf, TimeSpan.FromSeconds(5));
        await Task.Delay(500);
        Assert(!read.IsCompleted, "no data while stalled");
        px.SetStalled(false);
        await read;
        Assert(buf[2] == 3, "data after stall");
        px.DropAll();
        bool closed = false;
        try
        {
            using var t = new CancellationTokenSource(3000);
            int n = await s.ReceiveAsync(new byte[1], SocketFlags.None, t.Token);
            closed = n == 0;
        }
        catch (SocketException) { closed = true; }
        Assert(closed, "dropped connection is closed/reset");
        cts.Cancel();
        l.Stop();
    }

    private static async Task NetSimTls(FakeGameServer srv, TlsSettings tls)
    {
        await using var px = await Proxy(srv.Port, NetProfile.Poor with { LossPercent = 0 });
        var o = Opt(px.LocalPort, tls with { Sni = "127.0.0.1" });
        o.ConnectTimeout = TimeSpan.FromSeconds(15);
        await using var c = new GameClient(new GameClientOptions { Connection = o }, "via");
        await c.ConnectAsync();
        await c.WaitForAsync(() => c.Rtt.Count >= 2, TimeSpan.FromSeconds(10), "rtt samples via proxy");
        var r = c.Rtt.Summary();
        Assert(r.Min >= 280 && r.Max < 1500, $"RTT through 'poor' proxy: {r}");
    }
}
