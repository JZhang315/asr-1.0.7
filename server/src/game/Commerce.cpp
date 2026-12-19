// Facilities (SRS 4.4), shops & department stores (SRS 6, 13), restaurants & eating rooms (SRS 7)
#include <algorithm>
#include <cctype>

#include "common/Log.h"
#include "game/GameServer.h"

namespace vc::game {

Facility* GameServer::facility(const std::string& id) {
    auto it = facilityById_.find(id);
    return it == facilityById_.end() ? nullptr : it->second;
}
EatingRoom* GameServer::room(const std::string& roomId) {
    auto it = roomById_.find(roomId);
    return it == roomById_.end() ? nullptr : it->second;
}
const ProductCfg* GameServer::product(const std::string& id) const {
    auto it = productById_.find(id);
    return it == productById_.end() ? nullptr : it->second;
}
int64_t GameServer::stockOf(const ProductCfg& pc) {
    if (pc.stock < 0) return -1;
    auto it = stockCache_.find(pc.id);
    return it == stockCache_.end() ? pc.stock : it->second;
}

Facility& GameServer::requireInFacility(Ctx& c, const std::string& facilityId, const char* type) {
    auto& p = requireCity(c);
    Facility* f = facility(facilityId);
    if (!f || f->city != p.city) throw ApiError("FACILITY_NOT_FOUND");
    if (p.facility != f) throw ApiError("NOT_IN_FACILITY", "enter the facility first");
    if (type) {
        std::string t = type;
        bool ok = t == "shop" ? (f->cfg.type == "shop" || f->cfg.type == "department_store") : f->cfg.type == t;
        if (!ok) throw ApiError("WRONG_FACILITY_TYPE");
    }
    return *f;
}

// ------------------------------------------------------------------------------------------------
// Enter / leave

json::object GameServer::opEnterFacility(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    Facility* f = facility(ju::reqStr(req, "facilityId", 1, 64));
    if (!f || f->city != p.city) throw ApiError("FACILITY_NOT_FOUND");
    if (f->cfg.type == "sports_center") throw ApiError("WRONG_FACILITY_TYPE", "enter one of the sports center sections");
    if (p.facility == f) return {{"facility", f->infoJson()}};
    if (!f->cfg.rect.contains(p.x, p.z, 5.0)) throw ApiError("TOO_FAR", "move to the facility first");
    if (f->status() == "closed") throw ApiError("FACILITY_CLOSED");
    if (p.level < f->minLevel || (f->parent && p.level < f->parent->minLevel))
        throw ApiError("LEVEL_TOO_LOW", "facility requires level " + std::to_string(std::max(f->minLevel, f->parent ? f->parent->minLevel : 0)));
    if (static_cast<int>(f->members.size()) >= f->capacity || (f->parent && f->parent->occupancy() >= f->parent->capacity))
        throw ApiError("FACILITY_FULL");
    if (p.facility) leaveFacility(&p, "switched", false);
    if (p.vehicle) exitVehicle(&p);
    f->members.insert(p.userId);
    p.facility = f;
    return {{"facility", f->infoJson()}};
}

json::object GameServer::opLeaveFacility(Ctx& c, const json::object&) {
    auto& p = requireCity(c);
    if (!p.facility) throw ApiError("NOT_IN_FACILITY");
    leaveFacility(&p, "left", false);
    return {};
}

json::object GameServer::opFacilityInfo(Ctx& c, const json::object& req) {
    requirePlayer(c);
    Facility* f = facility(ju::reqStr(req, "facilityId", 1, 64));
    if (!f) throw ApiError("FACILITY_NOT_FOUND");
    auto o = f->infoJson();
    json::array sections;
    for (auto& r : f->rooms)
        sections.push_back(json::object{{"id", r->cfg.id}, {"name", r->cfg.name}, {"kind", "room"},
                                        {"status", r->owner ? "reserved" : "free"}, {"occupancy", r->members.size()}, {"capacity", r->cfg.capacity}});
    for (size_t i = 0; i < f->instances.size(); ++i)
        sections.push_back(json::object{{"id", f->cfg.id + "#" + std::to_string(i + 1)}, {"kind", f->sport->instanceKind},
                                        {"status", f->instances[i] ? "occupied" : "free"}});
    for (auto ch : f->children) sections.push_back(json::object{{"id", ch->cfg.id}, {"name", ch->cfg.name}, {"kind", "section"},
                                                                {"status", ch->status()}, {"occupancy", ch->occupancy()}, {"capacity", ch->capacity}});
    o["sections"] = sections;
    return {{"facility", o}};
}

void GameServer::leaveFacility(Player* p, const std::string& reason, bool notify) {
    Facility* f = p->facility;
    if (!f) return;
    for (auto& r : f->rooms) if (r->members.contains(p->userId)) leaveRoom(p, r.get());
    if (f->sport) {
        if (p->queueFac == f) leaveQueue(p);
        if (p->partyId && parties_.contains(p->partyId) && parties_[p->partyId]->fac == f) leaveParty(p);
        if (p->matchId) {
            auto it = matches_.find(p->matchId);
            if (it != matches_.end() && it->second->fac == f) playerLeftMatch(p, it->second.get(), true);
        }
        if (p->spectating) {
            auto it = matches_.find(p->spectating);
            if (it != matches_.end()) it->second->spectators.erase(p->userId);
            p->spectating = 0;
        }
    }
    f->members.erase(p->userId);
    p->facility = nullptr;
    if (notify) sendEvent(p, "facilityLeft", {{"facilityId", f->cfg.id}, {"reason", reason}});
}

// ------------------------------------------------------------------------------------------------
// Shops

json::object GameServer::opCatalog(Ctx& c, const json::object& req) {
    auto& f = requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "shop");
    auto& p = *c.p;
    auto category = ju::str(req, "category");
    auto department = ju::str(req, "department");
    auto search = ju::str(req, "search");
    std::string sl = search;
    std::transform(sl.begin(), sl.end(), sl.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    json::array products;
    std::set<std::string> departments;
    for (auto& pc : world_.products) {
        auto& cats = f.cfg.productCategories;
        if (std::find(cats.begin(), cats.end(), pc.category) == cats.end()) continue;
        departments.insert(pc.department);
        if (!category.empty() && pc.category != category) continue;
        if (!department.empty() && pc.department != department) continue;
        if (!sl.empty()) {
            std::string n = pc.name;
            std::transform(n.begin(), n.end(), n.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (n.find(sl) == std::string::npos && pc.id.find(sl) == std::string::npos) continue;
        }
        auto pcIt = p.purchaseCounts.find(pc.id);
        int64_t purchased = pcIt == p.purchaseCounts.end() ? 0 : pcIt->second;
        int64_t stock = stockOf(pc);
        products.push_back(json::object{{"id", pc.id}, {"name", pc.name}, {"category", pc.category}, {"department", pc.department},
                                        {"slot", pc.slot}, {"price", pc.price}, {"stock", stock < 0 ? json::value(nullptr) : json::value(stock)},
                                        {"purchaseLimit", pc.purchaseLimit ? json::value(pc.purchaseLimit) : json::value(nullptr)},
                                        {"purchased", purchased}, {"minLevel", pc.minLevel}, {"offer", pc.offer},
                                        {"available", stock != 0 && p.level >= pc.minLevel}});
    }
    json::array deps;
    for (auto& d : departments) deps.push_back(json::value(d));
    return {{"products", products}, {"departments", deps}};
}

json::object GameServer::opPurchase(Ctx& c, const json::object& req) {
    requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "shop");
    auto key = requireIdemKey(req);
    withIdempotency(c, "purchase", key, [this, req, key](Ctx& c2) -> json::object {
        auto& f = requireInFacility(c2, ju::reqStr(req, "facilityId", 1, 64), "shop");
        auto& p = *c2.p;
        auto productId = ju::reqStr(req, "productId", 1, 64);
        int64_t qty = ju::optInt(req, "qty").value_or(1);
        if (qty < 1 || qty > 10) throw ApiError("BAD_REQUEST", "qty must be 1..10");
        const ProductCfg* pc = product(productId);
        auto& cats = f.cfg.productCategories;
        if (!pc || std::find(cats.begin(), cats.end(), pc->category) == cats.end()) throw ApiError("PRODUCT_NOT_FOUND", "product not sold here");
        if (p.level < pc->minLevel) throw ApiError("LEVEL_TOO_LOW", "product requires level " + std::to_string(pc->minLevel));
        int64_t stock = stockOf(*pc);
        if (stock >= 0 && stock < qty) throw ApiError("OUT_OF_STOCK");
        int64_t purchased = p.purchaseCounts.contains(pc->id) ? p.purchaseCounts[pc->id] : 0;
        if (pc->purchaseLimit > 0 && purchased + qty > pc->purchaseLimit)
            throw ApiError("PURCHASE_LIMIT", "purchase limit is " + std::to_string(pc->purchaseLimit) + " per user");
        int64_t total = pc->price * qty;
        if (total > p.currency) throw ApiError("INSUFFICIENT_FUNDS");

        // Reserve in memory now (so concurrent requests see it); roll back if the DB transaction fails or is a replay.
        int64_t uid = p.userId;
        std::string pid = pc->id, name = pc->name, slot = pc->slot, facId = f.cfg.id;
        bool limited = pc->stock >= 0;
        int64_t initialStock = pc->stock;
        auto apply = [this, uid, pid, qty, total, limited](int sign) {
            if (limited) stockCache_[pid] -= sign * qty;
            if (auto q = player(uid)) {
                q->currency -= sign * total;
                q->purchaseCounts[pid] += sign * qty;
                q->inventory[pid] += sign * qty;
                if (q->inventory[pid] <= 0) q->inventory.erase(pid);
            }
        };
        if (limited && !stockCache_.contains(pid)) stockCache_[pid] = initialStock;
        apply(+1);
        int64_t now = time::wallMs();
        dbRespond(c2, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
            db::Tx tx(cn);
            if (auto prev = idemLookup(cn, uid, key, "purchase")) return *prev; // duplicate that was in flight
            if (limited) {
                if (cn.query("UPDATE product_stock SET remaining=remaining-? WHERE product_id=? AND remaining>=?", {qty, pid, qty}).affected == 0) {
                    if (!cn.query("SELECT 1 FROM product_stock WHERE product_id=?", {pid}).empty() || initialStock < qty) throw ApiError("OUT_OF_STOCK");
                    cn.query("INSERT INTO product_stock(product_id,remaining) VALUES(?,?)", {pid, initialStock - qty});
                }
            }
            if (cn.query("UPDATE users SET currency=currency-? WHERE id=? AND currency>=?", {total, uid, total}).affected == 0)
                throw ApiError("INSUFFICIENT_FUNDS");
            int64_t balance = cn.query("SELECT currency FROM users WHERE id=?", {uid}).first().i64(0);
            int64_t txId = cn.query("INSERT INTO transactions(user_id,kind,amount,balance_after,ref,created_at) VALUES(?,?,?,?,?,?)",
                                    {uid, "purchase", -total, balance, pid + " x" + std::to_string(qty) + " @" + facId, now}).lastInsertId;
            cn.query(cn.upsert("INSERT INTO inventory(user_id,product_id,qty,acquired_at) VALUES(?,?,?,?)", "user_id,product_id", "qty=inventory.qty+NEW.qty"),
                     {uid, pid, qty, now});
            cn.query(cn.upsert("INSERT INTO purchase_counts(user_id,product_id,qty) VALUES(?,?,?)", "user_id,product_id", "qty=purchase_counts.qty+NEW.qty"),
                     {uid, pid, qty});
            int64_t owned = cn.query("SELECT qty FROM inventory WHERE user_id=? AND product_id=?", {uid, pid}).first().i64(0);
            json::object resp{{"balance", balance}, {"transactionId", txId},
                              {"item", json::object{{"productId", pid}, {"name", name}, {"slot", slot}, {"qty", owned}}}};
            idemStore(cn, uid, key, "purchase", resp);
            tx.commit();
            return resp;
        }, [this, uid, facId, apply](json::object resp) {
            if (resp.contains("replayed")) { apply(-1); return resp; }
            if (auto fac = facility(facId)) fac->purchases++;
            if (auto q = player(uid)) {
                json::array ach;
                grantAchievement(q, "first_purchase", &ach);
                if (!ach.empty()) resp["achievements"] = ach;
                sendProfileUpdate(q);
            }
            return resp;
        }, [apply] { apply(-1); });
        return {};
    });
    return {};
}

