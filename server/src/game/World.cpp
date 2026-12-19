// Cities, admission, movement validation, vehicles, interest management, snapshots, map (SRS 4, 16, 23.4)
#include <algorithm>
#include <cmath>

#include "common/Log.h"
#include "game/GameServer.h"
#include "net/Frame.h"

namespace vc::game {

namespace {
uint16_t quantYaw(float yaw) {
    double y = std::fmod(static_cast<double>(yaw), 360.0);
    if (y < 0) y += 360.0;
    return static_cast<uint16_t>(static_cast<uint32_t>(y / 360.0 * 65536.0) & 0xffff);
}
double dist2(const Player* a, const Player* b) {
    double dx = a->x - b->x, dz = a->z - b->z;
    return dx * dx + dz * dz;
}
} // namespace

City* GameServer::city(const std::string& id) {
    auto it = cityById_.find(id);
    return it == cityById_.end() ? nullptr : it->second;
}

json::object GameServer::opListCities(Ctx&, const json::object&) {
    if (clusterOn()) return clusterCitiesJson();
    json::array a;
    for (auto& c : cities_)
        a.push_back(json::object{{"id", c->cfg.id}, {"name", c->cfg.name}, {"status", maintenance_ ? "maintenance" : c->status},
                                 {"users", c->players.size()}, {"capacity", c->capacity}, {"minLevel", c->minLevel}});
    return {{"cities", a}};
}

json::object GameServer::opEnterCity(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    return enterCity(c, p, ju::reqStr(req, "cityId", 1, 64), clusterOn());
}

// Admission (SRS 4.2) + placement. In cluster mode a city that is not hosted here, or whose instance here is full,
// is entered on another server: the player is handed over with a transfer ticket (PROTOCOL.md §9.3).
json::object GameServer::enterCity(Ctx& c, Player& p, const std::string& id, bool allowTransfer) {
    City* ct = city(id);
    if (!ct) {
        const CityCfg* cc = allowTransfer ? cityCfg(id) : nullptr;
        if (!cc) throw ApiError("CITY_NOT_FOUND");
        if (p.modelId.empty()) throw ApiError("NO_CHARACTER", "select a character before entering a city");
        if (p.city) throw ApiError("ALREADY_IN_CITY", "leave the current city first");
        if (maintenance_ || shuttingDown_) throw ApiError("MAINTENANCE", "server maintenance");
        const RemoteServer* s = pickServerForCity(id, true);
        if (!s) {
            bool hosted = false;
            for (auto& [sid, rs] : servers_) if (rs.cities.contains(id) && rs.alive(time::wallMs(), cfg_.cluster.serverTtlSec)) hosted = true;
            if (!registryOk_) throw ApiError("CLUSTER_UNAVAILABLE", "cluster registry unavailable");
            throw ApiError(hosted ? "CITY_FULL" : "CITY_CLOSED", hosted ? "all instances of this city are full" : "city is not available");
        }
        int minLevel = static_cast<int>(ju::i64(s->cities.at(id).as_object(), "minLevel", cc->minLevel));
        if (p.level < minLevel) throw ApiError("LEVEL_TOO_LOW", "city requires level " + std::to_string(minLevel));
        return transferPlayer(c, p, *s, id);
    }
    auto fail = [&](const char* code, const std::string& msg) {
        ct->admissionFailures[code]++;
        throw ApiError(code, msg);
    };
    if (p.modelId.empty()) fail("NO_CHARACTER", "select a character before entering a city");
    if (p.city == ct) throw ApiError("ALREADY_IN_CITY", "already in this city");
    if (p.city) throw ApiError("ALREADY_IN_CITY", "leave the current city first");
    if (maintenance_ || shuttingDown_) fail("MAINTENANCE", "server maintenance");
    if (ct->status != "online") fail("CITY_CLOSED", "city is " + ct->status);
    if (p.level < ct->minLevel) fail("LEVEL_TOO_LOW", "city requires level " + std::to_string(ct->minLevel));
    if (static_cast<int>(ct->players.size()) >= ct->capacity) {
        if (allowTransfer)
            if (const RemoteServer* s = pickServerForCity(id, true)) return transferPlayer(c, p, *s, id); // another instance
        fail("CITY_FULL", "city is at capacity");
    }
    placeInCity(&p, ct);
    json::array vs;
    for (auto& v : ct->vehicles) vs.push_back(v->toJson());
    return {{"cityId", ct->cfg.id}, {"playerId", p.playerId},
            {"spawn", json::object{{"x", p.x}, {"y", p.y}, {"z", p.z}, {"yaw", p.yaw}}},
            {"bounds", json::object{{"minX", 0}, {"minZ", 0}, {"maxX", ct->cfg.width}, {"maxZ", ct->cfg.depth}}},
            {"zone", json::object{{"id", p.zone->id}, {"name", p.zone->name}, {"interaction", p.zone->interaction}}},
            {"players", spawnsFor(&p)}, {"vehicles", vs}, {"tickRate", cfg_.tickRateHz}};
}

void GameServer::placeInCity(Player* p, City* c) {
    std::uniform_real_distribution<double> off(-3.0, 3.0);
    p->city = c;
    p->playerId = nextPlayerId_++;
    if (nextPlayerId_ == 0) nextPlayerId_ = 1;
    p->x = static_cast<float>(std::clamp(c->cfg.spawnX + off(rng_), 0.0, c->cfg.width));
    p->z = static_cast<float>(std::clamp(c->cfg.spawnZ + off(rng_), 0.0, c->cfg.depth));
    p->y = 0;
    p->yaw = static_cast<float>(c->cfg.spawnYaw);
    p->anim = 0;
    p->moveBudget = 0;
    p->lastMoveAt = time::now();
    p->lastInputSeq = 0;
    p->lastAckSent = 0;
    p->correction = false;
    p->zone = &c->zoneAt(p->x, p->z);
    p->known.clear();
    c->players[p->playerId] = p;
    presenceSet(p);
    log::debug("user {} entered {} as player {}", p->userId, c->cfg.id, p->playerId);
}

json::object GameServer::opLeaveCity(Ctx& c, const json::object&) {
    auto& p = requireCity(c);
    leaveQueue(&p);
    leaveParty(&p);
    leaveCity(&p, "left");
    presenceSet(&p);
    return {};
}

void GameServer::leaveCity(Player* p, const std::string& reason) {
    City* c = p->city;
    if (!c) return;
    exitVehicle(p);
    leaveFacility(p, reason, false);
    forgetEntity(p);
    c->players.erase(p->playerId);
    p->city = nullptr;
    p->playerId = 0;
    p->known.clear();
    p->zone = nullptr;
}

void GameServer::forgetEntity(Player* p) {
    if (!p->city) return;
    for (auto& [pid, q] : p->city->players) {
        if (q == p) continue;
        if (q->known.erase(p->playerId)) sendEvent(q, "despawn", {{"playerId", p->playerId}, {"userId", p->userId}});
    }
}

// ------------------------------------------------------------------------------------------------
// Movement

void GameServer::setPosition(Player* p, float x, float y, float z, float yaw, bool resetBudget) {
    p->x = x; p->y = y; p->z = z; p->yaw = yaw;
    if (p->city) p->zone = &p->city->zoneAt(x, z);
    if (resetBudget) { p->moveBudget = 0; p->lastMoveAt = time::now(); }
}

void GameServer::applyMove(Player* p, uint32_t seq, float x, float y, float z, float yaw, uint8_t anim) {
    if (seq <= p->lastInputSeq && p->lastInputSeq - seq < 0x80000000u) return; // stale/duplicate input
    p->lastInputSeq = seq;
    City* c = p->city;
    bool isDriver = p->vehicle && !p->vehicle->occupants.empty() && p->vehicle->occupants.front() == p->playerId;
    if (p->vehicle && !isDriver) return; // passengers follow the vehicle
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(yaw)) { p->correction = true; return; }
    if (x < 0 || z < 0 || x > c->cfg.width || z > c->cfg.depth || y < -5 || y > 100) {
        log::debug("move rejected: user {} seq {} out of bounds ({:.1f},{:.1f},{:.1f})", p->userId, seq, x, y, z);
        p->correction = true;
        return;
    }
    double maxSpeed = (isDriver ? world_.vehicleSpeed : world_.runSpeed) * world_.toleranceFactor;
    auto now = time::now();
    double dt = time::seconds(p->lastMoveAt, now);
    p->lastMoveAt = now;
    p->moveBudget = std::min(p->moveBudget + maxSpeed * dt, maxSpeed * world_.budgetCapSec);
    double dx = x - p->x, dz = z - p->z;
    double d = std::sqrt(dx * dx + dz * dz);
    if (d > p->moveBudget + 0.5) {
        log::debug("move rejected: user {} seq {} dist {:.2f} m budget {:.2f} m dt {:.3f} s", p->userId, seq, d, p->moveBudget, dt);
        p->correction = true; // speed hack / desync -> snap back
        return;
    }
    p->moveBudget = std::max(0.0, p->moveBudget - d);
    setPosition(p, x, y, z, yaw, false);
    p->anim = anim;
    if (isDriver) {
        auto v = p->vehicle;
        v->x = x; v->z = z; v->yaw = yaw;
        for (size_t i = 1; i < v->occupants.size(); ++i) {
            auto it = c->players.find(v->occupants[i]);
            if (it != c->players.end()) setPosition(it->second, x, y, z, yaw, true);
        }
    }
    if (p->facility && !p->facility->cfg.rect.contains(p->x, p->z, 10.0)) leaveFacility(p, "moved_away", true);
}

