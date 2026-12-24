// PortalTests.cpp - JSON, calendar, HTTP helpers, portal storage, reward rules and the HTTP API.
// The storage, rule and API tests run on the file backend; with ARENA_TEST_MYSQL=host:port:user:password:db
// in the environment the same tests run on MySQL instead. They DROP the portal_* and accounts tables of
// that database, so its name must contain "test".
#include "TestHarness.h"
#include "core/Calendar.h"
#include "core/Json.h"
#include "core/Random.h"
#include "core/Sha256.h"
#include "core/ThreadPool.h"
#include "core/Strand.h"
#include "db/FileAccountRepository.h"
#include "db/MySqlConn.h"
#include "portal/FilePortalStore.h"
#include "portal/MySqlPortalStore.h"
#include "portal/PortalApi.h"
#include "portal/PortalService.h"
#include "proto/Messages.h"

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <thread>

using namespace arena;
using namespace arena::portal;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        path = fs::temp_directory_path() / ("arena-portal-test-" + randomToken());   // unique across parallel test runs
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

struct FakeGame : GameLink {
    std::mutex mu;
    std::vector<std::pair<uint64_t, proto::RewardNoticeMsg>> notices;
    std::vector<uint64_t> kicked;
    void notifyReward(uint64_t id, const proto::RewardNoticeMsg& m) override { std::lock_guard<std::mutex> lk(mu); notices.push_back({id, m}); }
    void kickAccount(uint64_t id, const std::string&) override { std::lock_guard<std::mutex> lk(mu); kicked.push_back(id); }
    std::vector<std::string> presence(const std::vector<uint64_t>& ids) override { return std::vector<std::string>(ids.size(), "offline"); }
};

constexpr int64_t kDay = 86400000;
int64_t ms(int y, int m, int d, int h = 12) { return daysFromCivil({y, m, d}) * kDay + (int64_t)h * 3600000; }

// Set when the tests should run on MySQL.
const db::MySqlConfig* mysqlUnderTest() {
    static db::MySqlConfig cfg;
    static const bool on = [] {
        const char* env = std::getenv("ARENA_TEST_MYSQL");
        if (!env || !*env) return false;
        std::stringstream ss(env);
        std::string port;
        std::getline(ss, cfg.host, ':'); std::getline(ss, port, ':'); std::getline(ss, cfg.user, ':'); std::getline(ss, cfg.password, ':'); std::getline(ss, cfg.database, ':');
        cfg.port = std::atoi(port.c_str());
        if (cfg.database.find("test") == std::string::npos) { std::fprintf(stderr, "ARENA_TEST_MYSQL: refusing to use database '%s', its name must contain \"test\"\n", cfg.database.c_str()); std::exit(2); }
        return true;
    }();
    return on ? &cfg : nullptr;
}

void dropTables(bool accountsToo) {
#if ARENA_HAS_MYSQL
    db::MySqlConn c(*mysqlUnderTest());
    std::string err;
    if (!c.connect(&err)) test::fail(__FILE__, __LINE__, err);
    for (const char* t : {"portal_profiles", "portal_logins", "portal_battles", "portal_rewards", "portal_settings", "portal_files", "portal_ads", "portal_news", "portal_releases", "portal_feedback"})
        if (!c.query(std::string("DROP TABLE IF EXISTS ") + t, &err)) test::fail(__FILE__, __LINE__, err);
    if (accountsToo && !c.query("DROP TABLE IF EXISTS accounts", &err)) test::fail(__FILE__, __LINE__, err);
#else
    (void)accountsToo;
#endif
}

// A complete portal without sockets: storage, account repository, service and API, with a clock the test moves.
struct Rig {
    TempDir dir;
    ServerSettings settings;
    ThreadPool pool{2, "test"};
    std::shared_ptr<Strand> strand;
    std::unique_ptr<db::AccountRepository> accounts;
    std::unique_ptr<PortalStore> store;
    FakeGame game;
    std::atomic<int64_t> clock{ms(2026, 3, 1)};
    std::unique_ptr<PortalService> svc;
    std::unique_ptr<PortalApi> api;

