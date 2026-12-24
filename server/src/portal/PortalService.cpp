#include "portal/PortalService.h"
#include "app/Session.h"
#include "core/Logger.h"
#include "core/Platform.h"
#include "core/Random.h"
#include "core/Sha256.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>

namespace arena::portal {

namespace {
constexpr size_t kSessionsPerAccount = 8;
constexpr size_t kGameTokensPerAccount = 2;

// Turns an asynchronous repository call into a blocking one. Portal threads may wait; the
// lobby strand never does.
template <typename T>
std::optional<T> await(Executor& exec, std::function<void(std::function<void(T)>)> start) {
    auto promise = std::make_shared<std::promise<T>>();
    auto result = promise->get_future();
    if (!exec.submit([start = std::move(start), promise] { start([promise](T v) { promise->set_value(std::move(v)); }); })) return std::nullopt;
    if (result.wait_for(std::chrono::seconds(15)) != std::future_status::ready) return std::nullopt;
    return result.get();
}

struct FindResult { bool ok = false; std::optional<db::AccountRecord> rec; };
struct ListResult { bool ok = false; std::vector<db::AccountRecord> rows; int64_t total = 0; };
} // namespace

// ---------------------------------------------------------------- RateLimiter

void RateLimiter::trim(std::deque<int64_t>& q, int64_t now) const { while (!q.empty() && now - q.front() >= windowMs_) q.pop_front(); }

bool RateLimiter::allowed(const std::string& key, int64_t now) {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = events_.find(key);
    if (it == events_.end()) return true;
    trim(it->second, now);
    if (it->second.empty()) { events_.erase(it); return true; }
    return (int)it->second.size() < limit_;
}

void RateLimiter::hit(const std::string& key, int64_t now) {
    std::lock_guard<std::mutex> lk(mu_);
    if (events_.size() > 10000) {                                  // forget idle keys before the table grows without bound
        for (auto it = events_.begin(); it != events_.end();) { trim(it->second, now); it = it->second.empty() ? events_.erase(it) : std::next(it); }
    }
    auto& q = events_[key];
    trim(q, now);
    q.push_back(now);
    while ((int)q.size() > limit_) q.pop_front();
}

void RateLimiter::clear(const std::string& key) { std::lock_guard<std::mutex> lk(mu_); events_.erase(key); }

// ---------------------------------------------------------------- start

PortalService::PortalService(const ServerSettings& settings, PortalStore& store, db::AccountRepository& accounts, Executor& accountsExec,
                             Executor& jobs, GameLink& game, Clock clock)
    : settings_(settings), store_(store), accounts_(accounts), accountsExec_(accountsExec), jobs_(jobs), game_(game),
      clock_(clock ? std::move(clock) : Clock(platform::wallClockMs)) {}

bool PortalService::start(std::string* err) {
    if (!DayClock::parse(settings_.portalUtcOffsetMin, days_)) {
        if (err) *err = "portal_utc_offset_min must be 'local' or minutes from -840 to 840";
        return false;
    }
    std::string text;
    if (!store_.getSetting("rewards", text)) { if (err) *err = "cannot read the portal settings"; return false; }
    if (!text.empty()) {
        Json j;
        std::string why;
        if (!Json::parse(text, j, &why) || !rewards_.fromJson(j, &why)) { LOG_WARN() << "portal: stored reward settings are invalid (" << why << "), using the defaults"; }
    }
    std::vector<uint64_t> ids;
    if (!store_.profileIds(ProfileFilter::Banned, ids)) { if (err) *err = "cannot read the portal profiles"; return false; }
    banned_.insert(ids.begin(), ids.end());
    if (!ensureAdministrator(err)) return false;
    LOG_INFO() << "portal: storage=" << store_.describe() << " banned=" << ids.size() << " reward day=" << days_.describe();
    return true;
}

// The first start creates the administrator account. Its password comes from the configuration
// or is generated and left in a file only the server's user can read; it is never logged.
bool PortalService::ensureAdministrator(std::string* err) {
    std::vector<uint64_t> admins;
    if (!store_.profileIds(ProfileFilter::Admins, admins)) { if (err) *err = "cannot read the portal profiles"; return false; }
    if (!admins.empty()) return true;

    const std::string& name = settings_.portalAdminUser;
    bool generated = settings_.portalAdminPassword.empty();
    std::string password = generated ? randomToken().substr(0, 16) : settings_.portalAdminPassword;
    bool ok = false;
    auto rec = createAccount(name, password, ok);
    if (!ok) { if (err) *err = "cannot create the portal administrator '" + name + "'"; return false; }
    if (!rec) {
        // Somebody already plays under this name and knows its password: never promote it silently.
        LOG_ERROR() << "portal: there is no administrator yet, and the account '" << name << "' already belongs to a player. "
                    << "Set portal_admin_user to an unused name and restart to create one.";
        return true;
    }
    ProfileEdit e;
    e.role = Role::Admin;
    if (!store_.editProfile(rec->id, rec->username, e)) { if (err) *err = "cannot store the portal administrator"; return false; }
    if (!generated) { LOG_INFO() << "portal: created administrator '" << name << "' with the configured password"; return true; }

    namespace fs = std::filesystem;
    fs::path file = fs::path(settings_.dataDir) / "portal" / "initial-admin-password.txt";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    { std::ofstream create(file, std::ios::trunc); }               // restrict it before the secret goes in
    fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write, ec);
    std::ofstream out(file, std::ios::trunc);
    out << "user: " << name << "\npassword: " << password << "\n";
    out.close();
    if (!out) { if (err) *err = "cannot write " + file.string(); return false; }
    LOG_INFO() << "portal: created administrator '" << name << "', password in " << file.string() << " (change it after the first sign-in and delete the file)";
    return true;
}

