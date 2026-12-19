#include "game/GameServer.h"

#include <algorithm>
#include <cmath>

#include "common/Log.h"
#include "net/Frame.h"
#include "net/NetMetrics.h"

namespace vc::game {

// ------------------------------------------------------------------------------------------------
// Small model helpers

json::object Vehicle::toJson() const {
    json::array occ;
    for (auto o : occupants) occ.push_back(o);
    return {{"id", id}, {"x", x}, {"z", z}, {"yaw", yaw}, {"seats", seats}, {"occupants", occ},
            {"driver", occupants.empty() ? json::value(nullptr) : json::value(occupants.front())}};
}

json::object Order::toJson() const {
    return {{"orderId", id}, {"itemId", itemId}, {"name", name}, {"qty", qty},
            {"roomId", ju::nullable(roomId)}, {"status", status}, {"total", total},
            {"facilityId", fac ? json::value(fac->cfg.id) : json::value(nullptr)}};
}

bool Match::allMembers(const std::function<bool(int64_t)>& f) const {
    for (auto& t : teams) for (auto u : t) if (!left.contains(u) && !f(u)) return false;
    return true;
}
std::vector<int64_t> Match::participants() const {
    std::vector<int64_t> v;
    for (auto& t : teams) for (auto u : t) if (!left.contains(u)) v.push_back(u);
    return v;
}

int Facility::occupancy() const {
    int n = static_cast<int>(members.size());
    for (auto c : children) n += c->occupancy();
    return n;
}
std::string Facility::status() const {
    if (!open || (parent && !parent->open)) return "closed";
    if (occupancy() >= capacity) return "full";
    return "available";
}

const ZoneCfg& City::zoneAt(double x, double z) const {
    for (auto& zc : cfg.zones) if (zc.rect.contains(x, z)) return zc;
    return cfg.defaultZone;
}
Vehicle* City::vehicle(const std::string& id) {
    for (auto& v : vehicles) if (v->id == id) return v.get();
    return nullptr;
}

uint8_t Player::stateBits() const {
    uint8_t s = 0;
    if (vehicle) { s |= 1; if (!vehicle->occupants.empty() && vehicle->occupants.front() == playerId) s |= 4; }
    if (linkdead) s |= 2;
    return s;
}
bool Player::inInteractionArea() const {
    if (facility) return facility->cfg.interaction;
    return zone ? zone->interaction : true;
}

// ------------------------------------------------------------------------------------------------

GameServer::GameServer(const ServerConfig& cfg, WorldConfig world, asio::io_context& logicIo, asio::thread_pool& cryptoPool)
    : cfg_(cfg), world_(std::move(world)), logic_(logicIo), crypto_(cryptoPool), tickTimer_(logicIo), secondTimer_(logicIo),
      rng_(std::random_device{}()) {
    dbCfg_ = cfg_.db;
    // Startup work runs synchronously on a dedicated connection before the server accepts players.
    auto conn = db::connect(dbCfg_);
    db::migrate(*conn);
    startTime_ = time::now();
    lastDbOk_ = startTime_;
    tickWindowStart_ = startTime_;

    for (auto& p : world_.products) productById_[p.id] = &p;
    {
        for (auto& r : conn->query("SELECT product_id, remaining FROM product_stock").rows) stockCache_[r.str(0)] = r.i64(1);
    }
    // Cluster mode: a server may host only some cities (cluster.cities); the others are reached by transfer.
    for (auto& id : cfg_.cluster.cities) {
        bool known = false;
        for (auto& cc : world_.cities) known = known || cc.id == id;
        if (!known) throw std::runtime_error("cluster.cities: unknown city " + id);
    }
    for (auto& cc : world_.cities) {
        // Not hosted here: keep an unregistered "shadow" copy (static layout only) for map display.
        bool shadow = cfg_.cluster.enabled && !cfg_.cluster.cities.empty() &&
                      std::find(cfg_.cluster.cities.begin(), cfg_.cluster.cities.end(), cc.id) == cfg_.cluster.cities.end();
        auto c = std::make_unique<City>();
        c->cfg = cc;
        c->status = cc.status;
        c->capacity = cc.capacity;
        c->minLevel = cc.minLevel;
        for (auto& vc : cc.vehicles) {
            auto v = std::make_unique<Vehicle>();
            v->id = vc.id; v->city = c.get(); v->x = vc.x; v->z = vc.z; v->yaw = vc.yaw; v->seats = vc.seats;
            c->vehicles.push_back(std::move(v));
        }
        for (auto& fc : cc.facilities) {
            auto f = std::make_unique<Facility>();
            f->cfg = fc;
            f->city = c.get();
            f->capacity = fc.capacity;
            f->minLevel = fc.minLevel;
            if (fc.type == "sport") {
                f->sport = &world_.sports.at(fc.sport);
                f->instances.assign(static_cast<size_t>(std::max(1, fc.instances)), 0);
            }
            for (auto& rc : fc.rooms) {
                auto r = std::make_unique<EatingRoom>();
                r->cfg = rc;
                r->fac = f.get();
                if (shadow) { f->rooms.push_back(std::move(r)); continue; }
                if (roomById_.contains(rc.id)) throw std::runtime_error("duplicate room id " + rc.id);
                roomById_[rc.id] = r.get();
                f->rooms.push_back(std::move(r));
            }
            c->facilities.push_back(f.get());
            if (shadow) { shadowFacilities_.push_back(std::move(f)); continue; }
            if (facilityById_.contains(fc.id)) throw std::runtime_error("duplicate facility id " + fc.id);
            facilityById_[fc.id] = f.get();
            facilities_.push_back(std::move(f));
        }
        if (shadow) { shadowCities_[cc.id] = std::move(c); continue; }
        cityById_[cc.id] = c.get();
        cities_.push_back(std::move(c));
    }
    for (auto& f : facilities_)
        if (!f->cfg.parent.empty()) {
            auto it = facilityById_.find(f->cfg.parent);
            if (it == facilityById_.end()) throw std::runtime_error("unknown parent facility " + f->cfg.parent);
            f->parent = it->second;
            it->second->children.push_back(f.get());
        }

    // Recovery after restart: restore active reservations, settle in-flight orders.
    {
        int64_t now = time::wallMs();
        std::vector<int64_t> expired;
        for (auto& s : conn->query("SELECT id, room_id, owner_id, started_at, expires_at FROM reservations WHERE status='active'").rows) {
            auto it = roomById_.find(s.str(1));
            if (it == roomById_.end() || s.i64(4) <= now) { expired.push_back(s.i64(0)); continue; }
            auto r = it->second;
            r->reservationId = s.i64(0);
            r->owner = s.i64(2);
            r->startedAtMs = s.i64(3);
            r->expiresAtMs = s.i64(4);
        }
        for (auto id : expired) conn->query("UPDATE reservations SET status='expired' WHERE id=?", {id});
        conn->query("UPDATE orders SET status='delivered' WHERE status='preparing'");
        nextMatchId_ = conn->query("SELECT COALESCE(MAX(id),0) FROM matches").first().i64(0) + 1;
        conn->query("DELETE FROM resume_tokens WHERE expires_at < ?", {now});
        auto ph = conn->query("SELECT COUNT(*), COALESCE(SUM(exhibited),0) FROM photos").first();
        photosTotal_ = ph.i64(0);
        exhibitionsTotal_ = ph.i64(1);
    }
    conn.reset();
    pool_ = std::make_unique<db::Pool>(dbCfg_, dbCfg_.poolSize);
    registerHandlers();
    log::info("database: {} ({} worker{})", dbCfg_.type == "mysql" ? "MySQL " + dbCfg_.host + ":" + std::to_string(dbCfg_.port) + "/" + dbCfg_.database
                                                                : "SQLite " + dbCfg_.path, pool_->size(), pool_->size() == 1 ? "" : "s");
    log::info("world loaded: {} cities, {} facilities, {} products, {} sports", cities_.size(), facilities_.size(),
              world_.products.size(), world_.sports.size());
}

GameServer::~GameServer() {
    if (pool_) { pool_->drain(); pool_->stop(); }
}

void GameServer::registerHandlers() {
    handlers_ = {
        {"hello", &GameServer::opHello}, {"register", &GameServer::opRegister}, {"login", &GameServer::opLogin},
        {"resume", &GameServer::opResume}, {"join", &GameServer::opJoin}, {"logout", &GameServer::opLogout}, {"getProfile", &GameServer::opGetProfile},
        {"listModels", &GameServer::opListModels}, {"selectCharacter", &GameServer::opSelectCharacter},
        {"customize", &GameServer::opCustomize}, {"equip", &GameServer::opEquip}, {"unequip", &GameServer::opUnequip},
        {"inventory", &GameServer::opInventory},
        {"listCities", &GameServer::opListCities}, {"enterCity", &GameServer::opEnterCity}, {"leaveCity", &GameServer::opLeaveCity},
        {"enterVehicle", &GameServer::opEnterVehicle}, {"exitVehicle", &GameServer::opExitVehicle},
        {"devTeleport", &GameServer::opDevTeleport}, {"devGrantExp", &GameServer::opDevGrantExp},
        {"devSetCurrency", &GameServer::opDevSetCurrency}, {"whereAmI", &GameServer::opWhereAmI},
        {"mapStatus", &GameServer::opMapStatus}, {"mapSubscribe", &GameServer::opMapSubscribe}, {"navigate", &GameServer::opNavigate},
        {"chat", &GameServer::opChat}, {"chatHistory", &GameServer::opChatHistory}, {"chatSync", &GameServer::opChatSync},
        {"chatAck", &GameServer::opChatAck}, {"typing", &GameServer::opTyping}, {"conversations", &GameServer::opConversations},
        {"friendRequest", &GameServer::opFriendRequest}, {"friendRespond", &GameServer::opFriendRespond},
        {"friends", &GameServer::opFriends}, {"removeFriend", &GameServer::opRemoveFriend}, {"block", &GameServer::opBlock},
        {"unblock", &GameServer::opUnblock}, {"report", &GameServer::opReport}, {"searchUsers", &GameServer::opSearchUsers},
        {"enterFacility", &GameServer::opEnterFacility}, {"leaveFacility", &GameServer::opLeaveFacility},
        {"facilityInfo", &GameServer::opFacilityInfo}, {"catalog", &GameServer::opCatalog}, {"purchase", &GameServer::opPurchase},
        {"menu", &GameServer::opMenu}, {"orderFood", &GameServer::opOrderFood}, {"cancelOrder", &GameServer::opCancelOrder},
        {"listRooms", &GameServer::opListRooms}, {"reserveRoom", &GameServer::opReserveRoom},
        {"requestJoinRoom", &GameServer::opRequestJoinRoom}, {"respondJoin", &GameServer::opRespondJoin},
        {"enterRoom", &GameServer::opEnterRoom}, {"leaveRoom", &GameServer::opLeaveRoom}, {"releaseRoom", &GameServer::opReleaseRoom},
        {"takePhoto", &GameServer::opTakePhoto}, {"listPhotos", &GameServer::opListPhotos}, {"getPhoto", &GameServer::opGetPhoto},
        {"ratePhoto", &GameServer::opRatePhoto}, {"photoFeedback", &GameServer::opPhotoFeedback},
        {"deletePhoto", &GameServer::opDeletePhoto}, {"setPhotoExhibit", &GameServer::opSetPhotoExhibit},
        {"reportPhoto", &GameServer::opReportPhoto},
        {"activityInfo", &GameServer::opActivityInfo}, {"train", &GameServer::opTrain}, {"players", &GameServer::opPlayers},
        {"invite", &GameServer::opInvite}, {"respondInvite", &GameServer::opRespondInvite}, {"leaveParty", &GameServer::opLeaveParty},
        {"joinQueue", &GameServer::opJoinQueue}, {"leaveQueue", &GameServer::opLeaveQueue}, {"ready", &GameServer::opReady},
        {"leaveMatch", &GameServer::opLeaveMatch}, {"spectate", &GameServer::opSpectate}, {"rankings", &GameServer::opRankings},
        {"skills", &GameServer::opSkills},
    };
}

void GameServer::start() {
    scheduleTick();
    scheduleSecond();
}

// ------------------------------------------------------------------------------------------------
// IO callbacks

void GameServer::onOpen(const std::shared_ptr<net::Session>& s) {
    post([this, s] {
        if (shuttingDown_) { s->close("server shutting down"); return; }
        SessionCtx sc;
        sc.session = s;
        sc.reqBucket = TokenBucket(cfg_.requestBurst, cfg_.requestsPerSec);
        sessions_.emplace(s->id(), std::move(sc));
        log::debug("session {} connected from {}", s->id(), s->remote());
    });
}

void GameServer::onFrame(uint64_t sid, uint16_t type, std::string payload) {
    post([this, sid, type, p = std::move(payload)]() mutable {
        ++messagesIn_;
        switch (type) {
        case net::REQUEST: handleRequest(sid, std::move(p)); break;
        case net::MOVE: handleMove(sid, p); break;
        default: {
            net::NetMetrics::get().protocolErrors++;
            if (auto sc = sessionCtx(sid)) sc->session->close("unknown frame type");
        }
        }
    });
}

void GameServer::onClose(uint64_t sid, const std::string& reason) {
    post([this, sid, reason] {
        auto it = sessions_.find(sid);
        if (it == sessions_.end()) return;
        int64_t uid = it->second.userId;
        sessions_.erase(it);
        if (uid) {
            auto p = player(uid);
            if (p && p->sessionId == sid) onLinkdead(p, reason);
        }
        log::debug("session {} closed: {}", sid, reason);
    });
}

SessionCtx* GameServer::sessionCtx(uint64_t sid) {
    auto it = sessions_.find(sid);
    return it == sessions_.end() ? nullptr : &it->second;
}
Player* GameServer::player(int64_t userId) {
    auto it = players_.find(userId);
    return it == players_.end() ? nullptr : it->second.get();
}

// ------------------------------------------------------------------------------------------------
// Requests

static const std::set<std::string> kPublicOps = {"hello", "register", "login", "resume", "join"};

void GameServer::handleRequest(uint64_t sid, std::string payload) {
    auto sc = sessionCtx(sid);
    if (!sc) return;
    boost::system::error_code ec;
    auto v = json::parse(payload, ec);
    if (ec || !v.is_object()) {
        net::NetMetrics::get().protocolErrors++;
        sendError(*sc, 0, "BAD_REQUEST", "invalid JSON");
        return;
    }
    const auto& o = v.as_object();
    int64_t rid = ju::i64(o, "rid", 0);
    std::string op = ju::str(o, "op");
    if (!sc->reqBucket.take()) { sendError(*sc, rid, "RATE_LIMITED", "too many requests"); return; }
    auto h = handlers_.find(op);
    if (h == handlers_.end()) { sendError(*sc, rid, "UNKNOWN_OP", "unknown op '" + op + "'"); return; }
    Player* p = sc->userId ? player(sc->userId) : nullptr;
    if (!p && !kPublicOps.contains(op)) { sendError(*sc, rid, "NOT_AUTHENTICATED", "login required"); return; }
    Ctx c{*sc, p, rid};
    try {
        auto r = (this->*(h->second))(c, o);
        if (!c.deferred) sendResponse(*sc, rid, std::move(r));
    } catch (const ApiError& e) {
        sendError(*sc, rid, e.code, e.what());
    } catch (const std::exception& e) {
        ++errorsTotal_;
        log::error("error in op {}: {}", op, e.what());
        sendError(*sc, rid, "INTERNAL", "internal error");
    }
}

void GameServer::handleMove(uint64_t sid, const std::string& payload) {
    auto sc = sessionCtx(sid);
    if (!sc || !sc->userId) return;
    auto p = player(sc->userId);
    if (!p || !p->city) return;
    if (payload.size() < 22) { net::NetMetrics::get().protocolErrors++; return; }
    net::ByteReader r(payload);
    uint32_t seq = r.u32();
    float x = r.f32(), y = r.f32(), z = r.f32(), yaw = r.f32();
    uint8_t anim = r.u8();
    (void)r.u8();
    applyMove(p, seq, x, y, z, yaw, anim);
}

void GameServer::sendRaw(SessionCtx& sc, uint16_t type, std::string payload) {
    ++messagesOut_;
    sc.session->send(type, std::move(payload));
}

void GameServer::sendResponse(SessionCtx& sc, int64_t rid, json::object o) {
    o["rid"] = rid;
    o["ok"] = true;
    sendRaw(sc, net::RESPONSE, json::serialize(o));
}

void GameServer::sendError(SessionCtx& sc, int64_t rid, const std::string& code, const std::string& msg) {
    json::object o{{"rid", rid}, {"ok", false}, {"err", code}, {"msg", msg}};
    sendRaw(sc, net::RESPONSE, json::serialize(o));
}

void GameServer::sendEvent(Player* p, const char* ev, json::object o) {
    if (!p || !p->online()) return;
    o["ev"] = ev;
    ++messagesOut_;
    p->session->send(net::EVENT, json::serialize(o));
}

void GameServer::sendEventToUser(int64_t userId, const char* ev, const json::object& o) {
    sendEvent(player(userId), ev, o);
}

Player& GameServer::requirePlayer(Ctx& c) {
    if (!c.p) throw ApiError("NOT_AUTHENTICATED", "login required");
    return *c.p;
}
Player& GameServer::requireCharacter(Ctx& c) {
    auto& p = requirePlayer(c);
    if (p.modelId.empty()) throw ApiError("NO_CHARACTER", "select a character first");
    return p;
}
Player& GameServer::requireCity(Ctx& c) {
    auto& p = requirePlayer(c);
    if (!p.city) throw ApiError("NOT_IN_CITY", "enter a city first");
    return p;
}
void GameServer::devOnly() const {
    if (!cfg_.devMode) throw ApiError("DEV_DISABLED", "developer operations are disabled");
}

// ------------------------------------------------------------------------------------------------
// Session lifecycle

void GameServer::onLinkdead(Player* p, const std::string& reason) {
    p->linkdead = true;
    p->linkdeadSince = time::now();
    p->session.reset();
    p->sessionId = 0;
    p->known.clear();
    p->lastMapSig.clear();
    if (p->matchId) {
        auto it = matches_.find(p->matchId);
        if (it != matches_.end()) it->second->disconnected[p->userId] = time::now();
    }
    log::info("user {} ({}) link-dead: {}", p->userId, p->nickname, reason);
}

void GameServer::removePlayer(Player* p, const std::string& reason) {
    int64_t uid = p->userId;
    leaveQueue(p);
    if (p->matchId) {
        auto it = matches_.find(p->matchId);
        if (it != matches_.end()) playerLeftMatch(p, it->second.get(), true);
        p->matchId = 0;
    }
    if (p->spectating) {
        auto it = matches_.find(p->spectating);
        if (it != matches_.end()) it->second->spectators.erase(uid);
        p->spectating = 0;
    }
    leaveParty(p);
    if (p->city) leaveCity(p, reason);
    for (auto it = invites_.begin(); it != invites_.end();)
        it = (it->second.from == uid || it->second.to == uid) ? invites_.erase(it) : std::next(it);
    if (p->sessionId) {
        if (auto sc = sessionCtx(p->sessionId)) sc->userId = 0;
    }
    if (reason != "transfer") { // a transfer is not a logout: friends keep seeing the user online
        notifyPresence(p, false);
        presenceDel(uid);
    }
    log::info("user {} ({}) removed: {}", uid, p->nickname, reason);
    flushPlayer(p); // write-behind state must reach the DB before the player object goes away
    players_.erase(uid);
}

void GameServer::kickSession(SessionCtx& sc, const std::string& reason) {
    json::object o{{"ev", "kicked"}, {"reason", reason}};
    sc.session->send(net::EVENT, json::serialize(o));
    sc.session->closeAfterFlush("kicked: " + reason);
}

// ------------------------------------------------------------------------------------------------
// Ticks

void GameServer::scheduleTick() {
    auto period = std::chrono::microseconds(1000000 / cfg_.tickRateHz);
    tickTimer_.expires_after(period);
    tickTimer_.async_wait([this](boost::system::error_code ec) {
        if (ec) return;
        auto t0 = time::now();
        try { tick(); } catch (const std::exception& e) { ++errorsTotal_; log::error("tick exception: {}", e.what()); }
        double ms = std::chrono::duration<double, std::milli>(time::now() - t0).count();
        logicBusyNs_ += static_cast<uint64_t>(ms * 1e6);
        tickMsAvg_ = tickMsAvg_ * 0.95 + ms * 0.05;
        tickMsMaxWindow_ = std::max(tickMsMaxWindow_, ms);
        ++ticksInWindow_;
        scheduleTick();
    });
}

void GameServer::scheduleSecond() {
    secondTimer_.expires_after(std::chrono::seconds(1));
    secondTimer_.async_wait([this](boost::system::error_code ec) {
        if (ec) return;
        auto t0 = time::now();
        try { secondTick(); } catch (const std::exception& e) { ++errorsTotal_; log::error("secondTick exception: {}", e.what()); }
        logicBusyNs_ += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(time::now() - t0).count());
        scheduleSecond();
    });
}

