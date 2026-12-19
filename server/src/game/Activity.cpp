// Activity Management System (SRS 9, 10, 11, 12): training, partner selection, waiting rooms (parties),
// matchmaking, competitions, server-authoritative results, rankings, rewards.
#include <algorithm>
#include <cmath>
#include <numeric>

#include "common/Log.h"
#include "game/GameServer.h"

namespace vc::game {

Facility& GameServer::requireSportFacility(Ctx& c, const std::string& facilityId) {
    return requireInFacility(c, facilityId, "sport");
}

std::string GameServer::activityStatus(Player* p) const {
    if (p->matchId) return "in_match";
    if (p->queueFac) return "queued";
    if (p->partyId) return "in_party";
    return "available";
}

double GameServer::playerRating(Player* p, const std::string& sport) {
    auto it = p->ranks.find(sport);
    return it == p->ranks.end() ? world_.startRating : it->second.rating;
}

double GameServer::playerStrength(Player* p, const SportCfg& s) {
    double sum = 0;
    for (auto& sk : s.skills) sum += skillValue(p, s.id, sk);
    double avg = s.skills.empty() ? 0 : sum / static_cast<double>(s.skills.size());
    return 10.0 + avg * 0.8 + std::min(p->level, 50) * 0.4;
}

json::object GameServer::partyJson(Party* party) {
    json::array members;
    for (auto uid : party->members) {
        auto q = player(uid);
        members.push_back(json::object{{"userId", uid}, {"nickname", q ? q->nickname : ""}, {"level", q ? q->level : 0}});
    }
    return {{"partyId", party->id}, {"facilityId", party->fac->cfg.id}, {"leaderUserId", party->leader}, {"members", members},
            {"roomId", "party:" + std::to_string(party->id)}, {"capacity", world_.partyCapacity}};
}

void GameServer::sendPartyUpdate(Party* party) {
    auto o = json::object{{"party", partyJson(party)}};
    for (auto uid : party->members) sendEventToUser(uid, "partyUpdate", o);
}

json::object GameServer::matchJson(Match* m) {
    json::array teams;
    for (auto& t : m->teams) {
        json::array ta;
        for (auto uid : t) {
            auto q = player(uid);
            ta.push_back(json::object{{"userId", uid}, {"nickname", q ? q->nickname : ""}, {"level", q ? q->level : 0},
                                      {"ready", m->ready.contains(uid)}, {"left", m->left.contains(uid)}});
        }
        teams.push_back(ta);
    }
    return {{"matchId", m->id}, {"facilityId", m->fac->cfg.id}, {"sport", m->sport->id}, {"mode", m->mode->id},
            {"state", m->state}, {"teams", teams}, {"judged", m->mode->judged || m->mode->teams == 1},
            {"instanceId", m->instance >= 0 ? json::value(m->fac->cfg.id + "#" + std::to_string(m->instance + 1)) : json::value(nullptr)},
            {"roomId", m->roomId()}, {"spectators", m->spectators.size()},
            {"startedAtMs", m->startedAtMs ? json::value(m->startedAtMs) : json::value(nullptr)}, {"durationSec", m->durationSec},
            {"readyTimeoutSec", world_.readyTimeoutSec}};
}

void GameServer::sendToMatch(Match* m, const char* ev, const json::object& o, bool includeSpectators) {
    for (auto uid : m->participants()) sendEventToUser(uid, ev, o);
    if (includeSpectators)
        for (auto uid : m->spectators) sendEventToUser(uid, ev, o);
}

int64_t GameServer::activeMatches(City* c, bool competitionsOnly) const {
    int64_t n = 0;
    for (auto& [id, m] : matches_) {
        if (m->fac->city != c) continue;
        if (competitionsOnly ? m->state == "running" : (m->state == "running" || m->state == "waiting")) ++n;
    }
    return n;
}

// ------------------------------------------------------------------------------------------------

json::object GameServer::opActivityInfo(Ctx& c, const json::object& req) {
    auto& f = requireSportFacility(c, ju::reqStr(req, "facilityId", 1, 64));
    auto& p = *c.p;
    const SportCfg& s = *f.sport;
    json::array skills;
    for (auto& sk : s.skills) skills.push_back(json::value(sk));
    json::object trainings;
    for (auto& [t, l] : s.trainings) {
        json::array a;
        for (auto& x : l) a.push_back(json::value(x));
        trainings[t] = a;
    }
    json::object modes;
    for (auto& [id, m] : s.modes)
        modes[id] = json::object{{"teamSize", m.teamSize}, {"teams", m.teams}, {"minTeams", m.minTeams}, {"judged", m.judged || m.teams == 1},
                                 {"minLevel", m.minLevel}, {"maxLevel", m.maxLevel}};
    json::array inst;
    for (size_t i = 0; i < f.instances.size(); ++i)
        inst.push_back(json::object{{"id", f.cfg.id + "#" + std::to_string(i + 1)}, {"kind", s.instanceKind},
                                    {"state", f.instances[i] ? "occupied" : "free"},
                                    {"matchId", f.instances[i] ? json::value(f.instances[i]) : json::value(nullptr)}});
    json::object queueLen;
    for (auto& e : f.queue) {
        auto it = queueLen.find(e.mode);
        int64_t n = it == queueLen.end() ? 0 : it->value().as_int64();
        queueLen[e.mode] = n + static_cast<int64_t>(e.members.size());
    }
    json::object mySkills;
    for (auto& sk : s.skills) mySkills[sk] = std::round(skillValue(&p, s.id, sk) * 100.0) / 100.0;
    return {{"sport", s.id}, {"name", s.name}, {"skills", skills}, {"trainings", trainings}, {"modes", modes},
            {"instances", inst}, {"queue", queueLen}, {"mySkills", mySkills}, {"myRating", std::llround(playerRating(&p, s.id))},
            {"status", activityStatus(&p)}};
}

json::object GameServer::opTrain(Ctx& c, const json::object& req) {
    auto& f = requireSportFacility(c, ju::reqStr(req, "facilityId", 1, 64));
    auto& p = *c.p;
    const SportCfg& s = *f.sport;
    auto training = ju::reqStr(req, "training", 1, 64);
    auto it = s.trainings.find(training);
    if (it == s.trainings.end()) throw ApiError("TRAINING_NOT_FOUND", "unknown training for " + s.id);
    if (p.matchId) {
        auto m = matches_.find(p.matchId);
        if (m != matches_.end() && m->second->state == "running") throw ApiError("ALREADY_IN_MATCH");
    }
    auto now = time::now();
    auto lt = p.lastTrainAt.find(s.id);
    if (lt != p.lastTrainAt.end() && time::seconds(lt->second, now) < world_.trainingCooldownSec)
        throw ApiError("COOLDOWN", "training cooldown active");
    p.lastTrainAt[s.id] = now;
    std::uniform_real_distribution<double> var(0.8, 1.2);
    json::object gains, skills;
    for (auto& sk : it->second) {
        double v = skillValue(&p, s.id, sk);
        double g = std::round(1.0 * (1.0 - v / 100.0) * var(rng_) * 100.0) / 100.0; // diminishing returns
        setSkill(&p, s.id, sk, v + g);
        gains[sk] = g;
    }
    for (auto& sk : s.skills) skills[sk] = std::round(skillValue(&p, s.id, sk) * 100.0) / 100.0;
    f.trainings++;
    json::array ach;
    grantAchievement(&p, "first_training", &ach);
    addExp(&p, world_.trainingExp, &ach);
    return {{"sport", s.id}, {"training", training}, {"skills", skills}, {"gains", gains}, {"expGained", world_.trainingExp},
            {"exp", p.exp}, {"level", p.level}, {"achievements", ach}};
}

json::object GameServer::opPlayers(Ctx& c, const json::object& req) {
    auto& f = requireSportFacility(c, ju::reqStr(req, "facilityId", 1, 64));
    int64_t minL = ju::i64(req, "minLevel", 0), maxL = ju::i64(req, "maxLevel", 1000000);
    json::array a;
    for (auto uid : f.members) {
        auto q = player(uid);
        if (!q || q->level < minL || q->level > maxL) continue;
        a.push_back(json::object{{"userId", uid}, {"nickname", q->nickname}, {"level", q->level},
                                 {"rating", std::llround(playerRating(q, f.sport->id))}, {"status", activityStatus(q)},
                                 {"online", q->online()}, {"self", uid == c.p->userId}});
    }
    return {{"players", a}};
}

json::object GameServer::opInvite(Ctx& c, const json::object& req) {
    auto& f = requireSportFacility(c, ju::reqStr(req, "facilityId", 1, 64));
    auto& p = *c.p;
    int64_t target = ju::reqInt(req, "userId", 1, INT64_MAX);
    auto mode = ju::str(req, "mode");
    if (!mode.empty() && !f.sport->modes.contains(mode)) throw ApiError("MODE_NOT_FOUND");
    if (target == p.userId) throw ApiError("BAD_REQUEST", "cannot invite yourself");
    Player* t = player(target);
    if (!t || !t->online() || t->facility != &f) throw ApiError("TARGET_UNAVAILABLE", "player is not in this facility");
    if (t->blocked.contains(p.userId)) throw ApiError("BLOCKED");
    if (t->partyId || t->matchId || t->queueFac) throw ApiError("TARGET_UNAVAILABLE", "player is busy");
    if (p.matchId) throw ApiError("ALREADY_IN_MATCH");
    if (p.partyId) {
        auto& party = parties_.at(p.partyId);
        if (party->leader != p.userId) throw ApiError("NOT_PARTY_LEADER");
        if (static_cast<int>(party->members.size()) >= world_.partyCapacity) throw ApiError("PARTY_FULL");
    }
    Invite inv{nextInviteId_++, p.userId, target, &f, mode, time::now()};
    invites_[inv.id] = inv;
    sendEvent(t, "invite", {{"inviteId", inv.id}, {"fromUserId", p.userId}, {"fromNickname", p.nickname}, {"fromLevel", p.level},
                            {"facilityId", f.cfg.id}, {"mode", ju::nullable(mode)},
                            {"fromRating", std::llround(playerRating(&p, f.sport->id))}});
    return {{"inviteId", inv.id}};
}

json::object GameServer::opRespondInvite(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    int64_t id = ju::reqInt(req, "inviteId", 1, INT64_MAX);
    bool accept = ju::reqBool(req, "accept");
    auto it = invites_.find(id);
    if (it == invites_.end() || it->second.to != p.userId) throw ApiError("INVITE_NOT_FOUND");
    Invite inv = it->second;
    invites_.erase(it);
    Player* from = player(inv.from);
    if (!accept) {
        sendEvent(from, "inviteResponse", {{"inviteId", id}, {"userId", p.userId}, {"accepted", false}});
        return {};
    }
    if (!from || !from->online() || from->facility != inv.fac) throw ApiError("TARGET_UNAVAILABLE", "inviter is no longer available");
    if (p.facility != inv.fac) throw ApiError("NOT_IN_FACILITY");
    if (p.matchId) throw ApiError("ALREADY_IN_MATCH");
    if (from->matchId) throw ApiError("TARGET_UNAVAILABLE", "inviter is in a match");
    leaveQueue(&p);
    leaveParty(&p);
    Party* party = nullptr;
    if (from->partyId) {
        party = parties_.at(from->partyId).get();
        if (static_cast<int>(party->members.size()) >= world_.partyCapacity) throw ApiError("PARTY_FULL");
    } else {
        auto np = std::make_unique<Party>();
        np->id = nextPartyId_++;
        np->fac = inv.fac;
        np->leader = from->userId;
        np->members = {from->userId};
        from->partyId = np->id;
        party = np.get();
        parties_[np->id] = std::move(np);
    }
    if (from->queueFac) leaveQueue(from); // composition changed -> requeue explicitly
    party->members.push_back(p.userId);
    p.partyId = party->id;
    sendPartyUpdate(party);
    sendEvent(from, "inviteResponse", {{"inviteId", id}, {"userId", p.userId}, {"accepted", true}, {"party", partyJson(party)}});
    return {{"party", partyJson(party)}};
}

void GameServer::leaveParty(Player* p) {
    if (!p->partyId) return;
    auto it = parties_.find(p->partyId);
    p->partyId = 0;
    if (it == parties_.end()) return;
    Party* party = it->second.get();
    // a party queued together leaves the queue when its composition changes
    for (auto uid : party->members)
        if (auto q = player(uid); q && q->queueFac) { leaveQueue(q); break; }
    party->members.erase(std::remove(party->members.begin(), party->members.end(), p->userId), party->members.end());
    sendEvent(p, "partyUpdate", {{"party", nullptr}});
    if (party->members.size() < 2) {
        for (auto uid : party->members) {
            if (auto q = player(uid)) { q->partyId = 0; sendEvent(q, "partyUpdate", {{"party", nullptr}}); }
        }
        parties_.erase(it);
        return;
    }
    if (party->leader == p->userId) party->leader = party->members.front();
    sendPartyUpdate(party);
}

json::object GameServer::opLeaveParty(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    if (!p.partyId) throw ApiError("INVALID_STATE", "not in a party");
    leaveParty(&p);
    return {};
}

json::object GameServer::opJoinQueue(Ctx& c, const json::object& req) {
    auto& f = requireSportFacility(c, ju::reqStr(req, "facilityId", 1, 64));
    auto& p = *c.p;
    auto modeId = ju::reqStr(req, "mode", 1, 64);
    auto mit = f.sport->modes.find(modeId);
    if (mit == f.sport->modes.end()) throw ApiError("MODE_NOT_FOUND");
    const ModeCfg& mode = mit->second;
    if (p.matchId) throw ApiError("ALREADY_IN_MATCH");
    if (p.queueFac) throw ApiError("ALREADY_IN_QUEUE");
    std::vector<int64_t> members{p.userId};
    int64_t partyId = 0;
    if (p.partyId) {
        auto& party = parties_.at(p.partyId);
        if (party->leader != p.userId) throw ApiError("NOT_PARTY_LEADER", "only the party leader can queue");
        members = party->members;
        partyId = party->id;
    }
    if (static_cast<int>(members.size()) > mode.teamSize) throw ApiError("PARTY_TOO_LARGE", "party larger than team size");
    double ratingSum = 0;
    for (auto uid : members) {
        auto q = player(uid);
        if (!q || !q->online() || q->facility != &f) throw ApiError("TARGET_UNAVAILABLE", "all party members must be in the facility");
        if (q->matchId) throw ApiError("ALREADY_IN_MATCH");
        if (q->level < mode.minLevel || q->level > mode.maxLevel)
            throw ApiError("LEVEL_TOO_LOW", "mode requires level " + std::to_string(mode.minLevel) + "-" + std::to_string(mode.maxLevel));
        ratingSum += playerRating(q, f.sport->id);
    }
    QueueEntry e;
    e.leader = p.userId;
    e.members = members;
    e.mode = modeId;
    e.since = time::now();
    e.rating = ratingSum / static_cast<double>(members.size());
    e.partyId = partyId;
    f.queue.push_back(e);
    for (auto uid : members) {
        auto q = player(uid);
        q->queueFac = &f;
        if (uid != p.userId) sendEvent(q, "queueStatus", {{"facilityId", f.cfg.id}, {"mode", modeId}, {"queued", true}});
    }
    return {{"queued", true}, {"facilityId", f.cfg.id}, {"mode", modeId}, {"queueSize", f.queue.size()}};
}

void GameServer::leaveQueue(Player* p) {
    Facility* f = p->queueFac;
    if (!f) return;
    for (auto it = f->queue.begin(); it != f->queue.end(); ++it) {
        if (std::find(it->members.begin(), it->members.end(), p->userId) == it->members.end()) continue;
        for (auto uid : it->members) {
            if (auto q = player(uid)) {
                q->queueFac = nullptr;
                if (uid != p->userId) sendEvent(q, "queueStatus", {{"facilityId", f->cfg.id}, {"mode", it->mode}, {"queued", false}});
            }
        }
        f->queue.erase(it);
        break;
    }
    p->queueFac = nullptr;
}

json::object GameServer::opLeaveQueue(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    if (!p.queueFac) throw ApiError("NOT_IN_QUEUE");
    leaveQueue(&p);
    return {};
}

// ------------------------------------------------------------------------------------------------
// Matchmaking

void GameServer::matchmakingTick() {
    auto now = time::now();
    for (auto& fp : facilities_) {
        Facility* f = fp.get();
        if (!f->sport || f->queue.empty()) continue;
        bool formed = true;
        while (formed) {
            formed = false;
            std::set<std::string> modes;
            for (auto& e : f->queue) modes.insert(e.mode);
            for (auto& modeId : modes) {
                const ModeCfg& mode = f->sport->modes.at(modeId);
                std::vector<size_t> cand;
                for (size_t i = 0; i < f->queue.size(); ++i) {
                    auto& e = f->queue[i];
                    if (e.mode != modeId) continue;
                    bool ok = std::all_of(e.members.begin(), e.members.end(), [&](int64_t u) { auto q = player(u); return q && q->online(); });
                    if (ok) cand.push_back(i);
                }
                for (size_t ai = 0; ai < cand.size() && !formed; ++ai) {
                    auto& anchor = f->queue[cand[ai]];
                    double waited = time::seconds(anchor.since, now);
                    double window = world_.ratingWindow + world_.ratingWindowGrowthPerSec * waited;
                    std::vector<std::vector<size_t>> teams;
                    std::vector<int> sizes;
                    auto place = [&](size_t idx) {
                        int n = static_cast<int>(f->queue[idx].members.size());
                        for (size_t t = 0; t < teams.size(); ++t)
                            if (sizes[t] + n <= mode.teamSize) { teams[t].push_back(idx); sizes[t] += n; return; }
                        if (static_cast<int>(teams.size()) < mode.teams) { teams.push_back({idx}); sizes.push_back(n); }
                    };
                    place(cand[ai]);
                    for (size_t bi = 0; bi < cand.size(); ++bi) {
                        if (bi == ai) continue;
                        if (std::fabs(f->queue[cand[bi]].rating - anchor.rating) > window) continue;
                        place(cand[bi]);
                    }
                    int full = static_cast<int>(std::count(sizes.begin(), sizes.end(), mode.teamSize));
                    std::vector<size_t> chosenTeams;
                    if (full == mode.teams) {
                        for (size_t t = 0; t < teams.size(); ++t) chosenTeams.push_back(t);
                    } else if (waited >= world_.queueFillSec) {
                        for (size_t t = 0; t < teams.size(); ++t)
                            if (sizes[t] == mode.teamSize || sizes[t] >= mode.minTeamFill) chosenTeams.push_back(t);
                        if (static_cast<int>(chosenTeams.size()) < mode.minTeams) chosenTeams.clear();
                    }
                    if (chosenTeams.empty()) continue;
                    std::vector<std::vector<QueueEntry>> teamEntries;
                    std::set<size_t> used;
                    for (auto t : chosenTeams) {
                        std::vector<QueueEntry> te;
                        for (auto idx : teams[t]) { te.push_back(f->queue[idx]); used.insert(idx); }
                        teamEntries.push_back(std::move(te));
                    }
                    std::vector<QueueEntry> rest;
                    for (size_t i = 0; i < f->queue.size(); ++i) if (!used.contains(i)) rest.push_back(f->queue[i]);
                    f->queue = std::move(rest);
                    formMatch(f, mode, teamEntries);
                    formed = true;
                }
                if (formed) break; // queue changed: recompute candidates
            }
        }
    }
}

void GameServer::formMatch(Facility* f, const ModeCfg& mode, std::vector<std::vector<QueueEntry>>& teams) {
    auto m = std::make_unique<Match>();
    m->id = nextMatchId_++;
    m->fac = f;
    m->sport = f->sport;
    m->mode = &mode;
    m->created = time::now();
    m->durationSec = world_.matchDurationSec;
    for (auto& te : teams) {
        std::vector<int64_t> t;
        for (auto& e : te) for (auto uid : e.members) t.push_back(uid);
        m->teams.push_back(t);
    }
    for (auto uid : m->participants()) {
        if (auto q = player(uid)) { q->queueFac = nullptr; q->matchId = m->id; }
    }
    Match* raw = m.get();
    matches_[m->id] = std::move(m);
    log::info("match {} formed: {} {} at {} ({} players)", raw->id, raw->sport->id, raw->mode->id, f->cfg.id, raw->participants().size());
    sendToMatch(raw, "matchFound", {{"match", matchJson(raw)}}, false);
}

void GameServer::startMatch(Match* m, int instance) {
    m->state = "running";
    m->instance = instance;
    m->fac->instances[static_cast<size_t>(instance)] = m->id;
    m->started = time::now();
    m->startedAtMs = time::wallMs();
    sendToMatch(m, "matchStarted", {{"matchId", m->id}, {"instanceId", m->fac->cfg.id + "#" + std::to_string(instance + 1)},
                                    {"durationSec", m->durationSec}, {"match", matchJson(m)}});
}

void GameServer::cancelMatch(Match* m, const std::string& reason, bool requeueReady) {
    m->state = "cancelled";
    if (m->instance >= 0) m->fac->instances[static_cast<size_t>(m->instance)] = 0;
    sendToMatch(m, "matchCancelled", {{"matchId", m->id}, {"reason", reason}});
    for (auto uid : m->participants()) {
        auto q = player(uid);
        if (!q) continue;
        q->matchId = 0;
        if (requeueReady && m->ready.contains(uid) && q->online() && q->facility == m->fac && !q->partyId) {
            QueueEntry e{uid, {uid}, m->mode->id, time::now(), playerRating(q, m->sport->id), 0};
            m->fac->queue.push_back(e);
            q->queueFac = m->fac;
            sendEvent(q, "queueStatus", {{"facilityId", m->fac->cfg.id}, {"mode", m->mode->id}, {"queued", true}, {"requeued", true}});
        }
    }
    for (auto uid : m->spectators) if (auto q = player(uid)) q->spectating = 0;
    log::info("match {} cancelled: {}", m->id, reason);
}

void GameServer::playerLeftMatch(Player* p, Match* m, bool forfeit) {
    if (m->state == "finished" || m->state == "cancelled") { p->matchId = 0; return; }
    m->left.insert(p->userId);
    m->ready.erase(p->userId);
    p->matchId = 0;
    sendToMatch(m, "matchPlayerLeft", {{"matchId", m->id}, {"userId", p->userId}, {"forfeit", forfeit}});
    // Record the forfeit as a loss right away.
    if (m->state == "running") {
        auto& r = rank(p, m->sport->id);
        r.losses++;
        r.matches++;
        r.rating = std::max(0.0, r.rating - world_.eloK / 2.0);
        p->dirtyRanks.insert(m->sport->id);
    }
}

json::object GameServer::opReady(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "matchId", 1, INT64_MAX);
    auto it = matches_.find(id);
    if (it == matches_.end() || p.matchId != id) throw ApiError("MATCH_NOT_FOUND");
    Match* m = it->second.get();
    if (m->state != "waiting") throw ApiError("INVALID_STATE", "match already " + m->state);
    m->ready.insert(p.userId);
    sendToMatch(m, "matchReady", {{"matchId", id}, {"userId", p.userId}}, false);
    return {{"match", matchJson(m)}};
}