    Rig() {
        settings.dataDir = dir.path.string();
        settings.portalAdminPassword = "admin-secret";
        settings.portalUtcOffsetMin = "0";
        pool.start();
        strand = Strand::create(pool);
        settings.portalWebRoot = (dir.path / "web").string();
        fs::create_directories(settings.portalWebRoot);
        { std::ofstream(dir.path / "web" / "index.html") << "<!doctype html>"; }
        if (mysqlUnderTest()) { dropTables(true); accounts = std::make_unique<db::MySqlAccountRepository>(*mysqlUnderTest()); }
        else accounts = std::make_unique<db::FileAccountRepository>(settings.dataDir);
        std::string err;
        if (!accounts->start(&err)) test::fail(__FILE__, __LINE__, err);
        open();
    }
    ~Rig() { pool.stop(true); accounts->stop(); store->stop(); }
    void open() {
        api.reset(); svc.reset(); store.reset();
        if (mysqlUnderTest()) store = std::make_unique<MySqlPortalStore>(*mysqlUnderTest());
        else store = std::make_unique<FilePortalStore>(settings.dataDir);
        svc = std::make_unique<PortalService>(settings, *store, *accounts, *strand, pool, game, [this] { return clock.load(); });
        api = std::make_unique<PortalApi>(*svc, pool);
        std::string err;
        if (!store->start(&err) || !svc->start(&err) || !api->start(&err)) test::fail(__FILE__, __LINE__, err);
    }
    uint64_t player(const std::string& name) {
        bool ok = false;
        auto r = svc->createAccount(name, "password", ok);
        if (!ok || !r) test::fail(__FILE__, __LINE__, "cannot create " + name);
        return r->id;
    }
    std::map<std::string, int64_t> signIn(uint64_t id, const std::string& name) {
        std::map<std::string, int64_t> out;
        for (const auto& r : svc->checkIn(id, name, LoginSource::Game, "10.0.0.1")) out[toString(r.kind)] = r.amount;
        return out;
    }
    Profile profile(uint64_t id) { Profile p; store->getProfile(id, p); return p; }

    struct Reply { int status; Json body; web::HttpReply raw; };
    std::string cookie;                              // of the browser being simulated
    Reply call(const std::string& method, const std::string& path, const Json& body = Json(), std::map<std::string, std::string> headers = {{"x-arena-portal", "1"}}) {
        web::HttpRequest q;
        q.method = method;
        auto at = path.find('?');
        q.path = path.substr(0, at);
        if (at != std::string::npos) {
            std::stringstream ss(path.substr(at + 1));
            std::string kv;
            while (std::getline(ss, kv, '&')) q.query[kv.substr(0, kv.find('='))] = kv.substr(kv.find('=') + 1);
        }
        q.headers = std::move(headers);
        if (!cookie.empty()) q.headers["cookie"] = "other=1; arena_session=" + cookie;
        q.peerIp = "10.0.0.9";
        if (!body.isNull()) q.body = body.dump();
        Reply r;
        r.raw = api->process(q);
        r.status = r.raw.status;
        Json::parse(r.raw.body, r.body);
        for (const auto& h : r.raw.headers) if (h.first == "Set-Cookie") { auto v = h.second.substr(h.second.find('=') + 1); cookie = v.substr(0, v.find(';')); }
        return r;
    }
    Reply login(const std::string& user, const std::string& pass) { cookie.clear(); return call("POST", "/api/auth/login", Json::object().set("username", user).set("password", pass)); }
    // Goes through admit() like a real upload.
    Reply upload(const std::string& query, const std::string& content) {
        web::HttpRequest q;
        q.method = "POST"; q.path = "/api/admin/files";
        q.headers = {{"x-arena-portal", "1"}, {"cookie", "arena_session=" + cookie}};
        std::stringstream ss(query);
        std::string kv;
        while (std::getline(ss, kv, '&')) q.query[kv.substr(0, kv.find('='))] = kv.substr(kv.find('=') + 1);
        auto policy = api->admit(q);
        Reply r;
        if (policy.reject) { r.raw = policy.reply; }
        else {
            { std::ofstream(policy.uploadTo, std::ios::binary) << content; }
            q.uploadPath = policy.uploadTo; q.uploadSize = content.size(); q.uploadSha256 = sha256Hex(content);
            r.raw = api->process(q);
        }
        r.status = r.raw.status;
        Json::parse(r.raw.body, r.body);
        return r;
    }
};

const std::string kPng = std::string("\x89PNG\r\n\x1a\n", 8) + std::string(32, 'x');

} // namespace

// ---------------------------------------------------------------- utilities

TEST(json_round_trip_and_strictness) {
    Json j;
    std::string err;
    CHECK(Json::parse(" {\"a\":[1,-2,3.5,true,null],\"s\":\"q\\\"\\u00e9\\ud83d\\ude00\\n\",\"o\":{}} ", j, &err));
    CHECK_EQ(j["a"].items()[1].asInt(), (int64_t)-2);
    CHECK(!j["a"].items()[2].isInteger());
    CHECK_EQ(j["s"].asString(), std::string("q\"\xC3\xA9\xF0\x9F\x98\x80\n"));
    Json k;
    CHECK(Json::parse(j.dump(), k));
    CHECK_EQ(k.dump(), j.dump());
    CHECK(j["missing"]["deeper"].isNull());
    for (const char* bad : {"", "{", "[1,]", "{\"a\":1,}", "01", "1.", "nul", "\"\\x\"", "\"\t\"", "{\"a\" 1}", "[1] 2", "\"\\ud800\"", "\"\xC3\"", "\"\xC0\x80\"", "1e999"})
        CHECK(!Json::parse(bad, k));
    CHECK(!Json::parse(std::string(100, '[') + std::string(100, ']'), k));
    CHECK_EQ(utf8Length("h\xC3\xA9llo"), (size_t)5);
}