void GameServer::tick() {
    ++tickNo_;
    updateInterestAndSnapshots();
}

void GameServer::secondTick() {
    auto now = time::now();
    clusterTick();
    // link-dead expiry
    std::vector<Player*> expired;
    for (auto& [id, p] : players_)
        if (p->linkdead && time::seconds(p->linkdeadSince, now) > cfg_.linkdeadGraceSec) expired.push_back(p.get());
    for (auto p : expired) removePlayer(p, "link-dead grace period expired");

    // invites expiry
    for (auto it = invites_.begin(); it != invites_.end();)
        it = time::seconds(it->second.created, now) > world_.inviteTimeoutSec ? invites_.erase(it) : std::next(it);

    matchmakingTick();
    matchesTick();
    restaurantTick();
    chatTick();
    if (tickNo_ / static_cast<uint64_t>(cfg_.tickRateHz) % static_cast<uint64_t>(std::max(1, cfg_.mapUpdateSec)) == 0) pushMapUpdates();

    // metrics
    auto& nm = net::NetMetrics::get();
    connectRate_.sample(nm.connects);
    disconnectRate_.sample(nm.disconnects);
    errorRate_.sample(errorsTotal_ + nm.protocolErrors + nm.tlsHandshakeFailures);
    msgInRate_.sample(messagesIn_);
    msgOutRate_.sample(messagesOut_);
    bytesInRate_.sample(nm.bytesIn);
    bytesOutRate_.sample(nm.bytesOut);
    for (auto& c : cities_) { c->chatRate.sample(c->chatMessages); c->chatBlockedRate.sample(c->chatBlocked); }
    for (auto& f : facilities_) f->trainingRate.sample(f->trainings);
    double window = time::seconds(tickWindowStart_, now);
    if (window >= 1.0) {
        actualTickHz_ = static_cast<double>(ticksInWindow_) / window;
        tickMsMax_ = tickMsMaxWindow_;
        tickMsMaxWindow_ = 0;
        ticksInWindow_ = 0;
        uint64_t busy = logicBusyNs_.load();
        logicUtil_ = std::min(1.0, static_cast<double>(busy - lastBusyNs_) / (window * 1e9));
        lastBusyNs_ = busy;
        tickWindowStart_ = now;
    }
    flushDirtyPlayers();
    if (tickNo_ / static_cast<uint64_t>(cfg_.tickRateHz) % 10 == 0) {
        dbDo(0, [](db::Connection& cn) {
            auto r = cn.query("SELECT "
                              "SUM(CASE WHEN status='pending' THEN 1 ELSE 0 END), "
                              "SUM(CASE WHEN report_count>0 AND status IN ('approved','pending') THEN 1 ELSE 0 END), "
                              "SUM(CASE WHEN status='approved' AND reviewed=0 THEN 1 ELSE 0 END), "
                              "SUM(CASE WHEN status='approved' THEN 1 ELSE 0 END), "
                              "SUM(CASE WHEN status NOT IN ('deleted','failed') THEN 1 ELSE 0 END), "
                              "SUM(CASE WHEN status IN ('uploading','processing') THEN 1 ELSE 0 END) FROM photos").first();
            return json::object{{"pending", r.i64(0)}, {"reported", r.i64(1)}, {"unreviewed", r.i64(2)}, {"approved", r.i64(3)},
                                {"total", r.i64(4)}, {"uploading", r.i64(5)}, {"updatedAtMs", time::wallMs()}};
        }, [this](json::object* r, const std::string&, const std::string&) { if (r) photoCounts_ = *r; });
    }
    if (!dbPingInFlight_.exchange(true)) {
        auto t0 = std::make_shared<time::TimePoint>(time::now());
        dbDo(0, [](db::Connection& c) { c.query("SELECT 1"); return json::object{}; },
             [this, t0](json::object* r, const std::string& err, const std::string&) {
                 dbPingInFlight_ = false;
                 dbOk_ = r != nullptr;
                 if (r) { dbLatencyMs_ = time::seconds(*t0, time::now()) * 1000.0; lastDbOk_ = time::now(); }
             });
    } else if (time::secondsSince(lastDbOk_) > 10) {
        dbOk_ = false; // ping stuck -> database unhealthy
    }
    // purge stale login throttling state
    for (auto it = failedLogins_.begin(); it != failedLogins_.end();)
        it = it->second.second + std::chrono::seconds(cfg_.lockoutSec) < now ? failedLogins_.erase(it) : std::next(it);
}