// ------------------------------------------------------------------------------------------------
// Restaurants

json::object GameServer::opMenu(Ctx& c, const json::object& req) {
    auto& f = requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "restaurant");
    json::array items;
    for (auto& m : world_.menus[f.cfg.menu])
        items.push_back(json::object{{"id", m.id}, {"name", m.name}, {"price", m.price}, {"minLevel", m.minLevel}});
    return {{"items", items}};
}

json::object GameServer::opOrderFood(Ctx& c, const json::object& req) {
    requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "restaurant");
    auto key = requireIdemKey(req);
    withIdempotency(c, "orderFood", key, [this, req, key](Ctx& c2) -> json::object {
        auto& f = requireInFacility(c2, ju::reqStr(req, "facilityId", 1, 64), "restaurant");
        auto& p = *c2.p;
        auto itemId = ju::reqStr(req, "itemId", 1, 64);
        int64_t qty = ju::optInt(req, "qty").value_or(1);
        if (qty < 1 || qty > 20) throw ApiError("BAD_REQUEST", "qty must be 1..20");
        const MenuItemCfg* item = nullptr;
        for (auto& m : world_.menus[f.cfg.menu]) if (m.id == itemId) item = &m;
        if (!item) throw ApiError("PRODUCT_NOT_FOUND", "not on the menu");
        if (p.level < item->minLevel) throw ApiError("LEVEL_TOO_LOW", "item requires level " + std::to_string(item->minLevel));
        auto roomId = ju::str(req, "roomId");
        if (!roomId.empty()) {
            auto r = room(roomId);
            if (!r || r->fac != &f) throw ApiError("ROOM_NOT_FOUND");
            if (!r->members.contains(p.userId)) throw ApiError("NOT_IN_ROOM", "enter the eating room first");
        }
        int64_t total = item->price * qty;
        if (total > p.currency) throw ApiError("INSUFFICIENT_FUNDS");
        int64_t uid = p.userId;
        p.currency -= total; // reserve
        auto refund = [this, uid, total] { if (auto q = player(uid)) q->currency += total; };
        std::string facId = f.cfg.id, iid = item->id, iname = item->name;
        int64_t now = time::wallMs();
        dbRespond(c2, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
            db::Tx tx(cn);
            if (auto prev = idemLookup(cn, uid, key, "orderFood")) return *prev;
            if (cn.query("UPDATE users SET currency=currency-? WHERE id=? AND currency>=?", {total, uid, total}).affected == 0)
                throw ApiError("INSUFFICIENT_FUNDS");
            int64_t balance = cn.query("SELECT currency FROM users WHERE id=?", {uid}).first().i64(0);
            cn.query("INSERT INTO transactions(user_id,kind,amount,balance_after,ref,created_at) VALUES(?,?,?,?,?,?)",
                     {uid, "food_order", -total, balance, iid + " x" + std::to_string(qty) + " @" + facId, now});
            int64_t orderId = cn.query("INSERT INTO orders(user_id,facility_id,item_id,qty,room_id,total,status,created_at) VALUES(?,?,?,?,?,?,'preparing',?)",
                                       {uid, facId, iid, qty, roomId.empty() ? db::Value() : db::Value(roomId), total, now}).lastInsertId;
            json::object order{{"orderId", orderId}, {"itemId", iid}, {"name", iname}, {"qty", qty}, {"roomId", ju::nullable(roomId)},
                               {"status", "preparing"}, {"total", total}, {"facilityId", facId}};
            json::object resp{{"order", order}, {"balance", balance}};
            idemStore(cn, uid, key, "orderFood", resp);
            tx.commit();
            return resp;
        }, [this, uid, facId, iid, iname, roomId, qty, total, refund](json::object resp) {
            if (resp.contains("replayed")) { refund(); return resp; }
            Order o;
            o.id = resp.at("order").as_object().at("orderId").as_int64();
            o.userId = uid; o.fac = facility(facId); o.itemId = iid; o.name = iname; o.roomId = roomId;
            o.qty = static_cast<int>(qty); o.total = total; o.status = "preparing";
            o.readyAt = time::now() + std::chrono::seconds(world_.orderPrepareSec);
            orders_[o.id] = o;
            if (o.fac) o.fac->ordersTotal++;
            if (auto q = player(uid)) sendProfileUpdate(q);
            return resp;
        }, refund);
        return {};
    });
    return {};
}