TEST(calendar_days_birthdays_and_offsets) {
    CHECK_EQ(daysFromCivil({1970, 1, 1}), (int64_t)0);
    CHECK_EQ(daysFromCivil({2000, 3, 1}), (int64_t)11017);
    for (int64_t d = -800000; d < 800000; d += 997) CHECK_EQ(daysFromCivil(civilFromDays(d)), d);
    CivilDate x;
    CHECK(parseDate("2024-02-29", x));
    CHECK(!parseDate("2023-02-29", x));
    CHECK(!parseDate("2024-13-01", x));
    CHECK(!parseDate("2024-1-01", x));
    CHECK(isBirthday({2000, 2, 29}, {2024, 2, 29}));
    CHECK(!isBirthday({2000, 2, 29}, {2024, 2, 28}));
    CHECK(isBirthday({2000, 2, 29}, {2025, 2, 28}));
    CHECK(!isBirthday({2000, 5, 4}, {2025, 4, 5}));
    DayClock c;
    CHECK(DayClock::parse("540", c));                          // Tokyo: the day starts at 15:00 UTC
    CHECK_EQ(c.dayOf(ms(2026, 1, 1, 14)), daysFromCivil({2026, 1, 1}));
    CHECK_EQ(c.dayOf(ms(2026, 1, 1, 15)), daysFromCivil({2026, 1, 2}));
    CHECK(DayClock::parse("local", c));
    CHECK(!DayClock::parse("9h", c));
    CHECK(!DayClock::parse("9999", c));
}

TEST(sha256_stream_matches_one_shot) {
    std::string data;
    for (int i = 0; i < 1000; ++i) data += (char)(i * 7);
    for (size_t n : {0u, 1u, 55u, 56u, 63u, 64u, 65u, 119u, 120u, 1000u}) {
        Sha256Stream s;
        for (size_t at = 0; at < n; at += 13) s.update(data.data() + at, std::min<size_t>(13, n - at));
        CHECK_EQ(s.finishHex(), sha256Hex(data.substr(0, n)));
    }
}

TEST(http_ranges_and_decoding) {
    uint64_t from = 0, len = 0;
    CHECK_EQ(web::parseRange("bytes=0-", 100, from, len), 1); CHECK_EQ(from, (uint64_t)0); CHECK_EQ(len, (uint64_t)100);
    CHECK_EQ(web::parseRange("bytes=10-19", 100, from, len), 1); CHECK_EQ(from, (uint64_t)10); CHECK_EQ(len, (uint64_t)10);
    CHECK_EQ(web::parseRange("bytes=90-500", 100, from, len), 1); CHECK_EQ(len, (uint64_t)10);
    CHECK_EQ(web::parseRange("bytes=-30", 100, from, len), 1); CHECK_EQ(from, (uint64_t)70);
    CHECK_EQ(web::parseRange("bytes=100-", 100, from, len), -1);
    CHECK_EQ(web::parseRange("bytes=5-2", 100, from, len), 0);
    CHECK_EQ(web::parseRange("bytes=0-1,5-6", 100, from, len), 0);
    std::string out;
    CHECK(web::percentDecode("a%20b+c", out, true)); CHECK_EQ(out, std::string("a b c"));
    CHECK(web::percentDecode("a+b", out, false)); CHECK_EQ(out, std::string("a+b"));
    CHECK(!web::percentDecode("%0", out, false));
    CHECK(!web::percentDecode("%00", out, false));
}

TEST(portal_messages_round_trip) {
    proto::PortalInfoMsg a, a2;
    a.port = 8090; a.tls = true; a.publicUrl = "https://x"; a.token = "tok";
    proto::ByteWriter w; proto::encode(w, a);
    proto::ByteReader r(w.data());
    CHECK(proto::decode(r, a2) && a2.port == 8090 && a2.tls && a2.publicUrl == "https://x" && a2.token == "tok");
    proto::RewardNoticeMsg b, b2;
    b.kind = 4; b.streakDays = 30; b.amount = 5000000000ull; b.balance = 6; b.message = "m";
    proto::ByteWriter w2; proto::encode(w2, b);
    proto::ByteReader r2(w2.data());
    CHECK(proto::decode(r2, b2) && b2.kind == 4 && b2.streakDays == 30 && b2.amount == 5000000000ull && b2.balance == 6 && b2.message == "m");
}

