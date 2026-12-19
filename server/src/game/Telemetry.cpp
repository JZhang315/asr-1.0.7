// Telemetry snapshot + administrative actions (SRS 24)
#include <algorithm>
#include <cmath>

#include "common/Log.h"
#include "cluster/Redis.h"
#include "game/GameServer.h"
#include "net/Frame.h"
#include "net/NetMetrics.h"

namespace vc::game {

namespace {
double r2(double v) { return std::round(v * 100.0) / 100.0; }
json::value maybe(double v, bool ok) { return ok ? json::value(r2(v)) : json::value(nullptr); }
} // namespace

std::string GameServer::buildTelemetry() {
    auto& nm = net::NetMetrics::get();
    json::object t;
    t["serverId"] = cfg_.serverId;
    t["version"] = VC_VERSION;
    t["timestampMs"] = time::wallMs();
    t["status"] = shuttingDown_ ? "shutting_down" : maintenance_ ? "maintenance" : "online";
    t["host"] = host_ ? json::value(host_->snapshot()) : json::value(nullptr);

    int64_t authenticated = 0, linkdead = 0;
    for (auto& [id, p] : players_) { if (p->linkdead) ++linkdead; else if (p->session) ++authenticated; }
    double successRate = reconnectAttempts_ ? static_cast<double>(reconnectSucceeded_) / static_cast<double>(reconnectAttempts_) : 1.0;
    t["service"] = json::object{
        {"online", !shuttingDown_}, {"version", VC_VERSION}, {"maintenance", maintenance_},
        {"connections", nm.connections.load()}, {"maxConnections", cfg_.maxConnections},
        {"authenticatedSessions", authenticated}, {"linkdeadSessions", linkdead},
        {"connectsPerMin", r2(connectRate_.perMin())}, {"disconnectsPerMin", r2(disconnectRate_.perMin())},
        {"reconnects", json::object{{"attempts", reconnectAttempts_}, {"succeeded", reconnectSucceeded_}, {"restored", reconnectRestored_},
                                    {"successRate", r2(successRate)},
                                    {"avgDurationMs", reconnectDurationCount_ ? json::value(r2(reconnectDurationSumMs_ / static_cast<double>(reconnectDurationCount_))) : json::value(nullptr)}}},
        {"tick", json::object{{"targetHz", cfg_.tickRateHz}, {"actualHz", r2(actualTickHz_)}, {"avgMs", r2(tickMsAvg_)}, {"maxMs", r2(tickMsMax_)}}},
        {"workers", json::object{{"ioThreads", cfg_.ioThreads}, {"logicThreads", 1}, {"cryptoThreads", 2},
                                 {"logicUtilization", r2(logicUtil_)}, {"logicQueueLength", logicQueue_.load()}}},
        {"database", json::object{{"ok", dbOk_}, {"type", dbCfg_.type}, {"lastLatencyMs", r2(dbLatencyMs_)}, {"errors", pool_->errors()},
                                  {"workers", pool_->size()}, {"queueLength", pool_->queued()}, {"avgJobMs", r2(pool_->avgJobMs())},
                                  {"jobsDone", pool_->jobsDone()}}},
        {"errors", json::object{{"total", errorsTotal_ + nm.protocolErrors + nm.tlsHandshakeFailures}, {"perMin", r2(errorRate_.perMin())}}},
        {"tlsHandshakeFailures", nm.tlsHandshakeFailures.load()}, {"protocolErrors", nm.protocolErrors.load()},
        {"sendQueueOverflows", nm.queueOverflows.load()},
        {"processMemoryBytes", host_ ? json::value(static_cast<int64_t>(host_->processRssBytes())) : json::value(nullptr)},
        {"messages", json::object{{"inPerSec", r2(msgInRate_.perSec())}, {"outPerSec", r2(msgOutRate_.perSec())}}},
        {"uptimeSec", static_cast<int64_t>(time::secondsSince(startTime_))},
    };

    // Network
    json::object net;
    auto rtt = computePercentiles(nm.rttWindow.values());
    if (rtt)
        net["rttMs"] = json::object{{"samples", rtt->samples}, {"min", r2(rtt->min)}, {"mean", r2(rtt->mean)}, {"max", r2(rtt->max)},
                                    {"p50", r2(rtt->p50)}, {"p95", r2(rtt->p95)}, {"p99", r2(rtt->p99)}};
    else
        net["rttMs"] = nullptr;
    auto jit = nm.jitterWindow.values();
    double jsum = 0;
    for (double v : jit) jsum += v;
    net["jitterMs"] = maybe(jit.empty() ? 0 : jsum / static_cast<double>(jit.size()), !jit.empty());
    uint64_t pings = nm.pingsSent, lost = nm.pongsLost;
    net["estimatedLossPercent"] = maybe(pings ? 100.0 * static_cast<double>(lost) / static_cast<double>(pings) : 0, pings > 0);
    int64_t retrans = 0;
    bool haveRetrans = false;
    int64_t pending = 0;
    json::object quality{{"good", 0}, {"fair", 0}, {"poor", 0}, {"bad", 0}};
    std::vector<std::pair<double, json::object>> clients;
    for (auto& [sid, sc] : sessions_) {
        auto st = sc.session->stats();
        pending += st.pendingBytes;
        if (st.tcpRetrans >= 0) { retrans += st.tcpRetrans; haveRetrans = true; }
        auto& qv = quality[st.quality];
        qv = qv.as_int64() + 1;
        Player* p = sc.userId ? player(sc.userId) : nullptr;
        json::object co{{"sessionId", sid}, {"userId", p ? json::value(p->userId) : json::value(nullptr)},
                        {"nickname", p ? json::value(p->nickname) : json::value(nullptr)},
                        {"cityId", p && p->city ? json::value(p->city->cfg.id) : json::value(nullptr)},
                        {"rttMs", st.rttAvgMs >= 0 ? json::value(r2(st.rttAvgMs)) : json::value(nullptr)},
                        {"jitterMs", r2(st.jitterMs)}, {"lossPercent", r2(st.lossPercent)},
                        {"rxBytesPerSec", r2(st.rxBytesPerSec)}, {"txBytesPerSec", r2(st.txBytesPerSec)},
                        {"pendingBytes", st.pendingBytes}, {"quality", st.quality}, {"connectedSec", static_cast<int64_t>(st.connectedSec)},
                        {"tcpRetransmissions", st.tcpRetrans >= 0 ? json::value(st.tcpRetrans) : json::value(nullptr)}};
        clients.emplace_back(st.rttAvgMs, std::move(co));
    }
    std::sort(clients.begin(), clients.end(), [](auto& a, auto& b) { return a.first > b.first; });
    json::array ca;
    for (size_t i = 0; i < clients.size() && i < 100; ++i) ca.push_back(clients[i].second);
    net["tcpRetransmissions"] = haveRetrans ? json::value(retrans) : json::value(nullptr);
    net["rxBytesPerSec"] = r2(bytesInRate_.perSec());
    net["txBytesPerSec"] = r2(bytesOutRate_.perSec());
    net["pendingOutgoingBytes"] = pending;
    net["timeouts"] = nm.timeouts.load();
    net["disconnectsPerMin"] = r2(disconnectRate_.perMin());
    net["failedRecoveries"] = failedRecoveries_;
    net["quality"] = quality;
    net["clients"] = ca;
    net["clientsTotal"] = clients.size();
    t["network"] = net;

    // chat counters only: message contents are never exposed in monitoring (SRS 15)
    t["chatService"] = json::object{{"privateStored", chatStored_}, {"duplicatesSuppressed", chatDuplicates_},
                                    {"historyRequests", chatHistoryReqs_}, {"syncRequests", chatSyncReqs_},
                                    {"typingForwarded", typingFwd_}, {"typingDropped", typingDropped_}, {"receiptsSent", receiptsOut_},
                                    {"purged", chatPurged_}, {"liveConversations", liveConvs_.size()},
                                    {"retentionDays", cfg_.chatDmRetentionDays}};
    t["photos"] = photoCounts_.empty() ? json::value(nullptr) : json::value(photoCounts_);
    if (cfg_.cluster.enabled) {
        json::array srv;
        int64_t now = time::wallMs();
        for (auto& [id, rs] : servers_)
            srv.push_back(json::object{{"id", id}, {"host", rs.host}, {"port", rs.port}, {"status", rs.status},
                                       {"alive", rs.alive(now, cfg_.cluster.serverTtlSec)}, {"cities", rs.cities}});
        json::array hosted;
        for (auto& c : cities_) hosted.push_back(json::value(c->cfg.id));
        t["cluster"] = json::object{
            {"enabled", true}, {"redis", redis_ && redis_->connected()}, {"redisSubscriber", redisSub_ && redisSub_->connected()},
            {"registryOk", registryOk_}, {"hostedCities", hosted}, {"servers", srv},
            {"joins", json::object{{"ok", joinsOk_}, {"rejected", joinsRejected_}}}, {"transfersOut", transfersOut_},
            {"remoteKicks", remoteKicks_}, {"messagesIn", clusterMsgsIn_}, {"commandsOut", redis_ ? redis_->commandsTotal() : 0},
            {"redisErrors", redis_ ? redis_->errorsTotal() : 0}, {"redisReconnects", redis_ ? redis_->reconnects() : 0}};
    } else {
        t["cluster"] = json::object{{"enabled", false}};
    }

    // Cities
    json::array cities;
    for (auto& c : cities_) {
        int64_t inUse = 0;
        for (auto& v : c->vehicles) if (!v->occupants.empty()) ++inUse;
        int64_t waitingRooms = 0;
        for (auto& [id, party] : parties_) if (party->fac->city == c.get()) ++waitingRooms;
        for (auto& [id, m] : matches_) if (m->fac->city == c.get() && m->state == "waiting") ++waitingRooms;
        json::object af;
        for (auto code : {"LEVEL_TOO_LOW", "CITY_FULL", "CITY_CLOSED", "NO_CHARACTER", "MAINTENANCE"})
            af[code] = c->admissionFailures.contains(code) ? c->admissionFailures[code] : 0;
        cities.push_back(json::object{
            {"id", c->cfg.id}, {"name", c->cfg.name}, {"status", maintenance_ ? "maintenance" : c->status},
            {"users", c->players.size()}, {"capacity", c->capacity}, {"minLevel", c->minLevel},
            {"vehicles", json::object{{"total", c->vehicles.size()}, {"inUse", inUse}}},
            {"activeActivities", activeMatches(c.get(), false)}, {"activeCompetitions", activeMatches(c.get(), true)},
            {"waitingRooms", waitingRooms},
            {"chat", json::object{{"messagesPerMin", r2(c->chatRate.perMin())}, {"blockedPerMin", r2(c->chatBlockedRate.perMin())},
                                  {"messagesTotal", c->chatMessages}}},
            {"admissionFailures", af}, {"simTimeMsAvg", r2(c->simTimeMsAvg)}});
    }
    t["cities"] = cities;

    // Facilities
    json::array facs;
    int64_t photosTotal = photosTotal_, exhibitionsTotal = exhibitionsTotal_;
    for (auto& fp : facilities_) {
        Facility* f = fp.get();
        json::object st{{"purchases", f->purchases}};
        if (f->cfg.type == "restaurant") {
            int64_t res = 0, pendingOrders = 0;
            for (auto& r : f->rooms) if (r->owner) ++res;
            for (auto& [id, o] : orders_) if (o.fac == f && o.status == "preparing") ++pendingOrders;
            st["reservationsActive"] = res;
            st["roomsTotal"] = f->rooms.size();
            st["ordersPending"] = pendingOrders;
            st["ordersTotal"] = f->ordersTotal;
        }
        if (f->cfg.type == "photo_studio") {
            st["photoUploads"] = f->photoUploads;
            st["photos"] = photosTotal;
            st["exhibitions"] = exhibitionsTotal;
        }
        if (f->sport) {
            int64_t running = 0, waiting = 0, occupied = 0, pairs = 0, waitingRooms = 0;
            for (auto& [id, m] : matches_) {
                if (m->fac != f) continue;
                if (m->state == "running") ++running;
                if (m->state == "waiting") { ++waiting; ++waitingRooms; }
            }
            for (auto& [id, party] : parties_) if (party->fac == f) { ++waitingRooms; if (party->members.size() == 2) ++pairs; }
            for (auto i : f->instances) if (i) ++occupied;
            int64_t q = 0;
            for (auto& e : f->queue) q += static_cast<int64_t>(e.members.size());
            st["matchesRunning"] = running;
            st["matchesWaiting"] = waiting;
            st["matchesPlayed"] = f->matchesPlayed;
            st["waitingRooms"] = waitingRooms;
            st["pairsActive"] = pairs;
            st["queueLength"] = q;
            st["instancesOccupied"] = occupied;
            st["instancesTotal"] = f->instances.size();
            st["trainingsPerMin"] = r2(f->trainingRate.perMin());
            st["trainingsTotal"] = f->trainings;
        }
        facs.push_back(json::object{{"id", f->cfg.id}, {"cityId", f->city->cfg.id}, {"name", f->cfg.name}, {"type", f->cfg.type},
                                    {"category", f->cfg.category}, {"parent", ju::nullable(f->cfg.parent)},
                                    {"sport", f->sport ? json::value(f->sport->id) : json::value(nullptr)},
                                    {"status", f->status()}, {"occupancy", f->occupancy()}, {"capacity", f->capacity},
                                    {"minLevel", f->minLevel}, {"stats", st}});
    }
    t["facilities"] = facs;
    return json::serialize(t);
}

std::string GameServer::buildSessions(const std::string& q) {
    std::string ql = q;
    std::transform(ql.begin(), ql.end(), ql.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    json::array a;
    for (auto& [uid, p] : players_) {
        std::string n = p->nickname;
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        std::string u = p->username;
        std::transform(u.begin(), u.end(), u.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (!ql.empty() && n.rfind(ql, 0) != 0 && u.rfind(ql, 0) != 0) continue;
        json::object o{{"sessionId", p->sessionId ? json::value(p->sessionId) : json::value(nullptr)}, {"userId", uid},
                       {"nickname", p->nickname}, {"level", p->level},
                       {"cityId", p->city ? json::value(p->city->cfg.id) : json::value(nullptr)},
                       {"facilityId", p->facility ? json::value(p->facility->cfg.id) : json::value(nullptr)},
                       {"connected", p->online()}, {"linkdead", p->linkdead}};
        if (p->session) {
            auto st = p->session->stats();
            o["remote"] = p->session->remoteIp();
            o["connectedSec"] = static_cast<int64_t>(st.connectedSec);
            o["rttMs"] = st.rttAvgMs >= 0 ? json::value(r2(st.rttAvgMs)) : json::value(nullptr);
            o["quality"] = st.quality;
        }
        a.push_back(o);
        if (a.size() >= 200) break;
    }
    return json::serialize(json::object{{"sessions", a}, {"total", players_.size()}});
}

void GameServer::buildAudit(int limit, StrCb cb) {
    int64_t lim = std::clamp(limit, 1, 1000);
    dbDo(0, [lim](db::Connection& cn) {
        json::array a;
        for (auto& s : cn.query("SELECT ts, actor, action, params, result FROM admin_audit ORDER BY id DESC LIMIT ?", {lim}).rows) {
            boost::system::error_code ec;
            auto params = json::parse(s.str(3), ec);
            a.push_back(json::object{{"ts", s.i64(0)}, {"actor", s.str(1)}, {"action", s.str(2)},
                                     {"params", ec ? json::value(s.str(3)) : params}, {"result", s.str(4)}});
        }
        return json::object{{"entries", a}};
    }, [cb](json::object* r, const std::string& err, const std::string& msg) {
        if (!r) cb(500, json::serialize(json::object{{"error", msg}}));
        else cb(200, json::serialize(*r));
    });
}

void GameServer::audit(const std::string& actor, const std::string& action, const json::object& params, const std::string& result) {
    dbExec(0, "INSERT INTO admin_audit(ts,actor,action,params,result) VALUES(?,?,?,?,?)",
           {time::wallMs(), actor, action, json::serialize(params), result});
    log::info("ADMIN {} by '{}': {} -> {}", action, actor, json::serialize(params), result);
}

// Returns {status, body}; status 0 means the answer is delivered later through `cb`.
std::pair<int, std::string> GameServer::doAdmin(const std::string& action, const json::object& b, const std::string& actorIn, StrCb cb) {
    std::string actor = actorIn.empty() ? "unknown" : actorIn.substr(0, 64);
    auto fail = [&](int code, const std::string& msg) {
        audit(actor, action, b, "error: " + msg);
        return std::make_pair(code, json::serialize(json::object{{"ok", false}, {"error", msg}}));
    };
    auto ok = [&](json::object extra = {}) {
        audit(actor, action, b, "ok");
        extra["ok"] = true;
        return std::make_pair(200, json::serialize(extra));
    };
    try {
        if (action == "announce") {
            auto text = ju::str(b, "text");
            if (text.empty() || text.size() > 500) return fail(400, "text (1-500 chars) required");
            if (ju::str(b, "scope") == "cluster") {
                if (!clusterOn()) return fail(400, "cluster mode is not enabled");
                vcmd({"PUBLISH", "vc:all", json::serialize(json::object{{"t", "announce"}, {"text", text}})}); // every server incl. this one
                return ok({{"scope", "cluster"}});
            }
            int n = 0;
            broadcastAnnouncement(text, &n);
            return ok({{"delivered", n}});
        }
        if (action == "city") {
            City* c = city(ju::str(b, "cityId"));
            if (!c) return fail(404, "city not found");
            if (auto st = ju::optStr(b, "status")) {
                if (*st != "online" && *st != "maintenance" && *st != "closed") return fail(400, "status must be online|maintenance|closed");
                c->status = *st;
            }
            if (auto cap = ju::optInt(b, "capacity")) { if (*cap < 0 || *cap > 100000) return fail(400, "bad capacity"); c->capacity = static_cast<int>(*cap); }
            if (auto ml = ju::optInt(b, "minLevel")) { if (*ml < 0 || *ml > 1000) return fail(400, "bad minLevel"); c->minLevel = static_cast<int>(*ml); }
            return ok({{"city", json::object{{"id", c->cfg.id}, {"status", c->status}, {"capacity", c->capacity}, {"minLevel", c->minLevel}}}});
        }
        if (action == "facility") {
            Facility* f = facility(ju::str(b, "facilityId"));
            if (!f) return fail(404, "facility not found");
            if (ju::has(b, "open")) f->open = ju::boolean(b, "open", true);
            if (auto cap = ju::optInt(b, "capacity")) { if (*cap < 0 || *cap > 100000) return fail(400, "bad capacity"); f->capacity = static_cast<int>(*cap); }
            if (auto ml = ju::optInt(b, "minLevel")) { if (*ml < 0 || *ml > 1000) return fail(400, "bad minLevel"); f->minLevel = static_cast<int>(*ml); }
            return ok({{"facility", f->infoJson()}});
        }
        if (action == "disconnect" || action == "suspend") {
            int64_t uid = ju::i64(b, "userId", 0);
            auto reason = ju::str(b, "reason", action == "suspend" ? "SUSPENDED" : "DISCONNECTED_BY_ADMIN");
            if (uid <= 0) return fail(400, "userId required");
            if (action == "suspend") {
                int64_t minutes = ju::i64(b, "minutes", 60);
                if (minutes <= 0 || minutes > 525600 * 10) return fail(400, "bad minutes");
                int64_t until = time::wallMs() + minutes * 60000;
                // kick now (if online); the ban itself is written on the user's DB worker
                if (auto p = player(uid)) {
                    if (p->sessionId) if (auto sc = sessionCtx(p->sessionId)) { sc->userId = 0; kickSession(*sc, reason); }
                    removePlayer(p, "admin suspend");
                } else if (clusterOn()) {
                    publishToUser(uid, json::object{{"t", "kick"}, {"uid", uid}, {"reason", reason}}); // on another server
                }
                dbDo(static_cast<uint64_t>(uid), [uid, until, reason](db::Connection& cn) {
                    if (cn.query("UPDATE users SET banned_until=?, ban_reason=? WHERE id=?", {until, reason, uid}).affected == 0)
                        throw ApiError("NOT_FOUND", "user not found");
                    cn.query("DELETE FROM resume_tokens WHERE user_id=?", {uid});
                    return json::object{};
                }, [this, actor, action, b, cb](json::object* r, const std::string&, const std::string& msg) {
                    audit(actor, action, b, r ? "ok" : "error: " + msg);
                    cb(r ? 200 : 404, json::serialize(r ? json::object{{"ok", true}} : json::object{{"ok", false}, {"error", msg}}));
                });
                return {0, ""};
            }
            bool wasOnline = false;
            if (auto p = player(uid)) {
                wasOnline = p->online();
                if (p->sessionId)
                    if (auto sc = sessionCtx(p->sessionId)) { sc->userId = 0; kickSession(*sc, reason); }
                removePlayer(p, "admin " + action);
            } else if (action == "disconnect") {
                if (!clusterOn()) return fail(404, "user not online");
                // maybe on another server: forward the kick there
                publishToUser(uid, json::object{{"t", "kick"}, {"uid", uid}, {"reason", reason}});
                dbExec(static_cast<uint64_t>(uid), "DELETE FROM resume_tokens WHERE user_id=?", {uid});
                return ok({{"wasOnline", nullptr}, {"forwarded", true}});
            }
            dbExec(static_cast<uint64_t>(uid), "DELETE FROM resume_tokens WHERE user_id=?", {uid});
            return ok({{"wasOnline", wasOnline}});
        }
        if (action == "unsuspend") {
            int64_t uid = ju::i64(b, "userId", 0);
            dbDo(static_cast<uint64_t>(uid), [uid](db::Connection& cn) {
                if (cn.query("UPDATE users SET banned_until=0, ban_reason=NULL WHERE id=?", {uid}).affected == 0)
                    throw ApiError("NOT_FOUND", "user not found");
                return json::object{};
            }, [this, actor, action, b, cb](json::object* r, const std::string&, const std::string& msg) {
                audit(actor, action, b, r ? "ok" : "error: " + msg);
                cb(r ? 200 : 404, json::serialize(r ? json::object{{"ok", true}} : json::object{{"ok", false}, {"error", msg}}));
            });
            return {0, ""};
        }
        if (action == "maintenance") {
            maintenance_ = ju::boolean(b, "on", true);
            if (!shuttingDown_) status_ = maintenance_ ? "maintenance" : "online";
            auto s = json::serialize(json::object{{"ev", "maintenance"}, {"on", maintenance_}});
            for (auto& [uid, p] : players_) if (p->online()) p->session->send(net::EVENT, s);
            return ok({{"maintenance", maintenance_}});
        }
        if (action == "photoModerate") {
            int64_t photoId = ju::i64(b, "photoId", 0);
            auto decision = ju::str(b, "decision");
            auto reason = ju::str(b, "reason");
            if (photoId <= 0) return fail(400, "photoId required");
            std::string status = decision == "approve" ? "approved" : decision == "reject" ? "rejected" : decision == "delete" ? "deleted" : "";
            if (status.empty()) return fail(400, "decision must be approve|reject|delete");
            if (decision == "reject" && reason.empty()) return fail(400, "reason required for reject");
            if (reason.size() > 300) return fail(400, "reason too long");
            int64_t now = time::wallMs();
            std::string moderator = actor;
            dbDo(static_cast<uint64_t>(photoId), [=](db::Connection& cn) {
                db::Tx tx(cn);
                auto r = cn.query("SELECT user_id, status FROM photos WHERE id=?", {photoId});
                if (r.empty()) throw ApiError("NOT_FOUND", "photo not found");
                std::string cur = r.first().str(1);
                if (cur == "uploading" || cur == "processing" || cur == "failed")
                    throw ApiError("INVALID_STATE", "photo is not processed (" + cur + ")");
                if (cur == "deleted") throw ApiError("INVALID_STATE", "photo already deleted");
                cn.query("UPDATE photos SET status=?, reviewed=1, report_count=0, moderated_by=?, reject_reason=?, updated_at=? WHERE id=?",
                         {status, moderator, reason.empty() ? db::Value() : db::Value(reason), now, photoId});
                tx.commit();
                return json::object{{"userId", r.first().i64(0)}, {"previous", cur}};
            }, [this, actor, action, b, cb, photoId, status, reason](json::object* r, const std::string& err, const std::string& msg) {
                if (!r) {
                    audit(actor, action, b, "error: " + msg);
                    cb(err == "NOT_FOUND" ? 404 : err == "INVALID_STATE" ? 409 : 500, json::serialize(json::object{{"ok", false}, {"error", msg}}));
                    return;
                }
                audit(actor, action, b, "ok");
                json::object ev{{"photoId", photoId}, {"status", status}};
                if (!reason.empty()) ev["reason"] = reason;
                sendEventToUser(r->at("userId").as_int64(), "photoStatus", ev);
                cb(200, json::serialize(json::object{{"ok", true}, {"photoId", photoId}, {"status", status}, {"previous", r->at("previous")}}));
            });
            return {0, ""};
        }
        if (action == "shutdown") {
            int64_t grace = ju::i64(b, "graceSec", 10);
            if (grace < 0 || grace > 3600) return fail(400, "graceSec 0..3600");
            auto r = ok({{"graceSec", grace}});
            requestShutdown(static_cast<int>(grace), "admin '" + actor + "'");
            return r;
        }
        return fail(404, "unknown admin action");
    } catch (const std::exception& e) {
        ++errorsTotal_;
        return fail(500, e.what());
    }
}

} // namespace vc::game
