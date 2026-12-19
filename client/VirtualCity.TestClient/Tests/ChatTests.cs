using System.Text.Json;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

// Chat history, receipts, typing and catch-up (docs/ARCHITECTURE.md §6, PROTOCOL.md §5.4).
public static partial class AcceptanceTests
{
    private static string DmConv(long a, long b) => $"dm:{Math.Min(a, b)}:{Math.Max(a, b)}";

    private static Task<GameResponse> PmAsync(GameClient from, long to, string text, string? clientMsgId, TestContext ctx) =>
        from.RequestAsync("chat", new { channel = "private", to, text, clientMsgId }, null, ctx.Ct);

    // CH-001 Private chat: seq, idempotent resend, history paging, conversations list
    private static async Task CH001(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("pmA", "m1", "city_b", World.Plaza);
        var b = await ctx.NewUserAsync("pmB", "f1", "city_b", (World.Plaza.x + 2, World.Plaza.z));
        string conv = DmConv(a.UserId, b.UserId);

        string t1 = $"first {Guid.NewGuid():N}", cid = TestContext.NewKey();
        long mark = b.EventMark;
        var r1 = Check.Ok(await PmAsync(a, b.UserId, t1, cid, ctx), "private chat #1");
        Check.Equal(conv, r1.Str("convId"), "chat response convId");
        Check.Equal(1L, r1.Long("seq") ?? 0, "first message of a new conversation has seq 1");
        Check.That(r1.Long("ts") is > 0, "chat response ts");
        var ev = await b.WaitEventAsync("chat", e => e.Str("text") == t1, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal(conv, ev.Str("convId"), "chat event convId");
        Check.Equal(1L, ev.Long("seq") ?? 0, "chat event seq");

        // Resend with the same clientMsgId (e.g. response lost on 3G) → same seq, not delivered twice
        var r1b = Check.Ok(await PmAsync(a, b.UserId, t1, cid, ctx), "resend with the same clientMsgId");
        Check.Equal(1L, r1b.Long("seq") ?? 0, "resend returns the original seq");
        Check.Equal(true, r1b.Bool("duplicate"), "resend is flagged duplicate");
        Check.Err(await a.RequestAsync("chat", new { channel = "private", to = b.UserId, text = "x", clientMsgId = "bad id!" }, null, ctx.Ct),
            "BAD_REQUEST", "clientMsgId with illegal characters");

        string t2 = $"reply {Guid.NewGuid():N}", t3 = $"third {Guid.NewGuid():N}";
        Check.Equal(2L, Check.Ok(await PmAsync(b, a.UserId, t2, null, ctx), "reply").Long("seq") ?? 0, "reply seq");
        Check.Equal(3L, Check.Ok(await PmAsync(a, b.UserId, t3, TestContext.NewKey(), ctx), "#3").Long("seq") ?? 0, "third seq");
        await b.WaitEventAsync("chat", e => e.Str("text") == t3, ctx.EventTimeout, mark, ctx.Ct);
        await Task.Delay(300, ctx.Ct);
        Check.Equal(1, b.EventsSince(mark, "chat").Count(e => e.Data.Str("text") == t1), "copies of message #1 received by b");

        // History: newest page, older page, afterSeq, channel/to addressing
        var h = Check.Ok(await a.RequestAsync("chatHistory", new { convId = conv, limit = 2 }, null, ctx.Ct), "chatHistory latest");
        Check.Equal("2,3", string.Join(",", h.Arr("messages").Select(m => m.Long("seq"))), "latest page seqs");
        Check.Equal(true, h.Bool("hasMore"), "latest page hasMore");
        Check.Equal(3L, h.Long("lastSeq") ?? 0, "lastSeq");
        Check.Equal(t3, h.Arr("messages").Last().Str("text"), "latest message text");
        var h2 = Check.Ok(await a.RequestAsync("chatHistory", new { convId = conv, beforeSeq = 2, limit = 2 }, null, ctx.Ct), "chatHistory before 2");
        Check.Equal("1", string.Join(",", h2.Arr("messages").Select(m => m.Long("seq"))), "older page seqs");
        Check.Equal(false, h2.Bool("hasMore"), "older page hasMore");
        Check.Equal(a.UserId, h2.Arr("messages").First().Long("fromUserId") ?? 0, "message #1 fromUserId");
        var h3 = Check.Ok(await b.RequestAsync("chatHistory", new { channel = "private", to = a.UserId, afterSeq = 1 }, null, ctx.Ct), "chatHistory by channel/to");
        Check.Equal(conv, h3.Str("convId"), "convId from channel/to");
        Check.Equal("2,3", string.Join(",", h3.Arr("messages").Select(m => m.Long("seq"))), "afterSeq=1 seqs");

        // Access control
        var c = await ctx.NewUserAsync("pmC", "m2", "city_b", World.Plaza);
        Check.Err(await c.RequestAsync("chatHistory", new { convId = conv }, null, ctx.Ct), "FORBIDDEN", "chatHistory of someone else's conversation");
        Check.Err(await c.RequestAsync("chatHistory", new { convId = "dm:9:3" }, null, ctx.Ct), "BAD_REQUEST", "non-canonical conversation id");

        // Conversations list with unread count (b has read nothing; a's messages 1 and 3 are unread)
        var cl = Check.Ok(await b.RequestAsync("conversations", null, null, ctx.Ct), "conversations");
        var entry = cl.Arr("conversations").FirstOrDefault(x => x.Str("convId") == conv);
        Check.That(entry.ValueKind == JsonValueKind.Object, "conversation missing from b's list");
        Check.Equal(a.UserId, entry.Long("peer.userId") ?? 0, "conversation peer");
        Check.Equal(3L, entry.Long("lastSeq") ?? 0, "conversation lastSeq");
        Check.Equal(2L, entry.Long("unread") ?? -1, "unread count");
        Check.Equal(t3, entry.Str("lastMessage.text"), "lastMessage.text");
    }

    // CH-002 Delivered/read receipts and typing indicators (private)
    private static async Task CH002(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("rcA", "m1", "city_b", World.Plaza);
        var b = await ctx.NewUserAsync("rcB", "f1", "city_b", (World.Plaza.x + 2, World.Plaza.z));
        string conv = DmConv(a.UserId, b.UserId);
        var r = Check.Ok(await PmAsync(a, b.UserId, "are you there?", TestContext.NewKey(), ctx), "chat");
        long seq = r.Long("seq") ?? 0;

        long mark = a.EventMark;
        Check.Ok(await b.RequestAsync("chatAck", new { convId = conv, delivered = seq }, null, ctx.Ct), "chatAck delivered");
        var d = await a.WaitEventAsync("chatReceipt", e => e.Str("convId") == conv && (e.Long("delivered") ?? 0) >= seq, TimeSpan.FromSeconds(5), mark, ctx.Ct);
        Check.Equal(b.UserId, d.Long("userId") ?? 0, "chatReceipt.userId (delivered)");
        mark = a.EventMark;
        Check.Ok(await b.RequestAsync("chatAck", new { convId = conv, read = seq }, null, ctx.Ct), "chatAck read");
        await a.WaitEventAsync("chatReceipt", e => e.Str("convId") == conv && (e.Long("read") ?? 0) >= seq, TimeSpan.FromSeconds(5), mark, ctx.Ct);
        var h = Check.Ok(await a.RequestAsync("chatHistory", new { convId = conv }, null, ctx.Ct), "chatHistory after receipts");
        var rb = h.Arr("receipts").FirstOrDefault(x => x.Long("userId") == b.UserId);
        Check.Equal(seq, rb.ValueKind == JsonValueKind.Object ? rb.Long("read") ?? 0 : 0, "history receipts: b read");
        Check.Err(await b.RequestAsync("chatAck", new { convId = conv }, null, ctx.Ct), "BAD_REQUEST", "chatAck without seq");

        // Typing: forwarded, throttled, explicit stop
        mark = a.EventMark;
        Check.Ok(await b.RequestAsync("typing", new { convId = conv }, null, ctx.Ct), "typing");
        var ty = await a.WaitEventAsync("typing", e => e.Str("convId") == conv, ctx.EventTimeout, mark, ctx.Ct);
        Check.Equal(b.UserId, ty.Long("userId") ?? 0, "typing.userId");
        Check.Equal(true, ty.Bool("on"), "typing.on");
        Check.Ok(await b.RequestAsync("typing", new { convId = conv }, null, ctx.Ct), "typing again at once");
        await Task.Delay(400, ctx.Ct);
        Check.Equal(1, a.EventsSince(mark, "typing").Count, "typing events after two quick calls (throttled)");
        Check.Ok(await b.RequestAsync("typing", new { convId = conv, on = false }, null, ctx.Ct), "typing stop");
        await a.WaitEventAsync("typing", e => e.Str("convId") == conv && e.Bool("on") == false, ctx.EventTimeout, mark, ctx.Ct);

        // Not used in public chat
        Check.Err(await a.RequestAsync("typing", new { channel = "public" }, null, ctx.Ct), "BAD_REQUEST", "typing in public chat");
        Check.Err(await a.RequestAsync("chatAck", new { channel = "public", read = 1 }, null, ctx.Ct), "BAD_REQUEST", "receipt in public chat");
    }

    // CH-003 Messages sent while the recipient's connection is down arrive through chatSync after resume
    private static async Task CH003(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("syA", "m1", "city_b", World.Plaza);
        var b = await ctx.NewUserAsync("syB", "f1", "city_b", (World.Plaza.x + 2, World.Plaza.z));
        string conv = DmConv(a.UserId, b.UserId);
        long bPid = Check.NotNull(b.PlayerId, "b.playerId");
        Check.Ok(await PmAsync(a, b.UserId, "before the drop", null, ctx), "chat before drop");
        await b.WaitEventAsync("chat", e => e.Str("text") == "before the drop", ctx.EventTimeout, 0, ctx.Ct);
        Check.Ok(await b.RequestAsync("chatAck", new { convId = conv, delivered = 1 }, null, ctx.Ct), "ack #1");

        await a.WaitForAsync(() => a.Players.ContainsKey(bPid), ctx.EventTimeout, "a knows b", ctx.Ct);
        b.HoldReconnects = true;
        b.DropConnection();
        await a.WaitForAsync(() => a.Players.TryGetValue(bPid, out var p) && p.LinkDead, TimeSpan.FromSeconds(15), "a sees b link-dead", ctx.Ct);
        string m2 = $"while away {Guid.NewGuid():N}", m3 = $"still away {Guid.NewGuid():N}";
        Check.Equal(2L, Check.Ok(await PmAsync(a, b.UserId, m2, null, ctx), "chat to a link-dead user is accepted").Long("seq") ?? 0, "seq #2");
        Check.Equal(3L, Check.Ok(await PmAsync(a, b.UserId, m3, null, ctx), "second message while away").Long("seq") ?? 0, "seq #3");

        long mark = b.EventMark;
        b.HoldReconnects = false;
        await b.WaitForAsync(() => b.IsConnected && !b.IsReconnecting && b.Counters.ReconnectSucceeded > 0, TimeSpan.FromSeconds(20), "b resumes", ctx.Ct);
        Check.Equal(0, b.EventsSince(mark, "chat").Count(e => e.Data.Str("text") == m2), "live events for messages sent while away");

        var s = Check.Ok(await b.RequestAsync("chatSync", null, null, ctx.Ct), "chatSync after resume");
        var entry = s.Arr("conversations").FirstOrDefault(x => x.Str("convId") == conv);
        Check.That(entry.ValueKind == JsonValueKind.Object, "chatSync lacks the conversation");
        Check.Equal("2,3", string.Join(",", entry.Arr("messages").Select(m => m.Long("seq"))), "missed messages (after delivered=1)");
        Check.Equal(m2, entry.Arr("messages").First().Str("text"), "missed message text");

        Check.Ok(await b.RequestAsync("chatAck", new { convId = conv, delivered = 3 }, null, ctx.Ct), "ack after sync");
        var s2 = Check.Ok(await b.RequestAsync("chatSync", null, null, ctx.Ct), "chatSync after ack");
        Check.That(!s2.Arr("conversations").Any(x => x.Str("convId") == conv), "conversation still listed by chatSync after ack");
        var s3 = Check.Ok(await b.RequestAsync("chatSync", new { since = new[] { new { convId = conv, seq = 2L } } }, null, ctx.Ct), "chatSync with explicit seq");
        Check.Equal("3", string.Join(",", s3.Arr("conversations").First(x => x.Str("convId") == conv).Arr("messages").Select(m => m.Long("seq"))),
            "explicit since seq=2");

        await b.ShutdownAsync();
        await a.WaitForAsync(() => !a.Players.ContainsKey(bPid), TimeSpan.FromSeconds(10), "b gone after logout", ctx.Ct);
        Check.Err(await PmAsync(a, b.UserId, "you there?", null, ctx), "TARGET_UNAVAILABLE", "chat to a logged-out user");
    }

    // CH-004 Public and room conversations: ids, context history, receipts and typing in rooms, access control
    private static async Task CH004(TestContext ctx)
    {
        ctx.RequireDev();
        var a = await ctx.NewUserAsync("pcA", "m1", "city_b", World.Plaza);
        string text = $"plaza context {Guid.NewGuid():N}", cid = TestContext.NewKey();
        var r = Check.Ok(await a.RequestAsync("chat", new { channel = "public", text, clientMsgId = cid }, null, ctx.Ct), "public chat");
        string pubConv = Check.NotNull(r.Str("convId"), "public convId");
        Check.That(pubConv.StartsWith("pub:city_b:") && pubConv.Contains('~'), $"public convId format: {pubConv}");
        var dup = Check.Ok(await a.RequestAsync("chat", new { channel = "public", text, clientMsgId = cid }, null, ctx.Ct), "public resend");
        Check.Equal(r.Long("seq"), dup.Long("seq"), "public resend keeps seq");

        // A newcomer gets the recent context
        var c = await ctx.NewUserAsync("pcC", "f1", "city_b", (World.Plaza.x + 3, World.Plaza.z));
        var h = Check.Ok(await c.RequestAsync("chatHistory", new { channel = "public" }, null, ctx.Ct), "public chatHistory");
        Check.Equal(pubConv, h.Str("convId"), "public history convId");
        Check.That(h.Arr("messages").Any(m => m.Str("text") == text), "newcomer sees the recent public message");
        Check.Equal(1, h.Arr("messages").Count(m => m.Str("text") == text), "resent public message stored once");
        Check.Ok(await c.TeleportAsync(World.Highway.x, World.Highway.z, ctx.Ct));
        Check.Err(await c.RequestAsync("chatHistory", new { convId = pubConv }, null, ctx.Ct), "FORBIDDEN", "public history of another area");
        Check.Err(await a.RequestAsync("chatHistory", new { convId = pubConv.Split('~')[0] + "~zzzzzz" }, null, ctx.Ct), "CONV_EXPIRED", "stale public stream id");

        // Restaurant room
        var owner = await ctx.NewUserAsync("rmO", "m1", "city_b");
        var guest = await ctx.NewUserAsync("rmG", "f1", "city_b");
        foreach (var u in new[] { owner, guest }) await ctx.EnterFacilityAsync(u, "b_restaurant");
        string room = await FreeRoomAsync(ctx, owner);
        Check.Ok(await owner.RequestAsync("reserveRoom",
            new { facilityId = "b_restaurant", roomId = room, durationMin = 5, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "reserveRoom");
        string roomConv;
        try
        {
            long gMark = guest.EventMark, oMark = owner.EventMark;
            Check.Ok(await guest.RequestAsync("requestJoinRoom", new { roomId = room }, null, ctx.Ct), "requestJoinRoom");
            await owner.WaitEventAsync("joinRequest", e => e.Long("userId") == guest.UserId, ctx.EventTimeout, oMark, ctx.Ct);
            Check.Ok(await owner.RequestAsync("respondJoin", new { roomId = room, userId = guest.UserId, accept = true }, null, ctx.Ct), "accept");
            await guest.WaitEventAsync("joinResponse", e => e.Str("roomId") == room, ctx.EventTimeout, gMark, ctx.Ct);
            await owner.RequestAsync("enterRoom", new { roomId = room }, null, ctx.Ct);
            Check.Ok(await guest.RequestAsync("enterRoom", new { roomId = room }, null, ctx.Ct), "guest enterRoom");

            string chatRoom = $"eat:{room}";
            var rr = Check.Ok(await owner.ChatAsync("room", "welcome!", roomId: chatRoom, ct: ctx.Ct), "room chat");
            roomConv = Check.NotNull(rr.Str("convId"), "room convId");
            Check.That(roomConv.StartsWith($"room:{chatRoom}~"), $"room convId format: {roomConv}");
            long seq = rr.Long("seq") ?? 0;
            await guest.WaitEventAsync("chat", e => e.Str("convId") == roomConv && e.Long("seq") == seq, ctx.EventTimeout, gMark, ctx.Ct);

            oMark = owner.EventMark;
            Check.Ok(await guest.RequestAsync("typing", new { convId = roomConv }, null, ctx.Ct), "room typing");
            await owner.WaitEventAsync("typing", e => e.Str("convId") == roomConv && e.Long("userId") == guest.UserId, ctx.EventTimeout, oMark, ctx.Ct);
            Check.Ok(await guest.RequestAsync("chatAck", new { convId = roomConv, read = seq }, null, ctx.Ct), "room read receipt");
            var rc = await owner.WaitEventAsync("chatReceipt", e => e.Str("convId") == roomConv && e.Long("userId") == guest.UserId,
                TimeSpan.FromSeconds(5), oMark, ctx.Ct);
            Check.Equal(seq, rc.Long("read") ?? 0, "room chatReceipt.read");
            var gh = Check.Ok(await guest.RequestAsync("chatHistory", new { channel = "room", roomId = chatRoom }, null, ctx.Ct), "room history");
            Check.That(gh.Arr("messages").Any(m => m.Str("text") == "welcome!"), "room history has the message");
            var conv = Check.Ok(await guest.RequestAsync("conversations", null, null, ctx.Ct), "conversations with a room");
            Check.That(conv.Arr("rooms").Any(x => x.Str("convId") == roomConv), "room missing from conversations.rooms");
            Check.Err(await a.RequestAsync("chatHistory", new { convId = roomConv }, null, ctx.Ct), "NOT_IN_ROOM", "room history by non-member");
        }
        finally
        {
            await owner.RequestAsync("releaseRoom", new { roomId = room }, null, ctx.Ct);
        }
        // Reservation over: the conversation is gone (the next group starts a new one)
        Check.ErrAny(await guest.RequestAsync("chatHistory", new { convId = roomConv }, null, ctx.Ct), "room history after release",
            "NOT_IN_ROOM", "CONV_EXPIRED");
    }
}
