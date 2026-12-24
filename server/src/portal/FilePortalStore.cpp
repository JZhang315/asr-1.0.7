#include "portal/FilePortalStore.h"
#include "core/Logger.h"

#include <algorithm>
#include <filesystem>
#include <sstream>

namespace arena::portal {

namespace fs = std::filesystem;

namespace {

std::string battleKey(const BattleRow& b) { return std::to_string(b.accountId) + "|" + std::to_string(b.roomId) + "|" + std::to_string(b.startedMs); }
std::string rewardKey(uint64_t accountId, const RewardRow& r) { return std::to_string(accountId) + "|" + std::to_string((int)r.kind) + "|" + r.ref; }

bool replaceFile(const std::string& path, const std::string& content) {
    const fs::path target = fs::path(path), tmp = fs::path(path + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << content;
        out.close();
        if (!out) return false;
    }
    std::error_code ec;
    fs::rename(tmp, target, ec);
    return !ec;
}

template <typename Row>
void page(const std::vector<const Row*>& newestFirst, Page p, std::vector<Row>& out, int64_t& total) {
    total = (int64_t)newestFirst.size();
    out.clear();
    for (int64_t i = p.offset; i < total && i < p.offset + p.limit; ++i) out.push_back(*newestFirst[(size_t)i]);
}

Json toJson(const StoredFile& f) {
    return Json::object().set("id", f.id).set("kind", toString(f.kind)).set("name", f.name).set("diskName", f.diskName)
        .set("contentType", f.contentType).set("size", f.size).set("sha256", f.sha256).set("shared", f.shared)
        .set("uploadedBy", f.uploadedBy).set("createdMs", f.createdMs);
}
StoredFile fileFrom(const Json& j) {
    StoredFile f;
    f.id = (uint64_t)j["id"].asInt(); parseFileKind(j["kind"].asString(), f.kind); f.name = j["name"].asString(); f.diskName = j["diskName"].asString();
    f.contentType = j["contentType"].asString(); f.size = (uint64_t)j["size"].asInt(); f.sha256 = j["sha256"].asString();
    f.shared = j["shared"].asBool(); f.uploadedBy = j["uploadedBy"].asString(); f.createdMs = j["createdMs"].asInt();
    return f;
}
Json toJson(const Ad& a) {
    return Json::object().set("id", a.id).set("type", (int)a.type).set("title", a.title).set("text", a.text).set("imageId", a.imageId)
        .set("sortOrder", a.sortOrder).set("active", a.active).set("startMs", a.startMs).set("endMs", a.endMs)
        .set("createdMs", a.createdMs).set("updatedMs", a.updatedMs);
}
Ad adFrom(const Json& j) {
    Ad a;
    a.id = (uint64_t)j["id"].asInt(); a.type = j["type"].asInt() == 1 ? AdType::Text : AdType::Image; a.title = j["title"].asString();
    a.text = j["text"].asString(); a.imageId = (uint64_t)j["imageId"].asInt(); a.sortOrder = j["sortOrder"].asInt(); a.active = j["active"].asBool();
    a.startMs = j["startMs"].asInt(); a.endMs = j["endMs"].asInt(); a.createdMs = j["createdMs"].asInt(); a.updatedMs = j["updatedMs"].asInt();
    return a;
}
Json toJson(const News& n) {
    return Json::object().set("id", n.id).set("title", n.title).set("body", n.body).set("imageId", n.imageId).set("pinned", n.pinned)
        .set("published", n.published).set("publishMs", n.publishMs).set("createdMs", n.createdMs).set("updatedMs", n.updatedMs);
}
News newsFrom(const Json& j) {
    News n;
    n.id = (uint64_t)j["id"].asInt(); n.title = j["title"].asString(); n.body = j["body"].asString(); n.imageId = (uint64_t)j["imageId"].asInt();
    n.pinned = j["pinned"].asBool(); n.published = j["published"].asBool(); n.publishMs = j["publishMs"].asInt();
    n.createdMs = j["createdMs"].asInt(); n.updatedMs = j["updatedMs"].asInt();
    return n;
}
Json toJson(const AppRelease& r) {
    return Json::object().set("id", r.id).set("platform", r.platform).set("version", r.version).set("notes", r.notes).set("fileId", r.fileId)
        .set("mandatory", r.mandatory).set("published", r.published).set("downloads", r.downloads).set("createdMs", r.createdMs);
}
AppRelease releaseFrom(const Json& j) {
    AppRelease r;
    r.id = (uint64_t)j["id"].asInt(); r.platform = j["platform"].asString(); r.version = j["version"].asString(); r.notes = j["notes"].asString();
    r.fileId = (uint64_t)j["fileId"].asInt(); r.mandatory = j["mandatory"].asBool(); r.published = j["published"].asBool();
    r.downloads = (uint64_t)j["downloads"].asInt(); r.createdMs = j["createdMs"].asInt();
    return r;
}
Json toJson(const Feedback& f) {
    return Json::object().set("id", f.id).set("accountId", f.accountId).set("username", f.username).set("category", f.category)
        .set("title", f.title).set("message", f.message).set("status", (int)f.status).set("reply", f.reply).set("repliedBy", f.repliedBy)
        .set("repliedMs", f.repliedMs).set("createdMs", f.createdMs);
}
Feedback feedbackFrom(const Json& j) {
    Feedback f;
    f.id = (uint64_t)j["id"].asInt(); f.accountId = (uint64_t)j["accountId"].asInt(); f.username = j["username"].asString();
    f.category = j["category"].asString(); f.title = j["title"].asString(); f.message = j["message"].asString();
    f.status = (FeedbackStatus)std::clamp<int64_t>(j["status"].asInt(), 0, 2); f.reply = j["reply"].asString();
    f.repliedBy = j["repliedBy"].asString(); f.repliedMs = j["repliedMs"].asInt(); f.createdMs = j["createdMs"].asInt();
    return f;
}

// Journal line of one commit. Short names: there is one line per login.
Json toJson(const Commit& c) {
    Json j = Json::object().set("a", c.accountId).set("u", c.username);
    if (c.dailyChanged) j.set("d", Json::array().push(c.lastLoginDay).push(c.streak).push(c.bestStreak));
    if (c.login) j.set("l", Json::object().set("t", c.login->atMs).set("d", c.login->day).set("s", (int)c.login->source).set("ip", c.login->ip));
    if (c.battle) {
        const BattleRow& b = *c.battle;
        j.set("b", Json::object().set("r", b.roomId).set("s", b.startedMs).set("t", b.atMs).set("d", b.day).set("w", b.won).set("k", (int)b.kills).set("x", (int)b.deaths));
    }
    Json rs = Json::array();
    for (const auto& r : c.rewards) {
        if (!r.granted) continue;
        rs.push(Json::object().set("id", r.id).set("k", (int)r.kind).set("ref", r.ref).set("n", r.amount).set("bal", r.balance).set("t", r.atMs).set("d", r.day));
    }
    if (rs.size()) j.set("r", rs);
    return j;
}

bool commitFrom(const Json& j, Commit& c) {
    c.accountId = (uint64_t)j["a"].asInt();
    if (!c.accountId) return false;
    c.username = j["u"].asString();
    if (const Json* d = j.find("d")) {
        if (d->size() != 3) return false;
        c.dailyChanged = true;
        c.lastLoginDay = d->items()[0].asInt(); c.streak = (uint32_t)d->items()[1].asInt(); c.bestStreak = (uint32_t)d->items()[2].asInt();
    }
    if (const Json* l = j.find("l")) {
        LoginRow r;
        r.accountId = c.accountId; r.atMs = (*l)["t"].asInt(); r.day = (*l)["d"].asInt(); r.source = (*l)["s"].asInt() == 1 ? LoginSource::Web : LoginSource::Game; r.ip = (*l)["ip"].asString();
        c.login = r;
    }
    if (const Json* b = j.find("b")) {
        BattleRow r;
        r.accountId = c.accountId; r.roomId = (uint32_t)(*b)["r"].asInt(); r.startedMs = (*b)["s"].asInt(); r.atMs = (*b)["t"].asInt(); r.day = (*b)["d"].asInt();
        r.won = (*b)["w"].asBool(); r.kills = (uint16_t)(*b)["k"].asInt(); r.deaths = (uint16_t)(*b)["x"].asInt();
        c.battle = r;
    }
    for (const auto& x : j["r"].items()) {
        RewardRow r;
        int64_t kind = x["k"].asInt();
        if (kind < 1 || kind > kRewardKinds) return false;
        r.accountId = c.accountId; r.id = (uint64_t)x["id"].asInt(); r.kind = (RewardKind)kind; r.ref = x["ref"].asString();
        r.amount = x["n"].asInt(); r.balance = x["bal"].asInt(); r.atMs = x["t"].asInt(); r.day = x["d"].asInt(); r.granted = true;
        c.rewards.push_back(r);
    }
    return true;
}

} // namespace

FilePortalStore::FilePortalStore(std::string dataDir) : dir_((fs::path(dataDir) / "portal").string()) {}

bool FilePortalStore::start(std::string* err) {
    std::lock_guard<std::mutex> lk(mu_);
    std::error_code ec;
    fs::create_directories(dir_, ec);
    if (ec) { if (err) *err = "cannot create " + dir_ + ": " + ec.message(); return false; }
    if (!loadState(err) || !loadJournal(err)) return false;
    LOG_INFO() << "portal: loaded " << profiles_.size() << " profiles, " << logins_.size() << " logins, " << rewards_.size() << " rewards from " << dir_;
    return true;
}

void FilePortalStore::stop() {
    std::lock_guard<std::mutex> lk(mu_);
    journal_.close();
}

Profile& FilePortalStore::profile(uint64_t id) {
    Profile& p = profiles_[id];
    p.accountId = id;
    return p;
}

// ---------------------------------------------------------------- disk

bool FilePortalStore::loadState(std::string* err) {
    std::ifstream in(fs::path(dir_) / "state.json", std::ios::binary);
    if (!in) return true;                                    // first run
    std::stringstream ss;
    ss << in.rdbuf();
    Json j;
    std::string why;
    if (!Json::parse(ss.str(), j, &why)) {                    // never start empty over data we cannot read
        if (err) *err = dir_ + "/state.json is damaged: " + why;
        return false;
    }
    nextId_ = (uint64_t)j["nextId"].asInt(1);
    for (const auto& m : j["settings"].members()) settings_[m.first] = m.second.asString();
    for (const auto& x : j["profiles"].items()) {
        Profile& p = profile((uint64_t)x["id"].asInt());
        p.username = x["username"].asString(); p.role = x["admin"].asBool() ? Role::Admin : Role::User;
        p.status = x["banned"].asBool() ? AccountStatus::Banned : AccountStatus::Active; p.banReason = x["banReason"].asString();
        p.nickname = x["nickname"].asString(); p.email = x["email"].asString(); p.birthday = x["birthday"].asString();
    }
    for (const auto& x : j["files"].items()) { auto f = fileFrom(x); files_[f.id] = f; }
    for (const auto& x : j["ads"].items()) { auto a = adFrom(x); ads_[a.id] = a; }
    for (const auto& x : j["news"].items()) { auto n = newsFrom(x); news_[n.id] = n; }
    for (const auto& x : j["releases"].items()) { auto r = releaseFrom(x); releases_[r.id] = r; }
    for (const auto& x : j["feedback"].items()) { auto f = feedbackFrom(x); feedback_[f.id] = f; }
    return true;
}

bool FilePortalStore::saveState() {
    Json j = Json::object().set("nextId", nextId_);
    Json s = Json::object();
    for (const auto& kv : settings_) s.set(kv.first, kv.second);
    j.set("settings", s);
    Json ps = Json::array();
    for (const auto& kv : profiles_) {
        const Profile& p = kv.second;
        if (p.role == Role::User && p.status == AccountStatus::Active && p.nickname.empty() && p.email.empty() && p.birthday.empty()) continue;   // nothing edited
        ps.push(Json::object().set("id", p.accountId).set("username", p.username).set("admin", p.role == Role::Admin).set("banned", p.status == AccountStatus::Banned)
                    .set("banReason", p.banReason).set("nickname", p.nickname).set("email", p.email).set("birthday", p.birthday));
    }
    j.set("profiles", ps);
    auto list = [&](const char* key, const auto& map) { Json a = Json::array(); for (const auto& kv : map) a.push(toJson(kv.second)); j.set(key, a); };
    list("files", files_);
    list("ads", ads_);
    list("news", news_);
    list("releases", releases_);
    list("feedback", feedback_);
    if (replaceFile(dir_ + "/state.json", j.dump())) return true;
    LOG_ERROR() << "portal: cannot write " << dir_ << "/state.json";
    return false;
}

bool FilePortalStore::loadJournal(std::string* err) {
    const fs::path path = fs::path(dir_) / "journal.jsonl";
    bool endsWithNewline = true;
    {
        std::ifstream in(path, std::ios::binary);
        std::string line;
        size_t no = 0, bad = 0;
        while (std::getline(in, line)) {
            ++no;
            endsWithNewline = !in.eof();
            if (line.empty()) continue;
            Json j;
            Commit c;
            if (!Json::parse(line, j) || !commitFrom(j, c)) { ++bad; continue; }   // a crash can leave one torn line at the end
            apply(c);
        }
        if (bad) { LOG_WARN() << "portal: skipped " << bad << " unreadable of " << no << " lines in " << path.string(); }
    }
    journal_.open(path, std::ios::binary | std::ios::app);
    if (!endsWithNewline) journal_ << '\n';
    if (!journal_) { if (err) *err = "cannot write " + path.string(); return false; }
    return true;
}

// ---------------------------------------------------------------- accounts

bool FilePortalStore::getProfile(uint64_t id, Profile& out) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = profiles_.find(id);
    if (it != profiles_.end()) out = it->second;
    else { out = Profile{}; out.accountId = id; }
    return true;
}