// ------------------------------------------------------------------------------------------------
// Admin / telemetry entry points (thread-safe)

void GameServer::postTelemetry(StrCb cb) {
    post([this, cb = std::move(cb)] { cb(200, buildTelemetry()); });
}
void GameServer::postSessions(std::string q, StrCb cb) {
    post([this, q = std::move(q), cb = std::move(cb)] { cb(200, buildSessions(q)); });
}
void GameServer::postAudit(int limit, StrCb cb) {
    post([this, limit, cb = std::move(cb)] { buildAudit(limit, cb); });
}
void GameServer::postPhotos(std::string queue, int limit, int64_t before, StrCb cb) {
    post([this, queue = std::move(queue), limit, before, cb = std::move(cb)] { buildPhotoList(queue, limit, before, cb); });
}
void GameServer::postAdmin(std::string action, json::object body, std::string actor, StrCb cb) {
    post([this, action = std::move(action), body = std::move(body), actor = std::move(actor), cb = std::move(cb)] {
        auto [status, out] = doAdmin(action, body, actor, cb);
        if (status != 0) cb(status, out);
    });
}

void GameServer::requestShutdown(int graceSec, const std::string& reason) {
    post([this, graceSec, reason] {
        if (shuttingDown_) return;
        shuttingDown_ = true;
        status_ = "shutting_down";
        log::warn("shutdown requested ({}), grace {} s", reason, graceSec);
        for (auto& [sid, sc] : sessions_) {
            json::object o{{"ev", "serverShutdown"}, {"inSec", graceSec}};
            sc.session->send(net::EVENT, json::serialize(o));
        }
        auto t = std::make_shared<asio::steady_timer>(logic_, std::chrono::seconds(std::max(0, graceSec)));
        t->async_wait([this, t](boost::system::error_code) { finishShutdown(); });
    });
}