json::object GameServer::opDevTeleport(Ctx& c, const json::object& req) {
    devOnly();
    auto& p = requireCity(c);
    double x = ju::reqNum(req, "x"), z = ju::reqNum(req, "z");
    if (x < 0 || z < 0 || x > p.city->cfg.width || z > p.city->cfg.depth) throw ApiError("OUT_OF_BOUNDS");
    exitVehicle(&p);
    setPosition(&p, static_cast<float>(x), 0, static_cast<float>(z), p.yaw, true);
    p.correction = true;
    if (p.facility && !p.facility->cfg.rect.contains(p.x, p.z, 10.0)) leaveFacility(&p, "moved_away", true);
    return {{"pos", json::object{{"x", p.x}, {"y", p.y}, {"z", p.z}, {"yaw", p.yaw}}},
            {"zone", json::object{{"id", p.zone->id}, {"interaction", p.zone->interaction}}}};
}

json::object GameServer::opDevGrantExp(Ctx& c, const json::object& req) {
    devOnly();
    auto& p = requirePlayer(c);
    addExp(&p, ju::reqInt(req, "exp", 1, 10000000));
    return {{"profile", profileJson(&p, true)}};
}

json::object GameServer::opDevSetCurrency(Ctx& c, const json::object& req) {
    devOnly();
    auto& p = requirePlayer(c);
    int64_t amount = ju::reqInt(req, "amount", 0, 1000000000);
    addCurrency(&p, amount - p.currency, "dev_adjust", "devSetCurrency");
    return {{"profile", profileJson(&p, true)}};
}