bool FilePortalStore::getProfiles(const std::vector<uint64_t>& ids, std::vector<Profile>& out) {
    out.clear();
    for (uint64_t id : ids) { Profile p; getProfile(id, p); out.push_back(std::move(p)); }
    return true;
}

bool FilePortalStore::editProfile(uint64_t id, const std::string& username, const ProfileEdit& e) {
    std::lock_guard<std::mutex> lk(mu_);
    Profile& p = profile(id);
    if (!username.empty()) p.username = username;
    if (e.nickname) p.nickname = *e.nickname;
    if (e.email) p.email = *e.email;
    if (e.birthday) p.birthday = *e.birthday;
    if (e.banReason) p.banReason = *e.banReason;
    if (e.role) p.role = *e.role;
    if (e.status) p.status = *e.status;
    return saveState();
}

bool FilePortalStore::profileIds(ProfileFilter f, std::vector<uint64_t>& out) {
    std::lock_guard<std::mutex> lk(mu_);
    out.clear();
    for (const auto& kv : profiles_)
        if (f == ProfileFilter::Banned ? kv.second.status == AccountStatus::Banned : kv.second.role == Role::Admin) out.push_back(kv.first);
    std::sort(out.begin(), out.end());
    return true;
}

void FilePortalStore::apply(const Commit& c) {
    Profile& p = profile(c.accountId);
    if (!c.username.empty()) p.username = c.username;
    if (c.dailyChanged) { p.lastLoginDay = c.lastLoginDay; p.streak = c.streak; p.bestStreak = c.bestStreak; }
    if (c.login) { logins_.push_back(*c.login); p.logins++; p.lastLoginMs = c.login->atMs; }
    if (c.battle && battleKeys_.insert(battleKey(*c.battle)).second) battles_.push_back(*c.battle);
    for (const auto& r : c.rewards) {
        if (!r.granted) continue;
        rewards_.push_back(r);
        rewardKeys_.insert(rewardKey(c.accountId, r));
        p.coins += r.amount;
        nextRewardId_ = std::max(nextRewardId_, r.id + 1);
    }
}

