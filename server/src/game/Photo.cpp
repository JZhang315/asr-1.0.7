// Photo studio & exhibition (SRS 8), v2.
// The game connection only carries metadata. Image bytes go over HTTPS to the media service (virtualcity-media) using
// short-lived signed URLs; the media service validates, re-encodes and stores them (SeaweedFS / filesystem).
#include <cmath>

#include "common/Crypto.h"
#include "common/Log.h"
#include "game/GameServer.h"

namespace vc::game {

namespace {
// Column order is used by photoJson().
const char* kPhotoCols =
    "SELECT p.id, p.user_id, u.nickname, p.title, p.category, p.exhibited, p.created_at, p.facility_id, "
    "(SELECT AVG(stars) FROM photo_ratings r WHERE r.photo_id=p.id), "
    "(SELECT COUNT(*) FROM photo_ratings r WHERE r.photo_id=p.id), "
    "(SELECT COUNT(*) FROM photo_feedback f WHERE f.photo_id=p.id), "
    "p.status, p.width, p.height, p.bytes, p.reviewed, p.report_count, p.moderated_by, p.reject_reason, p.purged "
    "FROM photos p JOIN users u ON u.id=p.user_id ";
// Others see approved + exhibited photos; owners see all their own photos except deleted ones.
const char* kVisible = "((p.status='approved' AND p.exhibited=1) OR (p.user_id=? AND p.status<>'deleted'))";

std::string sanitizeText(std::string s) {
    for (auto& ch : s) if (static_cast<unsigned char>(ch) < 0x20) ch = ' ';
    return s;
}
} // namespace

std::string GameServer::PhotoSigner::download(int64_t photoId, const char* variant) const {
    int64_t exp = time::wallMs() / 1000 + ttlSec;
    auto sig = crypto::hmacSha256Hex(key, "get|" + std::to_string(photoId) + "|" + variant + "|" + std::to_string(exp));
    return baseUrl + "/v1/photos/" + std::to_string(photoId) + "/" + variant + "?exp=" + std::to_string(exp) + "&sig=" + sig;
}
std::string GameServer::PhotoSigner::upload(int64_t photoId, int64_t userId, int64_t exp) const {
    auto sig = crypto::hmacSha256Hex(key, "up|" + std::to_string(photoId) + "|" + std::to_string(userId) + "|" + std::to_string(exp));
    return baseUrl + "/v1/photos/" + std::to_string(photoId) + "?uid=" + std::to_string(userId) + "&exp=" + std::to_string(exp) + "&sig=" + sig;
}

json::object GameServer::photoJson(const db::Row& s, const PhotoSigner& sg, int64_t viewerId, bool moderator) {
    double avg = s.isNull(8) ? 0.0 : s.dbl(8);
    int64_t id = s.i64(0), owner = s.i64(1);
    std::string status = s.str(11);
    bool processed = s.i64(12) > 0 && s.i64(19) == 0; // has an image in storage
    bool canSee = status == "approved" || owner == viewerId || moderator;
    bool urls = processed && canSee && status != "deleted";
    json::object o{{"photoId", id}, {"userId", owner}, {"nickname", s.str(2)}, {"title", s.str(3)}, {"category", s.str(4)},
                   {"exhibited", s.i64(5) != 0}, {"ts", s.i64(6)}, {"facilityId", s.str(7)},
                   {"avgRating", std::round(avg * 100.0) / 100.0}, {"ratingCount", s.i64(9)}, {"feedbackCount", s.i64(10)},
                   {"status", status}, {"width", s.i64(12)}, {"height", s.i64(13)},
                   {"thumbUrl", urls ? json::value(sg.download(id, "thumb")) : json::value(nullptr)},
                   {"imageUrl", urls ? json::value(sg.download(id, "display")) : json::value(nullptr)},
                   {"rejectReason", (owner == viewerId || moderator) && !s.isNull(18) ? json::value(s.str(18)) : json::value(nullptr)}};
    if (moderator) {
        o["bytes"] = s.i64(14);
        o["reviewed"] = s.i64(15) != 0;
        o["reportCount"] = s.i64(16);
        o["moderatedBy"] = s.isNull(17) ? json::value(nullptr) : json::value(s.str(17));
    }
    return o;
}

json::object GameServer::opTakePhoto(Ctx& c, const json::object& req) {
    auto& f = requireInFacility(c, ju::reqStr(req, "facilityId", 1, 64), "photo_studio");
    auto& p = *c.p;
    if (ju::has(req, "imageBase64"))
        throw ApiError("BAD_REQUEST", "imageBase64 is no longer supported: upload the image to the returned upload.url (HTTPS PUT)");
    auto title = sanitizeText(ju::reqStr(req, "title", 1, 60));
    auto category = ju::str(req, "category", "general");
    if (category.empty() || category.size() > 30) throw ApiError("BAD_REQUEST", "invalid category");
    bool exhibit = ju::boolean(req, "exhibit", true);
    {   // per-user hourly upload limit
        auto& q = uploadsByUser_[std::to_string(p.userId)];
        auto t = time::now();
        while (!q.empty() && time::seconds(q.front(), t) > 3600) q.pop_front();
        if (static_cast<int>(q.size()) >= cfg_.uploadsPerHour) throw ApiError("RATE_LIMITED", "photo upload limit per hour reached");
        q.push_back(t);
    }
    int64_t uid = p.userId, now = time::wallMs();
    int maxPhotos = cfg_.maxPhotosPerUser;
    std::string facId = f.cfg.id;
    auto sg = photoSigner();
    int64_t exp = now / 1000 + cfg_.uploadTokenTtlSec;
    int64_t maxBytes = cfg_.maxUploadBytes;
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        db::Tx tx(cn);
        auto cnt = cn.query("SELECT COUNT(*) FROM photos WHERE user_id=? AND status NOT IN ('deleted','rejected','failed','uploading')", {uid}).first().i64(0);
        if (cnt >= maxPhotos) throw ApiError("PHOTO_QUOTA", "photo limit reached (" + std::to_string(maxPhotos) + ")");
        int64_t id = cn.query("INSERT INTO photos(user_id,facility_id,title,category,exhibited,image,created_at,status,updated_at) "
                              "VALUES(?,?,?,?,?,NULL,?,'uploading',?)",
                              {uid, facId, title, category, exhibit ? 1 : 0, now, now}).lastInsertId;
        auto r = cn.query(std::string(kPhotoCols) + "WHERE p.id=?", {id});
        tx.commit();
        return json::object{{"photo", photoJson(r.first(), sg, uid)},
                            {"upload", json::object{{"url", sg.upload(id, uid, exp)}, {"method", "PUT"}, {"maxBytes", maxBytes},
                                                    {"contentTypes", json::array{"image/jpeg", "image/png", "image/webp"}},
                                                    {"expiresAtMs", exp * 1000}}}};
    }, [this, uid, facId, exhibit](json::object resp) {
        if (auto fac = facility(facId)) fac->photoUploads++;
        ++photosTotal_;
        if (exhibit) ++exhibitionsTotal_;
        json::array ach;
        if (auto q = player(uid)) {
            grantAchievement(q, "photographer", &ach);
            addExp(q, world_.photoExp, &ach);
        }
        resp["achievements"] = ach;
        return resp;
    }, [this, uid] {
        auto& q = uploadsByUser_[std::to_string(uid)];
        if (!q.empty()) q.pop_back(); // failed request does not count
    });
    return {};
}