json::object GameServer::opWhereAmI(Ctx& c, const json::object&) {
    auto& p = requireCity(c);
    return {{"cityId", p.city->cfg.id}, {"zoneId", p.zone->id}, {"zoneName", p.zone->name},
            {"interaction", p.inInteractionArea()},
            {"facilityId", p.facility ? json::value(p.facility->cfg.id) : json::value(nullptr)},
            {"pos", json::object{{"x", p.x}, {"y", p.y}, {"z", p.z}, {"yaw", p.yaw}}}};
}

// ------------------------------------------------------------------------------------------------
// Vehicles

void GameServer::broadcastVehicle(Vehicle* v) {
    json::object o{{"vehicle", v->toJson()}};
    for (auto& [pid, q] : v->city->players) sendEvent(q, "vehicle", o);
}

json::object GameServer::opEnterVehicle(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    auto id = ju::reqStr(req, "vehicleId", 1, 64);
    Vehicle* v = p.city->vehicle(id);
    if (!v) throw ApiError("VEHICLE_NOT_FOUND");
    if (p.vehicle) throw ApiError("INVALID_STATE", "already in a vehicle");
    double dx = v->x - p.x, dz = v->z - p.z;
    if (std::sqrt(dx * dx + dz * dz) > world_.vehicleEnterDistance) throw ApiError("TOO_FAR", "walk closer to the vehicle");
    if (static_cast<int>(v->occupants.size()) >= v->seats) throw ApiError("VEHICLE_FULL");
    if (p.facility) leaveFacility(&p, "entered_vehicle", true);
    v->occupants.push_back(p.playerId);
    p.vehicle = v;
    setPosition(&p, static_cast<float>(v->x), 0, static_cast<float>(v->z), static_cast<float>(v->yaw), true);
    broadcastVehicle(v);
    bool driver = v->occupants.front() == p.playerId;
    return {{"vehicleId", v->id}, {"seat", v->occupants.size() - 1}, {"driver", driver},
            {"pos", json::object{{"x", p.x}, {"y", p.y}, {"z", p.z}, {"yaw", p.yaw}}}};
}