bool FilePortalStore::commit(Commit& c) {
    std::lock_guard<std::mutex> lk(mu_);
    if (c.battle && battleKeys_.count(battleKey(*c.battle))) c.battle.reset();
    int64_t coins = profile(c.accountId).coins;
    uint64_t id = nextRewardId_;
    for (auto& r : c.rewards) {
        r.accountId = c.accountId;
        r.granted = rewardKeys_.count(rewardKey(c.accountId, r)) == 0;
        if (r.granted) { r.id = id++; coins += r.amount; }
        r.balance = coins;
    }
    bool any = c.dailyChanged || c.login || c.battle;
    for (const auto& r : c.rewards) any = any || r.granted;
    if (!any) return true;
    journal_ << toJson(c).dump() << '\n';                     // one line = the whole commit
    journal_.flush();
    if (!journal_) {
        journal_.clear();
        LOG_ERROR() << "portal: cannot append to " << dir_ << "/journal.jsonl";
        return false;
    }
    apply(c);
    return true;
}

// ---------------------------------------------------------------- history and statistics

bool FilePortalStore::logins(uint64_t id, Page p, std::vector<LoginRow>& out, int64_t& total) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<const LoginRow*> hit;
    for (auto it = logins_.rbegin(); it != logins_.rend(); ++it) if (it->accountId == id) hit.push_back(&*it);
    page(hit, p, out, total);
    return true;
}

