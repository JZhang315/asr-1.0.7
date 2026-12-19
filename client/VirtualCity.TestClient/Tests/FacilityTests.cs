using System.Text.Json;
using VirtualCity.TestClient.Client;
using VirtualCity.TestClient.Net;

namespace VirtualCity.TestClient.Tests;

public static partial class AcceptanceTests
{
    // AT-010 Shop
    private static async Task AT010(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("shop", "m1", "city_b");
        long bal = c.Profile?.Long("currency") ?? 1000;
        await ctx.EnterFacilityAsync(c, "b_clothes");

        var cat = Check.Ok(await c.RequestAsync("catalog", new { facilityId = "b_clothes" }, null, ctx.Ct), "catalog b_clothes");
        var products = cat.Arr("products").ToList();
        Check.That(products.Count > 0, "catalog is empty");
        Check.That(products.All(p => p.Str("category") == "clothes"), "b_clothes catalog contains non-clothes products");
        var tshirt = products.FirstOrDefault(p => p.Str("id") == "top_tshirt_red");
        Check.That(tshirt.ValueKind == JsonValueKind.Object, "catalog lacks top_tshirt_red");
        long price = tshirt.Long("price") ?? 100;
        var limited = products.FirstOrDefault(p => p.Str("id") == "top_limited");
        Check.That(limited.ValueKind == JsonValueKind.Object, "catalog lacks top_limited");
        Check.Equal(1L, limited.Long("purchaseLimit") ?? -1, "top_limited.purchaseLimit");

        var buy = Check.Ok(await c.RequestAsync("purchase",
            new { facilityId = "b_clothes", productId = "top_tshirt_red", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "purchase t-shirt");
        Check.Equal(bal - price, buy.Long("balance") ?? -1, "balance after purchase");
        Check.Equal("top_tshirt_red", buy.Str("item.productId"), "purchased item");
        Check.That(buy.Str("transactionId") != null || buy.Long("transactionId") != null, "purchase lacks transactionId");
        bal -= price;

        Check.Ok(await c.RequestAsync("purchase",
            new { facilityId = "b_clothes", productId = "top_limited", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "first top_limited");
        Check.Err(await c.RequestAsync("purchase",
            new { facilityId = "b_clothes", productId = "top_limited", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct),
            "PURCHASE_LIMIT", "second top_limited (purchaseLimit 1)");
        Check.Err(await c.RequestAsync("purchase",
            new { facilityId = "b_clothes", productId = "no_such_product", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct),
            "PRODUCT_NOT_FOUND", "unknown product");

        // Purchased clothing can now be worn.
        Check.Ok(await c.RequestAsync("customize", new { appearance = new { top = "top_tshirt_red" } }, null, ctx.Ct), "wear purchased t-shirt");

        // Too far from the shoe shop.
        Check.Err(await c.RequestAsync("enterFacility", new { facilityId = "b_shoes" }, null, ctx.Ct), "TOO_FAR", "enterFacility b_shoes from b_clothes");
        Check.Ok(await c.RequestAsync("leaveFacility", null, null, ctx.Ct));
        Check.Err(await c.RequestAsync("purchase",
            new { facilityId = "b_clothes", productId = "top_jacket", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct),
            "NOT_IN_FACILITY", "purchase after leaving the shop");

        await ctx.EnterFacilityAsync(c, "b_shoes");
        Check.Err(await c.RequestAsync("purchase",
            new { facilityId = "b_shoes", productId = "shoes_gold", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct),
            "LEVEL_TOO_LOW", "shoes_gold (minLevel 2) at level 0");
        Check.Ok(await c.RequestAsync("devSetCurrency", new { amount = 0 }, null, ctx.Ct), "devSetCurrency 0");
        Check.Err(await c.RequestAsync("purchase",
            new { facilityId = "b_shoes", productId = "shoes_sneakers", qty = 1, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct),
            "INSUFFICIENT_FUNDS", "purchase with 0 currency");
    }

    /// <summary>Picks a free eating room (prefers b_rest_r1).</summary>
    private static async Task<string> FreeRoomAsync(TestContext ctx, GameClient c)
    {
        var rooms = Check.Ok(await c.RequestAsync("listRooms", new { facilityId = "b_restaurant" }, null, ctx.Ct), "listRooms").Arr("rooms").ToList();
        Check.That(rooms.Count > 0, "listRooms returned no rooms");
        var free = rooms.Where(r => r.Str("status") == "free" && (r.Long("minLevel") ?? 0) == 0)
            .Select(r => r.Str("roomId")!).ToList();
        if (free.Count == 0) throw new CheckFailedException("no free eating room in b_restaurant (reservations from earlier runs still active?)");
        if (!free.Contains("b_rest_r1")) ctx.Note($"b_rest_r1 not free, using {free[0]}");
        return free.Contains("b_rest_r1") ? "b_rest_r1" : free[0];
    }

    // AT-011 Restaurant
    private static async Task AT011(TestContext ctx)
    {
        var owner = await ctx.NewUserAsync("own", "m1", "city_b");
        var guest = await ctx.NewUserAsync("gst", "f1", "city_b");
        var other = await ctx.NewUserAsync("oth", "m2", "city_b");
        foreach (var c in new[] { owner, guest, other }) await ctx.EnterFacilityAsync(c, "b_restaurant");

        var menu = Check.Ok(await owner.RequestAsync("menu", new { facilityId = "b_restaurant" }, null, ctx.Ct), "menu").Arr("items").ToList();
        Check.That(menu.Any(i => i.Str("id") == "food_burger"), "menu lacks food_burger");

        string room = await FreeRoomAsync(ctx, owner);
        var res = Check.Ok(await owner.RequestAsync("reserveRoom",
            new { facilityId = "b_restaurant", roomId = room, durationMin = 5, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "reserveRoom");
        Check.Equal(owner.UserId, res.Long("reservation.ownerUserId") ?? 0, "reservation.ownerUserId");
        try
        {
            Check.ErrAny(await guest.RequestAsync("reserveRoom",
                new { facilityId = "b_restaurant", roomId = room, durationMin = 5, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct),
                "reserving an already reserved room", "ROOM_UNAVAILABLE");

            long oMark = owner.EventMark, gMark = guest.EventMark;
            var jr = Check.Ok(await guest.RequestAsync("requestJoinRoom", new { roomId = room }, null, ctx.Ct), "requestJoinRoom");
            ctx.Soft(jr.Str("status") == "pending", $"requestJoinRoom.status = {jr.Str("status")}");
            var req = await owner.WaitEventAsync("joinRequest", e => e.Long("userId") == guest.UserId, ctx.EventTimeout, oMark, ctx.Ct);
            Check.Equal(room, req.Str("roomId"), "joinRequest.roomId");

            Check.Err(await other.RequestAsync("respondJoin", new { roomId = room, userId = guest.UserId, accept = true }, null, ctx.Ct),
                "NOT_ROOM_OWNER", "non-owner respondJoin");
            Check.Ok(await owner.RequestAsync("respondJoin", new { roomId = room, userId = guest.UserId, accept = true }, null, ctx.Ct), "owner accepts");
            var jresp = await guest.WaitEventAsync("joinResponse", e => e.Str("roomId") == room, ctx.EventTimeout, gMark, ctx.Ct);
            Check.Equal(true, jresp.Bool("accepted"), "joinResponse.accepted");

            var ownerEnter = await owner.RequestAsync("enterRoom", new { roomId = room }, null, ctx.Ct);
            ctx.Soft(ownerEnter.Ok, $"owner enterRoom → {ownerEnter.Err}");
            var ge = Check.Ok(await guest.RequestAsync("enterRoom", new { roomId = room }, null, ctx.Ct), "accepted guest enterRoom");
            Check.That(ge.Arr("reservation.members").Any(m => m.ValueKind == JsonValueKind.Number && m.GetInt64() == guest.UserId),
                "guest missing from reservation.members");
            Check.Err(await other.RequestAsync("enterRoom", new { roomId = room }, null, ctx.Ct), "NOT_AUTHORIZED", "non-accepted user enterRoom");

            // Room chat
            string chatRoom = $"eat:{room}";
            string text = $"room chat {Guid.NewGuid():N}";
            gMark = guest.EventMark;
            Check.Ok(await owner.ChatAsync("room", text, roomId: chatRoom, ct: ctx.Ct), $"room chat to {chatRoom}");
            var rc = await guest.WaitEventAsync("chat", e => e.Str("text") == text, ctx.EventTimeout, gMark, ctx.Ct);
            Check.Equal("room", rc.Str("channel"), "room chat channel");
            Check.Err(await other.ChatAsync("room", "let me in", roomId: chatRoom, ct: ctx.Ct), "NOT_IN_ROOM", "room chat by non-member");

            // Food order delivered
            long bal = owner.Profile?.Long("currency") ?? 1000;
            oMark = owner.EventMark;
            var ord = Check.Ok(await owner.RequestAsync("orderFood",
                new { facilityId = "b_restaurant", itemId = "food_burger", qty = 1, roomId = room, idempotencyKey = TestContext.NewKey() }, null, ctx.Ct), "orderFood");
            var orderIdEl = Check.NotNull(ord.Get("order.orderId"), "order.orderId");
            string orderId = orderIdEl.ToString();
            ctx.Soft(ord.Str("order.status") == "preparing", $"new order status {ord.Str("order.status")}");
            ctx.Soft(ord.Long("balance") == bal - 20, $"balance after burger {ord.Long("balance")} (expected {bal - 20})");
            var os = await owner.WaitEventAsync("orderStatus",
                e => e.Get("order.orderId")?.ToString() == orderId && e.Str("order.status") == "delivered",
                TimeSpan.FromSeconds(15), oMark, ctx.Ct);
            ctx.Note($"order delivered: {Json.Compact(os, 160)}");
        }
        finally
        {
            try { await owner.RequestAsync("releaseRoom", new { roomId = room }, TimeSpan.FromSeconds(5)); } catch { /* cleanup */ }
        }
    }

    // AT-028 Transaction retry is idempotent
    private static async Task AT028(TestContext ctx)
    {
        var c = await ctx.NewUserAsync("idem", "m1", "city_b");
        await ctx.EnterFacilityAsync(c, "b_clothes");
        long bal0 = c.Profile?.Long("currency") ?? 1000;

        // 1) plain duplicate
        string key = TestContext.NewKey();
        var p1 = Check.Ok(await c.RequestAsync("purchase", new { facilityId = "b_clothes", productId = "top_tshirt_red", qty = 1, idempotencyKey = key }, null, ctx.Ct), "purchase #1");
        var p2 = Check.Ok(await c.RequestAsync("purchase", new { facilityId = "b_clothes", productId = "top_tshirt_red", qty = 1, idempotencyKey = key }, null, ctx.Ct), "purchase #1 repeated");
        Check.Equal(true, p2.Bool("replayed"), "repeated purchase replayed flag");
        Check.Equal(p1.Get("transactionId")?.ToString(), p2.Get("transactionId")?.ToString(), "replayed transactionId");
        Check.Equal(p1.Long("balance"), p2.Long("balance"), "replayed balance");
        Check.That(p1.Bool("replayed") != true, "first purchase must not be marked replayed");

        // 2) retry after the connection dropped right after sending (response possibly lost)
        string key2 = TestContext.NewKey();
        c.HoldReconnects = true;
        var conn = c.Connection!;
        var inflight = conn.SendRequestAsync("purchase", new { facilityId = "b_clothes", productId = "top_jacket", qty = 1, idempotencyKey = key2 });
        await Task.Delay(30, ctx.Ct);
        conn.Abort("test: drop with purchase in flight");
        try { await inflight; ctx.Note("in-flight purchase response arrived before the drop"); }
        catch (ConnectionClosedException) { ctx.Note("in-flight purchase response lost by the drop"); }
        c.HoldReconnects = false;
        await c.WaitForAsync(() => c.IsConnected && !c.IsReconnecting, TimeSpan.FromSeconds(20), "reconnect after drop", ctx.Ct);
        if (c.FacilityId != "b_clothes")
        {
            ctx.Note($"after resume facility={c.FacilityId ?? "null"}, re-entering b_clothes");
            await ctx.EnterFacilityAsync(c, "b_clothes");
        }
        var r1 = Check.Ok(await c.RequestAsync("purchase", new { facilityId = "b_clothes", productId = "top_jacket", qty = 1, idempotencyKey = key2 }, null, ctx.Ct), "retry after drop");
        var r2 = Check.Ok(await c.RequestAsync("purchase", new { facilityId = "b_clothes", productId = "top_jacket", qty = 1, idempotencyKey = key2 }, null, ctx.Ct), "second retry");
        Check.Equal(true, r2.Bool("replayed"), "second retry replayed");
        Check.Equal(r1.Get("transactionId")?.ToString(), r2.Get("transactionId")?.ToString(), "retry transactionId");

        var prof = Check.Ok(await c.RequestAsync("getProfile", null, null, ctx.Ct)).Get("profile")!.Value;
        Check.Equal(bal0 - 100 - 300, prof.Long("currency") ?? -1, "currency after 1 t-shirt + 1 jacket (charged once each)");
        var inv = Check.Ok(await c.RequestAsync("inventory", null, null, ctx.Ct)).Arr("items").ToList();
        Check.Equal(1L, ItemQty(inv, "top_tshirt_red") ?? 0, "t-shirt qty");
        Check.Equal(1L, ItemQty(inv, "top_jacket") ?? 0, "jacket qty");

        // 3) reservation + food order idempotency
        await ctx.EnterFacilityAsync(c, "b_restaurant");
        string room = await FreeRoomAsync(ctx, c);
        string rk = TestContext.NewKey();
        var rs1 = Check.Ok(await c.RequestAsync("reserveRoom", new { facilityId = "b_restaurant", roomId = room, durationMin = 2, idempotencyKey = rk }, null, ctx.Ct), "reserveRoom");
        try
        {
            var rs2 = Check.Ok(await c.RequestAsync("reserveRoom", new { facilityId = "b_restaurant", roomId = room, durationMin = 2, idempotencyKey = rk }, null, ctx.Ct), "reserveRoom repeated");
            Check.Equal(true, rs2.Bool("replayed"), "repeated reserveRoom replayed");
            Check.Equal(rs1.Long("reservation.startedAtMs"), rs2.Long("reservation.startedAtMs"), "replayed reservation identical");

            string ok = TestContext.NewKey();
            var o1 = Check.Ok(await c.RequestAsync("orderFood", new { facilityId = "b_restaurant", itemId = "drink_cola", qty = 1, idempotencyKey = ok }, null, ctx.Ct), "orderFood");
            var o2 = Check.Ok(await c.RequestAsync("orderFood", new { facilityId = "b_restaurant", itemId = "drink_cola", qty = 1, idempotencyKey = ok }, null, ctx.Ct), "orderFood repeated");
            Check.Equal(true, o2.Bool("replayed"), "repeated orderFood replayed");
            Check.Equal(o1.Get("order.orderId")?.ToString(), o2.Get("order.orderId")?.ToString(), "replayed orderId");
            Check.Equal(o1.Long("balance"), o2.Long("balance"), "orderFood charged once");
        }
        finally
        {
            try { await c.RequestAsync("releaseRoom", new { roomId = room }, TimeSpan.FromSeconds(5)); } catch { /* cleanup */ }
        }
    }
}