json::object GameServer::opLeaveMatch(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "matchId", 1, INT64_MAX);
    auto it = matches_.find(id);
    if (it == matches_.end() || p.matchId != id) throw ApiError("MATCH_NOT_FOUND");
    playerLeftMatch(&p, it->second.get(), true);
    return {};
}

json::object GameServer::opSpectate(Ctx& c, const json::object& req) {
    auto& p = requireCity(c);
    int64_t id = ju::reqInt(req, "matchId", 1, INT64_MAX);
    auto it = matches_.find(id);
    if (it == matches_.end()) throw ApiError("MATCH_NOT_FOUND");
    Match* m = it->second.get();
    if (p.facility != m->fac) throw ApiError("NOT_IN_FACILITY", "enter the facility to spectate");
    if (p.matchId == id) throw ApiError("ALREADY_IN_MATCH");
    if (p.spectating && matches_.contains(p.spectating)) matches_[p.spectating]->spectators.erase(p.userId);
    m->spectators.insert(p.userId);
    p.spectating = id;
    return {{"match", matchJson(m)}};
}

json::object GameServer::opRankings(Ctx& c, const json::object& req) {
    requirePlayer(c);
    auto sport = ju::reqStr(req, "sport", 1, 64);
    if (!world_.sports.contains(sport)) throw ApiError("BAD_REQUEST", "unknown sport");
    int64_t limit = std::clamp<int64_t>(ju::i64(req, "limit", 20), 1, 100);
    dbRespond(c, static_cast<uint64_t>(c.p->userId), [sport, limit](db::Connection& cn) {
        json::array a;
        int rankNo = 0;
        for (auto& s : cn.query("SELECT r.user_id, u.nickname, r.rating, r.wins, r.losses, r.matches FROM ranks r JOIN users u ON u.id=r.user_id "
                                "WHERE r.sport=? ORDER BY r.rating DESC, r.wins DESC LIMIT ?", {sport, limit}).rows)
            a.push_back(json::object{{"rank", ++rankNo}, {"userId", s.i64(0)}, {"nickname", s.str(1)}, {"rating", std::llround(s.dbl(2))},
                                     {"wins", s.i64(3)}, {"losses", s.i64(4)}, {"matches", s.i64(5)}});
        return json::object{{"sport", sport}, {"rankings", a}};
    });
    return {};
}