json::object GameServer::opCancelOrder(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "orderId", 1, INT64_MAX);
    auto it = orders_.find(id);
    if (it == orders_.end() || it->second.userId != p.userId) throw ApiError("ORDER_NOT_FOUND", "order not found or already completed");
    auto& o = it->second;
    if (o.status != "preparing") throw ApiError("INVALID_STATE", "order can no longer be cancelled");
    o.status = "cancelled"; // stops delivery immediately
    p.currency += o.total;
    int64_t uid = p.userId, total = o.total, now = time::wallMs();
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        db::Tx tx(cn);
        if (cn.query("UPDATE orders SET status='cancelled' WHERE id=? AND status='preparing'", {id}).affected == 0)
            throw ApiError("INVALID_STATE", "order can no longer be cancelled");
        cn.query("UPDATE users SET currency=currency+? WHERE id=?", {total, uid});
        int64_t balance = cn.query("SELECT currency FROM users WHERE id=?", {uid}).first().i64(0);
        cn.query("INSERT INTO transactions(user_id,kind,amount,balance_after,ref,created_at) VALUES(?,?,?,?,?,?)",
                 {uid, "refund", total, balance, "order " + std::to_string(id), now});
        tx.commit();
        return json::object{{"balance", balance}};
    }, [this, id, uid](json::object r) {
        auto oi = orders_.find(id);
        if (oi != orders_.end()) { r["order"] = oi->second.toJson(); orders_.erase(oi); }
        if (auto q = player(uid)) sendProfileUpdate(q);
        return r;
    }, [this, id, uid, total] {
        if (auto oi = orders_.find(id); oi != orders_.end()) oi->second.status = "preparing";
        if (auto q = player(uid)) q->currency -= total;
    });
    return {};
}