TEST(versions_and_image_types) {
    CHECK(compareVersions("1.10.0", "1.9.3") > 0);
    CHECK_EQ(compareVersions("1.0", "1.0.0"), 0);
    CHECK(compareVersions("2", "10") < 0);
    CHECK_EQ(std::string(sniffImage(kPng)), std::string("image/png"));
    CHECK(sniffImage("<svg onload=alert(1)>") == nullptr);
    CHECK(sniffImage("") == nullptr);
}

TEST(battle_results_know_human_opponents) {
    db::BattleRecord rec;
    auto add = [&](uint64_t id, int team, bool won, bool bot) { db::BattleRecord::Participant p; p.accountId = id; p.team = (uint8_t)team; p.won = won; p.isBot = bot; rec.players.push_back(p); };
    add(1, 0, true, false); add(2, 1, false, true); add(3, 0, true, false); add(4, 1, false, true);
    db::BattleStatsDelta d; d.accountId = 1; d.won = true; d.kills = 3;
    auto r = game::battleResults(rec, {d});
    CHECK_EQ(r.size(), (size_t)1);
    CHECK(r[0].won && !r[0].humanOpponent && r[0].kills == 3);
    rec.players[3].isBot = false;
    CHECK(game::battleResults(rec, {d})[0].humanOpponent);
    d.counted = false;                                          // a draw is no win
    CHECK(!game::battleResults(rec, {d})[0].won);
}

// ---------------------------------------------------------------- reward rules

TEST(daily_reward_once_per_day_within_the_configured_range) {
    Rig g;
    RewardSettings rs;
    rs.randomLoginMin = 5; rs.randomLoginMax = 9;
    CHECK(g.svc->setRewardSettings(rs));
    uint64_t id = g.player("alice");
    int64_t sum = 0;
    std::map<int64_t, int> seen;
    for (int d = 0; d < 60; ++d) {
        auto got = g.signIn(id, "alice");
        CHECK(got.count("random_login"));
        CHECK(got["random_login"] >= 5 && got["random_login"] <= 9);
        seen[got["random_login"]]++;
        for (auto& kv : got) sum += kv.second;
        CHECK(g.signIn(id, "alice").empty());                   // same day
        CHECK(g.svc->checkIn(id, "alice", std::nullopt, "").empty());
        g.clock += kDay;
    }
    CHECK(seen.size() >= 3);                                    // it is random
    CHECK_EQ(g.profile(id).coins, sum);
    CHECK_EQ((int)g.profile(id).logins, 120);                   // resumed sessions are not logins
}

TEST(streak_pays_every_30_days_and_breaks_on_a_missed_day) {
    Rig g;
    uint64_t id = g.player("bob");
    std::vector<int> paidOn;
    for (int d = 1; d <= 60; ++d) { if (g.signIn(id, "bob").count("streak")) paidOn.push_back(d); g.clock += kDay; }
    CHECK(paidOn == (std::vector<int>{30, 60}));
    CHECK_EQ((int)g.profile(id).streak, 60);
    g.clock += kDay;                                            // one day missed
    g.signIn(id, "bob");
    CHECK_EQ((int)g.profile(id).streak, 1);
    CHECK_EQ((int)g.profile(id).bestStreak, 60);
    // A resumed session on the next day keeps the streak going.
    g.clock += kDay;
    CHECK(!g.svc->checkIn(id, "bob", std::nullopt, "").empty());
    CHECK_EQ((int)g.profile(id).streak, 2);
    g.clock -= 5 * kDay;                                        // a clock that jumps back must not reset or pay anything
    CHECK(g.signIn(id, "bob").empty());
    CHECK_EQ((int)g.profile(id).streak, 2);
}

TEST(birthday_reward_once_a_year) {
    Rig g;
    uint64_t id = g.player("cleo");
    ProfileEdit e; e.birthday = "2000-03-02";
    g.store->editProfile(id, "cleo", e);
    CHECK(!g.signIn(id, "cleo").count("birthday"));
    g.clock += kDay;
    CHECK_EQ(g.signIn(id, "cleo")["birthday"], (int64_t)500);
    CHECK(!g.signIn(id, "cleo").count("birthday"));
    g.clock = ms(2027, 3, 2);
    CHECK(g.signIn(id, "cleo").count("birthday"));
    // Set during the day itself: paid at the next sign-in of that day.
    uint64_t dan = g.player("dan");
    g.signIn(dan, "dan");
    e.birthday = "1999-03-02";
    g.store->editProfile(dan, "dan", e);
    CHECK(g.signIn(dan, "dan").count("birthday"));
}