bool FilePortalStore::rewards(uint64_t id, const RewardKind* kind, Page p, std::vector<RewardRow>& out, int64_t& total) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<const RewardRow*> hit;
    for (auto it = rewards_.rbegin(); it != rewards_.rend(); ++it)
        if ((!id || it->accountId == id) && (!kind || it->kind == *kind)) hit.push_back(&*it);
    page(hit, p, out, total);
    for (auto& r : out) r.username = profile(r.accountId).username;
    return true;
}

bool FilePortalStore::rewardSums(uint64_t id, int64_t (&coins)[kRewardKinds]) {
    std::lock_guard<std::mutex> lk(mu_);
    std::fill(std::begin(coins), std::end(coins), 0);
    for (const auto& r : rewards_) if (!id || r.accountId == id) coins[(int)r.kind - 1] += r.amount;
    return true;
}

bool FilePortalStore::daily(int64_t from, int64_t to, std::vector<DailyStats>& out) {
    std::lock_guard<std::mutex> lk(mu_);
    out.assign((size_t)std::max<int64_t>(0, to - from + 1), {});
    for (size_t i = 0; i < out.size(); ++i) out[i].day = from + (int64_t)i;
    auto at = [&](int64_t day) { return day < from || day > to ? nullptr : &out[(size_t)(day - from)]; };
    std::vector<std::unordered_set<uint64_t>> seen(out.size());
    for (const auto& l : logins_) if (auto* d = at(l.day)) { d->logins++; seen[(size_t)(l.day - from)].insert(l.accountId); }
    for (const auto& b : battles_) if (auto* d = at(b.day)) { d->battles++; d->wins += b.won ? 1 : 0; }
    for (const auto& r : rewards_) if (auto* d = at(r.day)) { d->rewardCoins[(int)r.kind - 1] += r.amount; d->rewardCount[(int)r.kind - 1]++; }
    for (size_t i = 0; i < out.size(); ++i) out[i].players = (int64_t)seen[i].size();
    return true;
}