void GameServer::exitVehicle(Player* p) {
    Vehicle* v = p->vehicle;
    if (!v) return;
    v->occupants.erase(std::remove(v->occupants.begin(), v->occupants.end(), p->playerId), v->occupants.end());
    p->vehicle = nullptr;
    float nx = static_cast<float>(std::clamp(v->x + 2.0, 0.0, p->city ? p->city->cfg.width : v->x + 2.0));
    setPosition(p, nx, 0, static_cast<float>(v->z), p->yaw, true);
    p->correction = true;
    broadcastVehicle(v);
}

json::object GameServer::opExitVehicle(Ctx& c, const json::object&) {
    auto& p = requireCity(c);
    if (!p.vehicle) throw ApiError("NOT_IN_VEHICLE");
    exitVehicle(&p);
    return {{"pos", json::object{{"x", p.x}, {"y", p.y}, {"z", p.z}, {"yaw", p.yaw}}}};
}

// ------------------------------------------------------------------------------------------------
// Interest management + snapshots

json::object GameServer::spawnJson(Player* q) {
    return {{"playerId", q->playerId}, {"userId", q->userId}, {"nickname", q->nickname}, {"level", q->level},
            {"modelId", q->modelId}, {"appearance", q->appearance}, {"x", q->x}, {"y", q->y}, {"z", q->z},
            {"yaw", q->yaw}, {"anim", q->anim}, {"state", q->stateBits()},
            {"vehicleId", q->vehicle ? json::value(q->vehicle->id) : json::value(nullptr)}};
}

static std::vector<Player*> interestSet(Player* p, double radius, int maxN) {
    std::vector<std::pair<double, Player*>> cand;
    double r2 = radius * radius;
    for (auto& [pid, q] : p->city->players) {
        if (q == p) continue;
        double d = dist2(p, q);
        if (d <= r2) cand.emplace_back(d, q);
    }
    if (static_cast<int>(cand.size()) > maxN) {
        std::nth_element(cand.begin(), cand.begin() + maxN, cand.end(), [](auto& a, auto& b) { return a.first < b.first; });
        cand.resize(static_cast<size_t>(maxN));
    }
    std::vector<Player*> out;
    out.reserve(cand.size());
    for (auto& [d, q] : cand) out.push_back(q);
    return out;
}

json::array GameServer::spawnsFor(Player* p) {
    json::array a;
    p->known.clear();
    for (auto q : interestSet(p, world_.interestRadius, world_.maxInterest)) {
        a.push_back(spawnJson(q));
        p->known[q->playerId] = KnownEntity{q->x, q->y, q->z, quantYaw(q->yaw), q->anim, q->stateBits(), false};
    }
    return a;
}

void GameServer::updateInterestAndSnapshots() {
    int hz = cfg_.tickRateHz;
    uint64_t nearEvery = static_cast<uint64_t>(std::max(1, hz / std::max(1, world_.nearHz)));
    uint64_t farEvery = static_cast<uint64_t>(std::max(1, hz / std::max(1, world_.farHz)));
    bool reevaluate = tickNo_ % 5 == 0;
    for (auto& c : cities_) {
        auto t0 = time::now();
        for (auto& [pid, p] : c->players) {
            if (!p->online()) continue;
            uint64_t ne = nearEvery, fe = farEvery;
            // adaptive update rate for degraded links (SRS 23.3/23.4)
            double rtt = p->session->rttMs();
            if (rtt > 400 || p->session->pendingBytes() > 32 * 1024) { ne *= 2; fe *= 2; }
            buildSnapshot(p, tickNo_ % ne == 0, tickNo_ % fe == 0, reevaluate);
        }
        double ms = std::chrono::duration<double, std::milli>(time::now() - t0).count();
        c->simTimeMsAvg = c->simTimeMsAvg * 0.95 + ms * 0.05;
    }
}