// ---------------------------------------------------------------- game events (lobby strand)

bool PortalService::loginAllowed(uint64_t accountId) {
    std::lock_guard<std::mutex> lk(bannedMu_);
    return banned_.count(accountId) == 0;
}

void PortalService::onPlayerOnline(uint64_t accountId, const std::string& name, bool freshLogin, const std::shared_ptr<Session>& s) {
    proto::PortalInfoMsg info;
    info.port = settings_.portalPort;
    info.tls = settings_.portalTls;
    info.publicUrl = settings_.portalPublicUrl;
    info.token = openSession(accountId, name, /*admin=*/false, /*fromGame=*/true);   // whatever the account's role is
    s->sendMsg(info);

    std::string ip = s->peer().substr(0, s->peer().rfind(':'));
    std::optional<LoginSource> login;
    if (freshLogin) login = LoginSource::Game;
    jobs_.submit([this, accountId, name, login, ip] { checkIn(accountId, name, login, ip); });
}

void PortalService::onBattleFinished(uint32_t roomId, int64_t startedMs, std::vector<game::PlayerBattleResult> players) {
    for (auto& r : players) {
        // At shutdown the portal threads may already be gone: record the result here instead of losing it.
        if (!jobs_.submit([this, roomId, startedMs, r] { recordBattle(roomId, startedMs, r); })) recordBattle(roomId, startedMs, r);
    }
}

// ---------------------------------------------------------------- accounts

std::optional<db::AccountRecord> PortalService::accountByName(const std::string& username, bool& ok) {
    auto r = await<FindResult>(accountsExec_, [this, username](std::function<void(FindResult)> done) {
        accounts_.findByName(username, accountsExec_, [done](bool k, std::optional<db::AccountRecord> rec) { done({k, std::move(rec)}); });
    });
    ok = r && r->ok;
    return ok ? r->rec : std::nullopt;
}

std::optional<db::AccountRecord> PortalService::accountById(uint64_t id, bool& ok) {
    auto r = await<FindResult>(accountsExec_, [this, id](std::function<void(FindResult)> done) {
        accounts_.findById(id, accountsExec_, [done](bool k, std::optional<db::AccountRecord> rec) { done({k, std::move(rec)}); });
    });
    ok = r && r->ok;
    return ok ? r->rec : std::nullopt;
}

std::vector<db::AccountRecord> PortalService::listAccounts(const db::AccountQuery& q, int64_t& total, bool& ok) {
    auto r = await<ListResult>(accountsExec_, [this, q](std::function<void(ListResult)> done) {
        accounts_.list(q, accountsExec_, [done](bool k, std::vector<db::AccountRecord> rows, int64_t n) { done({k, std::move(rows), n}); });
    });
    ok = r && r->ok;
    total = ok ? r->total : 0;
    return ok ? std::move(r->rows) : std::vector<db::AccountRecord>{};
}

std::optional<db::AccountRecord> PortalService::createAccount(const std::string& username, const std::string& password, bool& ok) {
    db::AccountRecord rec;
    rec.username = username;
    rec.salt = randomToken().substr(0, 16);
    rec.passHash = hashPassword(password, rec.salt);
    rec.createdMs = now();
    auto r = await<FindResult>(accountsExec_, [this, rec](std::function<void(FindResult)> done) {
        accounts_.create(rec, accountsExec_, [done](bool k, std::optional<db::AccountRecord> created) { done({k, std::move(created)}); });
    });
    ok = r && r->ok;
    return ok ? r->rec : std::nullopt;
}