json::object GameServer::opListPhotos(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    auto fac = ju::str(req, "facilityId");
    auto category = ju::str(req, "category");
    auto sort = ju::str(req, "sort", "new");
    bool mine = ju::boolean(req, "mine", false);
    int64_t limit = std::clamp<int64_t>(ju::i64(req, "limit", 20), 1, 50);
    int64_t uid = p.userId;
    std::string sql = std::string(kPhotoCols) + "WHERE " + kVisible +
                      " AND (?='' OR p.facility_id=?) AND (?='' OR p.category=?) AND (?=0 OR p.user_id=?) " +
                      (sort == "top" ? "ORDER BY 9 DESC, 10 DESC, p.id DESC " : "ORDER BY p.id DESC ") + "LIMIT ?";
    auto sg = photoSigner();
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        json::array a;
        for (auto& r : cn.query(sql, {uid, fac, fac, category, category, mine ? 1 : 0, uid, limit}).rows) a.push_back(photoJson(r, sg, uid));
        return json::object{{"photos", a}};
    });
    return {};
}

json::object GameServer::opGetPhoto(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "photoId", 1, INT64_MAX), uid = p.userId;
    auto sg = photoSigner();
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        auto r = cn.query(std::string(kPhotoCols) + "WHERE p.id=? AND " + kVisible, {id, uid});
        if (r.empty()) throw ApiError("PHOTO_NOT_FOUND");
        json::array fb;
        for (auto& f : cn.query("SELECT f.user_id, u.nickname, f.text, f.created_at FROM photo_feedback f JOIN users u ON u.id=f.user_id "
                                "WHERE f.photo_id=? ORDER BY f.id", {id}).rows)
            fb.push_back(json::object{{"userId", f.i64(0)}, {"nickname", f.str(1)}, {"text", f.str(2)}, {"ts", f.i64(3)}});
        return json::object{{"photo", photoJson(r.first(), sg, uid)}, {"feedback", fb}};
    });
    return {};
}