void GameServer::finishShutdown() {
    log::info("finishing shutdown: closing {} sessions, flushing player state", sessions_.size());
    for (auto& [uid, p] : players_) flushPlayer(p.get());
    if (clusterOn()) {
        // leave the registry now (the gateway stops sending players here) and release our presence keys
        vcmd({"DEL", "vc:server:" + cfg_.serverId});
        vcmd({"SREM", "vc:servers", cfg_.serverId});
        for (auto& [uid, p] : players_) presenceDel(uid);
    }
    pool_->drain();
    for (auto& [sid, sc] : sessions_) kickSession(sc, "SERVER_SHUTDOWN");
    // persist reservations etc. are write-through; mark nothing else
    tickTimer_.cancel();
    secondTimer_.cancel();
    auto t = std::make_shared<asio::steady_timer>(logic_, std::chrono::milliseconds(500));
    t->async_wait([this, t](boost::system::error_code) {
        if (onShutdownComplete) onShutdownComplete();
    });
}


// ------------------------------------------------------------------------------------------------
// Async database helpers

void GameServer::dbDo(uint64_t key, DbJob job, std::function<void(json::object*, const std::string&, const std::string&)> done) {
    pool_->submit(key, [this, job = std::move(job), done = std::move(done)](db::Connection& c) mutable {
        auto res = std::make_shared<json::object>();
        std::string err, msg;
        try {
            *res = job(c);
        } catch (const ApiError& e) {
            err = e.code; msg = e.what();
        } catch (const std::exception& e) {
            pool_->noteError();
            log::error("database job error: {}", e.what());
            err = "INTERNAL"; msg = "database error";
        }
        post([res, err, msg, done = std::move(done)] { done(err.empty() ? res.get() : nullptr, err, msg); });
    });
}