bool PortalService::setPassword(uint64_t accountId, const std::string& password) {
    std::string salt = randomToken().substr(0, 16), hash = hashPassword(password, salt);
    auto r = await<bool>(accountsExec_, [this, accountId, salt, hash](std::function<void(bool)> done) {
        accounts_.updatePassword(accountId, salt, hash, accountsExec_, [done](bool k) { done(k); });
    });
    return r && *r;
}

bool PortalService::passwordMatches(const db::AccountRecord& rec, const std::string& password) {
    std::string h = hashPassword(password, rec.salt);
    if (h.size() != rec.passHash.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < h.size(); ++i) diff |= (unsigned char)(h[i] ^ rec.passHash[i]);
    return diff == 0;
}

bool PortalService::editAccount(uint64_t accountId, const std::string& username, const ProfileEdit& e) {
    if (!store_.editProfile(accountId, username, e)) return false;
    if (e.role) closeSessionsOf(accountId);
    if (e.status) {
        const bool ban = *e.status == AccountStatus::Banned;
        {
            std::lock_guard<std::mutex> lk(bannedMu_);
            if (ban) banned_.insert(accountId); else banned_.erase(accountId);
        }
        if (ban) {
            closeSessionsOf(accountId);
            std::string reason = e.banReason ? *e.banReason : std::string();
            game_.kickAccount(accountId, reason.empty() ? "this account is banned" : "this account is banned: " + reason);
        }
        LOG_INFO() << "portal: account '" << username << "' " << (ban ? "banned" : "unbanned");
    }
    return true;
}

// ---------------------------------------------------------------- web sessions

std::string PortalService::openSession(uint64_t accountId, const std::string& username, bool admin, bool fromGame) {
    std::string token = randomToken();
    std::lock_guard<std::mutex> lk(sessionsMu_);
    WebSession s;
    s.accountId = accountId; s.username = username; s.admin = admin; s.fromGame = fromGame; s.expiresMs = now() + kSessionMs;
    sessions_[token] = s;
    auto& mine = sessionsByAccount_[accountId];
    mine.push_back(token);
    // The oldest session of the same kind makes room, so a client that reconnects a lot never
    // signs its player out of the browser.
    size_t same = 0;
    std::string oldest;
    for (const auto& t : mine) if (sessions_[t].fromGame == fromGame) { if (!same++) oldest = t; }
    if (same > (fromGame ? kGameTokensPerAccount : kSessionsPerAccount)) dropSession(oldest);
    return token;
}

void PortalService::dropSession(const std::string& token) {
    auto it = sessions_.find(token);
    if (it == sessions_.end()) return;
    const std::string key = token;                                // `token` may live in the containers edited below
    auto by = sessionsByAccount_.find(it->second.accountId);
    sessions_.erase(it);
    if (by == sessionsByAccount_.end()) return;
    by->second.erase(std::remove(by->second.begin(), by->second.end(), key), by->second.end());
    if (by->second.empty()) sessionsByAccount_.erase(by);
}

std::optional<WebSession> PortalService::session(const std::string& token) {
    if (token.empty()) return std::nullopt;
    std::lock_guard<std::mutex> lk(sessionsMu_);
    auto it = sessions_.find(token);
    if (it == sessions_.end()) return std::nullopt;
    int64_t t = now();
    if (t >= it->second.expiresMs) { dropSession(token); return std::nullopt; }
    it->second.expiresMs = t + kSessionMs;
    return it->second;
}

void PortalService::closeSession(const std::string& token) { std::lock_guard<std::mutex> lk(sessionsMu_); dropSession(token); }

void PortalService::closeSessionsOf(uint64_t accountId, const std::string& except) {
    std::lock_guard<std::mutex> lk(sessionsMu_);
    auto by = sessionsByAccount_.find(accountId);
    if (by == sessionsByAccount_.end()) return;
    const std::deque<std::string> all = by->second;
    for (const auto& t : all) if (t != except) dropSession(t);
}

// ---------------------------------------------------------------- rewards

RewardSettings PortalService::rewardSettings() { std::lock_guard<std::mutex> lk(settingsMu_); return rewards_; }

bool PortalService::setRewardSettings(const RewardSettings& s) {
    if (!store_.putSetting("rewards", s.toJson().dump())) return false;
    std::lock_guard<std::mutex> lk(settingsMu_);
    rewards_ = s;
    return true;
}