json::object GameServer::opSkills(Ctx& c, const json::object&) {
    auto& p = requirePlayer(c);
    json::object all;
    for (auto& [id, s] : world_.sports) {
        json::object so;
        for (auto& sk : s.skills) so[sk] = std::round(skillValue(&p, id, sk) * 100.0) / 100.0;
        all[id] = so;
    }
    return {{"skills", all}};
}

// ------------------------------------------------------------------------------------------------
// Match lifecycle

void GameServer::matchesTick() {
    auto now = time::now();
    std::vector<int64_t> done;
    for (auto& [id, mp] : matches_) {
        Match* m = mp.get();
        auto active = m->participants();
        if (m->state == "waiting") {
            if (active.empty()) { cancelMatch(m, "all_players_left", false); done.push_back(id); continue; }
            if (!m->left.empty()) { cancelMatch(m, "player_left", true); done.push_back(id); continue; }
            bool allReady = std::all_of(active.begin(), active.end(), [&](int64_t u) { return m->ready.contains(u); });
            if (allReady) {
                for (size_t i = 0; i < m->fac->instances.size(); ++i)
                    if (!m->fac->instances[i]) { startMatch(m, static_cast<int>(i)); break; }
            } else if (time::seconds(m->created, now) > world_.readyTimeoutSec) {
                cancelMatch(m, "ready_timeout", true);
                done.push_back(id);
            }
        } else if (m->state == "running") {
            for (auto it = m->disconnected.begin(); it != m->disconnected.end();) {
                if (time::seconds(it->second, now) > cfg_.matchGraceSec) {
                    int64_t uid = it->first;
                    it = m->disconnected.erase(it);
                    if (auto q = player(uid)) playerLeftMatch(q, m, true);
                } else ++it;
            }
            active = m->participants();
            int teamsWithPlayers = 0;
            for (auto& t : m->teams)
                if (std::any_of(t.begin(), t.end(), [&](int64_t u) { return !m->left.contains(u); })) ++teamsWithPlayers;
            bool multiTeam = m->teams.size() > 1;
            if (active.empty()) { cancelMatch(m, "all_players_left", false); done.push_back(id); continue; }
            if ((multiTeam && teamsWithPlayers <= 1) || time::seconds(m->started, now) >= m->durationSec) {
                finishMatch(m);
                done.push_back(id);
            }
        }
    }
    for (auto id : done) matches_.erase(id);
}