TEST(winner_reward_once_per_battle_and_bot_rule) {
    Rig g;
    uint64_t id = g.player("eve");
    game::PlayerBattleResult r;
    r.accountId = id; r.name = "eve"; r.won = true; r.humanOpponent = false; r.kills = 2;
    CHECK_EQ(g.svc->recordBattle(7, 1000, r).size(), (size_t)1);
    CHECK(g.svc->recordBattle(7, 1000, r).empty());             // the same battle reported twice
    CHECK_EQ(g.svc->recordBattle(7, 2000, r).size(), (size_t)1);
    RewardSettings rs = g.svc->rewardSettings();
    rs.winnerBotsCount = false; rs.winnerAmount = 70;
    g.svc->setRewardSettings(rs);
    CHECK(g.svc->recordBattle(8, 1, r).empty());
    r.humanOpponent = true;
    CHECK_EQ(g.svc->recordBattle(9, 1, r)[0].amount, (int64_t)70);
    r.won = false;
    CHECK(g.svc->recordBattle(10, 1, r).empty());
    CHECK_EQ(g.profile(id).coins, (int64_t)170);
    std::vector<LeaderRow> top;
    g.store->leaders(g.svc->today(), g.svc->today(), 10, top);
    CHECK(top.size() == 1 && top[0].wins == 4 && top[0].battles == 5 && top[0].username == "eve");
    CHECK_EQ(g.game.notices.size(), (size_t)3);
    CHECK_EQ(g.game.notices.back().second.balance, (uint64_t)170);
}

TEST(concurrent_sign_ins_pay_once) {
    Rig g;
    uint64_t id = g.player("fay");
    std::atomic<int> paid{0};
    std::vector<std::thread> ts;
    for (int i = 0; i < 8; ++i) ts.emplace_back([&] { for (int k = 0; k < 20; ++k) paid += (int)g.svc->checkIn(id, "fay", LoginSource::Web, "").size(); });
    for (auto& t : ts) t.join();
    CHECK_EQ(paid.load(), 1);
    CHECK_EQ((int)g.profile(id).logins, 160);
}

TEST(file_store_survives_restart_and_a_torn_journal) {
    if (mysqlUnderTest()) return;                               // about the file format
    Rig g;
    uint64_t id = g.player("gil");
    for (int d = 0; d < 3; ++d) { g.signIn(id, "gil"); g.clock += kDay; }
    ProfileEdit e; e.nickname = "Gilly \"G\"\n"; e.status = AccountStatus::Banned; e.banReason = "spam";
    CHECK(g.svc->editAccount(id, "gil", e));
    CHECK(g.game.kicked == std::vector<uint64_t>{id});
    News n; n.title = "Hello"; n.body = "World"; n.publishMs = 1;
    CHECK(g.store->putNews(n));
    const Profile before = g.profile(id);
    g.store->stop();
    { std::ofstream(fs::path(g.settings.dataDir) / "portal" / "journal.jsonl", std::ios::app | std::ios::binary) << "{\"a\":" << id << ",\"r\":[{\"id\":99"; }   // crash in the middle of a write
    g.open();
    const Profile after = g.profile(id);
    CHECK_EQ(after.coins, before.coins);
    CHECK(after.streak == 3 && after.logins == 3 && after.lastLoginDay == before.lastLoginDay && after.nickname == before.nickname && after.username == "gil");
    CHECK(!g.svc->loginAllowed(id));
    CHECK(!g.signIn(id, "gil").empty());                        // appended after the torn line ...
    const int64_t coins = g.profile(id).coins;
    g.store->stop();
    g.open();
    CHECK_EQ(g.profile(id).coins, coins);                       // ... and still readable
    std::vector<News> news;
    g.store->news(news);
    CHECK(news.size() == 1 && news[0].title == "Hello");
}