json::object GameServer::reservationJson(EatingRoom* r) {
    json::array members, pending, accepted;
    for (auto m : r->members) members.push_back(m);
    for (auto m : r->pending) pending.push_back(m);
    for (auto m : r->accepted) accepted.push_back(m);
    json::object o{{"roomId", r->cfg.id}, {"name", r->cfg.name}, {"facilityId", r->fac->cfg.id}, {"capacity", r->cfg.capacity},
                   {"minLevel", r->cfg.minLevel}, {"status", r->owner ? "reserved" : "free"},
                   {"ownerUserId", r->owner ? json::value(r->owner) : json::value(nullptr)},
                   {"members", members}, {"pending", pending}, {"accepted", accepted},
                   {"startedAtMs", r->owner ? json::value(r->startedAtMs) : json::value(nullptr)},
                   {"expiresAtMs", r->owner ? json::value(r->expiresAtMs) : json::value(nullptr)},
                   {"chatRoomId", r->chatId()}};
    if (r->owner) {
        auto ow = player(r->owner);
        o["ownerNickname"] = ow ? json::value(ow->nickname) : json::value(nullptr);
    }
    return o;
}

json::object GameServer::opListRooms(Ctx& c, const json::object& req) {
    auto& f = requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "restaurant");
    json::array rooms;
    for (auto& r : f.rooms) rooms.push_back(reservationJson(r.get()));
    return {{"rooms", rooms}};
}