void GameServer::dbRespond(Ctx& c, uint64_t key, DbJob job, DbAfter after, std::function<void()> onFail) {
    c.deferred = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid;
    dbDo(key, std::move(job), [this, sid, rid, after = std::move(after), onFail = std::move(onFail)](json::object* r, const std::string& err, const std::string& msg) {
        if (!r) {
            if (onFail) onFail();
            if (auto sc = sessionCtx(sid)) sendError(*sc, rid, err, msg);
            return;
        }
        json::object out = after ? after(std::move(*r)) : std::move(*r);
        if (auto sc = sessionCtx(sid)) sendResponse(*sc, rid, std::move(out));
    });
}

void GameServer::withIdempotency(Ctx& c, const std::string& op, const std::string& key, std::function<json::object(Ctx&)> body) {
    c.deferred = true;
    uint64_t sid = c.sc.session->id();
    int64_t rid = c.rid, uid = c.p->userId;
    dbDo(static_cast<uint64_t>(uid), [uid, key, op](db::Connection& cn) {
        auto prev = idemLookup(cn, uid, key, op);
        return prev ? json::object{{"found", true}, {"resp", *prev}} : json::object{{"found", false}};
    }, [this, sid, rid, uid, body = std::move(body)](json::object* r, const std::string& err, const std::string& msg) {
        auto sc = sessionCtx(sid);
        if (!sc) return;
        if (!r) { sendError(*sc, rid, err, msg); return; }
        if (r->at("found").as_bool()) { sendResponse(*sc, rid, r->at("resp").as_object()); return; }
        Player* p = sc->userId == uid ? player(uid) : nullptr;
        if (!p) { sendError(*sc, rid, "NOT_AUTHENTICATED", "session ended"); return; }
        Ctx c2{*sc, p, rid};
        try {
            auto out = body(c2);
            if (!c2.deferred) sendResponse(*sc, rid, std::move(out));
        } catch (const ApiError& e) {
            sendError(*sc, rid, e.code, e.what());
        } catch (const std::exception& e) {
            ++errorsTotal_;
            log::error("idempotent op error: {}", e.what());
            sendError(*sc, rid, "INTERNAL", "internal error");
        }
    });
}