TEST(store_keeps_text_exactly_and_pages_newest_first) {
    Rig g;
    uint64_t id = g.player("o.brien-1");
    const std::string tricky = "O'Brien \\ \"x\" % _ ; DROP TABLE accounts; -- \xF0\x9F\x8E\x89";
    ProfileEdit e; e.nickname = "O'B \\ \xF0\x9F\x8E\x89";
    CHECK(g.store->editProfile(id, "o.brien-1", e));
    CHECK_EQ(g.profile(id).nickname, *e.nickname);
    for (int i = 0; i < 5; ++i) {
        Feedback f;
        f.accountId = id; f.username = "o.brien-1"; f.category = "bug"; f.title = "t" + std::to_string(i); f.message = tricky; f.createdMs = i;
        CHECK(g.store->putFeedback(f));
    }
    std::vector<Feedback> rows;
    int64_t total = 0;
    CHECK(g.store->feedback(id, nullptr, Page{1, 2}, rows, total));
    CHECK(total == 5 && rows.size() == 2 && rows[0].title == "t3" && rows[1].title == "t2" && rows[0].message == tricky);
    bool ok = false;
    db::AccountQuery q;
    q.nameContains = "O.BRIEN";                                 // case-insensitive
    CHECK(g.svc->listAccounts(q, total, ok).size() == 1 && ok);
    q.nameContains = "o_brien";                                 // no wildcards
    CHECK(g.svc->listAccounts(q, total, ok).empty() && ok);
    std::vector<LoginRow> logins;
    g.signIn(id, "o.brien-1");
    CHECK(g.store->logins(id, Page{0, 10}, logins, total));
    CHECK(total == 1 && logins[0].ip == "10.0.0.1" && logins[0].source == LoginSource::Game);
}

// ---------------------------------------------------------------- HTTP API

TEST(api_access_rules) {
    Rig g;
    CHECK_EQ(g.call("GET", "/api/me").status, 401);
    CHECK_EQ(g.call("GET", "/api/admin/stats").status, 401);
    CHECK_EQ(g.call("POST", "/api/auth/login", Json::object().set("username", "admin").set("password", "admin-secret"), {}).status, 403);   // no X-Arena-Portal: cross-site
    CHECK_EQ(g.call("POST", "/api/auth/register", Json::object().set("username", "hana").set("password", "secret1").set("birthday", "2001-02-03")).status, 200);
    CHECK_EQ(g.call("GET", "/api/me").body["account"]["birthday"].asString(), std::string("2001-02-03"));
    CHECK_EQ(g.call("GET", "/api/admin/accounts").status, 403);
    CHECK_EQ(g.upload("kind=image&name=a.png", kPng).status, 403);
    CHECK_EQ(g.call("PUT", "/api/me", Json::object().set("birthday", "2001-03-01")).status, 409);
    CHECK_EQ(g.call("PUT", "/api/me", Json::object().set("nickname", "Hana").set("email", "nope")).status, 400);
    CHECK_EQ(g.call("POST", "/api/auth/register", Json::object().set("username", "hana").set("password", "secret2")).status, 409);
    const std::string old = g.cookie;
    g.call("POST", "/api/auth/logout");
    g.cookie = old;
    CHECK_EQ(g.call("GET", "/api/me").status, 401);
    // The token a game client receives works for the player pages but never for administration.
    bool ok = false;
    auto admin = g.svc->accountByName("admin", ok);
    std::string token = g.svc->openSession(admin->id, "admin", false, true);
    g.cookie.clear();
    CHECK_EQ(g.call("GET", "/api/me", Json(), {{"authorization", "Bearer " + token}}).status, 200);
    CHECK_EQ(g.call("GET", "/api/admin/stats", Json(), {{"authorization", "Bearer " + token}}).status, 403);
}

TEST(api_blocks_password_guessing) {
    Rig g;
    g.player("ivy");
    for (int i = 0; i < 8; ++i) CHECK_EQ(g.login("ivy", "wrong").status, 401);
    CHECK_EQ(g.login("ivy", "password").status, 429);
    CHECK_EQ(g.login("admin", "admin-secret").status, 200);     // other names are not affected
    g.clock += 6 * 60 * 1000;
    CHECK_EQ(g.login("ivy", "password").status, 200);
}

TEST(api_account_administration) {
    Rig g;
    uint64_t id = g.player("jon");
    CHECK_EQ(g.login("admin", "admin-secret").status, 200);
    const std::string adminCookie = g.cookie;
    auto list = g.call("GET", "/api/admin/accounts?search=JO");
    CHECK(list.body["total"].asInt() == 1 && list.body["items"].items()[0]["username"].asString() == "jon");
    CHECK_EQ(g.login("jon", "password").status, 200);
    const std::string jon = g.cookie;
    g.cookie = adminCookie;
    const std::string url = "/api/admin/accounts/" + std::to_string(id);
    CHECK_EQ(g.call("PUT", url, Json::object().set("banned", true).set("banReason", "cheating")).status, 200);
    CHECK_EQ(g.call("GET", "/api/admin/accounts?filter=banned").body["total"].asInt(), (int64_t)1);
    g.cookie = jon;
    CHECK_EQ(g.call("GET", "/api/me").status, 401);             // signed out at once
    CHECK(g.login("jon", "password").body["error"].asString().find("cheating") != std::string::npos);
    CHECK(!g.svc->loginAllowed(id));
    g.cookie = adminCookie;
    CHECK_EQ(g.call("PUT", url, Json::object().set("banned", false)).status, 200);
    CHECK(g.svc->loginAllowed(id));
    CHECK_EQ(g.call("POST", url + "/password", Json::object().set("newPassword", "new-pass")).status, 200);
    CHECK_EQ(g.login("jon", "password").status, 401);
    CHECK_EQ(g.login("jon", "new-pass").status, 200);
    g.cookie = adminCookie;
    bool ok = false;
    auto me = g.svc->accountByName("admin", ok);
    CHECK_EQ(g.call("PUT", "/api/admin/accounts/" + std::to_string(me->id), Json::object().set("banned", true)).status, 409);
    CHECK_EQ(g.call("PUT", "/api/admin/accounts/" + std::to_string(me->id), Json::object().set("admin", false)).status, 409);
}