json::object GameServer::opReserveRoom(Ctx& c, const json::object& req) {
    requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "restaurant");
    auto key = requireIdemKey(req);
    withIdempotency(c, "reserveRoom", key, [this, req, key](Ctx& c2) -> json::object {
        auto& f = requireInFacility(c2, ju::reqStr(req, "facilityId", 1, 64), "restaurant");
        auto& p = *c2.p;
        auto r = room(ju::reqStr(req, "roomId", 1, 64));
        if (!r || r->fac != &f) throw ApiError("ROOM_NOT_FOUND");
        int64_t minutes = ju::reqInt(req, "durationMin", 1, 120);
        if (r->owner) throw ApiError("ROOM_UNAVAILABLE", "room is already reserved");
        if (p.level < r->cfg.minLevel) throw ApiError("LEVEL_TOO_LOW", "room requires level " + std::to_string(r->cfg.minLevel));
        for (auto& [id, other] : roomById_)
            if (other->owner == p.userId) throw ApiError("ROOM_UNAVAILABLE", "you already hold a reservation (" + id + ")");
        // reserve in memory (blocks double booking while the insert is in flight)
        int64_t uid = p.userId, now = time::wallMs();
        r->owner = uid;
        r->reservationId = 0;
        r->startedAtMs = now;
        r->expiresAtMs = now + minutes * 60000;
        r->members = {uid};
        r->accepted.clear();
        r->pending.clear();
        p.rooms.insert(r->chatId());
        std::string roomId = r->cfg.id, facId = f.cfg.id;
        json::object snapshot = reservationJson(r);
        auto release = [this, roomId, uid] {
            auto rr = room(roomId);
            if (rr && rr->owner == uid && rr->reservationId == 0) {
                if (auto q = player(uid)) q->rooms.erase(rr->chatId());
                rr->owner = 0; rr->members.clear(); rr->startedAtMs = rr->expiresAtMs = 0;
            }
        };
        int64_t expires = r->expiresAtMs;
        dbRespond(c2, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
            db::Tx tx(cn);
            if (auto prev = idemLookup(cn, uid, key, "reserveRoom")) return *prev;
            int64_t resId = cn.query("INSERT INTO reservations(facility_id,room_id,owner_id,started_at,expires_at,status) VALUES(?,?,?,?,?,'active')",
                                     {facId, roomId, uid, now, expires}).lastInsertId;
            json::object res = snapshot;
            res["reservationId"] = resId;
            json::object resp{{"reservation", res}};
            idemStore(cn, uid, key, "reserveRoom", resp);
            tx.commit();
            return resp;
        }, [this, roomId, release](json::object resp) {
            if (resp.contains("replayed")) { release(); return resp; }
            if (auto rr = room(roomId)) rr->reservationId = resp.at("reservation").as_object().at("reservationId").as_int64();
            return resp;
        }, release);
        return {};
    });
    return {};
}

