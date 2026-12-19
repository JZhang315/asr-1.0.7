using System.Net;
using System.Text;
using System.Text.Json;
using VirtualCity.TestClient.Cli;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

/// <summary>Photo studio v2 (PROTOCOL.md §5.9, §7.4b, §7.5 photoModerate, §8 media service).</summary>
public static partial class AcceptanceTests
{
    private const string PhotoFacility = "b_photo";

    private sealed record TakenPhoto(long PhotoId, string UploadUrl, long MaxBytes, JsonElement Response);

    private static HttpsClient Media(TestContext ctx) =>
        new(ctx.Settings.Common.Tls with { Sni = null }, ctx.Settings.Common.MediaUrl);

    private static AdminApi? OptionalAdmin(TestContext ctx) =>
        ctx.Settings.AdminUrl != null && ctx.Settings.AdminToken != null
            ? new AdminApi(ctx.Settings.AdminUrl, ctx.Settings.Common.Tls with { Sni = null }) : null;

    /// <summary>takePhoto (no imageBase64) and validate the Upload object.</summary>
    private static async Task<TakenPhoto> TakePhotoAsync(TestContext ctx, GameClient c, string title, bool exhibit,
        string category = "portrait")
    {
        var r = Check.Ok(await c.RequestAsync("takePhoto",
            new { facilityId = PhotoFacility, title, category, exhibit }, null, ctx.Ct), $"{c.Name}: takePhoto");
        long id = Check.NotNull(r.Long("photo.photoId"), "takePhoto photo.photoId");
        Check.Equal("uploading", r.Str("photo.status"), "takePhoto photo.status");
        string url = Check.NotNull(r.Str("upload.url"), "takePhoto upload.url");
        Check.That(url.StartsWith("https://", StringComparison.Ordinal), $"upload.url is not https: {url}");
        Check.That(HttpsClient.QueryValue(url, "sig") != null && HttpsClient.QueryValue(url, "exp") != null,
            $"upload.url lacks exp/sig query parameters: {url}");
        ctx.Soft(r.Str("upload.method") == "PUT", $"upload.method = {r.Str("upload.method")} (expected PUT)");
        long maxBytes = r.Long("upload.maxBytes") ?? 0;
        ctx.Soft(maxBytes > 0, "upload.maxBytes missing");
        var types = r.Arr("upload.contentTypes").Select(t => t.GetString()).ToList();
        ctx.Soft(types.Contains(Images.JpegType) && types.Contains(Images.PngType), $"upload.contentTypes = [{string.Join(",", types)}]");
        long exp = r.Long("upload.expiresAtMs") ?? 0;
        ctx.Soft(exp > DateTimeOffset.UtcNow.ToUnixTimeMilliseconds(), $"upload.expiresAtMs {exp} is not in the future");
        ctx.Soft(!r.Has("imageBase64") && !r.Has("photo.imageBase64"), "takePhoto response still carries imageBase64");
        return new TakenPhoto(id, url, maxBytes > 0 ? maxBytes : 2 * 1024 * 1024, r);
    }

    private static async Task<HttpResult> PutImageAsync(TestContext ctx, HttpsClient m, string url, byte[] body, string? type,
        string what, Action<HttpRequestMessage>? configure = null)
    {
        try
        {
            var content = new ByteArrayContent(body);
            if (type != null) content.Headers.ContentType = new System.Net.Http.Headers.MediaTypeHeaderValue(type);
            var r = await m.SendAsync(HttpMethod.Put, url, content, null, ctx.Ct, configure);
            if (ctx.Settings.Common.Verbose) Out.Dim($"    PUT {what}: {r.Brief()}");
            return r;
        }
        catch (HttpRequestException ex)
        {
            throw new CheckFailedException($"{what}: PUT {m.Resolve(url).GetLeftPart(UriPartial.Authority)} failed: {Flatten(ex)}");
        }
    }

    /// <summary>
    /// Negative-case PUT: sends <c>Expect: 100-continue</c> so the server can refuse after the headers without the client
    /// still pushing the body into a closed connection (which surfaces as a reset instead of the HTTP status).
    /// </summary>
    private static Task<HttpResult> PutRejectAsync(TestContext ctx, HttpsClient m, string url, byte[] body, string? type, string what) =>
        PutImageAsync(ctx, m, url, body, type, what, r => r.Headers.ExpectContinue = true);

