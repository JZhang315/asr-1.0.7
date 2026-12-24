#include "portal/PortalApi.h"
#include "core/Logger.h"
#include "core/Random.h"
#include "game/AccountStore.h"
#include "web/StaticFiles.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace arena::portal {

namespace fs = std::filesystem;
using web::HttpReply;
using web::HttpRequest;

namespace {

const char* kCookie = "arena_session";

struct HttpError {
    int status;
    std::string message;
};

HttpReply json(const Json& j, int status = 200) {
    HttpReply r;
    r.status = status;
    r.body = j.dump();
    return r;
}
HttpReply errorReply(int status, const std::string& message) { return json(Json::object().set("error", message), status); }
HttpReply okReply() { return json(Json::object().set("ok", true)); }

// A storage call failed; the details are in the server log.
void need(bool ok) { if (!ok) throw HttpError{503, "The server could not reach its storage. Try again in a moment."}; }
[[noreturn]] void notFound(const std::string& what) { throw HttpError{404, what + " not found"}; }

std::string trimmed(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') ++a;
    while (b > a && (unsigned char)s[b - 1] <= ' ') --b;
    return s.substr(a, b - a);
}

// Reads a text member: trimmed, limited in characters, no control characters (line breaks and
// tabs only when multiline).
std::string text(const Json& body, const char* key, const char* label, size_t min, size_t max, bool multiline = false) {
    const Json& v = body[key];
    if (!v.isNull() && !v.isString()) throw HttpError{400, std::string(label) + " must be text"};
    std::string s = trimmed(v.asString());
    for (unsigned char ch : s)
        if ((ch < 0x20 && !(multiline && (ch == '\n' || ch == '\r' || ch == '\t'))) || ch == 0x7F) throw HttpError{400, std::string(label) + " contains characters that are not allowed"};
    size_t n = utf8Length(s);
    if (n < min) throw HttpError{400, min == 1 ? std::string(label) + " is required" : std::string(label) + " needs at least " + std::to_string(min) + " characters"};
    if (n > max) throw HttpError{400, std::string(label) + " can have at most " + std::to_string(max) + " characters"};
    return s;
}
bool flag(const Json& body, const char* key, bool def) {
    const Json* v = body.find(key);
    if (!v) return def;
    if (!v->isBool()) throw HttpError{400, std::string(key) + " must be true or false"};
    return v->asBool();
}
int64_t integer(const Json& body, const char* key, int64_t def, int64_t lo, int64_t hi) {
    const Json* v = body.find(key);
    if (!v || v->isNull()) return def;
    if (!v->isInteger() || v->asInt() < lo || v->asInt() > hi) throw HttpError{400, std::string(key) + " is out of range"};
    return v->asInt();
}
constexpr int64_t kMaxId = 9007199254740991;      // exact in JavaScript
constexpr int64_t kMaxMs = 253402300799000;       // year 9999

std::string passwordFrom(const Json& body, const char* key) {
    const std::string& p = body[key].asString();                  // not trimmed: spaces are part of a password
    if (utf8Length(p) < 6) throw HttpError{400, "The password needs at least 6 characters"};
    if (p.size() > 128) throw HttpError{400, "The password is too long"};
    return p;
}
std::string birthdayFrom(const Json& body, int64_t today) {
    std::string s = trimmed(body["birthday"].asString());
    if (s.empty()) return s;
    CivilDate d;
    if (!parseDate(s, d) || d.year < 1900 || daysFromCivil(d) > today) throw HttpError{400, "The birthday is not a valid date"};
    return s;
}
std::string emailFrom(const Json& body) {
    std::string s = text(body, "email", "The email address", 0, 120);
    if (s.empty()) return s;
    auto at = s.find('@');
    if (at == std::string::npos || at == 0 || at + 1 == s.size() || s.find(' ') != std::string::npos || s.find('@', at + 1) != std::string::npos)
        throw HttpError{400, "The email address is not valid"};
    return s;
}

Page pageOf(const HttpRequest& r) {
    auto number = [&](const char* name, int64_t def, int64_t lo, int64_t hi) {
        std::string s = r.param(name);
        if (s.empty()) return def;
        char* end = nullptr;
        long long v = std::strtoll(s.c_str(), &end, 10);
        if (*end || v < lo || v > hi) throw HttpError{400, std::string(name) + " is out of range"};
        return (int64_t)v;
    };
    Page p;
    p.limit = number("limit", 20, 1, 100);
    p.offset = (number("page", 1, 1, 1000000) - 1) * p.limit;
    return p;
}
Json listReply(Json items, int64_t total) { return Json::object().set("items", std::move(items)).set("total", total); }

// "/api/admin/news/12" -> {"api","admin","news","12"}
std::vector<std::string> segments(const std::string& path) {
    std::vector<std::string> out;
    size_t i = 1;
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        out.push_back(path.substr(i, j - i));
        i = j + 1;
    }
    return out;
}
uint64_t idFrom(const std::string& s) {
    if (s.empty() || s.size() > 16 || s.find_first_not_of("0123456789") != std::string::npos) notFound("Page");
    return (uint64_t)std::strtoull(s.c_str(), nullptr, 10);
}

std::string imageUrl(uint64_t id) { return id ? "/api/files/" + std::to_string(id) : std::string(); }