void GameServer::buildSnapshot(Player* p, bool nearDue, bool farDue, bool reevaluate) {
    City* c = p->city;
    if (reevaluate) {
        auto set = interestSet(p, world_.interestRadius, world_.maxInterest);
        std::unordered_map<uint32_t, Player*> next;
        for (auto q : set) next[q->playerId] = q;
        for (auto it = p->known.begin(); it != p->known.end();) {
            if (!next.contains(it->first)) {
                sendEvent(p, "despawn", {{"playerId", it->first}, {"reason", "out_of_range"}});
                it = p->known.erase(it);
            } else ++it;
        }
        for (auto& [qid, q] : next) {
            if (p->known.contains(qid)) continue;
            sendEvent(p, "spawn", {{"player", spawnJson(q)}});
            p->known[qid] = KnownEntity{q->x, q->y, q->z, quantYaw(q->yaw), q->anim, q->stateBits(), false};
        }
    }
    if (p->session->snapshotPending()) return; // previous snapshot not yet on the wire -> skip (coalescing)
    if (!nearDue && !farDue && !p->correction) return;

    net::ByteWriter w(64);
    w.u32(static_cast<uint32_t>(tickNo_));
    w.u32(p->lastInputSeq);
    uint8_t flags = p->correction ? 1 : 0;
    w.u8(flags);
    if (p->correction) { w.f32(p->x); w.f32(p->y); w.f32(p->z); w.f32(p->yaw); }
    size_t countPos = w.size();
    w.u16(0);
    uint16_t count = 0;
    double near2 = world_.nearRadius * world_.nearRadius;
    for (auto it = p->known.begin(); it != p->known.end();) {
        auto qi = c->players.find(it->first);
        if (qi == c->players.end()) {
            sendEvent(p, "despawn", {{"playerId", it->first}, {"reason", "left"}});
            it = p->known.erase(it);
            continue;
        }
        Player* q = qi->second;
        auto& k = it->second;
        ++it;
        bool due = dist2(p, q) <= near2 ? nearDue : farDue;
        if (!due) continue;
        uint16_t yq = quantYaw(q->yaw);
        uint8_t st = q->stateBits();
        bool changed = std::fabs(k.x - q->x) > 0.01f || std::fabs(k.y - q->y) > 0.01f || std::fabs(k.z - q->z) > 0.01f ||
                       k.yawQ != yq || k.anim != q->anim || k.state != st || k.dirty;
        if (!changed) continue;
        if (count == 65535) break;
        w.u32(q->playerId); w.f32(q->x); w.f32(q->y); w.f32(q->z); w.u16(yq); w.u8(q->anim); w.u8(st);
        k = KnownEntity{q->x, q->y, q->z, yq, q->anim, st, false};
        ++count;
    }
    bool ackChanged = p->lastInputSeq != p->lastAckSent && nearDue;
    if (count == 0 && !p->correction && !ackChanged) return;
    std::string buf = w.take();
    std::memcpy(buf.data() + countPos, &count, 2);
    p->correction = false;
    p->lastAckSent = p->lastInputSeq;
    ++messagesOut_;
    p->session->sendSnapshot(std::move(buf));
}

// ------------------------------------------------------------------------------------------------
// Map (SRS 16)