    private static async Task<HttpResult> GetUrlAsync(TestContext ctx, HttpsClient m, string url, string what, string? bearer = null)
    {
        try
        {
            var r = await m.GetAsync(url, bearer, ctx.Ct);
            if (ctx.Settings.Common.Verbose) Out.Dim($"    GET {what}: {r.Brief()}");
            return r;
        }
        catch (HttpRequestException ex)
        {
            throw new CheckFailedException($"{what}: GET {m.Resolve(url).GetLeftPart(UriPartial.Authority)} failed: {Flatten(ex)}");
        }
    }

    private static string Flatten(Exception ex)
    {
        var parts = new List<string>();
        for (Exception? e = ex; e != null; e = e.InnerException) parts.Add(e.Message);
        return string.Join(" → ", parts.Distinct());
    }

    private static void ExpectHttp(HttpResult r, string what, params int[] codes)
    {
        if (Array.IndexOf(codes, r.Code) < 0)
            throw new CheckFailedException($"{what}: expected HTTP {string.Join("/", codes)}, got {r.Brief(160)}");
    }

    /// <summary>Polls the owner's getPhoto until the photo left uploading/processing and has its URLs.</summary>
    private static async Task<JsonElement> WaitProcessedAsync(TestContext ctx, GameClient owner, long photoId, TimeSpan? timeout = null)
    {
        var until = DateTime.UtcNow + (timeout ?? TimeSpan.FromSeconds(15));
        JsonElement last;
        while (true)
        {
            last = Check.Ok(await owner.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), $"{owner.Name}: getPhoto {photoId}");
            var st = last.Str("photo.status");
            bool done = st is not ("uploading" or "processing") &&
                        (st is "failed" or "rejected" or "deleted" || (last.Str("photo.thumbUrl") != null && last.Str("photo.imageUrl") != null));
            if (done) return last;
            if (DateTime.UtcNow > until)
                throw new CheckFailedException($"photo {photoId} not processed in time: {Json.Compact(last.Get("photo") ?? last, 300)}");
            await Task.Delay(300, ctx.Ct);
        }
    }

    private static (int w, int h) Fit(int w, int h, int maxSide)
    {
        double s = Math.Min(1.0, (double)maxSide / Math.Max(w, h));
        return ((int)Math.Round(w * s), (int)Math.Round(h * s));
    }

    /// <summary>Downloads a variant and checks: JPEG, ≤ maxSide, no EXIF APP1, no metadata marker, expected size (soft).</summary>
    private static async Task<JpegInfo> CheckVariantAsync(TestContext ctx, HttpsClient m, string url, string what, int maxSide,
        (int w, int h)? expect)
    {
        var r = await GetUrlAsync(ctx, m, url, what);
        ExpectHttp(r, what, 200);
        Check.Equal("image/jpeg", r.ContentType, $"{what}: Content-Type");
        Check.That(r.Body.Length > 4 && r.Body[0] == 0xFF && r.Body[1] == 0xD8, $"{what}: body does not start with FF D8");
        var info = JpegInfo.Parse(r.Body);
        Check.That(info.SofMarker != null && info.Width > 0 && info.Height > 0, $"{what}: no SOF segment ({info})");
        Check.That(Math.Max(info.Width, info.Height) <= maxSide, $"{what}: {info.Width}x{info.Height} exceeds {maxSide} px");
        Check.That(!info.HasExif, $"{what}: output still contains an EXIF APP1 segment (metadata not stripped)");
        Check.That(r.Body.AsSpan().IndexOf(Encoding.ASCII.GetBytes(Images.ExifMakeMarker)) < 0, $"{what}: output contains the EXIF Make marker");
        ctx.Soft(info.HasEoi, $"{what}: JPEG has no EOI ({info.Error})");
        ctx.Soft(r.Header("Cache-Control").Contains("private", StringComparison.OrdinalIgnoreCase),
            $"{what}: Cache-Control = '{r.Header("Cache-Control")}' (expected private, max-age=300)");
        ctx.Soft(r.Header("ETag").Length > 0, $"{what}: no ETag header");
        if (expect is { } e)
            ctx.Soft(Math.Abs(info.Width - e.w) <= 2 && Math.Abs(info.Height - e.h) <= 2,
                $"{what}: {info.Width}x{info.Height}, expected ≈{e.w}x{e.h}");
        return info;
    }

    private static bool Lists(JsonElement listResp, long photoId) => listResp.Arr("photos").Any(p => p.Long("photoId") == photoId);

    // AT-012 Photo studio (v2: HTTPS upload to the media service)
    private static async Task AT012(TestContext ctx)
    {
        using var media = Media(ctx);
        using var api = OptionalAdmin(ctx);
        string? readTok = ctx.Settings.ReadToken ?? ctx.Settings.AdminToken;

        var a = await ctx.NewUserAsync("ph1", "f2", "city_b");
        var b = await ctx.NewUserAsync("ph2", "m3", "city_b");
        Check.ErrAny(await b.RequestAsync("takePhoto", new { facilityId = PhotoFacility, title = "outside", category = "general", exhibit = true }, null, ctx.Ct),
            "takePhoto outside the studio", "NOT_IN_FACILITY", "TOO_FAR");
        await ctx.EnterFacilityAsync(a, PhotoFacility);

        // 1) PNG 1600×1200 → display 1280×960, thumb 320×240
        string title = $"Sunset {ctx.Settings.RunId}";
        var p1 = await TakePhotoAsync(ctx, a, title, exhibit: true);
        long photoId = p1.PhotoId;
        var png = Images.GradientPng(1600, 1200);
        var up = await PutImageAsync(ctx, media, p1.UploadUrl, png, Images.PngType, "upload PNG");
        ExpectHttp(up, "upload PNG 1600x1200", 200);
        string mode = Check.NotNull(up.Json?.Str("status"), $"upload response status ({up.Brief()})");
        Check.That(mode is "pending" or "approved", $"upload response status = {mode} (expected pending|approved)");
        ctx.Soft(up.Json?.Long("photoId") == photoId, $"upload response photoId = {up.Json?.Long("photoId")}");
        ctx.Soft(up.Json?.Long("width") == 1280 && up.Json?.Long("height") == 960,
            $"upload response {up.Json?.Long("width")}x{up.Json?.Long("height")} (expected display size 1280x960)");
        ctx.Note($"PNG {png.Length} B uploaded in {up.Elapsed.TotalMilliseconds:0} ms → {mode} ({(mode == "pending" ? "pre" : "post")}-moderation)");

        var own = await WaitProcessedAsync(ctx, a, photoId);
        Check.Equal(mode, own.Str("photo.status"), "owner getPhoto status after upload");
        Check.Equal(title, own.Str("photo.title"), "photo.title");
        Check.Equal(true, own.Bool("photo.exhibited"), "photo.exhibited");
        var mine = Check.Ok(await a.RequestAsync("listPhotos", new { mine = true, limit = 50 }, null, ctx.Ct), "listPhotos mine");
        Check.That(Lists(mine, photoId), "own photo missing from listPhotos mine:true");
        string thumbUrl = own.Str("photo.thumbUrl")!, imageUrl = own.Str("photo.imageUrl")!;
        await CheckVariantAsync(ctx, media, thumbUrl, "PNG thumb", 320, Fit(1600, 1200, 320));
        await CheckVariantAsync(ctx, media, imageUrl, "PNG display", 1280, Fit(1600, 1200, 1280));

        // 2) JPEG 480×240 with EXIF orientation 6 (+GPS) → output rotated: 240×480 / 160×320, metadata stripped
        var p2 = await TakePhotoAsync(ctx, a, $"Rotated {ctx.Settings.RunId}", exhibit: false, category: "street");
        var jpg = Images.Jpeg(480, 240, exifOrientation: 6, gps: true);
        var up2 = await PutImageAsync(ctx, media, p2.UploadUrl, jpg, Images.JpegType, "upload EXIF JPEG");
        ExpectHttp(up2, "upload JPEG with EXIF orientation 6", 200);
        var own2 = await WaitProcessedAsync(ctx, a, p2.PhotoId);
        Check.Equal(mode, own2.Str("photo.status"), "EXIF JPEG status");
        var t2 = await CheckVariantAsync(ctx, media, own2.Str("photo.thumbUrl")!, "EXIF thumb", 320, (160, 320));
        var d2 = await CheckVariantAsync(ctx, media, own2.Str("photo.imageUrl")!, "EXIF display", 1280, (240, 480));
        Check.That(t2.Width < t2.Height && d2.Width < d2.Height,
            $"EXIF orientation 6 not applied: stored 480x240, got display {d2.Width}x{d2.Height}, thumb {t2.Width}x{t2.Height} (expected portrait)");
        ctx.Soft(own2.Long("photo.width") == 240 && own2.Long("photo.height") == 480,
            $"EXIF photo.width/height = {own2.Long("photo.width")}x{own2.Long("photo.height")} (expected 240x480)");

        // 3) Visibility for other users
        Check.Err(await b.RequestAsync("getPhoto", new { photoId = p2.PhotoId }, null, ctx.Ct), "PHOTO_NOT_FOUND", "B getPhoto of A's non-exhibited photo");
        bool approved = mode == "approved";
        if (!approved)
        {
            Check.Err(await b.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), "PHOTO_NOT_FOUND", "B getPhoto of A's pending photo");
            var bl = Check.Ok(await b.RequestAsync("listPhotos", new { facilityId = PhotoFacility, sort = "new", limit = 50 }, null, ctx.Ct), "B listPhotos");
            Check.That(!Lists(bl, photoId), "A's pending photo is visible in B's listPhotos");
            Check.Err(await b.RequestAsync("ratePhoto", new { photoId, stars = 4 }, null, ctx.Ct), "PHOTO_NOT_FOUND", "B rates A's pending photo");
        }

        // 4) Moderation (admin API)
        if (api != null)
        {
            var queue = approved ? "moderation" : "pending";
            var (qs, qbody) = await api.SendAsync(HttpMethod.Get, $"/api/v1/photos?queue={queue}&limit=50", readTok, null, ctx.Ct);
            Check.Equal(HttpStatusCode.OK, qs, $"GET /api/v1/photos?queue={queue} ({(ctx.Settings.ReadToken != null ? "read" : "admin")} token)");
            var entry = qbody?.Arr("photos").FirstOrDefault(p => p.Long("photoId") == photoId);
            Check.That(entry is { ValueKind: JsonValueKind.Object }, $"photo {photoId} not in queue={queue}");
            var en = entry!.Value;
            ctx.Soft(en.Str("status") == mode, $"queue entry status {en.Str("status")}");
            ctx.Soft(en.Long("userId") == a.UserId, $"queue entry userId {en.Long("userId")}");
            ctx.Soft(qbody?.Has("counts") == true, "photos queue response lacks counts");
            if (approved) ctx.Soft(en.Bool("reviewed") == false, "post-moderation photo should be reviewed=false");
            if (en.Str("thumbUrl") is { } adminThumb)
            {
                var at = await GetUrlAsync(ctx, media, adminThumb, "admin thumbUrl");
                ctx.Soft(at.Code == 200 && at.ContentType == "image/jpeg", $"admin queue thumbUrl → {at.Brief(100)}");
            }
            else ctx.Note("WARN queue entry has no thumbUrl");

            if (ctx.Settings.ReadToken is { } rt)
            {
                var (rs, _) = await api.SendAsync(HttpMethod.Post, "/api/v1/admin/photoModerate", rt, new { photoId, decision = "approve" }, ctx.Ct);
                Check.That(rs is HttpStatusCode.Forbidden or HttpStatusCode.Unauthorized, $"photoModerate with READ token → {(int)rs} (expected 403)");
            }
            if (!approved)
            {
                long mark = a.EventMark;
                var (ms, mbody) = await api.SendAsync(HttpMethod.Post, "/api/v1/admin/photoModerate", ctx.Settings.AdminToken,
                    new { photoId, decision = "approve" }, ctx.Ct);
                Check.Equal(HttpStatusCode.OK, ms, "POST /api/v1/admin/photoModerate approve");
                Check.Equal(true, mbody?.Bool("ok"), "photoModerate ok");
                var ev = await a.WaitEventAsync("photoStatus", e => e.Long("photoId") == photoId, ctx.EventTimeout, mark, ctx.Ct);
                Check.Equal("approved", ev.Str("status"), "photoStatus.status");
                approved = true;
            }
        }
        else if (!approved)
        {
            ctx.Note("WARN moderation/rating/report part NOT RUN: server is in pre-moderation mode and no --admin-url/--admin-token was given");
        }

        if (approved)
        {
            var bg = Check.Ok(await b.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), "B getPhoto of approved photo");
            Check.Equal("approved", bg.Str("photo.status"), "B sees status");
            var bl = Check.Ok(await b.RequestAsync("listPhotos", new { facilityId = PhotoFacility, sort = "new", limit = 50 }, null, ctx.Ct), "B listPhotos");
            Check.That(Lists(bl, photoId), "approved exhibited photo not in B's listPhotos(new)");
            if (bg.Str("photo.thumbUrl") is { } bThumb)
                await CheckVariantAsync(ctx, media, bThumb, "B thumb", 320, null);
            else throw new CheckFailedException("B getPhoto: approved photo has no thumbUrl");

            // exhibit toggle
            var ex0 = Check.Ok(await a.RequestAsync("setPhotoExhibit", new { photoId, exhibit = false }, null, ctx.Ct), "setPhotoExhibit false");
            ctx.Soft(ex0.Bool("photo.exhibited") == false, "setPhotoExhibit response photo.exhibited");
            Check.Err(await b.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), "PHOTO_NOT_FOUND", "B getPhoto of un-exhibited photo");
            Check.ErrAny(await b.RequestAsync("setPhotoExhibit", new { photoId, exhibit = true }, null, ctx.Ct), "B setPhotoExhibit on A's photo",
                "NOT_AUTHORIZED", "PHOTO_NOT_FOUND");
            Check.Ok(await a.RequestAsync("setPhotoExhibit", new { photoId, exhibit = true }, null, ctx.Ct), "setPhotoExhibit true");

            // rating + feedback
            var rate = Check.Ok(await b.RequestAsync("ratePhoto", new { photoId, stars = 4 }, null, ctx.Ct), "B ratePhoto 4");
            Check.Near(4, rate.Num("avgRating") ?? 0, 0.001, "avgRating");
            Check.Equal(1L, rate.Long("ratingCount") ?? 0, "ratingCount");
            var rerate = Check.Ok(await b.RequestAsync("ratePhoto", new { photoId, stars = 2 }, null, ctx.Ct), "B re-rate 2");
            Check.Equal(1L, rerate.Long("ratingCount") ?? 0, "ratingCount after re-rating (replaces)");
            Check.Near(2, rerate.Num("avgRating") ?? 0, 0.001, "avgRating after re-rating");
            Check.Err(await a.RequestAsync("ratePhoto", new { photoId, stars = 5 }, null, ctx.Ct), "CANNOT_RATE_OWN", "A rates own photo");
            string fb = $"Nice light! {Guid.NewGuid():N}";
            Check.Ok(await b.RequestAsync("photoFeedback", new { photoId, text = fb }, null, ctx.Ct), "B photoFeedback");
            var gp = Check.Ok(await a.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), "A getPhoto");
            Check.That(gp.Arr("feedback").Any(f => f.Str("text") == fb && f.Long("userId") == b.UserId), "feedback not returned by getPhoto");
            Check.Equal(1L, gp.Long("photo.feedbackCount") ?? 0, "photo.feedbackCount");
            Check.Near(2, gp.Num("photo.avgRating") ?? 0, 0.001, "photo.avgRating");

            // report → moderation queue
            var rep = Check.Ok(await b.RequestAsync("reportPhoto", new { photoId, reason = "test report: offensive?" }, null, ctx.Ct), "B reportPhoto");
            Check.That(rep.Has("reportId"), "reportPhoto lacks reportId");
            if (api != null)
            {
                var (rs, rbody) = await api.SendAsync(HttpMethod.Get, "/api/v1/photos?queue=reported&limit=50", readTok, null, ctx.Ct);
                Check.Equal(HttpStatusCode.OK, rs, "GET /api/v1/photos?queue=reported");
                var re = rbody?.Arr("photos").FirstOrDefault(p => p.Long("photoId") == photoId);
                Check.That(re is { ValueKind: JsonValueKind.Object }, $"reported photo {photoId} not in queue=reported");
                ctx.Soft((re!.Value.Long("reportCount") ?? 0) >= 1, $"reportCount = {re.Value.Long("reportCount")}");
                ctx.Soft(re.Value.Arr("reports").Any(r => r.Long("reporterId") == b.UserId), "reports[] lacks B as reporter");
            }
            else ctx.Note("reportPhoto OK; queue=reported not checked (no --admin-url/--admin-token)");
        }

        // 5) delete
        Check.ErrAny(await b.RequestAsync("deletePhoto", new { photoId }, null, ctx.Ct), "B deletePhoto on A's photo", "NOT_AUTHORIZED", "PHOTO_NOT_FOUND");
        Check.Ok(await a.RequestAsync("deletePhoto", new { photoId }, null, ctx.Ct), "A deletePhoto");
        Check.Err(await b.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), "PHOTO_NOT_FOUND", "B getPhoto after delete");
        var bl2 = Check.Ok(await b.RequestAsync("listPhotos", new { facilityId = PhotoFacility, sort = "new", limit = 50 }, null, ctx.Ct), "B listPhotos after delete");
        Check.That(!Lists(bl2, photoId), "deleted photo still in B's listPhotos");
        var mine2 = Check.Ok(await a.RequestAsync("listPhotos", new { mine = true, limit = 50 }, null, ctx.Ct), "A listPhotos mine after delete");
        Check.That(!Lists(mine2, photoId), "deleted photo still in A's listPhotos mine:true");
        Check.That(Lists(mine2, p2.PhotoId), "A's other (non-exhibited) photo missing from listPhotos mine:true");
        Check.Err(await a.RequestAsync("getPhoto", new { photoId }, null, ctx.Ct), "PHOTO_NOT_FOUND", "owner getPhoto after delete");
        var old = await GetUrlAsync(ctx, media, imageUrl, "display URL after delete");
        ctx.Note($"previously issued display URL after deletePhoto → HTTP {old.Code} (spec: file purged after retention; URL behaviour unspecified)");
        Check.Err(await b.RequestAsync("ratePhoto", new { photoId = 999_999_999L, stars = 3 }, null, ctx.Ct), "PHOTO_NOT_FOUND", "rate unknown photo");
        if (api != null)
        {
            var (qs, qb) = await api.SendAsync(HttpMethod.Get, "/api/v1/photos?queue=all&limit=50", readTok, null, ctx.Ct);
            if (qs == HttpStatusCode.OK && qb?.Arr("photos").FirstOrDefault(p => p.Long("photoId") == photoId) is { ValueKind: JsonValueKind.Object } d)
                ctx.Soft(d.Str("status") == "deleted", $"queue=all status after delete = {d.Str("status")}");
        }
        Check.Ok(await a.RequestAsync("deletePhoto", new { photoId = p2.PhotoId }, null, ctx.Ct), "A deletePhoto (EXIF photo cleanup)");
    }

    /// <summary>HttpContent without a known length → sent with Transfer-Encoding: chunked.</summary>
    private sealed class ChunkedContent : HttpContent
    {
        private readonly byte[] _data;
        public ChunkedContent(byte[] data, string type)
        {
            _data = data;
            Headers.ContentType = new System.Net.Http.Headers.MediaTypeHeaderValue(type);
        }

        protected override Task SerializeToStreamAsync(Stream stream, TransportContext? context) => stream.WriteAsync(_data).AsTask();

        protected override bool TryComputeLength(out long length)
        {
            length = -1;
            return false;
        }
    }

    // AT-012b Media upload security (no admin token needed)
    private static async Task AT012b(TestContext ctx)
    {
        using var media = Media(ctx);
        var u = await ctx.NewUserAsync("msec", "m2", "city_b");
        await ctx.EnterFacilityAsync(u, PhotoFacility);
        var small = Images.GradientPng(320, 240, seed: 3);
        var created = new List<long>();
        try
        {
            // --- photo 1: signature checks, then a valid upload, then 409
            var p1 = await TakePhotoAsync(ctx, u, $"sec1 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p1.PhotoId);
            string url = p1.UploadUrl;
            string sig = HttpsClient.QueryValue(url, "sig")!;
            long exp = long.Parse(HttpsClient.QueryValue(url, "exp")!, System.Globalization.CultureInfo.InvariantCulture);
            long now = HttpsClient.NowSec;
            ctx.Soft(exp > now && exp < now + 24 * 3600, $"upload exp {exp} is not within (now, now+24h] (now {now})");
            string flipped = sig[..^1] + (sig[^1] == '0' ? '1' : '0');
            ExpectHttp(await PutRejectAsync(ctx, media, HttpsClient.WithQuery(url, "sig", flipped), small, Images.PngType, "tampered sig"),
                "PUT with tampered sig", 401);
            ExpectHttp(await PutRejectAsync(ctx, media, HttpsClient.WithQuery(url, "exp", HttpsClient.Inv(now - 60)), small, Images.PngType, "expired"),
                "PUT with exp in the past (sig not re-computed)", 401);
            ExpectHttp(await PutRejectAsync(ctx, media, HttpsClient.WithQuery(url, "exp", HttpsClient.Inv(exp + 3600)), small, Images.PngType, "extended exp"),
                "PUT with extended exp (sig not re-computed)", 401);
            if (HttpsClient.QueryValue(url, "uid") is { } uid && long.TryParse(uid, out long uidN))
                ExpectHttp(await PutRejectAsync(ctx, media, HttpsClient.WithQuery(url, "uid", HttpsClient.Inv(uidN + 1)), small, Images.PngType, "other uid"),
                    "PUT with altered uid", 401);
            else ctx.Note("WARN upload URL has no numeric uid parameter");
            ExpectHttp(await PutRejectAsync(ctx, media, HttpsClient.WithQuery(url, "sig", null), small, Images.PngType, "no sig"),
                "PUT without sig", 401, 400);
            var otherPath = HttpsClient.WithPath(url, $"/v1/photos/{p1.PhotoId + 1_000_000}");
            ExpectHttp(await PutRejectAsync(ctx, media, otherPath, small, Images.PngType, "other photoId"),
                "PUT with the signature of another photoId", 401, 404);

            // Same rejection WITHOUT Expect: 100-continue (how a naive client uploads): is the 401 still delivered?
            try
            {
                var naive = await media.PutAsync(HttpsClient.WithQuery(url, "sig", flipped), small, Images.PngType, ctx.Ct);
                ctx.Soft(naive.Code == 401, $"tampered sig without Expect → {naive.Brief(100)}");
            }
            catch (HttpRequestException ex)
            {
                ctx.Note($"WARN PUT {small.Length} B with bad sig and no 'Expect: 100-continue' → transport error instead of 401 " +
                         $"({Flatten(ex)}): the server answers after the headers and closes without draining the body");
            }

            var ok = await PutImageAsync(ctx, media, url, small, Images.PngType, "valid upload");
            ExpectHttp(ok, "valid PUT after rejected attempts", 200);
            ExpectHttp(await PutRejectAsync(ctx, media, url, small, Images.PngType, "second PUT"), "second PUT to the same URL", 409);

            // downloads
            var ph = await WaitProcessedAsync(ctx, u, p1.PhotoId);
            string thumb = Check.NotNull(ph.Str("photo.thumbUrl"), "photo.thumbUrl");
            string disp = Check.NotNull(ph.Str("photo.imageUrl"), "photo.imageUrl");
            ExpectHttp(await GetUrlAsync(ctx, media, thumb, "thumb"), "GET thumb", 200);
            ExpectHttp(await GetUrlAsync(ctx, media, disp, "display"), "GET display", 200);
            string thumbPath = new Uri(thumb).AbsolutePath;
            Check.That(thumbPath.EndsWith("/thumb", StringComparison.Ordinal), $"thumbUrl path {thumbPath} does not end with /thumb");
            string basePath = thumbPath[..^"/thumb".Length];
            ExpectHttp(await GetUrlAsync(ctx, media, HttpsClient.WithPath(thumb, basePath + "/display"), "variant swap"),
                "GET display with the thumb signature", 401, 404);
            ExpectHttp(await GetUrlAsync(ctx, media, HttpsClient.WithPath(thumb, basePath + "/original"), "variant original"),
                "GET variant 'original' (must never be served)", 401, 404, 400);
            string dsig = Check.NotNull(HttpsClient.QueryValue(thumb, "sig"), "thumbUrl sig");
            ExpectHttp(await GetUrlAsync(ctx, media, HttpsClient.WithQuery(thumb, "sig", new string('0', dsig.Length)), "bad sig"),
                "GET thumb with bad sig", 401, 404);
            ExpectHttp(await GetUrlAsync(ctx, media, HttpsClient.WithQuery(thumb, "exp", HttpsClient.Inv(HttpsClient.NowSec - 10)), "expired"),
                "GET thumb with exp in the past", 401, 404);
            ExpectHttp(await GetUrlAsync(ctx, media, HttpsClient.WithPath(thumb, $"/v1/photos/{p1.PhotoId + 1_000_000}/thumb"), "other id"),
                "GET another photoId with this signature", 401, 404);

            // health / metrics
            var health = await GetUrlAsync(ctx, media, new UriBuilder(new Uri(url)) { Path = "/v1/health", Query = "" }.Uri.AbsoluteUri, "health");
            ExpectHttp(health, "GET /v1/health", 200);
            ctx.Soft(health.Json?.Bool("ok") == true, $"/v1/health ok != true: {health.Brief(150)}");
            ctx.Note($"media health: storage {health.Json?.Str("storage.type")} ok={health.Json?.Bool("storage.ok")}");
            var metricsUrl = new UriBuilder(new Uri(url)) { Path = "/v1/metrics", Query = "" }.Uri.AbsoluteUri;
            var mNo = await GetUrlAsync(ctx, media, metricsUrl, "metrics without token");
            ctx.Soft(mNo.Code is 401 or 403, $"GET /v1/metrics without token → {mNo.Code} (expected 401/403)");
            if (ctx.Settings.MediaToken is { } mt)
            {
                var mOk = await GetUrlAsync(ctx, media, metricsUrl, "metrics", mt);
                ctx.Soft(mOk.Code == 200 && mOk.Json?.Has("uploads") == true, $"GET /v1/metrics with --media-token → {mOk.Brief(120)}");
                if (mOk.Code == 200) ctx.Note($"media metrics: uploads {Json.Compact(mOk.Json?.Get("uploads") ?? default, 160)}");
            }
            else ctx.Note("/v1/metrics with token not checked (pass --media-token = adminToken of the media config)");

            // --- photo 2: chunked upload without Content-Length → 411 (soft)
            var p2 = await TakePhotoAsync(ctx, u, $"sec2 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p2.PhotoId);
            try
            {
                var ch = await media.SendAsync(HttpMethod.Put, p2.UploadUrl, new ChunkedContent(small, Images.PngType), null, ctx.Ct,
                    r => r.Headers.ExpectContinue = true);
                ctx.Soft(ch.Code == 411, $"chunked PUT without Content-Length → {ch.Brief(120)} (spec lists 411 Length Required)");
            }
            catch (HttpRequestException ex) { ctx.Note($"WARN chunked PUT → transport error {Flatten(ex)} (expected 411)"); }

            // --- photo 4: random bytes → 415
            var p4 = await TakePhotoAsync(ctx, u, $"sec4 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p4.PhotoId);
            var rnd = new byte[4096];
            new Random(42).NextBytes(rnd);
            rnd[0] = 0x00;
            ExpectHttp(await PutRejectAsync(ctx, media, p4.UploadUrl, rnd, Images.JpegType, "random bytes"), "PUT random bytes declared image/jpeg", 415);
            var st4 = Check.Ok(await u.RequestAsync("getPhoto", new { photoId = p4.PhotoId }, null, ctx.Ct), "getPhoto after 415");
            ctx.Soft(st4.Str("photo.status") is "uploading" or "failed", $"status after rejected upload = {st4.Str("photo.status")}");
            Check.That(st4.Str("photo.thumbUrl") == null, "rejected upload has a thumbUrl");
            ctx.Note($"status after a 415 upload: {st4.Str("photo.status")}");

            // --- photo 5: truncated PNG declaring 20000×20000 → 422
            var p5 = await TakePhotoAsync(ctx, u, $"sec5 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p5.PhotoId);
            ExpectHttp(await PutRejectAsync(ctx, media, p5.UploadUrl, Images.TruncatedPng(20000, 20000), Images.PngType, "png bomb"),
                "PUT truncated PNG with IHDR 20000x20000", 422);

            // --- photo 6: truncated JPEG declaring 30000×30000 → 422
            var p6 = await TakePhotoAsync(ctx, u, $"sec6 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p6.PhotoId);
            ExpectHttp(await PutRejectAsync(ctx, media, p6.UploadUrl, Images.TruncatedJpeg(30000, 30000), Images.JpegType, "jpeg bomb"),
                "PUT truncated JPEG with SOF 30000x30000", 422);

            // --- photo 7: complete, valid PNG 9000×16 (> 8000 px per side) → 422
            var p7 = await TakePhotoAsync(ctx, u, $"sec7 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p7.PhotoId);
            var wide = Images.Png(9000, 16, (x, y) => ((byte)(x & 0xFF), (byte)y, 0));
            ExpectHttp(await PutRejectAsync(ctx, media, p7.UploadUrl, wide, Images.PngType, "9000 px wide"),
                $"PUT valid PNG 9000x16 ({wide.Length} B, > 8000 px per side)", 422);

            // --- photo 8: PNG bytes declared as image/jpeg → type detected from bytes → 200 (soft)
            var p8 = await TakePhotoAsync(ctx, u, $"sec8 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p8.PhotoId);
            var mis = await PutImageAsync(ctx, media, p8.UploadUrl, small, Images.JpegType, "type mismatch");
            ctx.Soft(mis.Code == 200, $"PNG body with Content-Type image/jpeg → {mis.Brief(120)} (spec: type detected from the bytes)");

            // --- photo 3 (last, a transport failure here must not hide the other checks): > maxBytes → 413 (Expect: 100-continue so the server can refuse before the body is sent)
            var p3 = await TakePhotoAsync(ctx, u, $"sec3 {ctx.Settings.RunId}", exhibit: false);
            created.Add(p3.PhotoId);
            var big = new byte[Math.Max(p3.MaxBytes, 2 * 1024 * 1024) + 1];
            small.AsSpan(0, 64).CopyTo(big); // PNG signature + IHDR, so a type check alone cannot reject it
            ExpectHttp(await PutRejectAsync(ctx, media, p3.UploadUrl, big, Images.PngType, "too large"),
                $"PUT {big.Length} bytes (> maxBytes {p3.MaxBytes})", 413);
        }
        finally
        {
            foreach (var id in created)
            {
                try { await u.RequestAsync("deletePhoto", new { photoId = id }, TimeSpan.FromSeconds(5)); } catch { /* cleanup */ }
            }
        }
    }
}