bool FilePortalStore::leaders(int64_t from, int64_t to, int limit, std::vector<LeaderRow>& out) {
    std::lock_guard<std::mutex> lk(mu_);
    std::unordered_map<uint64_t, LeaderRow> by;
    for (const auto& b : battles_) {
        if (b.day < from || b.day > to) continue;
        LeaderRow& r = by[b.accountId];
        r.accountId = b.accountId; r.battles++; r.wins += b.won ? 1 : 0; r.kills += b.kills;
    }
    out.clear();
    for (auto& kv : by) if (kv.second.wins) { kv.second.username = profile(kv.first).username; kv.second.nickname = profile(kv.first).nickname; out.push_back(kv.second); }
    std::sort(out.begin(), out.end(), [](const LeaderRow& a, const LeaderRow& b) {
        if (a.wins != b.wins) return a.wins > b.wins;
        if (a.battles != b.battles) return a.battles < b.battles;
        return a.accountId < b.accountId;
    });
    if ((int)out.size() > limit) out.resize((size_t)limit);
    return true;
}

bool FilePortalStore::totals(PortalTotals& t) {
    std::lock_guard<std::mutex> lk(mu_);
    t = PortalTotals{};
    for (const auto& kv : profiles_) {
        t.banned += kv.second.status == AccountStatus::Banned;
        t.admins += kv.second.role == Role::Admin;
        t.coins += kv.second.coins;
    }
    for (const auto& kv : feedback_) t.openFeedback += kv.second.status != FeedbackStatus::Closed;
    return true;
}

// ---------------------------------------------------------------- settings