std::vector<RewardRow> PortalService::checkIn(uint64_t accountId, const std::string& username, std::optional<LoginSource> login, const std::string& ip) {
    std::vector<RewardRow> granted;
    uint32_t streak = 0;
    {
        std::lock_guard<std::mutex> lk(lockOf(accountId));
        Profile p;
        if (!store_.getProfile(accountId, p)) return {};
        const RewardSettings rs = rewardSettings();
        const int64_t at = now(), day = days_.dayOf(at);

        Commit c;
        c.accountId = accountId;
        c.username = username;
        if (login) { LoginRow l; l.accountId = accountId; l.atMs = at; l.day = day; l.source = *login; l.ip = ip; c.login = l; }
        auto reward = [&](RewardKind k, std::string ref, int64_t amount) {
            RewardRow r;
            r.accountId = accountId; r.kind = k; r.ref = std::move(ref); r.amount = amount; r.atMs = at; r.day = day;
            c.rewards.push_back(std::move(r));
        };
        streak = p.streak;
        if (day > p.lastLoginDay) {                                  // first time today
            streak = p.lastLoginDay == day - 1 ? p.streak + 1 : 1;
            c.dailyChanged = true;
            c.lastLoginDay = day; c.streak = streak; c.bestStreak = std::max(p.bestStreak, streak);
            if (rs.randomLoginEnabled) {
                uint64_t span = (uint64_t)(rs.randomLoginMax - rs.randomLoginMin) + 1;
                reward(RewardKind::RandomLogin, formatDay(day), rs.randomLoginMin + (int64_t)(randomSeed() % span));
            }
            if (rs.streakEnabled && streak % (uint32_t)rs.streakDays == 0) reward(RewardKind::Streak, formatDay(day), rs.streakAmount);
        }
        CivilDate birth;
        const CivilDate todayDate = civilFromDays(day);
        if (rs.birthdayEnabled && parseDate(p.birthday, birth) && isBirthday(birth, todayDate))
            reward(RewardKind::Birthday, std::to_string(todayDate.year), rs.birthdayAmount);

        if (!c.login && !c.dailyChanged && c.rewards.empty()) return {};
        if (!store_.commit(c)) return {};
        for (auto& r : c.rewards) if (r.granted) granted.push_back(r);
    }
    notify(accountId, granted, streak);
    return granted;
}

std::vector<RewardRow> PortalService::recordBattle(uint32_t roomId, int64_t startedMs, const game::PlayerBattleResult& r) {
    std::vector<RewardRow> granted;
    {
        std::lock_guard<std::mutex> lk(lockOf(r.accountId));
        const RewardSettings rs = rewardSettings();
        const int64_t at = now(), day = days_.dayOf(at);
        Commit c;
        c.accountId = r.accountId;
        c.username = r.name;
        BattleRow b;
        b.accountId = r.accountId; b.roomId = roomId; b.startedMs = startedMs; b.atMs = at; b.day = day; b.won = r.won; b.kills = r.kills; b.deaths = r.deaths;
        c.battle = b;
        if (r.won && rs.winnerEnabled && (r.humanOpponent || rs.winnerBotsCount)) {
            RewardRow w;
            w.accountId = r.accountId; w.kind = RewardKind::Winner; w.ref = std::to_string(roomId) + "-" + std::to_string(startedMs);
            w.amount = rs.winnerAmount; w.atMs = at; w.day = day;
            c.rewards.push_back(std::move(w));
        }
        if (!store_.commit(c)) return {};
        for (auto& w : c.rewards) if (w.granted) granted.push_back(w);
    }
    notify(r.accountId, granted, 0);
    return granted;
}

std::string rewardTitle(const RewardRow& r, uint32_t streak) {
    switch (r.kind) {
        case RewardKind::RandomLogin: return "Daily login reward";
        case RewardKind::Birthday:    return "Happy birthday!";
        case RewardKind::Winner:      return "Victory reward";
        case RewardKind::Streak:      return std::to_string(streak) + " days in a row";
    }
    return "Reward";
}

void PortalService::notify(uint64_t accountId, const std::vector<RewardRow>& rewards, uint32_t streak) {
    for (const auto& r : rewards) {
        LOG_INFO() << "portal: account " << accountId << " received " << r.amount << " coins (" << toString(r.kind) << " " << r.ref << "), balance " << r.balance;
        proto::RewardNoticeMsg m;
        m.kind = (uint8_t)r.kind;
        m.streakDays = streak;
        m.amount = (uint64_t)r.amount;
        m.balance = (uint64_t)r.balance;
        m.message = rewardTitle(r, streak);
        game_.notifyReward(accountId, m);
    }
}

} // namespace arena::portal