json::object GameServer::opRequestJoinRoom(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    auto r = room(ju::reqStr(req, "roomId", 1, 64));
    if (!r) throw ApiError("ROOM_NOT_FOUND");
    if (!r->owner) throw ApiError("ROOM_UNAVAILABLE", "room is not reserved");
    if (p.facility != r->fac) throw ApiError("NOT_IN_FACILITY", "enter the restaurant first");
    if (r->owner == p.userId || r->accepted.contains(p.userId)) return {{"status", "accepted"}};
    if (p.level < r->cfg.minLevel) throw ApiError("LEVEL_TOO_LOW");
    r->pending.insert(p.userId);
    sendEventToUser(r->owner, "joinRequest", {{"roomId", r->cfg.id}, {"userId", p.userId}, {"nickname", p.nickname}, {"level", p.level}});
    return {{"status", "pending"}};
}

json::object GameServer::opRespondJoin(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto r = room(ju::reqStr(req, "roomId", 1, 64));
    if (!r) throw ApiError("ROOM_NOT_FOUND");
    if (r->owner != p.userId) throw ApiError("NOT_ROOM_OWNER");
    int64_t uid = ju::reqInt(req, "userId", 1, INT64_MAX);
    bool accept = ju::reqBool(req, "accept");
    if (!r->pending.erase(uid)) throw ApiError("TARGET_NOT_FOUND", "no pending request from this user");
    if (accept) r->accepted.insert(uid);
    sendEventToUser(uid, "joinResponse", {{"roomId", r->cfg.id}, {"accepted", accept}});
    return {};
}