TEST(api_ads_news_and_start_sequence) {
    Rig g;
    g.login("admin", "admin-secret");
    CHECK_EQ(g.upload("kind=image&name=evil.png", "<svg onload=alert(1)>").status, 415);
    auto img = g.upload("kind=image&name=..\\..\\ad one.png", kPng);
    CHECK_EQ(img.status, 201);
    CHECK_EQ(img.body["name"].asString(), std::string("ad one.png"));
    const int64_t image = img.body["id"].asInt();
    auto ad = [&](const char* title, int order, int64_t start, int64_t end, bool active = true) {
        return g.call("POST", "/api/admin/ads", Json::object().set("type", "image").set("title", title).set("imageId", image).set("sortOrder", order).set("startMs", start).set("endMs", end).set("active", active));
    };
    const int64_t now = g.clock;
    CHECK_EQ(ad("second", 2, 0, 0).status, 201);
    CHECK_EQ(ad("first", 1, now - 5, now + 5).status, 201);
    ad("future", 0, now + 5, 0); ad("over", 0, 0, now); ad("off", 0, 0, 0, false);
    CHECK_EQ(ad("bad", 0, 10, 5).status, 400);
    CHECK_EQ(g.call("POST", "/api/admin/ads", Json::object().set("type", "image").set("title", "x").set("imageId", 999)).status, 400);
    CHECK_EQ(g.call("POST", "/api/admin/ads", Json::object().set("type", "text").set("title", "Sale").set("text", "Today only")).status, 201);
    CHECK_EQ(g.call("POST", "/api/admin/news", Json::object().set("title", "Old").set("body", "a").set("publishMs", now - 100)).status, 201);
    CHECK_EQ(g.call("POST", "/api/admin/news", Json::object().set("title", "Pinned").set("body", "b").set("publishMs", now - 200).set("pinned", true)).status, 201);
    g.call("POST", "/api/admin/news", Json::object().set("title", "Later").set("body", "c").set("publishMs", now + 100));
    g.call("POST", "/api/admin/news", Json::object().set("title", "Draft").set("body", "d").set("published", false));
    CHECK_EQ(g.call("DELETE", "/api/admin/files/" + std::to_string(image)).status, 409);   // still used

    g.player("kim");
    g.login("kim", "password");
    auto home = g.call("GET", "/api/home").body;
    CHECK(home["imageAds"].size() == 2 && home["imageAds"].items()[0]["title"].asString() == "first" && home["imageAds"].items()[1]["title"].asString() == "second");
    CHECK(home["textAds"].size() == 1);
    CHECK(home["news"].size() == 2 && home["news"].items()[0]["title"].asString() == "Pinned");
    auto pic = g.call("GET", home["imageAds"].items()[0]["image"].asString());
    CHECK(pic.status == 200 && pic.raw.contentType == "image/png" && !pic.raw.filePath.empty());
}