json::object GameServer::mapJson(City* c, Player* viewer) {
    json::object city{{"id", c->cfg.id}, {"name", c->cfg.name}, {"status", maintenance_ ? "maintenance" : c->status},
                      {"users", c->players.size()}, {"capacity", c->capacity}, {"minLevel", c->minLevel},
                      {"width", c->cfg.width}, {"depth", c->cfg.depth}};
    json::array zones;
    for (auto& z : c->cfg.zones)
        zones.push_back(json::object{{"id", z.id}, {"name", z.name}, {"interaction", z.interaction}, {"rect", z.rect.toJson()}});
    zones.push_back(json::object{{"id", c->cfg.defaultZone.id}, {"name", c->cfg.defaultZone.name},
                                 {"interaction", c->cfg.defaultZone.interaction}, {"rect", c->cfg.defaultZone.rect.toJson()}, {"default", true}});
    json::array roads;
    for (auto& r : c->cfg.roads) {
        json::array pts;
        for (auto& [x, z] : r.points) pts.push_back(json::array{x, z});
        roads.push_back(json::object{{"id", r.id}, {"name", r.name}, {"kind", r.kind}, {"width", r.width}, {"points", pts}});
    }
    json::array facs;
    for (auto f : c->facilities) {
        auto o = f->infoJson();
        // L4 sections / activity locations
        json::array sections;
        for (auto& r : f->rooms)
            sections.push_back(json::object{{"id", r->cfg.id}, {"name", r->cfg.name}, {"kind", "room"},
                                            {"status", r->owner ? "reserved" : "free"}, {"occupancy", r->members.size()},
                                            {"capacity", r->cfg.capacity}, {"minLevel", r->cfg.minLevel}});
        json::array acts;
        if (f->sport) {
            for (size_t i = 0; i < f->instances.size(); ++i) {
                int64_t mid = f->instances[i];
                int occ = 0;
                if (mid && matches_.contains(mid)) occ = static_cast<int>(matches_[mid]->participants().size());
                sections.push_back(json::object{{"id", f->cfg.id + "#" + std::to_string(i + 1)},
                                                {"name", f->sport->instanceKind + " " + std::to_string(i + 1)},
                                                {"kind", f->sport->instanceKind}, {"status", mid ? "occupied" : "free"},
                                                {"occupancy", occ}, {"matchId", mid ? json::value(mid) : json::value(nullptr)}});
            }
            for (auto& [mid, m] : matches_)
                if (m->fac == f && (m->state == "waiting" || m->state == "running"))
                    acts.push_back(json::object{{"matchId", mid}, {"mode", m->mode->id}, {"state", m->state},
                                                {"participants", m->participants().size()}});
        }
        o["sections"] = sections;
        o["activities"] = acts;
        facs.push_back(o);
    }
    json::array vs;
    for (auto& v : c->vehicles) vs.push_back(v->toJson());
    json::object m{{"city", city}, {"zones", zones}, {"roads", roads}, {"facilities", facs}, {"vehicles", vs},
                   {"updatedAtMs", time::wallMs()}};
    if (viewer && viewer->city == c)
        m["self"] = json::object{{"x", viewer->x}, {"z", viewer->z}, {"zoneId", viewer->zone ? viewer->zone->id : ""},
                                 {"facilityId", viewer->facility ? json::value(viewer->facility->cfg.id) : json::value(nullptr)}};
    else
        m["self"] = nullptr;
    return m;
}

json::object Facility::infoJson() const {
    json::array services;
    const std::string& t = cfg.type;
    auto add = [&](std::initializer_list<const char*> l) { for (auto s : l) services.push_back(json::value(s)); };
    if (t == "shop" || t == "department_store") add({"browse", "purchase", "chat"});
    else if (t == "restaurant") add({"menu", "order", "reserve_room", "chat"});
    else if (t == "photo_studio") add({"take_photo", "exhibition", "rate", "feedback", "chat"});
    else if (t == "sport") add({"training", "partner_selection", "waiting_room", "matchmaking", "competition", "spectate", "chat"});
    else if (t == "sports_center") add({"sections"});
    json::object o{{"id", cfg.id}, {"name", cfg.name}, {"type", cfg.type}, {"category", cfg.category},
                   {"cityId", city ? city->cfg.id : ""}, {"parent", ju::nullable(cfg.parent)},
                   {"rect", cfg.rect.toJson()}, {"entrance", json::object{{"x", cfg.entranceX}, {"z", cfg.entranceZ}}},
                   {"status", status()}, {"occupancy", occupancy()}, {"capacity", capacity}, {"minLevel", minLevel},
                   {"interaction", cfg.interaction}, {"services", services}};
    if (sport) o["sport"] = sport->id;
    return o;
}

std::string GameServer::mapSignature(City* c) {
    std::string s = c->status + "|" + std::to_string(c->players.size()) + "|" + std::to_string(c->capacity) + (maintenance_ ? "M" : "");
    for (auto f : c->facilities) s += "|" + f->cfg.id + ":" + std::to_string(f->occupancy()) + ":" + std::to_string(f->capacity) + ":" + f->status();
    return s;
}