void GameServer::dbExec(uint64_t key, std::string sql, db::Params params) {
    pool_->submit(key, [sql = std::move(sql), params = std::move(params)](db::Connection& c) { c.query(sql, params); });
}

void GameServer::dbRun(uint64_t key, std::function<void(db::Connection&)> job) { pool_->submit(key, std::move(job)); }

void GameServer::flushPlayer(Player* p) {
    flushChatAcks(p);
    if (!p->dirtyProgress && !p->dirtyAppearance && p->dirtySkills.empty() && p->dirtyRanks.empty()) return;
    // Snapshot the dirty state now (logic thread); the worker only sees copies.
    int64_t uid = p->userId;
    bool prog = p->dirtyProgress, app = p->dirtyAppearance;
    int level = p->level;
    int64_t exp = p->exp;
    std::string model = p->modelId, appearance = json::serialize(p->appearance);
    std::vector<std::tuple<std::string, std::string, double>> skills;
    for (auto& [sport, skill] : p->dirtySkills) skills.emplace_back(sport, skill, skillValue(p, sport, skill));
    std::vector<std::pair<std::string, RankRow>> ranks;
    for (auto& sport : p->dirtyRanks) ranks.emplace_back(sport, rank(p, sport));
    p->dirtyProgress = p->dirtyAppearance = false;
    p->dirtySkills.clear();
    p->dirtyRanks.clear();
    dbRun(static_cast<uint64_t>(uid), [=](db::Connection& c) {
        db::Tx tx(c);
        if (prog) c.query("UPDATE users SET level=?, exp=? WHERE id=?", {level, exp, uid});
        if (app) c.query("UPDATE users SET model_id=?, appearance=? WHERE id=?", {model.empty() ? db::Value() : db::Value(model), appearance, uid});
        for (auto& [sport, skill, v] : skills)
            c.query(c.upsert("INSERT INTO skills(user_id,sport,skill,value) VALUES(?,?,?,?)", "user_id,sport,skill", "value=NEW.value"),
                    {uid, sport, skill, v});
        for (auto& [sport, r] : ranks)
            c.query(c.upsert("INSERT INTO ranks(user_id,sport,rating,wins,losses,matches) VALUES(?,?,?,?,?,?)", "user_id,sport",
                             "rating=NEW.rating, wins=NEW.wins, losses=NEW.losses, matches=NEW.matches"),
                    {uid, sport, r.rating, r.wins, r.losses, r.matches});
        tx.commit();
    });
}

void GameServer::flushDirtyPlayers() {
    for (auto& [uid, p] : players_) flushPlayer(p.get());
}

} // namespace vc::game