Json toJson(const RewardRow& r, bool withAccount) {
    Json j = Json::object();
    j.set("id", r.id).set("kind", toString(r.kind)).set("amount", r.amount).set("balance", r.balance).set("atMs", r.atMs).set("day", formatDay(r.day));
    if (withAccount) j.set("accountId", r.accountId).set("username", r.username);
    return j;
}
Json rewardsJson(const std::vector<RewardRow>& rows, bool withAccount = false) {
    Json a = Json::array();
    for (const auto& r : rows) a.push(toJson(r, withAccount));
    return a;
}
Json toJson(const Ad& a, bool admin) {
    Json j = Json::object();
    j.set("id", a.id).set("type", a.type == AdType::Image ? "image" : "text").set("title", a.title).set("text", a.text).set("image", imageUrl(a.imageId));
    if (admin) j.set("imageId", a.imageId).set("sortOrder", a.sortOrder).set("active", a.active).set("startMs", a.startMs).set("endMs", a.endMs).set("updatedMs", a.updatedMs);
    return j;
}
Json toJson(const News& n, bool admin) {
    Json j = Json::object();
    j.set("id", n.id).set("title", n.title).set("body", n.body).set("image", imageUrl(n.imageId)).set("pinned", n.pinned).set("publishMs", n.publishMs);
    if (admin) j.set("imageId", n.imageId).set("published", n.published).set("updatedMs", n.updatedMs);
    return j;
}
Json toJson(const StoredFile& f, bool admin) {
    Json j = Json::object();
    j.set("id", f.id).set("name", f.name).set("size", f.size).set("createdMs", f.createdMs).set("url", "/api/files/" + std::to_string(f.id));
    if (admin) j.set("kind", toString(f.kind)).set("contentType", f.contentType).set("sha256", f.sha256).set("shared", f.shared).set("uploadedBy", f.uploadedBy);
    return j;
}
Json toJson(const AppRelease& r, const StoredFile& f, bool admin) {
    Json j = Json::object();
    j.set("id", r.id).set("platform", r.platform).set("version", r.version).set("notes", r.notes).set("mandatory", r.mandatory).set("createdMs", r.createdMs)
     .set("fileName", f.name).set("size", f.size).set("sha256", f.sha256).set("url", "/api/app/releases/" + std::to_string(r.id) + "/download");
    if (admin) j.set("fileId", r.fileId).set("published", r.published).set("downloads", r.downloads);
    return j;
}
Json toJson(const Feedback& f, bool admin) {
    Json j = Json::object();
    j.set("id", f.id).set("category", f.category).set("title", f.title).set("message", f.message).set("status", toString(f.status))
     .set("reply", f.reply).set("repliedMs", f.repliedMs).set("createdMs", f.createdMs);
    if (admin) j.set("accountId", f.accountId).set("username", f.username).set("repliedBy", f.repliedBy);
    return j;
}

const char* kPlatforms[] = {"windows", "android", "linux", "macos", "ios"};
bool visible(const Ad& a, int64_t now) { return a.active && (!a.startMs || now >= a.startMs) && (!a.endMs || now < a.endMs); }
bool visible(const News& n, int64_t now) { return n.published && now >= n.publishMs; }

} // namespace

const char* sniffImage(const std::string& b) {
    if (b.size() >= 8 && b.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0) return "image/png";
    if (b.size() >= 3 && b.compare(0, 3, "\xFF\xD8\xFF") == 0) return "image/jpeg";
    if (b.size() >= 6 && (b.compare(0, 6, "GIF87a") == 0 || b.compare(0, 6, "GIF89a") == 0)) return "image/gif";
    if (b.size() >= 12 && b.compare(0, 4, "RIFF") == 0 && b.compare(8, 4, "WEBP") == 0) return "image/webp";
    return nullptr;
}

int compareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, k = 0;
    auto part = [](const std::string& s, size_t& at) {
        while (at < s.size() && !std::isdigit((unsigned char)s[at])) ++at;
        uint64_t v = 0;
        while (at < s.size() && std::isdigit((unsigned char)s[at])) v = std::min<uint64_t>(v * 10 + (uint64_t)(s[at++] - '0'), 1000000000000ull);
        return v;
    };
    while (i < a.size() || k < b.size()) {
        uint64_t x = part(a, i), y = part(b, k);
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

// ---------------------------------------------------------------- entry points

struct PortalApi::Ctx {
    HttpRequest& req;
    std::vector<std::string> path;                   // segments after "api"
    Json body = Json::object();
    std::string token;
    std::optional<WebSession> session;

    explicit Ctx(HttpRequest& r) : req(r), path(segments(r.path)) { path.erase(path.begin()); }
    bool is(const char* method, size_t n) const { return req.method == method && path.size() == n; }
    const std::string& seg(size_t i) const { static const std::string kNone; return i < path.size() ? path[i] : kNone; }
};

PortalApi::PortalApi(PortalService& service, Executor& workers)
    : svc_(service), workers_(workers), filesDir_((fs::path(service.settings().dataDir) / "portal" / "files").string()) {}

bool PortalApi::start(std::string* err) {
    std::error_code ec;
    fs::create_directories(filesDir_, ec);
    if (ec) { if (err) *err = "cannot create " + filesDir_ + ": " + ec.message(); return false; }
    for (const auto& e : fs::directory_iterator(filesDir_, ec))
        if (e.path().filename().string().rfind("incoming-", 0) == 0) { std::error_code ignored; fs::remove(e.path(), ignored); }
    if (!fs::is_regular_file(fs::path(svc_.settings().portalWebRoot) / "index.html", ec)) {
        LOG_WARN() << "portal: no index.html in portal_web_root=" << svc_.settings().portalWebRoot << " - the API works, the web page does not (see docs/portal.md)";
    }
    return true;
}

std::string PortalApi::filePath(const std::string& diskName) const { return (fs::path(filesDir_) / diskName).string(); }

std::string PortalApi::sessionToken(const HttpRequest& req) const {
    std::string auth = req.header("authorization");
    if (auth.rfind("Bearer ", 0) == 0) return auth.substr(7);
    return req.cookie(kCookie);
}

web::BodyPolicy PortalApi::admit(const HttpRequest& r) {
    web::BodyPolicy p;
    if (r.method == "POST" && r.path == "/api/admin/files") {
        auto deny = [&](int status, const char* why) { p.reject = true; p.reply = errorReply(status, why); return p; };
        auto s = svc_.session(sessionToken(r));
        if (!s) return deny(401, "Sign in first");
        if (!s->admin) return deny(403, "Only an administrator can do this");
        if (r.header("x-arena-portal") != "1") return deny(403, "Missing X-Arena-Portal header");
        p.maxBody = r.param("kind") == "image" ? kMaxImageBytes : (size_t)svc_.settings().portalMaxUploadMb * 1024 * 1024;
        p.uploadTo = filePath("incoming-" + randomToken());
        return p;
    }
    p.maxBody = r.path.rfind("/api/", 0) == 0 ? 256 * 1024 : 0;
    return p;
}

void PortalApi::handle(HttpRequest req, Done done) {
    auto shared = std::make_shared<HttpRequest>(std::move(req));
    if (!workers_.submit([this, shared, done] { done(process(*shared)); })) {
        if (!shared->uploadPath.empty()) { std::error_code ec; fs::remove(shared->uploadPath, ec); }
        done(errorReply(503, "The server is shutting down"));
    }
}

HttpReply PortalApi::process(HttpRequest& req) {
    HttpReply r;
    try {
        if (req.path.rfind("/api/", 0) == 0) {
            Ctx c(req);
            r = route(c);
        } else {
            r = staticFile(req);
        }
    } catch (const HttpError& e) {
        r = errorReply(e.status, e.message);
    } catch (const std::exception& e) {
        LOG_ERROR() << "portal: " << req.method << " " << req.path << ": " << e.what();
        r = errorReply(500, "Something went wrong on the server");
    }
    // An upload nobody took over (rejected, or an error above) is removed again.
    if (!req.uploadPath.empty()) { std::error_code ec; fs::remove(req.uploadPath, ec); }
    r.headers.emplace_back("Referrer-Policy", "same-origin");
    r.headers.emplace_back("X-Frame-Options", "DENY");
    return r;
}

HttpReply PortalApi::staticFile(const HttpRequest& req) {
    if (req.method != "GET" && req.method != "HEAD") throw HttpError{405, "method not allowed"};
    std::string rel;
    const bool index = req.path == "/" || req.path == "/index.html";
    if (!index && !web::safeRelativePath(req.path, rel)) notFound("Page");
    if (index) rel = "index.html";
    fs::path file = fs::path(svc_.settings().portalWebRoot) / rel;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        if (index) return HttpReply::text(503, "The portal web page is not installed next to the server. Build it (web/portal, see docs/portal.md) or set portal_web_root.");
        notFound("Page");
    }
    HttpReply r;
    r.contentType = web::contentTypeFor(rel);
    r.filePath = file.string();
    // Built assets carry a content hash in their name; everything else must be revalidated.
    r.cacheControl = rel.rfind("assets/", 0) == 0 ? "public, max-age=31536000, immutable" : "no-cache";
    if (index) r.headers.emplace_back("Content-Security-Policy",
        "default-src 'self'; img-src 'self' data: blob:; style-src 'self' 'unsafe-inline'; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'");
    return r;
}

