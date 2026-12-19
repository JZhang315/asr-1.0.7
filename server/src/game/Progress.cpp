// Progression (level/EXP), currency, achievements, skills, ranks, idempotency (SRS 2.3, 12, 13, 23.3)
//
// Persistence model:
//  * level/EXP, skills, ranks, appearance: kept in memory (authoritative while the user is online on this server)
//    and written behind by flushPlayer() about once per second, on logout and on shutdown.
//  * money: every change is a DB transaction routed to the user's DB worker (FIFO per user).
//  * achievements: append-only insert, routed to the user's worker.
#include <cmath>

#include "common/Log.h"
#include "game/GameServer.h"

namespace vc::game {

int GameServer::levelForExp(int64_t exp) const {
    if (exp <= 0) return 0;
    return static_cast<int>(std::floor(std::sqrt(static_cast<double>(exp) / world_.expPerLevelFactor)));
}

void GameServer::sendProfileUpdate(Player* p) {
    sendEvent(p, "profileUpdate", {{"profile", json::object{{"userId", p->userId}, {"level", p->level}, {"exp", p->exp},
                                                            {"currency", p->currency}}}});
}

void GameServer::addExp(Player* p, int64_t exp, json::array* newAchievements) {
    if (exp <= 0) return;
    p->exp += exp;
    int before = p->level;
    p->level = levelForExp(p->exp);
    markProgress(p);
    if (p->level != before) {
        if (p->level >= 5) grantAchievement(p, "level_5", newAchievements);
        if (p->level >= 10) grantAchievement(p, "level_10", newAchievements);
        log::info("user {} reached level {}", p->userId, p->level);
    }
    sendProfileUpdate(p);
}

bool GameServer::addCurrency(Player* p, int64_t delta, const std::string& kind, const std::string& ref) {
    if (p->currency + delta < 0) return false;
    int64_t uid = p->userId, now = time::wallMs();
    p->currency += delta;
    dbRun(static_cast<uint64_t>(uid), [=](db::Connection& c) {
        // relative update: correct even if an earlier in-flight money operation of this user is rolled back
        db::Tx tx(c);
        c.query("UPDATE users SET currency=currency+? WHERE id=?", {delta, uid});
        int64_t bal = c.query("SELECT currency FROM users WHERE id=?", {uid}).first().i64(0);
        c.query("INSERT INTO transactions(user_id,kind,amount,balance_after,ref,created_at) VALUES(?,?,?,?,?,?)",
                {uid, kind, delta, bal, ref, now});
        tx.commit();
    });
    return true;
}

void GameServer::grantAchievement(Player* p, const std::string& code, json::array* out) {
    if (p->achievements.contains(code)) return;
    p->achievements.insert(code);
    dbRun(static_cast<uint64_t>(p->userId), [uid = p->userId, code, now = time::wallMs()](db::Connection& c) {
        c.query(c.insertIgnore() + " INTO achievements(user_id,code,earned_at) VALUES(?,?,?)", {uid, code, now});
    });
    if (out) out->push_back(json::value(code));
}

double GameServer::skillValue(Player* p, const std::string& sport, const std::string& skill) {
    auto it = p->skills.find(sport);
    if (it == p->skills.end()) return 0;
    auto jt = it->second.find(skill);
    return jt == it->second.end() ? 0 : jt->second;
}

void GameServer::setSkill(Player* p, const std::string& sport, const std::string& skill, double v) {
    p->skills[sport][skill] = std::clamp(v, 0.0, 100.0);
    p->dirtySkills.insert({sport, skill});
}

RankRow& GameServer::rank(Player* p, const std::string& sport) {
    auto it = p->ranks.find(sport);
    if (it == p->ranks.end()) it = p->ranks.emplace(sport, RankRow{world_.startRating, 0, 0, 0}).first;
    return it->second;
}

std::string GameServer::requireIdemKey(const json::object& req) {
    auto k = ju::str(req, "idempotencyKey");
    if (k.size() < 8 || k.size() > 64) throw ApiError("BAD_REQUEST", "idempotencyKey (8-64 chars) is required");
    return k;
}

// Runs inside the operation's DB transaction (on a worker).
std::optional<json::object> GameServer::idemLookup(db::Connection& c, int64_t userId, const std::string& key, const std::string& op) {
    auto r = c.query("SELECT op, response FROM idempotency WHERE user_id=? AND idem_key=?", {userId, key});
    if (r.empty()) return std::nullopt;
    if (r.first().str(0) != op) throw ApiError("BAD_REQUEST", "idempotencyKey already used for a different operation");
    auto o = json::parse(r.first().str(1)).as_object();
    o["replayed"] = true;
    return o;
}

void GameServer::idemStore(db::Connection& c, int64_t userId, const std::string& key, const std::string& op, const json::object& resp) {
    c.query("INSERT INTO idempotency(user_id,idem_key,op,response,created_at) VALUES(?,?,?,?,?)",
            {userId, key, op, json::serialize(resp), time::wallMs()});
}

} // namespace vc::game