json::object GameServer::opRatePhoto(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "photoId", 1, INT64_MAX), stars = ju::reqInt(req, "stars", 1, 5), uid = p.userId;
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        auto o = cn.query("SELECT user_id FROM photos WHERE id=? AND status='approved' AND (exhibited=1 OR user_id=?)", {id, uid});
        if (o.empty()) throw ApiError("PHOTO_NOT_FOUND");
        if (o.first().i64(0) == uid) throw ApiError("CANNOT_RATE_OWN", "you cannot rate your own photo");
        cn.query(cn.upsert("INSERT INTO photo_ratings(photo_id,user_id,stars) VALUES(?,?,?)", "photo_id,user_id", "stars=NEW.stars"), {id, uid, stars});
        auto s = cn.query("SELECT AVG(stars), COUNT(*) FROM photo_ratings WHERE photo_id=?", {id}).first();
        return json::object{{"photoId", id}, {"avgRating", std::round(s.dbl(0) * 100.0) / 100.0}, {"ratingCount", s.i64(1)}};
    });
    return {};
}

json::object GameServer::opPhotoFeedback(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "photoId", 1, INT64_MAX), uid = p.userId, now = time::wallMs();
    auto text = sanitizeText(ju::reqStr(req, "text", 1, 300));
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        if (cn.query("SELECT 1 FROM photos WHERE id=? AND status='approved' AND (exhibited=1 OR user_id=?)", {id, uid}).empty())
            throw ApiError("PHOTO_NOT_FOUND");
        auto fid = cn.query("INSERT INTO photo_feedback(photo_id,user_id,text,created_at) VALUES(?,?,?,?)", {id, uid, text, now}).lastInsertId;
        return json::object{{"feedbackId", fid}};
    });
    return {};
}

json::object GameServer::opDeletePhoto(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "photoId", 1, INT64_MAX), uid = p.userId, now = time::wallMs();
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        if (cn.query("UPDATE photos SET status='deleted', updated_at=? WHERE id=? AND user_id=? AND status<>'deleted'", {now, id, uid}).affected == 0)
            throw ApiError("PHOTO_NOT_FOUND");
        return json::object{};
    });
    return {};
}

json::object GameServer::opSetPhotoExhibit(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "photoId", 1, INT64_MAX), uid = p.userId, now = time::wallMs();
    bool exhibit = ju::reqBool(req, "exhibit");
    auto sg = photoSigner();
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        if (cn.query("UPDATE photos SET exhibited=?, updated_at=? WHERE id=? AND user_id=? AND status<>'deleted'",
                     {exhibit ? 1 : 0, now, id, uid}).affected == 0)
            throw ApiError("PHOTO_NOT_FOUND");
        return json::object{{"photo", photoJson(cn.query(std::string(kPhotoCols) + "WHERE p.id=?", {id}).first(), sg, uid)}};
    });
    return {};
}