bool FilePortalStore::getSetting(const std::string& name, std::string& json) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = settings_.find(name);
    json = it == settings_.end() ? std::string() : it->second;
    return true;
}
bool FilePortalStore::putSetting(const std::string& name, const std::string& json) {
    std::lock_guard<std::mutex> lk(mu_);
    settings_[name] = json;
    return saveState();
}

// ---------------------------------------------------------------- content

namespace {
template <typename T>
std::vector<T> newestFirst(const std::map<uint64_t, T>& m) {
    std::vector<T> v;
    for (auto it = m.rbegin(); it != m.rend(); ++it) v.push_back(it->second);
    return v;
}
} // namespace

bool FilePortalStore::files(const FileKind* kind, std::vector<StoredFile>& out) {
    std::lock_guard<std::mutex> lk(mu_);
    out = newestFirst(files_);
    if (kind) out.erase(std::remove_if(out.begin(), out.end(), [&](const StoredFile& f) { return f.kind != *kind; }), out.end());
    return true;
}
bool FilePortalStore::file(uint64_t id, StoredFile& out) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = files_.find(id);
    out = it == files_.end() ? StoredFile{} : it->second;
    return true;
}
bool FilePortalStore::putFile(StoredFile& f) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!f.id) f.id = nextId_++;
    files_[f.id] = f;
    return saveState();
}
bool FilePortalStore::removeFile(uint64_t id) { std::lock_guard<std::mutex> lk(mu_); files_.erase(id); return saveState(); }

bool FilePortalStore::ads(std::vector<Ad>& out) {
    std::lock_guard<std::mutex> lk(mu_);
    out.clear();
    for (const auto& kv : ads_) out.push_back(kv.second);
    std::stable_sort(out.begin(), out.end(), [](const Ad& a, const Ad& b) { return a.sortOrder < b.sortOrder; });
    return true;
}
bool FilePortalStore::putAd(Ad& a) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!a.id) a.id = nextId_++;
    ads_[a.id] = a;
    return saveState();
}
bool FilePortalStore::removeAd(uint64_t id) { std::lock_guard<std::mutex> lk(mu_); ads_.erase(id); return saveState(); }

bool FilePortalStore::news(std::vector<News>& out) {
    std::lock_guard<std::mutex> lk(mu_);
    out = newestFirst(news_);
    std::stable_sort(out.begin(), out.end(), [](const News& a, const News& b) { return a.pinned != b.pinned ? a.pinned : a.publishMs > b.publishMs; });
    return true;
}
bool FilePortalStore::putNews(News& n) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!n.id) n.id = nextId_++;
    news_[n.id] = n;
    return saveState();
}
bool FilePortalStore::removeNews(uint64_t id) { std::lock_guard<std::mutex> lk(mu_); news_.erase(id); return saveState(); }

bool FilePortalStore::releases(std::vector<AppRelease>& out) { std::lock_guard<std::mutex> lk(mu_); out = newestFirst(releases_); return true; }
bool FilePortalStore::putRelease(AppRelease& r) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!r.id) r.id = nextId_++;
    auto it = releases_.find(r.id);
    r.downloads = it == releases_.end() ? 0 : it->second.downloads;
    releases_[r.id] = r;
    return saveState();
}
bool FilePortalStore::removeRelease(uint64_t id) { std::lock_guard<std::mutex> lk(mu_); releases_.erase(id); return saveState(); }
bool FilePortalStore::countDownload(uint64_t id) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = releases_.find(id);
    if (it == releases_.end()) return true;
    it->second.downloads++;
    return saveState();
}

// ---------------------------------------------------------------- feedback

bool FilePortalStore::feedback(uint64_t accountId, const FeedbackStatus* status, Page p, std::vector<Feedback>& out, int64_t& total) {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<const Feedback*> hit;
    for (auto it = feedback_.rbegin(); it != feedback_.rend(); ++it)
        if ((!accountId || it->second.accountId == accountId) && (!status || it->second.status == *status)) hit.push_back(&it->second);
    page(hit, p, out, total);
    return true;
}
bool FilePortalStore::feedbackById(uint64_t id, Feedback& out) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = feedback_.find(id);
    out = it == feedback_.end() ? Feedback{} : it->second;
    return true;
}
bool FilePortalStore::putFeedback(Feedback& f) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!f.id) f.id = nextId_++;
    feedback_[f.id] = f;
    return saveState();
}

} // namespace arena::portal