json::object GameServer::opEnterRoom(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    auto r = room(ju::reqStr(req, "roomId", 1, 64));
    if (!r) throw ApiError("ROOM_NOT_FOUND");
    if (!r->owner) throw ApiError("ROOM_UNAVAILABLE", "room is not reserved");
    if (p.facility != r->fac) throw ApiError("NOT_IN_FACILITY", "enter the restaurant first");
    if (r->owner != p.userId && !r->accepted.contains(p.userId)) throw ApiError("NOT_AUTHORIZED", "the room owner must accept you first");
    if (!r->members.contains(p.userId) && static_cast<int>(r->members.size()) >= r->cfg.capacity) throw ApiError("ROOM_FULL");
    r->members.insert(p.userId);
    p.rooms.insert(r->chatId());
    return {{"reservation", reservationJson(r)}};
}

void GameServer::leaveRoom(Player* p, EatingRoom* r) {
    r->members.erase(p->userId);
    p->rooms.erase(r->chatId());
}

json::object GameServer::opLeaveRoom(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto r = room(ju::reqStr(req, "roomId", 1, 64));
    if (!r) throw ApiError("ROOM_NOT_FOUND");
    if (!r->members.contains(p.userId)) throw ApiError("NOT_IN_ROOM");
    leaveRoom(&p, r);
    return {};
}

json::object GameServer::opReleaseRoom(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto r = room(ju::reqStr(req, "roomId", 1, 64));
    if (!r) throw ApiError("ROOM_NOT_FOUND");
    if (r->owner != p.userId) throw ApiError("NOT_ROOM_OWNER");
    endReservation(r, "released");
    return {};
}

void GameServer::endReservation(EatingRoom* r, const std::string& reason) {
    std::set<int64_t> notify = r->members;
    notify.insert(r->owner);
    for (auto uid : notify) {
        if (auto q = player(uid)) {
            q->rooms.erase(r->chatId());
            sendEvent(q, "roomExpired", {{"roomId", r->cfg.id}, {"reason", reason}});
        }
    }
    if (r->reservationId)
        dbExec(static_cast<uint64_t>(r->owner), "UPDATE reservations SET status=? WHERE id=?",
               {reason == "released" ? "released" : "expired", r->reservationId});
    liveConvs_.erase("room:" + r->chatId()); // the next group gets a new conversation (no history from this one)
    r->owner = 0;
    r->reservationId = 0;
    r->members.clear();
    r->accepted.clear();
    r->pending.clear();
    r->startedAtMs = r->expiresAtMs = 0;
}

void GameServer::restaurantTick() {
    auto now = time::now();
    for (auto it = orders_.begin(); it != orders_.end();) {
        auto& o = it->second;
        if (o.status == "cancelled") { ++it; continue; } // refund in flight; erased by the cancel callback
        if (o.status == "preparing" && now >= o.readyAt) {
            o.status = "delivered";
            dbExec(static_cast<uint64_t>(o.userId), "UPDATE orders SET status='delivered' WHERE id=? AND status='preparing'", {o.id});
            sendEventToUser(o.userId, "orderStatus", {{"order", o.toJson()}});
            // Notify the room members too when the food is delivered to a reserved room.
            if (!o.roomId.empty())
                if (auto r = room(o.roomId))
                    for (auto uid : r->members)
                        if (uid != o.userId) sendEventToUser(uid, "orderStatus", {{"order", o.toJson()}});
            it = orders_.erase(it);
        } else ++it;
    }
    int64_t wall = time::wallMs();
    for (auto& [id, r] : roomById_)
        if (r->owner && wall >= r->expiresAtMs) endReservation(r, "expired");
}

} // namespace vc::game