json::object GameServer::opReportPhoto(Ctx& c, const json::object& req) {
    auto& p = requirePlayer(c);
    int64_t id = ju::reqInt(req, "photoId", 1, INT64_MAX), uid = p.userId, now = time::wallMs();
    auto reason = sanitizeText(ju::reqStr(req, "reason", 1, 300));
    dbRespond(c, static_cast<uint64_t>(uid), [=](db::Connection& cn) {
        db::Tx tx(cn);
        auto o = cn.query("SELECT user_id FROM photos WHERE id=? AND status='approved' AND exhibited=1", {id});
        if (o.empty()) throw ApiError("PHOTO_NOT_FOUND");
        if (o.first().i64(0) == uid) throw ApiError("BAD_REQUEST", "you cannot report your own photo");
        auto rid = cn.query("INSERT INTO photo_reports(photo_id,reporter_id,reason,created_at) VALUES(?,?,?,?)", {id, uid, reason, now}).lastInsertId;
        cn.query("UPDATE photos SET report_count=report_count+1, reviewed=0, updated_at=? WHERE id=?", {now, id});
        tx.commit();
        return json::object{{"reportId", rid}};
    }, [id, uid](json::object r) {
        log::info("photo {} reported by user {}", id, uid);
        return r;
    });
    return {};
}

// ------------------------------------------------------------------------------------------------
// Moderation (admin API, PROTOCOL §7.4b / §7.5)

void GameServer::buildPhotoList(const std::string& queue, int limitIn, int64_t before, StrCb cb) {
    std::string where;
    if (queue == "pending") where = "p.status='pending'";
    else if (queue == "reported") where = "p.report_count>0 AND p.status IN ('approved','pending')";
    else if (queue == "approved") where = "p.status='approved'";
    else if (queue == "rejected") where = "p.status='rejected'";
    else if (queue == "all") where = "p.status<>'deleted'";
    else where = "(p.status='pending' OR (p.status='approved' AND (p.reviewed=0 OR p.report_count>0)))"; // moderation queue
    int64_t limit = std::clamp(limitIn, 1, 200);
    std::string sql = std::string(kPhotoCols) + "WHERE " + where + " AND (?=0 OR p.id<?) ORDER BY p.id DESC LIMIT ?";
    auto sg = photoSigner();
    dbDo(0, [=](db::Connection& cn) {
        json::array a;
        for (auto& r : cn.query(sql, {before, before, limit}).rows) {
            auto o = photoJson(r, sg, 0, true);
            json::array reports;
            if (o.at("reportCount").as_int64() > 0)
                for (auto& x : cn.query("SELECT reporter_id, reason, created_at FROM photo_reports WHERE photo_id=? ORDER BY id DESC LIMIT 20",
                                        {o.at("photoId").as_int64()}).rows)
                    reports.push_back(json::object{{"reporterId", x.i64(0)}, {"reason", x.str(1)}, {"ts", x.i64(2)}});
            o["reports"] = reports;
            o["bytes"] = r.i64(14);
            a.push_back(o);
        }
        auto cnt = cn.query("SELECT SUM(CASE WHEN status='pending' THEN 1 ELSE 0 END), "
                            "SUM(CASE WHEN report_count>0 AND status IN ('approved','pending') THEN 1 ELSE 0 END), "
                            "SUM(CASE WHEN status='approved' AND reviewed=0 THEN 1 ELSE 0 END) FROM photos").first();
        return json::object{{"photos", a}, {"counts", json::object{{"pending", cnt.i64(0)}, {"reported", cnt.i64(1)}, {"unreviewed", cnt.i64(2)}}}};
    }, [cb](json::object* r, const std::string&, const std::string& msg) {
        if (r) cb(200, json::serialize(*r));
        else cb(500, json::serialize(json::object{{"error", msg}}));
    });
}

} // namespace vc::game