void GameServer::finishMatch(Match* m) {
    m->state = "finished";
    if (m->instance >= 0) m->fac->instances[static_cast<size_t>(m->instance)] = 0;
    const SportCfg& s = *m->sport;
    const ModeCfg& mode = *m->mode;
    size_t nTeams = m->teams.size();
    bool judged = mode.judged || nTeams == 1;
    std::uniform_real_distribution<double> uni(0.75, 1.25);
    std::normal_distribution<double> noise(0.0, 0.8);

    struct TeamRes { double strength = 0, rating = 0, score = 0, expected = 0; bool forfeit = true; json::array judges; };
    std::vector<TeamRes> tr(nTeams);
    for (size_t t = 0; t < nTeams; ++t) {
        int n = 0;
        for (auto uid : m->teams[t]) {
            auto q = player(uid);
            if (!q) continue;
            tr[t].rating += playerRating(q, s.id);
            if (m->left.contains(uid)) continue;
            tr[t].strength += playerStrength(q, s);
            ++n;
        }
        tr[t].rating /= std::max<size_t>(1, m->teams[t].size());
        if (n) { tr[t].strength /= n; tr[t].forfeit = false; }
    }
    int winner = -1;
    if (judged) {
        // Judge scoring (e.g. artistic pair skating): 5 judges 0..10, drop highest & lowest.
        for (auto& t : tr) {
            if (t.forfeit) continue;
            std::vector<double> js;
            for (int j = 0; j < 5; ++j) js.push_back(std::clamp(3.0 + t.strength / 100.0 * 6.0 + noise(rng_), 0.0, 10.0));
            for (auto v : js) t.judges.push_back(std::round(v * 10.0) / 10.0);
            std::sort(js.begin(), js.end());
            t.score = std::round((js[1] + js[2] + js[3]) * 10.0) / 10.0;
            t.expected = std::clamp(15.0 + (t.rating - world_.startRating) / 50.0, 5.0, 27.0);
        }
    } else {
        for (auto& t : tr) {
            if (t.forfeit) { t.score = 0; continue; }
            double perf = t.strength * uni(rng_);
            t.score = std::round(perf * (s.id == "bowling" ? 4.0 : s.id == "basketball" ? 2.0 : 1.0));
        }
    }
    double best = -1;
    for (size_t t = 0; t < nTeams; ++t)
        if (!tr[t].forfeit && tr[t].score > best) { best = tr[t].score; winner = static_cast<int>(t); }
    // Versus matches never end in a draw: a tie at the top is decided by a tiebreak point
    // (otherwise the reported winner would get no rating change).
    if (!(judged && nTeams == 1) && winner >= 0) {
        std::vector<size_t> tied;
        for (size_t t = 0; t < nTeams; ++t)
            if (!tr[t].forfeit && tr[t].score == best) tied.push_back(t);
        if (tied.size() > 1) {
            size_t w = tied[std::uniform_int_distribution<size_t>(0, tied.size() - 1)(rng_)];
            tr[w].score += judged ? 0.1 : 1.0;
            tr[w].score = std::round(tr[w].score * 10.0) / 10.0;
            winner = static_cast<int>(w);
        }
    }

    // rating deltas
    std::vector<double> delta(nTeams, 0.0);
    if (judged && nTeams == 1) {
        if (!tr[0].forfeit) delta[0] = std::clamp(world_.eloK * (tr[0].score - tr[0].expected) / 10.0, -world_.eloK, world_.eloK);
    } else {
        double k = world_.eloK / static_cast<double>(std::max<size_t>(1, nTeams - 1));
        for (size_t a = 0; a < nTeams; ++a)
            for (size_t b = 0; b < nTeams; ++b) {
                if (a == b) continue;
                double ea = 1.0 / (1.0 + std::pow(10.0, (tr[b].rating - tr[a].rating) / 400.0));
                double sa = tr[a].score > tr[b].score ? 1.0 : tr[a].score == tr[b].score ? 0.5 : 0.0;
                if (tr[a].forfeit) sa = 0.0;
                delta[a] += k * (sa - ea);
            }
    }

    json::array teamsOut;
    std::map<int64_t, json::object> selfOut;
    int64_t endedMs = time::wallMs();
    std::vector<db::Params> participantRows;
    for (size_t t = 0; t < nTeams; ++t) {
        bool won = judged && nTeams == 1 ? (!tr[t].forfeit && tr[t].score >= tr[t].expected) : static_cast<int>(t) == winner;
        json::array players;
        for (auto uid : m->teams[t]) {
            auto q = player(uid);
            bool left = m->left.contains(uid);
            double before = q ? playerRating(q, s.id) : world_.startRating;
            double after = before;
            int exp = 0, coins = 0;
            json::object gains;
            json::array ach;
            if (q && !left) {
                auto& r = rank(q, s.id);
                r.rating = std::max(0.0, r.rating + delta[t]);
                after = r.rating;
                r.matches++;
                if (won) r.wins++; else r.losses++;
                q->dirtyRanks.insert(s.id);
                exp = world_.matchParticipationExp + (won ? world_.matchWinExp : 0);
                coins = world_.matchParticipationCurrency + (won ? world_.matchWinCurrency : 0);
                for (auto& sk : s.skills) {
                    double v = skillValue(q, s.id, sk);
                    double g = std::round(0.3 * (1.0 - v / 100.0) * 100.0) / 100.0;
                    setSkill(q, s.id, sk, v + g);
                    gains[sk] = g;
                }
                grantAchievement(q, "first_match", &ach);
                if (won) grantAchievement(q, "first_win", &ach);
                if (s.id == "ice_skating" && mode.teamSize == 2) grantAchievement(q, "skating_pair_performer", &ach);
                addCurrency(q, coins, "match_reward", "match " + std::to_string(m->id));
                addExp(q, exp, &ach);
                selfOut[uid] = json::object{{"expGained", exp}, {"level", q->level}, {"exp", q->exp}, {"skillGains", gains},
                                            {"currencyReward", coins}, {"currency", q->currency}, {"achievements", ach}, {"won", won},
                                            {"ratingBefore", std::llround(before)}, {"ratingAfter", std::llround(after)}};
            }
            participantRows.push_back({m->id, uid, static_cast<int64_t>(t), tr[t].score, before, after, static_cast<int64_t>(exp)});
            players.push_back(json::object{{"userId", uid}, {"nickname", q ? q->nickname : ""}, {"ratingBefore", std::llround(before)},
                                           {"ratingAfter", std::llround(after)}, {"expGained", exp}, {"forfeit", left}});
        }
        json::object to{{"team", static_cast<int64_t>(t)}, {"score", tr[t].score}, {"won", won}, {"forfeit", tr[t].forfeit}, {"players", players}};
        if (judged) { to["judges"] = tr[t].judges; to["expectedScore"] = std::round(tr[t].expected * 10.0) / 10.0; }
        teamsOut.push_back(to);
    }
    json::object result{{"matchId", m->id}, {"facilityId", m->fac->cfg.id}, {"sport", s.id}, {"mode", mode.id},
                        {"judged", judged}, {"winnerTeam", winner >= 0 && !(judged && nTeams == 1) ? json::value(winner) : json::value(nullptr)},
                        {"teams", teamsOut}, {"durationSec", m->durationSec}, {"endedAtMs", endedMs}};
    // Persist the result (REPLACE keeps it idempotent) and flush the participants' progression right away.
    dbRun(static_cast<uint64_t>(m->id), [matchRow = db::Params{m->id, m->fac->cfg.id, s.id, mode.id, m->startedAtMs, endedMs, json::serialize(result)},
                                         participantRows](db::Connection& cn) {
        db::Tx tx(cn);
        cn.query("REPLACE INTO matches(id,facility_id,sport,mode,started_at,ended_at,result) VALUES(?,?,?,?,?,?,?)", matchRow);
        for (auto& row : participantRows)
            cn.query("REPLACE INTO match_participants(match_id,user_id,team,score,rating_before,rating_after,exp_gained) VALUES(?,?,?,?,?,?,?)", row);
        tx.commit();
    });
    for (auto& t : m->teams) for (auto uid : t) if (auto q = player(uid)) flushPlayer(q);
    m->fac->matchesPlayed++;

    for (auto uid : m->participants()) {
        auto q = player(uid);
        if (!q) continue;
        q->matchId = 0;
        json::object ev = result;
        if (selfOut.contains(uid)) ev["self"] = selfOut[uid];
        sendEvent(q, "matchResult", ev);
    }
    for (auto uid : m->spectators) {
        if (auto q = player(uid)) { q->spectating = 0; sendEvent(q, "matchResult", result); }
    }
    log::info("match {} finished ({} {}), winner team {}", m->id, s.id, mode.id, winner);
}

} // namespace vc::game