void GameServer::pushMapUpdates() {
    std::unordered_map<City*, std::pair<std::string, json::object>> cache;
    for (auto& [uid, p] : players_) {
        if (!p->mapSubscribed || !p->online() || !p->city) continue;
        auto it = cache.find(p->city);
        if (it == cache.end()) {
            City* c = p->city;
            json::array facs;
            for (auto f : c->facilities)
                facs.push_back(json::object{{"id", f->cfg.id}, {"status", f->status()}, {"occupancy", f->occupancy()}, {"capacity", f->capacity}});
            json::object o{{"cityId", c->cfg.id},
                           {"city", json::object{{"users", c->players.size()}, {"status", maintenance_ ? "maintenance" : c->status}, {"capacity", c->capacity}}},
                           {"facilities", facs}, {"updatedAtMs", time::wallMs()}};
            it = cache.emplace(c, std::make_pair(mapSignature(c), std::move(o))).first;
        }
        if (p->lastMapSig == it->second.first) continue;
        p->lastMapSig = it->second.first;
        sendEvent(p.get(), "mapUpdate", it->second.second);
    }
}

json::object GameServer::opMapStatus(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto id = ju::str(req, "cityId");
    City* ct = id.empty() ? p.city : city(id);
    if (!ct && !id.empty()) {
        // cluster: a city hosted by other servers -> static layout + cluster-wide totals (no live facility state)
        auto sh = shadowCities_.find(id);
        if (sh == shadowCities_.end()) throw ApiError("CITY_NOT_FOUND");
        auto m = mapJson(sh->second.get(), &p);
        auto& cityObj = m["city"].as_object();
        json::array servers;
        int64_t users = 0, cap = 0;
        std::string st = "closed";
        int64_t now = time::wallMs();
        for (auto& [sid, rs] : servers_) {
            auto ci = rs.cities.if_contains(id);
            if (!ci || !ci->is_object() || !rs.alive(now, cfg_.cluster.serverTtlSec)) continue;
            auto& o = ci->as_object();
            servers.push_back(json::value(sid));
            if (rs.status == "online" && ju::str(o, "status", "online") == "online") {
                users += ju::i64(o, "users", 0);
                cap += ju::i64(o, "capacity", 0);
                st = "online";
            }
        }
        cityObj["users"] = users;
        cityObj["capacity"] = cap;
        cityObj["status"] = st;
        m["live"] = false;           // facility occupancy/activities are only known to the hosting servers
        m["servers"] = servers;
        return {{"map", m}};
    }
    if (!ct) throw ApiError(id.empty() ? "NOT_IN_CITY" : "CITY_NOT_FOUND");
    return {{"map", mapJson(ct, &p)}};
}

json::object GameServer::opMapSubscribe(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    p.mapSubscribed = ju::boolean(req, "on", true);
    p.lastMapSig.clear();
    return {{"on", p.mapSubscribed}, {"intervalSec", cfg_.mapUpdateSec}};
}

json::object GameServer::opNavigate(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    auto f = facility(ju::reqStr(req, "facilityId", 1, 64));
    if (!f) throw ApiError("FACILITY_NOT_FOUND");
    json::object o{{"target", json::object{{"x", f->cfg.entranceX}, {"z", f->cfg.entranceZ}}}};
    if (f->city != p.city) {
        o["accessible"] = false;
        o["reason"] = "OTHER_CITY";
        o["distance"] = nullptr;
        return o;
    }
    double dx = f->cfg.entranceX - p.x, dz = f->cfg.entranceZ - p.z;
    o["distance"] = std::round(std::sqrt(dx * dx + dz * dz) * 10.0) / 10.0;
    std::string reason;
    if (f->status() == "closed") reason = "FACILITY_CLOSED";
    else if (p.level < f->minLevel || (f->parent && p.level < f->parent->minLevel)) reason = "LEVEL_TOO_LOW";
    else if (f->status() == "full") reason = "FACILITY_FULL";
    o["accessible"] = reason.empty();
    if (!reason.empty()) o["reason"] = reason;
    // straight-line waypoint list (route guidance is TBD in the SRS)
    o["waypoints"] = json::array{json::array{p.x, p.z}, json::array{f->cfg.entranceX, f->cfg.entranceZ}};
    return o;
}

} // namespace vc::game