TEST(api_releases_and_files) {
    Rig g;
    g.login("admin", "admin-secret");
    auto release = [&](const char* version, bool mandatory, const char* platform = "windows") {
        auto f = g.upload("kind=app&name=game.zip", std::string("package ") + version);
        return g.call("POST", "/api/admin/releases", Json::object().set("platform", platform).set("version", version).set("fileId", f.body["id"].asInt()).set("mandatory", mandatory));
    };
    CHECK_EQ(release("1.9.0", true).status, 201);
    CHECK_EQ(release("1.10.0", false).status, 201);
    CHECK_EQ(release("1.10", false).status, 409);
    CHECK_EQ(release("v2", false).status, 400);
    auto hidden = g.upload("kind=file&name=secret.txt", "s"), shared = g.upload("kind=file&name=guide.txt&shared=1", "g");

    g.cookie.clear();
    CHECK_EQ(g.call("GET", "/api/app/update?platform=windows&version=1.0").status, 401);   // players only
    g.player("lea");
    g.login("lea", "password");
    auto up = g.call("GET", "/api/app/update?platform=windows&version=1.8.5").body;
    CHECK(up["updateAvailable"].asBool() && up["release"]["version"].asString() == "1.10.0" && up["release"]["mandatory"].asBool());   // 1.9.0 was mandatory
    CHECK(!g.call("GET", "/api/app/update?platform=windows&version=1.9.0").body["release"]["mandatory"].asBool());
    CHECK(!g.call("GET", "/api/app/update?platform=windows&version=1.10.0").body["updateAvailable"].asBool());
    CHECK(!g.call("GET", "/api/app/update?platform=ios&version=1").body["updateAvailable"].asBool());
    CHECK_EQ(up["release"]["sha256"].asString(), sha256Hex("package 1.10.0"));
    const std::string url = up["release"]["url"].asString();
    CHECK_EQ(g.call("GET", url).status, 200);
    g.call("GET", url, Json(), {{"range", "bytes=5-"}});        // resuming is not another download
    std::vector<AppRelease> all;
    g.store->releases(all);
    uint64_t downloads = 0;
    for (auto& r : all) downloads += r.downloads;
    CHECK_EQ(downloads, (uint64_t)1);
    CHECK_EQ(g.call("GET", "/api/files").body["items"].size(), (size_t)1);
    CHECK_EQ(g.call("GET", shared.body["url"].asString()).status, 200);
    CHECK_EQ(g.call("GET", hidden.body["url"].asString()).status, 404);
}

TEST(api_feedback_settings_and_statistics) {
    Rig g;
    g.player("mia");
    g.login("mia", "password");
    auto sent = g.call("POST", "/api/feedback", Json::object().set("category", "bug").set("title", "Crash").set("message", "line 1\nline 2"));
    CHECK_EQ(sent.status, 201);
    CHECK_EQ(g.call("POST", "/api/feedback", Json::object().set("category", "x").set("title", "a").set("message", "b")).status, 400);
    const std::string mia = g.cookie;
    g.login("admin", "admin-secret");
    CHECK_EQ(g.call("GET", "/api/admin/feedback?status=open").body["items"].items()[0]["username"].asString(), std::string("mia"));
    CHECK_EQ(g.call("PUT", "/api/admin/feedback/" + std::to_string(sent.body["id"].asInt()), Json::object().set("status", "closed").set("reply", "Fixed")).status, 200);
    CHECK_EQ(g.call("PUT", "/api/admin/reward-settings", Json::object().set("randomLoginMin", 50).set("randomLoginMax", 40)).status, 400);
    CHECK_EQ(g.call("PUT", "/api/admin/reward-settings", Json::object().set("winnerAmount", 2.5)).status, 400);
    CHECK_EQ(g.call("PUT", "/api/admin/reward-settings", Json::object().set("winnerAmount", 123)).body["winnerAmount"].asInt(), (int64_t)123);
    auto stats = g.call("GET", "/api/admin/stats?days=7").body;
    CHECK_EQ(stats["daily"].size(), (size_t)7);
    CHECK_EQ(stats["daily"].items()[6]["logins"].asInt(), (int64_t)2);
    CHECK_EQ(stats["totals"]["accounts"].asInt(), (int64_t)2);
    CHECK_EQ(stats["totals"]["openFeedback"].asInt(), (int64_t)0);
    CHECK_EQ(g.call("GET", "/api/admin/rewards?kind=random_login").body["total"].asInt(), (int64_t)2);
    g.cookie = mia;
    CHECK_EQ(g.call("GET", "/api/feedback").body["items"].items()[0]["reply"].asString(), std::string("Fixed"));
}

TEST(administrator_is_never_taken_from_a_player) {
    Rig g;                                                      // has an administrator already; start over with a player named "root"
    g.player("root");
    g.settings.portalAdminUser = "root";
    g.store->stop();
    fs::remove_all(fs::path(g.settings.dataDir) / "portal");
    if (mysqlUnderTest()) dropTables(false);
    g.open();
    std::vector<uint64_t> admins;
    g.store->profileIds(ProfileFilter::Admins, admins);
    CHECK(admins.empty());
    g.settings.portalAdminUser = "boss";
    g.settings.portalAdminPassword.clear();
    g.open();
    g.store->profileIds(ProfileFilter::Admins, admins);
    CHECK_EQ(admins.size(), (size_t)1);
    std::ifstream in(fs::path(g.settings.dataDir) / "portal" / "initial-admin-password.txt");
    std::string line, password;
    while (std::getline(in, line)) if (line.rfind("password: ", 0) == 0) password = line.substr(10);
    CHECK_EQ(g.login("boss", password).status, 200);
}