// ---------------------------------------------------------------- public routes

HttpReply PortalApi::route(Ctx& c) {
    const HttpRequest& q = c.req;
    const bool bearer = q.header("authorization").rfind("Bearer ", 0) == 0;
    const bool reads = q.method == "GET" || q.method == "HEAD";
    if (!reads && !bearer && q.header("x-arena-portal") != "1") throw HttpError{403, "Missing X-Arena-Portal header"};
    if (c.req.method == "HEAD") c.req.method = "GET";              // the connection drops the body
    if (!q.body.empty()) {
        std::string why;
        if (!Json::parse(q.body, c.body, &why)) throw HttpError{400, "The request is not valid JSON: " + why};
        if (!c.body.isObject()) throw HttpError{400, "The request must be a JSON object"};
    }
    c.token = sessionToken(q);
    c.session = svc_.session(c.token);

    if (c.is("GET", 1) && c.seg(0) == "config")
        return json(Json::object().set("allowRegister", svc_.settings().portalAllowRegister).set("maxUploadMb", svc_.settings().portalMaxUploadMb).set("maxImageMb", (int64_t)(kMaxImageBytes >> 20)));
    if (c.seg(0) == "auth" && c.is("POST", 2)) {
        if (c.seg(1) == "login") return signIn(c);
        if (c.seg(1) == "register") return signUp(c);
        if (c.seg(1) == "logout") {
            svc_.closeSession(c.token);
            HttpReply r = okReply();
            r.headers.emplace_back("Set-Cookie", std::string(kCookie) + "=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
            return r;
        }
    }
    if (!c.session) throw HttpError{401, "Sign in first"};
    if (c.seg(0) == "admin") {
        if (!c.session->admin) throw HttpError{403, "Only an administrator can do this"};
        return adminRoute(c);
    }
    return userRoute(c);
}

HttpReply PortalApi::signIn(Ctx& c) {
    const std::string username = trimmed(c.body["username"].asString()), password = c.body["password"].asString();
    if (username.empty() || password.empty()) throw HttpError{400, "Enter your user name and password"};
    const int64_t now = svc_.now();
    std::string lower = username;
    for (auto& ch : lower) ch = (char)std::tolower((unsigned char)ch);
    const std::string key = c.req.peerIp + "|" + lower;
    if (!loginFailures_.allowed(key, now) || !addressFailures_.allowed(c.req.peerIp, now))
        throw HttpError{429, "Too many failed sign-ins. Wait a few minutes and try again."};

    bool ok = true;
    std::optional<db::AccountRecord> rec;
    if (game::AccountStore::validUsername(username) && password.size() <= 128) rec = svc_.accountByName(username, ok);
    need(ok);
    if (!rec || !PortalService::passwordMatches(*rec, password)) {
        loginFailures_.hit(key, now);
        addressFailures_.hit(c.req.peerIp, now);
        throw HttpError{401, "The user name or password is wrong"};
    }
    loginFailures_.clear(key);
    if (!svc_.loginAllowed(rec->id)) {
        Profile p;
        svc_.store().getProfile(rec->id, p);
        throw HttpError{403, p.banReason.empty() ? std::string("This account is banned") : "This account is banned: " + p.banReason};
    }
    Profile p;
    need(svc_.store().getProfile(rec->id, p));
    const bool admin = p.role == Role::Admin;
    auto rewards = svc_.checkIn(rec->id, rec->username, LoginSource::Web, c.req.peerIp);
    std::string token = svc_.openSession(rec->id, rec->username, admin, /*fromGame=*/false);
    HttpReply r = json(Json::object().set("username", rec->username).set("admin", admin).set("rewards", rewardsJson(rewards)));
    r.headers.emplace_back("Set-Cookie", std::string(kCookie) + "=" + token + "; Path=/; HttpOnly; SameSite=Strict" + (c.req.tls ? "; Secure" : ""));
    return r;
}

HttpReply PortalApi::signUp(Ctx& c) {
    if (!svc_.settings().portalAllowRegister) throw HttpError{403, "Creating accounts on the web page is switched off"};
    const int64_t now = svc_.now();
    if (!signUps_.allowed(c.req.peerIp, now)) throw HttpError{429, "Too many new accounts from this address. Try again later."};
    const std::string username = trimmed(c.body["username"].asString());
    if (!game::AccountStore::validUsername(username)) throw HttpError{400, "The user name can have 1 to 24 letters, digits, dots, dashes and underscores"};
    const std::string password = passwordFrom(c.body, "password");
    ProfileEdit e;
    e.nickname = text(c.body, "nickname", "The nickname", 0, 32);
    e.email = emailFrom(c.body);
    e.birthday = birthdayFrom(c.body, svc_.today());
    bool ok = false;
    auto rec = svc_.createAccount(username, password, ok);
    need(ok);
    if (!rec) throw HttpError{409, "This user name is taken"};
    signUps_.hit(c.req.peerIp, now);
    need(svc_.store().editProfile(rec->id, rec->username, e));
    return signIn(c);
}

// ---------------------------------------------------------------- signed-in players

Json PortalApi::accountJson(const db::AccountRecord& a, const Profile& p, const std::string& presence) const {
    Json j = Json::object();
    j.set("id", a.id).set("username", a.username).set("nickname", p.nickname).set("email", p.email).set("birthday", p.birthday)
     .set("admin", p.role == Role::Admin).set("banned", p.status == AccountStatus::Banned).set("banReason", p.banReason)
     .set("coins", p.coins).set("logins", (int64_t)p.logins).set("streak", (int64_t)p.streak).set("bestStreak", (int64_t)p.bestStreak)
     .set("wins", (int64_t)a.wins).set("losses", (int64_t)a.losses).set("battles", (int64_t)a.battles).set("kills", (int64_t)a.kills).set("deaths", (int64_t)a.deaths)
     .set("createdMs", a.createdMs).set("lastLoginMs", std::max(a.lastLoginMs, p.lastLoginMs));
    if (!presence.empty()) j.set("presence", presence);
    return j;
}

HttpReply PortalApi::me(Ctx& c) {
    const uint64_t id = c.session->accountId;
    // Opening the page on a new day counts for the streak even when the browser is still signed in.
    auto rewards = svc_.checkIn(id, c.session->username, std::nullopt, c.req.peerIp);
    bool ok = false;
    auto rec = svc_.accountById(id, ok);
    need(ok);
    if (!rec) notFound("Account");
    Profile p;
    need(svc_.store().getProfile(id, p));
    int64_t sums[kRewardKinds];
    need(svc_.store().rewardSums(id, sums));
    Json byKind = Json::object();
    for (int k = 1; k <= kRewardKinds; ++k) byKind.set(toString((RewardKind)k), sums[k - 1]);
    const RewardSettings rs = svc_.rewardSettings();
    Json offer = Json::object().set("randomLogin", rs.randomLoginEnabled).set("randomLoginMin", rs.randomLoginMin).set("randomLoginMax", rs.randomLoginMax)
        .set("birthday", rs.birthdayEnabled).set("birthdayAmount", rs.birthdayAmount).set("winner", rs.winnerEnabled).set("winnerAmount", rs.winnerAmount)
        .set("streak", rs.streakEnabled).set("streakAmount", rs.streakAmount).set("streakDays", rs.streakDays);
    Json account = accountJson(*rec, p, "");
    account.set("admin", c.session->admin);              // what this session may do
    return json(Json::object().set("account", account).set("rewardsByKind", byKind).set("offer", offer).set("newRewards", rewardsJson(rewards)));
}

// Everything the start sequence needs in one round trip: image advertisements, news, then the
// text advertisements of the main page.
HttpReply PortalApi::home(Ctx&) {
    std::vector<Ad> ads;
    std::vector<News> news;
    need(svc_.store().ads(ads) && svc_.store().news(news));
    const int64_t now = svc_.now();
    Json images = Json::array(), texts = Json::array(), items = Json::array();
    for (const auto& a : ads) if (visible(a, now)) (a.type == AdType::Image ? images : texts).push(toJson(a, false));
    for (const auto& n : news) if (visible(n, now) && items.size() < 5) items.push(toJson(n, false));
    return json(Json::object().set("imageAds", images).set("textAds", texts).set("news", items));
}

HttpReply PortalApi::downloadFile(Ctx&, const StoredFile& f, bool attachment) {
    HttpReply r;
    r.contentType = attachment ? "application/octet-stream" : f.contentType;
    r.filePath = filePath(f.diskName);
    r.etag = "\"" + f.sha256 + "\"";
    r.cacheControl = "private, max-age=86400";
    if (attachment) {
        std::string ascii, encoded;
        static const char* hex = "0123456789ABCDEF";
        for (unsigned char ch : f.name) {
            ascii += (ch < 0x20 || ch > 0x7E || ch == '"' || ch == '\\') ? '_' : (char)ch;
            if (std::isalnum(ch) || ch == '.' || ch == '-' || ch == '_') encoded += (char)ch;
            else { encoded += '%'; encoded += hex[ch >> 4]; encoded += hex[ch & 15]; }
        }
        r.headers.emplace_back("Content-Disposition", "attachment; filename=\"" + ascii + "\"; filename*=UTF-8''" + encoded);
    }
    return r;
}

HttpReply PortalApi::userRoute(Ctx& c) {
    PortalStore& st = svc_.store();
    const uint64_t id = c.session->accountId;
    const std::string& what = c.seg(0);

    if (what == "me") {
        if (c.is("GET", 1)) return me(c);
        if (c.is("PUT", 1)) {
            ProfileEdit e;
            if (c.body.has("nickname")) e.nickname = text(c.body, "nickname", "The nickname", 0, 32);
            if (c.body.has("email")) e.email = emailFrom(c.body);
            if (c.body.has("birthday")) {
                Profile p;
                need(st.getProfile(id, p));
                std::string b = birthdayFrom(c.body, svc_.today());
                // Movable birthdays would be a yearly reward on demand.
                if (!p.birthday.empty() && b != p.birthday) throw HttpError{409, "The birthday can only be set once. Ask an administrator to correct it."};
                e.birthday = b;
            }
            need(st.editProfile(id, c.session->username, e));
            return me(c);
        }
        if (c.is("POST", 2) && c.seg(1) == "password") {
            const std::string key = "password|" + std::to_string(id);
            if (!loginFailures_.allowed(key, svc_.now())) throw HttpError{429, "Too many wrong passwords. Wait a few minutes and try again."};
            const std::string next = passwordFrom(c.body, "newPassword");
            bool ok = false;
            auto rec = svc_.accountById(id, ok);
            need(ok && rec);
            if (!PortalService::passwordMatches(*rec, c.body["currentPassword"].asString())) {
                loginFailures_.hit(key, svc_.now());
                throw HttpError{403, "The current password is wrong"};
            }
            need(svc_.setPassword(id, next));
            svc_.closeSessionsOf(id, c.token);
            return okReply();
        }
        if (c.is("GET", 2) && c.seg(1) == "rewards") {
            std::vector<RewardRow> rows;
            int64_t total = 0;
            need(st.rewards(id, nullptr, pageOf(c.req), rows, total));
            return json(listReply(rewardsJson(rows), total));
        }
        if (c.is("GET", 2) && c.seg(1) == "logins") {
            std::vector<LoginRow> rows;
            int64_t total = 0;
            need(st.logins(id, pageOf(c.req), rows, total));
            Json a = Json::array();
            for (const auto& l : rows) a.push(Json::object().set("atMs", l.atMs).set("source", l.source == LoginSource::Web ? "web" : "game").set("ip", l.ip));
            return json(listReply(a, total));
        }
    }
    if (what == "home" && c.is("GET", 1)) return home(c);
    if (what == "news" && c.req.method == "GET") {
        std::vector<News> all;
        need(st.news(all));
        all.erase(std::remove_if(all.begin(), all.end(), [now = svc_.now()](const News& n) { return !visible(n, now); }), all.end());
        if (c.path.size() == 2) {
            const uint64_t nid = idFrom(c.seg(1));
            for (const auto& n : all) if (n.id == nid) return json(toJson(n, false));
            notFound("News");
        }
        Page p = pageOf(c.req);
        Json a = Json::array();
        for (int64_t i = p.offset; i < (int64_t)all.size() && i < p.offset + p.limit; ++i) a.push(toJson(all[(size_t)i], false));
        return json(listReply(a, (int64_t)all.size()));
    }
    if (what == "files" && c.req.method == "GET") {
        if (c.path.size() == 1) {
            std::vector<StoredFile> all;
            const FileKind kind = FileKind::File;
            need(st.files(&kind, all));
            Json a = Json::array();
            for (const auto& f : all) if (f.shared) a.push(toJson(f, false));
            return json(Json::object().set("items", a));
        }
        if (c.path.size() == 2) {
            StoredFile f;
            need(st.file(idFrom(c.seg(1)), f));
            const bool allowed = f.id && (c.session->admin || f.kind == FileKind::Image || (f.kind == FileKind::File && f.shared));
            if (!allowed) notFound("File");
            return downloadFile(c, f, f.kind != FileKind::Image);
        }
    }
    if (what == "app" && c.req.method == "GET") {
        std::vector<AppRelease> all;
        need(st.releases(all));
        if (c.path.size() == 4 && c.seg(1) == "releases" && c.seg(3) == "download") {
            const uint64_t rid = idFrom(c.seg(2));
            for (const auto& r : all) {
                if (r.id != rid || (!r.published && !c.session->admin)) continue;
                StoredFile f;
                need(st.file(r.fileId, f));
                if (!f.id) notFound("File");
                const std::string range = c.req.header("range");      // a resumed download is not a second one
                if (range.empty() || range.rfind("bytes=0-", 0) == 0) st.countDownload(r.id);
                return downloadFile(c, f, true);
            }
            notFound("Release");
        }
        // Newest published version of each platform.
        std::vector<AppRelease> latest;
        for (const char* platform : kPlatforms) {
            const AppRelease* best = nullptr;
            for (const auto& r : all) if (r.published && r.platform == platform && (!best || compareVersions(r.version, best->version) > 0)) best = &r;
            if (best) latest.push_back(*best);
        }
        if (c.path.size() == 2 && c.seg(1) == "releases") {
            Json a = Json::array();
            for (const auto& r : latest) { StoredFile f; need(st.file(r.fileId, f)); if (f.id) a.push(toJson(r, f, false)); }
            return json(Json::object().set("items", a));
        }
        if (c.path.size() == 2 && c.seg(1) == "update") {
            const std::string platform = c.req.param("platform"), version = c.req.param("version");
            if (platform.empty() || version.empty()) throw HttpError{400, "platform and version are required"};
            for (const auto& r : latest) {
                if (r.platform != platform || compareVersions(r.version, version) <= 0) continue;
                StoredFile f;
                need(st.file(r.fileId, f));
                if (!f.id) break;
                // Any newer mandatory release makes the update mandatory, also when a later one is optional.
                bool mandatory = false;
                for (const auto& x : all) mandatory = mandatory || (x.published && x.mandatory && x.platform == platform && compareVersions(x.version, version) > 0);
                Json release = toJson(r, f, false);
                release.set("mandatory", mandatory);
                return json(Json::object().set("updateAvailable", true).set("release", release));
            }
            return json(Json::object().set("updateAvailable", false));
        }
    }
    if (what == "feedback") {
        if (c.is("GET", 1)) {
            std::vector<Feedback> rows;
            int64_t total = 0;
            need(st.feedback(id, nullptr, pageOf(c.req), rows, total));
            Json a = Json::array();
            for (const auto& f : rows) a.push(toJson(f, false));
            return json(listReply(a, total));
        }
        if (c.is("POST", 1)) {
            const std::string key = std::to_string(id);
            if (!feedbacks_.allowed(key, svc_.now())) throw HttpError{429, "You have sent a lot of feedback. Try again in an hour."};
            Feedback f;
            f.accountId = id;
            f.username = c.session->username;
            f.category = c.body["category"].asString();
            if (f.category != "bug" && f.category != "suggestion" && f.category != "account" && f.category != "other") throw HttpError{400, "Choose a category"};
            f.title = text(c.body, "title", "The title", 1, 120);
            f.message = text(c.body, "message", "The message", 1, 4000, true);
            f.createdMs = svc_.now();
            need(st.putFeedback(f));
            feedbacks_.hit(key, svc_.now());
            return json(toJson(f, false), 201);
        }
    }
    notFound("Page");
}

// ---------------------------------------------------------------- administration

HttpReply PortalApi::adminRoute(Ctx& c) {
    PortalStore& st = svc_.store();
    const std::string& what = c.seg(1);
    const std::string& method = c.req.method;
    const int64_t now = svc_.now();
    auto wantImage = [&](uint64_t imageId) {
        StoredFile f;
        need(st.file(imageId, f));
        if (!f.id || f.kind != FileKind::Image) throw HttpError{400, "Choose an uploaded image"};
    };

    if (what == "accounts") return adminAccounts(c);
    if (what == "files") return adminFiles(c);
    if (what == "stats" && c.is("GET", 2)) return adminStats(c);

    if (what == "ads") {
        std::vector<Ad> all;
        need(st.ads(all));
        if (c.is("GET", 2)) {
            Json a = Json::array();
            for (const auto& x : all) a.push(toJson(x, true));
            return json(Json::object().set("items", a));
        }
        Ad x;
        const bool create = c.is("POST", 2);
        if (!create) {
            const uint64_t id = idFrom(c.seg(2));
            for (const auto& e : all) if (e.id == id) x = e;
            if (!x.id || c.path.size() != 3) notFound("Advertisement");
            if (method == "DELETE") { need(st.removeAd(id)); return okReply(); }
            if (method != "PUT") throw HttpError{405, "method not allowed"};
        }
        const std::string type = c.body["type"].asString();
        if (type != "image" && type != "text") throw HttpError{400, "An advertisement is an image or a text"};
        x.type = type == "image" ? AdType::Image : AdType::Text;
        x.title = text(c.body, "title", "The title", 1, 120);
        x.text = text(c.body, "text", "The text", x.type == AdType::Text ? 1 : 0, 500, true);
        x.imageId = x.type == AdType::Image ? (uint64_t)integer(c.body, "imageId", 0, 0, kMaxId) : 0;
        if (x.type == AdType::Image) wantImage(x.imageId);
        x.sortOrder = integer(c.body, "sortOrder", 0, -1000000, 1000000);
        x.active = flag(c.body, "active", true);
        x.startMs = integer(c.body, "startMs", 0, 0, kMaxMs);
        x.endMs = integer(c.body, "endMs", 0, 0, kMaxMs);
        if (x.startMs && x.endMs && x.endMs <= x.startMs) throw HttpError{400, "The end must be after the start"};
        if (create) x.createdMs = now;
        x.updatedMs = now;
        need(st.putAd(x));
        return json(toJson(x, true), create ? 201 : 200);
    }

    if (what == "news") {
        std::vector<News> all;
        need(st.news(all));
        if (c.is("GET", 2)) {
            Json a = Json::array();
            for (const auto& x : all) a.push(toJson(x, true));
            return json(Json::object().set("items", a));
        }
        News x;
        const bool create = c.is("POST", 2);
        if (!create) {
            const uint64_t id = idFrom(c.seg(2));
            for (const auto& e : all) if (e.id == id) x = e;
            if (!x.id || c.path.size() != 3) notFound("News");
            if (method == "DELETE") { need(st.removeNews(id)); return okReply(); }
            if (method != "PUT") throw HttpError{405, "method not allowed"};
        }
        x.title = text(c.body, "title", "The title", 1, 200);
        x.body = text(c.body, "body", "The text", 1, 20000, true);
        x.imageId = (uint64_t)integer(c.body, "imageId", 0, 0, kMaxId);
        if (x.imageId) wantImage(x.imageId);
        x.pinned = flag(c.body, "pinned", false);
        x.published = flag(c.body, "published", true);
        x.publishMs = integer(c.body, "publishMs", 0, 0, kMaxMs);
        if (!x.publishMs) x.publishMs = now;
        if (create) x.createdMs = now;
        x.updatedMs = now;
        need(st.putNews(x));
        return json(toJson(x, true), create ? 201 : 200);
    }

    if (what == "releases") {
        std::vector<AppRelease> all;
        need(st.releases(all));
        if (c.is("GET", 2)) {
            Json a = Json::array();
            for (const auto& x : all) { StoredFile f; need(st.file(x.fileId, f)); a.push(toJson(x, f, true)); }
            return json(Json::object().set("items", a));
        }
        AppRelease x;
        const bool create = c.is("POST", 2);
        if (!create) {
            const uint64_t id = idFrom(c.seg(2));
            for (const auto& e : all) if (e.id == id) x = e;
            if (!x.id || c.path.size() != 3) notFound("Release");
            if (method == "DELETE") { need(st.removeRelease(id)); return okReply(); }
            if (method != "PUT") throw HttpError{405, "method not allowed"};
        }
        x.platform = c.body["platform"].asString();
        if (std::none_of(std::begin(kPlatforms), std::end(kPlatforms), [&](const char* p) { return x.platform == p; })) throw HttpError{400, "Choose a platform"};
        x.version = text(c.body, "version", "The version", 1, 40);
        if (x.version.find_first_not_of("0123456789.") != std::string::npos || !std::isdigit((unsigned char)x.version[0])) throw HttpError{400, "The version must look like 1.2.3"};
        for (const auto& e : all) if (e.id != x.id && e.platform == x.platform && compareVersions(e.version, x.version) == 0) throw HttpError{409, "This version already exists for " + x.platform};
        x.notes = text(c.body, "notes", "The release notes", 0, 4000, true);
        x.fileId = (uint64_t)integer(c.body, "fileId", 0, 0, kMaxId);
        StoredFile f;
        need(st.file(x.fileId, f));
        if (!f.id || f.kind != FileKind::App) throw HttpError{400, "Upload the application package first"};
        x.mandatory = flag(c.body, "mandatory", false);
        x.published = flag(c.body, "published", true);
        if (create) x.createdMs = now;
        need(st.putRelease(x));
        return json(toJson(x, f, true), create ? 201 : 200);
    }

    if (what == "reward-settings" && c.path.size() == 2) {
        if (method == "GET") return json(svc_.rewardSettings().toJson());
        if (method == "PUT") {
            RewardSettings s = svc_.rewardSettings();
            std::string why;
            if (!s.fromJson(c.body, &why)) throw HttpError{400, why};
            need(svc_.setRewardSettings(s));
            LOG_INFO() << "portal: '" << c.session->username << "' changed the reward settings: " << s.toJson().dump();
            return json(s.toJson());
        }
    }
    if (what == "rewards" && c.is("GET", 2)) {
        RewardKind kind{};
        const std::string k = c.req.param("kind");
        if (!k.empty() && !parseRewardKind(k, kind)) throw HttpError{400, "Unknown reward kind"};
        const std::string account = c.req.param("accountId");
        std::vector<RewardRow> rows;
        int64_t total = 0;
        need(st.rewards(account.empty() ? 0 : idFrom(account), k.empty() ? nullptr : &kind, pageOf(c.req), rows, total));
        return json(listReply(rewardsJson(rows, true), total));
    }

    if (what == "feedback") {
        if (c.is("GET", 2)) {
            FeedbackStatus s{};
            const std::string k = c.req.param("status");
            if (!k.empty() && !parseFeedbackStatus(k, s)) throw HttpError{400, "Unknown status"};
            std::vector<Feedback> rows;
            int64_t total = 0;
            need(st.feedback(0, k.empty() ? nullptr : &s, pageOf(c.req), rows, total));
            Json a = Json::array();
            for (const auto& f : rows) a.push(toJson(f, true));
            return json(listReply(a, total));
        }
        if (c.is("PUT", 3)) {
            Feedback f;
            need(st.feedbackById(idFrom(c.seg(2)), f));
            if (!f.id) notFound("Feedback");
            if (!parseFeedbackStatus(c.body["status"].asString(), f.status)) throw HttpError{400, "Choose a status"};
            if (c.body.has("reply")) {
                std::string reply = text(c.body, "reply", "The reply", 0, 4000, true);
                if (reply != f.reply) { f.reply = reply; f.repliedBy = c.session->username; f.repliedMs = reply.empty() ? 0 : now; }
            }
            need(st.putFeedback(f));
            return json(toJson(f, true));
        }
    }
    notFound("Page");
}

HttpReply PortalApi::adminAccounts(Ctx& c) {
    PortalStore& st = svc_.store();
    const std::string& method = c.req.method;

    if (c.is("GET", 2)) {
        db::AccountQuery q;
        const Page p = pageOf(c.req);
        q.offset = p.offset;
        q.limit = p.limit;
        q.nameContains = trimmed(c.req.param("search")).substr(0, 24);
        if (!validUtf8(q.nameContains)) throw HttpError{400, "The search text is not valid"};
        const std::string filter = c.req.param("filter");
        if (filter == "banned" || filter == "admins") {
            std::vector<uint64_t> ids;
            need(st.profileIds(filter == "banned" ? ProfileFilter::Banned : ProfileFilter::Admins, ids));
            q.onlyIds = std::move(ids);
        } else if (!filter.empty()) {
            throw HttpError{400, "Unknown filter"};
        }
        bool ok = false;
        int64_t total = 0;
        auto rows = svc_.listAccounts(q, total, ok);
        need(ok);
        std::vector<uint64_t> ids;
        for (const auto& r : rows) ids.push_back(r.id);
        std::vector<Profile> profiles;
        need(st.getProfiles(ids, profiles));
        auto presence = svc_.game().presence(ids);
        Json a = Json::array();
        for (size_t i = 0; i < rows.size(); ++i) a.push(accountJson(rows[i], profiles[i], presence[i]));
        return json(listReply(a, total));
    }
    if (c.is("POST", 2)) {
        const std::string username = trimmed(c.body["username"].asString());
        if (!game::AccountStore::validUsername(username)) throw HttpError{400, "The user name can have 1 to 24 letters, digits, dots, dashes and underscores"};
        const std::string password = passwordFrom(c.body, "password");
        ProfileEdit e;
        e.nickname = text(c.body, "nickname", "The nickname", 0, 32);
        e.email = emailFrom(c.body);
        e.birthday = birthdayFrom(c.body, svc_.today());
        e.role = flag(c.body, "admin", false) ? Role::Admin : Role::User;
        bool ok = false;
        auto rec = svc_.createAccount(username, password, ok);
        need(ok);
        if (!rec) throw HttpError{409, "This user name is taken"};
        need(st.editProfile(rec->id, rec->username, e));
        LOG_INFO() << "portal: '" << c.session->username << "' created account '" << username << "'" << (*e.role == Role::Admin ? " (administrator)" : "");
        Profile p;
        need(st.getProfile(rec->id, p));
        return json(accountJson(*rec, p, "offline"), 201);
    }

    const uint64_t id = idFrom(c.seg(2));
    bool ok = false;
    auto rec = svc_.accountById(id, ok);
    need(ok);
    if (!rec) notFound("Account");

    if (c.is("GET", 3) || c.is("PUT", 3)) {
        if (method == "PUT") {
            const bool self = id == c.session->accountId;
            ProfileEdit e;
            if (c.body.has("nickname")) e.nickname = text(c.body, "nickname", "The nickname", 0, 32);
            if (c.body.has("email")) e.email = emailFrom(c.body);
            if (c.body.has("birthday")) e.birthday = birthdayFrom(c.body, svc_.today());
            Profile p;
            need(st.getProfile(id, p));
            const Role role = flag(c.body, "admin", p.role == Role::Admin) ? Role::Admin : Role::User;
            const AccountStatus status = flag(c.body, "banned", p.status == AccountStatus::Banned) ? AccountStatus::Banned : AccountStatus::Active;
            if (self && (role != Role::Admin || status == AccountStatus::Banned)) throw HttpError{409, "You cannot ban yourself or give up your own administrator role"};
            if (role != p.role) e.role = role;
            if (c.body.has("banReason") || status != p.status) e.banReason = status == AccountStatus::Banned ? text(c.body, "banReason", "The reason", 0, 200) : std::string();
            if (status != p.status) e.status = status;
            need(svc_.editAccount(id, rec->username, e));
            if (e.role || e.status) {
                LOG_INFO() << "portal: '" << c.session->username << "' changed account '" << rec->username << "': admin=" << (role == Role::Admin) << " banned=" << (status == AccountStatus::Banned);
            }
        }
        Profile p;
        need(st.getProfile(id, p));
        int64_t sums[kRewardKinds];
        need(st.rewardSums(id, sums));
        Json byKind = Json::object();
        for (int k = 1; k <= kRewardKinds; ++k) byKind.set(toString((RewardKind)k), sums[k - 1]);
        Json j = accountJson(*rec, p, svc_.game().presence({id})[0]);
        j.set("rewardsByKind", byKind);
        return json(j);
    }
    if (c.is("GET", 4) && c.seg(3) == "logins") {
        std::vector<LoginRow> rows;
        int64_t total = 0;
        need(st.logins(id, pageOf(c.req), rows, total));
        Json a = Json::array();
        for (const auto& l : rows) a.push(Json::object().set("atMs", l.atMs).set("source", l.source == LoginSource::Web ? "web" : "game").set("ip", l.ip));
        return json(listReply(a, total));
    }
    if (c.is("POST", 4) && c.seg(3) == "password") {
        need(svc_.setPassword(id, passwordFrom(c.body, "newPassword")));
        svc_.closeSessionsOf(id, c.token);
        LOG_INFO() << "portal: '" << c.session->username << "' set a new password for '" << rec->username << "'";
        return okReply();
    }
    notFound("Page");
}

HttpReply PortalApi::adminFiles(Ctx& c) {
    PortalStore& st = svc_.store();
    if (c.is("GET", 2)) {
        FileKind kind{};
        const std::string k = c.req.param("kind");
        if (!k.empty() && !parseFileKind(k, kind)) throw HttpError{400, "Unknown file kind"};
        std::vector<StoredFile> all;
        need(st.files(k.empty() ? nullptr : &kind, all));
        Json a = Json::array();
        for (const auto& f : all) a.push(toJson(f, true));
        return json(Json::object().set("items", a));
    }
    if (c.is("POST", 2)) {                                      // body = the file itself, streamed to uploadPath
        StoredFile f;
        if (!parseFileKind(c.req.param("kind"), f.kind)) throw HttpError{400, "Unknown file kind"};
        if (c.req.uploadPath.empty() || c.req.uploadSize == 0) throw HttpError{400, "The file is empty"};
        std::string name = trimmed(c.req.param("name"));
        name = name.substr(name.find_last_of("/\\") + 1);          // npos + 1 == 0
        for (unsigned char ch : name) if (ch < 0x20 || ch == 0x7F) throw HttpError{400, "The file name contains characters that are not allowed"};
        if (name.empty() || !validUtf8(name) || utf8Length(name) > 200) throw HttpError{400, "The file name is not valid"};
        f.name = name;
        f.size = c.req.uploadSize;
        f.sha256 = c.req.uploadSha256;
        f.contentType = "application/octet-stream";
        if (f.kind == FileKind::Image) {
            std::string first(16, '\0');
            std::ifstream in(c.req.uploadPath, std::ios::binary);
            in.read(&first[0], (std::streamsize)first.size());
            first.resize((size_t)in.gcount());
            const char* mime = sniffImage(first);                 // the content decides, not the name or the browser
            if (!mime) throw HttpError{415, "Images must be PNG, JPEG, GIF or WebP"};
            f.contentType = mime;
        }
        f.shared = f.kind == FileKind::File && c.req.param("shared") == "1";
        f.diskName = randomToken() + ".bin";
        f.uploadedBy = c.session->username;
        f.createdMs = svc_.now();
        std::error_code ec;
        fs::rename(c.req.uploadPath, filePath(f.diskName), ec);
        if (ec) { LOG_ERROR() << "portal: storing an upload failed: " << ec.message(); throw HttpError{500, "The server could not store the file"}; }
        c.req.uploadPath.clear();
        if (!st.putFile(f)) { fs::remove(filePath(f.diskName), ec); need(false); }
        LOG_INFO() << "portal: '" << c.session->username << "' uploaded " << toString(f.kind) << " '" << f.name << "' (" << f.size << " bytes)";
        return json(toJson(f, true), 201);
    }
    if (c.path.size() != 3) notFound("Page");
    StoredFile f;
    need(st.file(idFrom(c.seg(2)), f));
    if (!f.id) notFound("File");
    if (c.req.method == "PUT") {
        if (f.kind != FileKind::File) throw HttpError{400, "Only files of kind 'file' can be shared"};
        f.shared = flag(c.body, "shared", f.shared);
        need(st.putFile(f));
        return json(toJson(f, true));
    }
    if (c.req.method == "DELETE") {
        std::vector<Ad> ads;
        std::vector<News> news;
        std::vector<AppRelease> releases;
        need(st.ads(ads) && st.news(news) && st.releases(releases));
        for (const auto& a : ads) if (a.imageId == f.id) throw HttpError{409, "This image is used by the advertisement \"" + a.title + "\""};
        for (const auto& n : news) if (n.imageId == f.id) throw HttpError{409, "This image is used by the news \"" + n.title + "\""};
        for (const auto& r : releases) if (r.fileId == f.id) throw HttpError{409, "This file belongs to release " + r.version + " for " + r.platform};
        need(st.removeFile(f.id));
        std::error_code ec;
        fs::remove(filePath(f.diskName), ec);
        return okReply();
    }
    throw HttpError{405, "method not allowed"};
}

HttpReply PortalApi::adminStats(Ctx& c) {
    PortalStore& st = svc_.store();
    int64_t days = std::strtoll(c.req.param("days", "30").c_str(), nullptr, 10);
    if (days < 1 || days > 366) throw HttpError{400, "days must be from 1 to 366"};
    const int64_t to = svc_.today(), from = to - days + 1;
    std::vector<DailyStats> daily;
    std::vector<LeaderRow> leaders;
    PortalTotals t;
    need(st.daily(from, to, daily) && st.leaders(from, to, 10, leaders) && st.totals(t));
    bool ok = false;
    int64_t accounts = 0;
    db::AccountQuery q;
    q.limit = 1;
    svc_.listAccounts(q, accounts, ok);
    need(ok);

    Json rows = Json::array();
    for (const auto& d : daily) {
        Json coins = Json::object(), count = Json::object();
        for (int k = 1; k <= kRewardKinds; ++k) { coins.set(toString((RewardKind)k), d.rewardCoins[k - 1]); count.set(toString((RewardKind)k), d.rewardCount[k - 1]); }
        rows.push(Json::object().set("day", formatDay(d.day)).set("logins", d.logins).set("players", d.players).set("battles", d.battles).set("wins", d.wins)
                      .set("rewardCoins", coins).set("rewardCount", count));
    }
    Json top = Json::array();
    for (const auto& l : leaders)
        top.push(Json::object().set("accountId", l.accountId).set("username", l.username).set("nickname", l.nickname).set("battles", l.battles).set("wins", l.wins).set("kills", l.kills));
    return json(Json::object().set("daily", rows).set("leaders", top)
        .set("totals", Json::object().set("accounts", accounts).set("banned", t.banned).set("admins", t.admins).set("coins", t.coins).set("openFeedback", t.openFeedback)));
}

} // namespace arena::portal
