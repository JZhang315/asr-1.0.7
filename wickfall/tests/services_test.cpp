#include <gtest/gtest.h>

#include <condition_variable>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>

#include "coordinator/authenticator.hpp"
#include "coordinator/backup.hpp"
#include "coordinator/group_manager.hpp"
#include "coordinator/matchmaker.hpp"
#include "coordinator/moderation.hpp"
#include "coordinator/monitor.hpp"
#include "coordinator/node_registry.hpp"
#include "coordinator/profile_store.hpp"
#include "coordinator/progression.hpp"
#include "coordinator/ranking.hpp"
#include "coordinator/replay_store.hpp"
#include "coordinator/shared_objects.hpp"
#include "matchserver/action_log.hpp"
#include "matchserver/command_validator.hpp"
#include "matchserver/game_json.hpp"
#include "matchserver/match_runner.hpp"
#include "net/address_guard.hpp"
#include "net/json_writer.hpp"
#include "net/tls.hpp"

using namespace wf;

namespace {
QueueTicket solo(AccountId id, int rating, const std::string& region = "eu", double joinedAt = 0) {
  return {"t" + std::to_string(id), {id}, rating, region, joinedAt};
}
std::size_t players(const std::vector<QueueTicket>& group) {
  std::size_t n = 0;
  for (const auto& t : group) n += t.members.size();
  return n;
}
}  // namespace

// ---------------------------------------------------------------- matchmaking

TEST(Matchmaker, FullGroupStartsAtOnceAndKeepsTheOldestPlayer) {
  Matchmaker mm({});
  for (int i = 0; i < 10; ++i) mm.add(solo(i, 1000 + i));
  const auto groups = mm.poll("eu", 0, 10);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].size(), 8u);
  EXPECT_EQ(groups[0][0].id, "t0");
  EXPECT_EQ(mm.size(), 2u);
}

TEST(Matchmaker, PartiesStayTogetherAndNeverOverfillAMatch) {
  Matchmaker mm({});
  mm.add({"a", {1, 2, 3, 4}, 1000, "eu", 0});
  mm.add({"b", {5, 6, 7}, 1000, "eu", 0});
  mm.add({"c", {8, 9}, 1000, "eu", 0});  // would make nine
  EXPECT_TRUE(mm.poll("eu", 1, 10).empty());
  mm.add(solo(10, 1000));
  const auto groups = mm.poll("eu", 1, 10);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(players(groups[0]), 8u);
  EXPECT_NE(mm.ticketOf(9), nullptr);
  EXPECT_EQ(mm.ticketOf(9), mm.ticketOf(8));
  EXPECT_EQ(mm.ticketOf(5), nullptr);
}

TEST(Matchmaker, SpreadWidensWithWaiting) {
  Matchmaker mm({.seats = 2, .maxWait = 1000, .baseSpread = 100, .spreadPerSecond = 10});
  mm.add(solo(1, 1000));
  mm.add(solo(2, 1300));
  EXPECT_TRUE(mm.poll("eu", 5, 10).empty());
  EXPECT_EQ(mm.poll("eu", 20, 10).size(), 1u);
}

TEST(Matchmaker, ShortGroupStartsAfterMaxWaitButNeverCrossesRegions) {
  Matchmaker mm({.maxWait = 20});
  mm.add(solo(1, 1000, "eu"));
  mm.add(solo(2, 1000, "us"));
  EXPECT_TRUE(mm.poll("eu", 19, 10).empty());
  const auto groups = mm.poll("eu", 20, 10);
  ASSERT_EQ(groups.size(), 1u);
  EXPECT_EQ(groups[0].size(), 1u);
  EXPECT_EQ(mm.size(), 1u);
}

TEST(Matchmaker, PlayersKeepTheirPlaceWhenServersAreFull) {
  Matchmaker mm({});
  for (int i = 0; i < 16; ++i) mm.add(solo(i, 1000));
  EXPECT_TRUE(mm.poll("eu", 100, 0).empty());
  EXPECT_EQ(mm.poll("eu", 100, 1).size(), 1u);
  EXPECT_EQ(mm.size(), 8u);
}

TEST(Matchmaker, PassesOverWhoeverIsAwayButKeepsTheirPlace) {
  Matchmaker mm({});
  for (int i = 0; i < 9; ++i) mm.add(solo(i, 1000));
  const auto groups = mm.poll("eu", 0, 10, [](const QueueTicket& t) { return t.id != "t0"; });
  ASSERT_EQ(groups.size(), 1u);
  for (const auto& t : groups[0]) EXPECT_NE(t.id, "t0");
  EXPECT_NE(mm.ticketOf(0), nullptr);
  EXPECT_EQ(mm.poll("eu", 100, 10).at(0).at(0).id, "t0");
}

// Whatever comes along: nobody is lost, doubled, crowded out or matched beyond the limit.
TEST(Matchmaker, HoldsItsPromisesForRandomQueues) {
  Rng rng(5);
  for (int run = 0; run < 60; ++run) {
    const Matchmaker::Config config;
    Matchmaker mm(config);
    std::map<std::string, QueueTicket> waiting;
    AccountId next = 1;
    for (int i = rng.below(200); i > 0; --i) {
      QueueTicket t{"t" + std::to_string(i), {}, 600 + rng.below(run % 2 ? 900 : 60), rng.below(3) ? "eu" : "us", double(rng.below(15))};
      for (int m = 1 + (rng.below(3) ? 0 : rng.below(4)); m > 0; --m) t.members.push_back(next++);
      waiting[t.id] = t;
      mm.add(t);
    }
    const double now = 15 + rng.below(10);
    for (const auto& group : mm.poll("eu", now, 1000)) {
      const QueueTicket& seed = group.front();
      EXPECT_LE(players(group), config.seats);
      EXPECT_TRUE(players(group) == config.seats || now - seed.joinedAt >= config.maxWait);
      for (const auto& t : group) {
        EXPECT_EQ(waiting.erase(t.id), 1u) << "handed out twice";
        EXPECT_EQ(t.region, "eu");
        EXPECT_LE(std::abs(t.rating - seed.rating), config.baseSpread + config.spreadPerSecond * (now - seed.joinedAt));
        for (AccountId a : t.members) EXPECT_EQ(mm.ticketOf(a), nullptr);
      }
    }
    EXPECT_EQ(mm.size(), waiting.size());
    for (const auto& [id, t] : waiting) {
      ASSERT_NE(mm.ticketOf(t.members.front()), nullptr);
      EXPECT_EQ(mm.ticketOf(t.members.back())->id, id);
      if (t.region == "eu") {
        EXPECT_LT(now - t.joinedAt, config.maxWait) << "left waiting too long";
      }
    }
  }
}

// ---------------------------------------------------------------- groups, ranking, servers

TEST(GroupManager, LeadershipPassesOnAndEmptyGroupsDisappear) {
  GroupManager g(3);
  const std::string code = g.create({1, 2}).code;
  EXPECT_TRUE(g.fits(*g.find(code), 1));
  EXPECT_FALSE(g.fits(*g.find(code), 2));
  g.add(code, {3});
  EXPECT_EQ(g.remove(1).leader(), 2);
  EXPECT_EQ(g.of(1), nullptr);
  g.remove(2);
  EXPECT_TRUE(g.remove(3).members.empty());
  EXPECT_EQ(g.find(code), nullptr);
  EXPECT_TRUE(g.remove(3).code.empty());
}

TEST(Rating, WinnersGainLosersLoseAndUpsetsPayMore) {
  const auto even = ratingDeltas({{1000, 1}, {1000, 2}, {1000, 3}});
  EXPECT_GT(even[0], 0);
  EXPECT_EQ(even[1], 0);
  EXPECT_LT(even[2], 0);
  EXPECT_GT(ratingDeltas({{800, 1}, {1200, 2}})[0], ratingDeltas({{1200, 1}, {800, 2}})[0]);
  EXPECT_EQ(ratingDeltas({{1000, 3}})[0], 0);  // alone among bots
}

TEST(NodeRegistry, PicksLeastLoadedShareAndSkipsUnavailable) {
  NodeRegistry r;
  const auto add = [&](const char* id, const char* region, int load, int capacity) {
    Node& n = r.upsert(id);
    n.region = region;
    n.load = load;
    n.capacity = capacity;
    n.connected = true;
  };
  add("small", "eu", 5, 10);
  add("big", "eu", 20, 100);
  add("far", "us", 0, 100);
  EXPECT_EQ(r.pick("eu", {}), "big");
  EXPECT_EQ(r.pick("eu", {"big"}), "small");
  EXPECT_EQ(r.pick("eu", {"big", "small"}), std::nullopt);
  r.find("big")->draining = true;
  EXPECT_EQ(r.pick("eu", {}), "small");
  r.find("small")->connected = false;
  EXPECT_EQ(r.pick("eu", {}), std::nullopt);
  EXPECT_EQ(r.regions().at("eu"), 0);
}

// ---------------------------------------------------------------- shared objects

TEST(SharedObjects, TellsExactlyThoseWhoNeedToKnow) {
  std::vector<std::pair<AccountId, std::string>> sent;
  SharedObjectCache cache([&](AccountId to, const json::object& m) { sent.push_back({to, std::string(m.at("msg").as_string())}); });
  using Sent = std::vector<std::pair<AccountId, std::string>>;
  const auto take = [&] { return std::exchange(sent, {}); };

  cache.share("party", "p", {{"n", 1}}, {1, 2});
  EXPECT_EQ(take(), (Sent{{1, "SharedObjectChanged"}, {2, "SharedObjectChanged"}}));
  cache.share("party", "p", {{"n", 1}}, {1, 2});  // nothing changed
  EXPECT_EQ(take(), Sent{});
  cache.share("party", "p", {{"n", 1}}, {1, 2, 3});  // only the newcomer
  EXPECT_EQ(take(), (Sent{{3, "SharedObjectChanged"}}));
  cache.share("party", "p", {{"n", 2}}, {1, 3});
  EXPECT_EQ(take(), (Sent{{2, "SharedObjectRemoved"}, {1, "SharedObjectChanged"}, {3, "SharedObjectChanged"}}));

  const json::array all = cache.everythingFor(1).at("objects").as_array();
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].at("version").as_int64(), 2);
  EXPECT_TRUE(cache.everythingFor(2).at("objects").as_array().empty());

  cache.destroy("party", "p");
  EXPECT_EQ(take(), (Sent{{1, "SharedObjectRemoved"}, {3, "SharedObjectRemoved"}}));
  EXPECT_EQ(cache.size(), 0u);
  cache.destroy("party", "p");
  EXPECT_EQ(take(), Sent{});
}

// ---------------------------------------------------------------- profiles

class StoreTest : public testing::Test {
 protected:
  void SetUp() override { path_ = testing::TempDir() + "wickfall_store_" + randomToken(6); }
  void TearDown() override { std::filesystem::remove(path_); }
  std::string path_;
};

TEST_F(StoreTest, SurvivesRestartAndCountsEachResultOnce) {
  AccountId id = 0;
  {
    ProfileStore s(path_);
    id = s.create("Ada", "steam:1").id;
    EXPECT_TRUE(s.closeMatch("m1", {{id, 25, 1, 100, 30}}, 100));
    EXPECT_FALSE(s.closeMatch("m1", {{id, 25, 1, 100, 30}}, 100));
    EXPECT_TRUE(s.closeMatch("m2", {{id, -10, 6, 35, 5}}, 200));
  }
  for (int restart = 0; restart < 2; ++restart) {  // the second reads a compacted file
    ProfileStore s(path_);
    const Profile* p = s.findByIdentity("steam:1");
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->rating, 1015);
    EXPECT_EQ(p->peak, 1025);
    EXPECT_EQ(p->games, 2);
    EXPECT_EQ(p->wins, 1);
    EXPECT_EQ(p->topFours, 1);
    EXPECT_EQ(p->xp, 135);
    EXPECT_EQ(p->wax, 35);
    ASSERT_EQ(p->recent.size(), 2u);
    EXPECT_EQ(p->recent[0].match, "m2");
    EXPECT_FALSE(s.closeMatch("m1", {{id, 25, 1, 100, 30}}, 300));
  }
  ProfileStore s(path_);
  EXPECT_GT(s.create("Bo", "hash-b").id, id);
}

TEST_F(StoreTest, LeaderboardFollowsRatings) {
  ProfileStore s("");
  const AccountId a = s.create("A", "a").id, b = s.create("B", "b").id;
  s.create("Idle", "c");  // never played: not listed
  s.closeMatch("m1", {{a, 10, 1, 0, 0}, {b, -10, 2, 0, 0}}, 0);
  EXPECT_EQ(s.leaders(10).at(0)->id, a);
  s.closeMatch("m2", {{a, -30, 2, 0, 0}, {b, 30, 1, 0, 0}}, 0);
  ASSERT_EQ(s.leaders(10).size(), 2u);
  EXPECT_EQ(s.leaders(10)[0]->id, b);
  EXPECT_EQ(s.leaders(1).size(), 1u);
}

TEST_F(StoreTest, ToleratesATornLastLineButNotCorruption) {
  { ProfileStore(path_).create("Ada", "steam:1"); }
  { std::ofstream(path_, std::ios::app) << R"({"t":"closed","id":"m)"; }
  {
    ProfileStore s(path_);
    EXPECT_EQ(s.size(), 1u);
  }
  { std::ofstream(path_, std::ios::app) << "garbage\n{\"t\":\"closed\",\"id\":\"x\",\"at\":0,\"changes\":[]}\n"; }
  EXPECT_THROW(ProfileStore{path_}, std::runtime_error);
}

TEST_F(StoreTest, ReadsFilesFromBeforeSteamAndProgression) {
  std::ofstream(path_) << R"({"t":"profile","id":3,"name":"Old","token":"abc","rating":1000,"peak":1000,"games":0,"wins":0,"top4":0,"recent":[]})"
                       << "\n"
                       << R"({"t":"closed","id":"m1","at":5,"changes":[[3,20,1]]})" << "\n";
  for (int restart = 0; restart < 2; ++restart) {
    ProfileStore s(path_);
    const Profile* p = s.findByIdentity("token:abc");
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->rating, 1020);
    EXPECT_EQ(p->xp, 0);
  }
}

// ---------------------------------------------------------------- login and progression

// ---------------------------------------------------------------- replays

class ReplayStoreTest : public testing::Test {
 protected:
  void SetUp() override { folder_ = testing::TempDir() + "wickfall_replays_" + randomToken(6); }
  void TearDown() override { std::filesystem::remove_all(folder_); }
  static std::string file(std::size_t size) { return "WFR1" + std::string(size - 4, 'x'); }
  std::string folder_;
};

TEST_F(ReplayStoreTest, KeepsFilesAndFindsThemAgain) {
  {
    ReplayStore store({.folder = folder_});
    store.put("ab1", "WFR1hello");
    store.put("ab1", "WFR1other");  // reported twice: the first one stays
    store.put("cd2", "not a replay");
    for (const char* bad : {"", "../ab", "AB", "a.b", "a/b"}) {
      store.put(bad, "WFR1hello");
      EXPECT_FALSE(store.sizeOf(bad)) << bad;
      EXPECT_FALSE(store.read(bad, 0, 10)) << bad;
    }
    EXPECT_EQ(store.count(), 1u);
  }
  std::ofstream(folder_ + "/ef3.wfr.new") << "WFR1 stopped in the mid";
  std::ofstream(folder_ + "/notes.txt") << "someone's";
  ReplayStore store({.folder = folder_});
  EXPECT_EQ(store.count(), 1u);
  EXPECT_EQ(store.bytes(), 9);
  EXPECT_EQ(store.sizeOf("ab1"), 9);
  EXPECT_EQ(store.read("ab1", 0, 4), "WFR1");
  EXPECT_EQ(store.read("ab1", 4, 100), "hello");
  EXPECT_EQ(store.read("ab1", 9, 100), "");
  EXPECT_FALSE(store.read("ab1", 10, 1));
  EXPECT_FALSE(store.read("ab1", -1, 1));
  EXPECT_FALSE(std::filesystem::exists(folder_ + "/ef3.wfr.new"));
  EXPECT_TRUE(std::filesystem::exists(folder_ + "/notes.txt"));  // not ours, not touched
  const auto others = std::filesystem::perms::group_all | std::filesystem::perms::others_all;
  EXPECT_EQ(std::filesystem::status(folder_).permissions() & others, std::filesystem::perms::none);
  EXPECT_EQ(std::filesystem::status(folder_ + "/ab1.wfr").permissions() & others, std::filesystem::perms::none);

  std::filesystem::remove(folder_ + "/ab1.wfr");  // by someone else, meanwhile
  EXPECT_FALSE(store.read("ab1", 0, 4));
}

TEST_F(ReplayStoreTest, TheOldestMakeRoom) {
  ReplayStore store({.folder = folder_, .days = 2, .maxMb = 1});
  const std::int64_t now = std::time(nullptr);
  for (const char* id : {"a1", "a2", "a3", "a4"}) store.put(id, file(400 * 1024));
  store.tidy(now);
  EXPECT_EQ(store.count(), 2u);
  EXPECT_FALSE(store.sizeOf("a2"));
  EXPECT_TRUE(store.sizeOf("a3") && store.sizeOf("a4"));
  EXPECT_FALSE(std::filesystem::exists(folder_ + "/a1.wfr"));

  // Their age is known after a restart as well.
  std::filesystem::last_write_time(folder_ + "/a4.wfr", std::filesystem::file_time_type::clock::now() - std::chrono::hours(47));
  ReplayStore again({.folder = folder_, .days = 2, .maxMb = 1});
  again.tidy(now);
  EXPECT_EQ(again.count(), 2u);
  again.tidy(now + 2 * 3600);
  EXPECT_FALSE(again.sizeOf("a4"));
  again.tidy(now + 3 * 86400);
  EXPECT_EQ(again.count(), 0u);
  EXPECT_EQ(again.bytes(), 0);
}

TEST_F(ReplayStoreTest, TroubleWithTheDiskIsNoReasonToStop) {
  std::ofstream(folder_) << "a file where the folder should be";
  ReplayStore blocked({.folder = folder_});
  blocked.put("ab1", "WFR1hello");
  EXPECT_EQ(blocked.count(), 0u);
  ReplayStore off({.folder = ""});
  off.put("ab1", "WFR1hello");
  EXPECT_FALSE(off.isOn());
  EXPECT_EQ(off.count(), 0u);
}

// ---------------------------------------------------------------- moderation

class ModerationTest : public testing::Test {
 protected:
  void SetUp() override { path_ = testing::TempDir() + "wickfall_moderation_" + randomToken(6); }
  void TearDown() override { std::filesystem::remove(path_); }
  static Moderation::Report report(AccountId by, AccountId about, const std::string& match, std::int64_t at = kNow) {
    return {by, about, match, "cheating", "look at round 7", at};
  }
  static constexpr std::int64_t kNow = 1'800'000'000, kDay = 86400;
  std::string path_;
};

TEST_F(ModerationTest, DecisionsOutlastARestart) {
  {
    Moderation m(path_, kNow);
    m.ban(1, {0, "for good", kNow});
    m.ban(2, {kNow + 100, "a while", kNow + 1});
    m.ban(3, {0, "a mistake", kNow});
    EXPECT_TRUE(m.lift(3));
    EXPECT_FALSE(m.lift(3));
    m.setService({"Hello \"everyone\"\n", kNow + 60, 7});
    m.log({kNow, "ann", "banned someone"});
    EXPECT_TRUE(m.report(report(4, 5, "aa")));
    EXPECT_TRUE(m.report(report(4, 6, "aa")));
    m.settle(6);
  }
  for (int restart = 0; restart < 2; ++restart) {  // the second one reads what the first one wrote anew
    Moderation m(path_, kNow);
    ASSERT_NE(m.banOf(1, kNow), nullptr);
    EXPECT_EQ(m.banOf(1, kNow)->reason, "for good");
    EXPECT_NE(m.banOf(2, kNow + 99), nullptr);
    EXPECT_EQ(m.banOf(2, kNow + 100), nullptr);
    EXPECT_EQ(m.banOf(3, kNow), nullptr);
    EXPECT_EQ(m.bans(kNow).size(), 2u);
    EXPECT_EQ(m.bans(kNow).front().first, 2);
    EXPECT_EQ(m.service().notice, "Hello \"everyone\"\n");
    EXPECT_EQ(m.service().maintenanceAt, kNow + 60);
    EXPECT_EQ(m.service().minBuild, 7);
    ASSERT_EQ(m.actions().size(), 1u);
    EXPECT_EQ(m.actions().front().what, "banned someone");
    ASSERT_EQ(m.suspects(10, kNow).size(), 1u);
    EXPECT_EQ(m.suspects(10, kNow)[0].reports[0].text, "look at round 7");
    EXPECT_EQ(m.reportsAbout(6), 0u);
  }
  Moderation later(path_, kNow + 40 * kDay);  // what no longer matters is dropped
  EXPECT_EQ(later.reportsAbout(5), 0u);
  EXPECT_NE(later.banOf(1, kNow + 40 * kDay), nullptr);
}

TEST_F(ModerationTest, ManyPeopleWeighMoreThanManyReports) {
  Moderation m("", kNow);
  for (int i = 0; i < 5; ++i) EXPECT_TRUE(m.report(report(1, 50, "m" + std::to_string(i))));
  EXPECT_TRUE(m.report(report(1, 50, "m0")));  // sent twice, as on a bad network
  EXPECT_EQ(m.reportsAbout(50), 5u);
  for (AccountId by : {2, 3, 4}) EXPECT_TRUE(m.report(report(by, 60, "x")));
  const auto suspects = m.suspects(10, kNow);
  ASSERT_EQ(suspects.size(), 2u);
  EXPECT_EQ(suspects[0].account, 60);
  EXPECT_EQ(suspects[0].reporters, 3u);
  EXPECT_EQ(suspects[1].reporters, 1u);
  EXPECT_EQ(m.suspects(1, kNow).size(), 1u);

  int accepted = 0;
  for (int i = 0; i < 100; ++i) accepted += m.report(report(9, 100 + i, "y"));
  EXPECT_EQ(accepted, 20);
  EXPECT_TRUE(m.report(report(9, 500, "z", kNow + kDay)));
  for (int i = 0; i < 200; ++i) m.report(report(1000 + i, 70, "w"));
  EXPECT_EQ(m.reportsAbout(70), 50u);  // enough to look at
  EXPECT_TRUE(Moderation::isReason("name"));
  EXPECT_FALSE(Moderation::isReason("winning"));
}

TEST_F(StoreTest, PlayersCanBeFoundAndRenamed) {
  AccountId ann = 0;
  {
    ProfileStore store(path_);
    ann = store.create("Ann", "steam:76561190000000001").id;
    store.create("Joanna", "token:x");
    store.create("Ben", "token:y");
    const auto names = [&](std::string_view text) {
      std::vector<std::string> out;
      for (const Profile* p : store.search(text, 10)) out.push_back(p->name);
      return out;
    };
    using Names = std::vector<std::string>;
    EXPECT_EQ(names("ANN"), (Names{"Ann", "Joanna"}));  // the exact one first
    EXPECT_EQ(names("76561190000000001"), Names{"Ann"});
    EXPECT_EQ(names(std::to_string(ann)), Names{"Ann"});
    EXPECT_EQ(names("x"), Names{});  // nothing about how people log in
    EXPECT_EQ(names(""), Names{});
    store.rename(ann, "Anna");
  }
  ProfileStore again(path_);
  EXPECT_EQ(again.find(ann)->name, "Anna");
  EXPECT_EQ(again.size(), 3u);
}

// ---------------------------------------------------------------- backups

class BackupTest : public testing::Test {
 protected:
  void SetUp() override {
    folder_ = testing::TempDir() + "wickfall_backup_" + randomToken(6);
    std::filesystem::create_directories(folder_);
    std::ofstream(file()) << "one\n";
  }
  void TearDown() override { std::filesystem::remove_all(folder_); }
  std::string file() const { return folder_ + "/profiles.jsonl"; }
  std::vector<std::string> copies() const {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder_ + "/backups", ec)) out.push_back(e.path().string());
    std::sort(out.begin(), out.end());
    return out;
  }
  static void waitFor(const std::function<bool()>& what) {
    for (int i = 0; i < 1000 && !what(); ++i) std::this_thread::sleep_for(milliseconds(10));
    EXPECT_TRUE(what());
  }
  std::string folder_;
};

TEST_F(BackupTest, CopiesNowAndThenAndKeepsAFew) {
  {
    Backup backup({{file(), ""}, folder_ + "/backups", std::chrono::seconds(1), 2});
    waitFor([&] { return copies().size() == 2; });
    std::ofstream(file(), std::ios::app) << "two\n";
    const std::string first = copies().front();
    waitFor([&] { return copies().size() == 2 && copies().front() > first && std::filesystem::file_size(copies().back()) == 8; });
    EXPECT_EQ(backup.state().trouble, "");
    EXPECT_NEAR(static_cast<double>(backup.state().last), static_cast<double>(std::time(nullptr)), 3);
  }
  const auto others = std::filesystem::perms::group_all | std::filesystem::perms::others_all;
  EXPECT_EQ(std::filesystem::status(copies().back()).permissions() & others, std::filesystem::perms::none);
  const auto before = copies();
  Backup later({{file(), ""}, folder_ + "/backups", std::chrono::hours(1), 2});  // the last one is recent enough
  std::this_thread::sleep_for(milliseconds(300));
  EXPECT_EQ(copies(), before);
  EXPECT_GT(later.state().last, 0);
}

TEST_F(BackupTest, SaysSoWhenItCannot) {
  std::ofstream(folder_ + "/backups") << "a file where the folder should be";
  Backup backup({{file()}, folder_ + "/backups", std::chrono::hours(1), 2});
  waitFor([&] { return backup.state().trouble.find("no backup") != std::string::npos; });
  std::this_thread::sleep_for(milliseconds(1200));
  EXPECT_NE(backup.state().trouble, "");  // and keeps saying it
  EXPECT_EQ(backup.state().last, 0);
}

// ---------------------------------------------------------------- strangers and encryption

TEST(AddressGuard, LimitsStrangersByWhereTheyComeFrom) {
  AddressGuard guard(2);
  const auto from = [&](const char* address) { return guard.admit(boost::asio::ip::make_address(address)); };
  auto a = from("192.0.2.1"), b = from("192.0.2.1");
  EXPECT_TRUE(a && b);
  EXPECT_FALSE(from("192.0.2.1"));
  EXPECT_FALSE(from("::ffff:192.0.2.1"));  // the same one, written differently
  EXPECT_TRUE(from("192.0.2.2"));
  a.reset();
  EXPECT_TRUE(from("192.0.2.1"));
  auto c = from("2001:db8::1"), d = from("2001:db8::ffff:2");
  EXPECT_FALSE(from("2001:db8::3"));  // one household
  EXPECT_TRUE(from("2001:db8:0:1::1"));
  AddressGuard::Pass survivor;
  {
    AddressGuard gone(1);
    survivor = gone.admit(boost::asio::ip::make_address("192.0.2.9"));
  }
  survivor.reset();  // later than the guard: no harm
}

// Two connections talking to each other inside one process.
struct Pair {
  explicit Pair(const TlsServer* tls, bool mustEncrypt, const TlsClient* client, const std::string& host = "localhost") {
    tcp::acceptor acceptor(io, {asio::ip::address_v4::loopback(), 0});
    tcp::socket near(io), far(io);
    near.connect(acceptor.local_endpoint());
    acceptor.accept(far);
    server = std::make_shared<LineConn>(std::move(far), LineConn::internalLimits(), tls, mustEncrypt);
    dialer = std::make_shared<LineConn>(std::move(near), LineConn::internalLimits());
    if (client != nullptr) dialer->encrypt(*client, host);
    server->start([this](const json::object& m) { atServer.push_back(m); server->send(m); }, [this] { serverClosed = true; });
    dialer->start([this](const json::object& m) { atDialer.push_back(m); }, [this] { dialerClosed = true; });
  }
  ~Pair() {
    server->close();
    dialer->close();
    io.restart();
    io.run();
  }
  void runUntil(const std::function<bool()>& done) {
    const auto end = Clock::now() + std::chrono::seconds(5);
    while (!done() && Clock::now() < end) io.run_one_for(milliseconds(50));
    EXPECT_TRUE(done());
  }
  asio::io_context io;
  std::shared_ptr<LineConn> server, dialer;
  std::vector<json::object> atServer, atDialer;
  bool serverClosed = false, dialerClosed = false;
};

class TlsTest : public testing::Test {
 protected:
  void SetUp() override {
    folder_ = testing::TempDir() + "wickfall_tls_" + randomToken(6);
    std::filesystem::create_directories(folder_);
    make("DNS:localhost");
  }
  void TearDown() override { std::filesystem::remove_all(folder_); }
  void make(const std::string& name) {
    const std::string command = "openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 30 -subj /CN=test -addext subjectAltName=" +
                                name + " -keyout " + key() + " -out " + cert() + " 2>/dev/null";
    ASSERT_EQ(std::system(command.c_str()), 0);
  }
  std::string cert() const { return folder_ + "/cert.pem"; }
  std::string key() const { return folder_ + "/key.pem"; }
  std::string folder_;
};

TEST_F(TlsTest, CarriesMessagesOfAnySizeBothWays) {
  const TlsServer tls(cert(), key());
  const TlsClient client(cert());
  Pair pair(&tls, true, &client);
  std::size_t sent = 0;
  for (const std::size_t size : {1u, 100u, 16383u, 16384u, 16385u, 70000u, 900000u}) {
    pair.dialer->send({{"text", std::string(size, 'x')}});
    ++sent;
  }
  for (int i = 0; i < 2000; ++i, ++sent) pair.dialer->send({{"n", i}});
  pair.runUntil([&] { return pair.atDialer.size() == sent; });
  EXPECT_EQ(pair.atDialer, pair.atServer);
  EXPECT_EQ(pair.atDialer[6].at("text").as_string().size(), 900000u);
  EXPECT_EQ(pair.atDialer.back().at("n").as_int64(), 1999);
  EXPECT_TRUE(pair.server->isEncrypted() && pair.dialer->isEncrypted());

  pair.server->send({{"last", true}});  // whatever was said before hanging up still arrives
  pair.server->closeAfterFlush();
  pair.runUntil([&] { return pair.serverClosed && pair.dialerClosed; });
  EXPECT_TRUE(pair.atDialer.back().contains("last"));
}

TEST_F(TlsTest, WhoDoesNotEncryptIsServedOrTurnedAway) {
  const TlsServer tls(cert(), key());
  Pair relaxed(&tls, false, nullptr);
  relaxed.dialer->send({{"n", 1}});
  relaxed.runUntil([&] { return relaxed.atDialer.size() == 1; });
  EXPECT_FALSE(relaxed.server->isEncrypted());
  Pair strict(&tls, true, nullptr);
  strict.dialer->send({{"n", 1}});
  strict.runUntil([&] { return strict.dialerClosed; });
  EXPECT_TRUE(strict.atServer.empty());
  ASSERT_EQ(strict.atDialer.size(), 1u);
  EXPECT_EQ(strict.atDialer[0].at("code"), "encryption_required");
}

TEST_F(TlsTest, ImpostorsAreNotTrusted) {
  const TlsServer real(cert(), key()), impostor = TlsServer::selfSigned();
  const TlsClient client(cert());
  EXPECT_NE(real.fingerprint(), impostor.fingerprint());
  EXPECT_NE(TlsServer::selfSigned().fingerprint(), impostor.fingerprint());
  EXPECT_EQ(real.fingerprint().size(), 64u);
  for (const auto& [server, name] : {std::pair{&impostor, "localhost"}, std::pair{&real, "elsewhere.example"}, std::pair{&real, "127.0.0.1"}}) {
    Pair pair(server, true, &client, name);
    pair.dialer->send({{"secret", "for the real one only"}});
    pair.runUntil([&] { return pair.dialerClosed; });
    EXPECT_TRUE(pair.atServer.empty()) << name;
  }
  make("IP:127.0.0.1");
  const TlsServer byAddress(cert(), key());
  const TlsClient trusts(cert());
  Pair pair(&byAddress, true, &trusts, "127.0.0.1");
  pair.dialer->send({{"n", 1}});
  pair.runUntil([&] { return pair.atDialer.size() == 1; });
}

TEST_F(TlsTest, RenewsItsCertificateWhileItRuns) {
  TlsServer tls(cert(), key());
  const std::string first = tls.fingerprint();
  EXPECT_NEAR(static_cast<double>(tls.expiresAt() - std::time(nullptr)), 30 * 86400, 120);
  const TlsClient client(cert());
  Pair open(&tls, true, &client);
  open.dialer->send({{"n", 1}});
  open.runUntil([&] { return open.atDialer.size() == 1; });
  tls.refresh();
  EXPECT_EQ(tls.fingerprint(), first);

  const auto later = [&](int seconds) {
    for (const auto& f : {cert(), key()}) std::filesystem::last_write_time(f, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(seconds));
  };
  std::ofstream(cert()) << "not a certificate";
  later(10);
  tls.refresh();
  EXPECT_EQ(tls.fingerprint(), first);  // better than none
  make("DNS:localhost");
  later(20);
  tls.refresh();
  EXPECT_NE(tls.fingerprint(), first);
  open.dialer->send({{"n", 2}});  // whoever is connected stays connected
  open.runUntil([&] { return open.atDialer.size() == 2; });
  EXPECT_THROW(TlsServer(cert(), folder_ + "/nothing.pem"), std::runtime_error);
}

TEST_F(TlsTest, GarbageAfterThePromiseOfEncryptionIsDropped) {
  const TlsServer tls(cert(), key());
  Pair pair(&tls, true, nullptr);
  pair.dialer->sendLine(std::string(1, 22) + std::string(500, 'x') + "\n");
  pair.runUntil([&] { return pair.serverClosed && pair.dialerClosed; });
  EXPECT_TRUE(pair.atServer.empty());
}

TEST(Base64, ThereAndBack) {
  EXPECT_EQ(toBase64(""), "");
  EXPECT_EQ(toBase64("a"), "YQ==");
  EXPECT_EQ(toBase64("ab"), "YWI=");
  EXPECT_EQ(toBase64("abc"), "YWJj");
  std::string all;
  for (int i = 0; i < 1000; ++i) all += static_cast<char>(i * 7);
  for (std::size_t n : {0u, 1u, 2u, 3u, 255u, 1000u}) EXPECT_EQ(fromBase64(toBase64(all.substr(0, n))), all.substr(0, n));
  for (const char* bad : {"Y", "YQ=", "Y Q=", "YQ==YQ==", "YWJj!", "===="}) EXPECT_FALSE(fromBase64(bad)) << bad;
}

TEST(SteamAuth, OnlyAClearYesLetsSomeoneIn) {
  const auto ask = [](int status, const char* body) { return SteamAuthenticator::interpret(status, body); };
  const auto yes = ask(200, R"({"response":{"params":{"result":"OK","steamid":"76561190000000001","ownersteamid":"1","vacbanned":false,"publisherbanned":false}}})");
  EXPECT_TRUE(yes.error.empty());
  EXPECT_EQ(yes.identity, "steam:76561190000000001");
  EXPECT_EQ(ask(200, R"({"response":{"params":{"result":"OK","steamid":"7","publisherbanned":true}}})").error, "banned");
  EXPECT_EQ(ask(200, R"({"response":{"error":{"errorcode":101,"errordesc":"Invalid ticket"}}})").error, "steam_ticket_rejected");
  for (const char* no : {R"({"response":{"params":{"steamid":"7"}}})", R"({"response":{"params":{"result":"Expired","steamid":"7"}}})",
                         R"({"response":{"params":{"result":"OK"}}})", R"({"response":{"params":{"result":"OK","steamid":"0"}}})",
                         R"({"response":{"params":{"result":"OK","steamid":7}}})", R"({"response":{"params":{"result":"OK","steamid":"7x"}}})"})
    EXPECT_EQ(ask(200, no).error, "steam_ticket_rejected") << no;
  for (const char* odd : {"", "[]", "<html>", "{}", R"({"response":[]})", R"({"response":{}})"})
    EXPECT_EQ(ask(200, odd).error, "auth_unavailable") << odd;
  for (int status : {0, 401, 403, 429, 500, 503})
    EXPECT_EQ(ask(status, R"({"response":{"params":{"result":"OK","steamid":"7"}}})").error, "auth_unavailable");
}

TEST(Progression, LevelsFollowFromTotalXp) {
  EXPECT_EQ(accountLevel(0).level, 1);
  EXPECT_EQ(accountLevel(99).level, 1);
  EXPECT_EQ(accountLevel(100).level, 2);
  EXPECT_EQ(accountLevel(224).xp, 124);
  EXPECT_EQ(accountLevel(225).level, 3);
}

TEST(Progression, BetterPlacesPayMoreAndBotsPayHalf) {
  for (int place = 1; place < 8; ++place) {
    EXPECT_GT(rewardFor(place, 8, 0).xp, rewardFor(place + 1, 8, 0).xp);
    EXPECT_GE(rewardFor(place, 8, 0).wax, rewardFor(place + 1, 8, 0).wax);
  }
  EXPECT_EQ(rewardFor(2, 1, 0).xp, rewardFor(2, 2, 0).xp / 2);
  const Reward levelUp = rewardFor(1, 8, 50);
  EXPECT_EQ(levelUp.levelsGained, 1);
  EXPECT_EQ(levelUp.wax, rewardFor(1, 8, 120).wax + 50);
}

// ---------------------------------------------------------------- monitor

namespace {

struct MonitorTest : ::testing::Test {
  asio::io_context io;
  Monitor monitor{io,
                  {.port = 0, .key = "0123456789abcdef", .adminKey = {}, .files = {}},
                  {.status = [] { return json::object(); }, .sample = [] { return Monitor::Sample(); }, .metrics = {}, .desk = {}, .act = {}}};
  static constexpr std::int64_t kNow = 1'800'000'000'000;

  void keep(std::int64_t msAgo, int matches, double wait = 0) {
    Monitor::Sample s;
    s.at = kNow - msAgo;
    s.online = 10 * matches;
    s.queued = {{"eu", 1}, {"us", 5}};
    s.servers = {{"a", "eu", matches, 10, 8 * matches, 0.2, 0.1, 30, 5, wait}, {"b", "us", 1, 10, 8, 0.6, 0.1, 30, 5, 2}};
    monitor.keep(std::move(s));
  }
  static double last(const json::object& h, std::string_view what) {
    const json::array& values = h.at(what).get_array();
    for (std::size_t i = values.size(); i-- > 0;)
      if (!values[i].is_null()) return values[i].to_number<double>();
    return -1;
  }
};

}  // namespace

TEST_F(MonitorTest, HistoryAddsUpAveragesAndKeepsTheWorst) {
  for (int s = 60; s >= 0; s -= 5) keep(s * 1000, s < 5 ? 4 : 2, s == 0 ? 90 : 1);
  const auto all = monitor.history(900, "", "", kNow);
  EXPECT_EQ(all.at("matches").get_array().size(), 180u);
  EXPECT_EQ(last(all, "matches"), 5);  // both servers
  EXPECT_EQ(last(all, "queued"), 6);
  EXPECT_EQ(last(all, "network"), 0.6);  // the busier one
  EXPECT_EQ(last(all, "wait_ms"), 90);
  EXPECT_TRUE(all.at("matches").at(0).is_null()) << "nothing is known from back then";
  EXPECT_EQ(last(monitor.history(900, "us", "", kNow), "matches"), 1);
  EXPECT_EQ(last(monitor.history(900, "us", "", kNow), "queued"), 5);
  EXPECT_EQ(last(monitor.history(900, "", "a", kNow), "capacity"), 10);
  EXPECT_EQ(last(monitor.history(900, "", "nobody", kNow), "matches"), 0);
  const auto hour = monitor.history(3600, "", "", kNow);  // four samples a step
  EXPECT_EQ(hour.at("step").as_int64(), 20000);
}

TEST_F(MonitorTest, ADayIsKeptByTheMinuteWithoutLosingItsPeaks) {
  for (int s = 7200; s >= 0; s -= 5) keep(s * 1000, 1, s == 3725 ? 400 : 1);  // one bad moment, over an hour ago
  const auto day = monitor.history(86400, "", "", kNow);
  double worst = 0;
  for (const auto& v : day.at("wait_ms").get_array())
    if (!v.is_null()) worst = std::max(worst, v.to_number<double>());
  EXPECT_EQ(worst, 400);
  EXPECT_EQ(last(day, "matches"), 2);
}

TEST_F(MonitorTest, WhatRepeatsItselfIsToldOnce) {
  for (int i = 0; i < 50; ++i) {
    monitor.note("the same again", Level::Warning);
    monitor.note("and this", Level::Error);
  }
  monitor.note("something new", Level::Info);
  const json::array events = monitor.events();
  ASSERT_EQ(events.size(), 3u);
  EXPECT_EQ(events[0].at("text"), "something new");
  EXPECT_EQ(events[2].at("times").as_int64(), 50);
  for (int i = 0; i < 1000; ++i) monitor.note(std::to_string(i), Level::Info);
  EXPECT_EQ(monitor.events().size(), 200u);
}

TEST(Stopwatches, KnowTheSlowOnesFromTheRest) {
  Stopwatches w;
  EXPECT_EQ(w.takeMs(0.99), 0);
  for (int i = 0; i < 980; ++i) w.add(std::chrono::microseconds(100));
  for (int i = 0; i < 20; ++i) w.add(std::chrono::milliseconds(50));
  const double slow = w.takeMs(0.99);
  EXPECT_GE(slow, 50);
  EXPECT_LE(slow, 50 * 1.2);
  EXPECT_EQ(w.takeMs(0.99), 0) << "starts anew";
  for (int i = 0; i < 1000; ++i) w.add(std::chrono::microseconds(100));
  EXPECT_NEAR(w.takeMs(0.5), 0.11, 0.02);
}

// ---------------------------------------------------------------- match server

TEST(Commands, AcceptsValidAndRejectsMalformed) {
  const auto parse = [](const char* text) {
    const auto o = json::parse(text).as_object();
    return parseCommand(std::string(o.at("msg").as_string()), o);
  };
  const auto action = [&](const char* text) { return std::get<ActionRequest>(std::get<Command>(parse(text))).action; };
  EXPECT_EQ(action(R"({"msg":"BuyHero","slot":4})").slot, 4);
  EXPECT_EQ(action(R"({"msg":"MoveHero","uid":3,"col":2,"row":1})").to.index, 10);
  EXPECT_FALSE(action(R"({"msg":"MoveHero","uid":3,"bench":0})").to.onBoard);
  EXPECT_EQ(std::get<WatchRequest>(std::get<Command>(parse(R"({"msg":"WatchPlayer","seat":7})"))).seat, 7);
  EXPECT_FALSE(std::get<WatchRequest>(std::get<Command>(parse(R"({"msg":"StopWatching"})"))).seat.has_value());
  for (const char* bad :
       {R"({"msg":"BuyHero"})", R"({"msg":"BuyHero","slot":5})", R"({"msg":"BuyHero","slot":-1})", R"({"msg":"BuyHero","slot":"0"})",
        R"({"msg":"BuyHero","slot":1.5})", R"({"msg":"SellHero","uid":0})", R"({"msg":"SellHero","uid":99999999999})",
        R"({"msg":"MoveHero","uid":1})", R"({"msg":"MoveHero","uid":1,"col":8,"row":0})", R"({"msg":"MoveHero","uid":1,"col":0})",
        R"({"msg":"RerollShop","n":0})", R"({"msg":"RerollShop","n":"1"})", R"({"msg":"RerollShop","round":0})",
        R"({"msg":"ScoutPlayer","seat":8})", R"({"msg":"WatchPlayer"})", R"({"msg":"WatchPlayer","seat":-1})", R"({"msg":"dance"})"})
    EXPECT_TRUE(std::holds_alternative<std::string_view>(parse(bad))) << bad;
  const auto numbered = std::get<ActionRequest>(std::get<Command>(parse(R"({"msg":"RerollShop","n":7,"round":3})")));
  EXPECT_EQ(numbered.number, 7);
  EXPECT_EQ(numbered.round, 3);
  EXPECT_EQ(std::get<ActionRequest>(std::get<Command>(parse(R"({"msg":"RerollShop"})"))).number, 0);
}

TEST(ActionLog, RemembersWhatBecameOfEachAction) {
  ActionLog log;
  EXPECT_FALSE(log.outcome(1).has_value());
  log.record(1, "");
  log.record(2, "not_enough_oil");
  EXPECT_EQ(log.outcome(1), "");
  EXPECT_EQ(log.outcome(2), "not_enough_oil");
  EXPECT_FALSE(log.outcome(3).has_value());
  log.record(5, "");  // numbers may be left out, but not used later
  EXPECT_EQ(log.outcome(4), "too_late");
  for (int n = 6; n < 1000; ++n) log.record(n, "");
  EXPECT_EQ(log.outcome(999), "");
  EXPECT_EQ(log.outcome(2), "too_late");  // forgotten, but never carried out again
  EXPECT_EQ(log.last(), 999);
}

TEST(JsonWriter, WritesWhatAParserReads) {
  JsonWriter w(16);
  const std::string awkward = "a\"b\\c\n\x01 \xc3\xa9";
  w.beginObject().field("text", std::string_view(awkward)).field("low", -9223372036854775807LL - 1).field("yes", true);
  w.key("list").beginArray().value(1).value(nullptr).beginArray().endArray().beginObject().endObject().value(false).endArray();
  w.field("end", 0).endObject();
  const std::string text = w.take();
  const json::value parsed = json::parse(text);
  EXPECT_EQ(parsed, (json::value{{"text", awkward}, {"low", INT64_MIN}, {"yes", true},
                                 {"list", json::array{1, nullptr, json::array{}, json::object{}, false}}, {"end", 0}}));
}

TEST(BattleMessages, PiecesAddUpToTheWholeAndKeepTheEndSecret) {
  std::vector<SeatConfig> seats;
  for (int i = 0; i < 8; ++i) seats.push_back({"b", true});
  Match m(std::move(seats), 21);
  int told = 0;
  while (m.phase() != Phase::Finished) {
    m.advance();
    if (m.phase() != Phase::Combat) continue;
    for (int seat = 0; seat < kSeats; ++seat) {
      if (!inBattle(m, seat)) continue;
      const auto parse = [](const std::string& line) { return json::parse(line).as_object(); };
      const auto whole = parse(combatStartJson(m, seat, {}));
      ASSERT_TRUE(whole.at("complete").as_bool());
      for (const int chunk : {7, 60, 400}) {
        BattleWindow window{milliseconds(0), 0, chunk};
        auto message = parse(combatStartJson(m, seat, window));
        json::array events = message.at("events").as_array();
        while (battleContinues(m, seat, {milliseconds(0), window.until, 0})) {
          ASSERT_FALSE(message.at("complete").as_bool());
          ASSERT_FALSE(message.contains("winner") || message.contains("ticks"));
          for (const auto& e : message.at("events").as_array()) ASSERT_LE(e.at(0).as_int64(), window.until);
          window = {milliseconds(0), window.until, window.until + chunk};
          message = parse(combatEventJson(m, seat, window));
          for (const auto& e : message.at("events").as_array()) events.push_back(e);
          ++told;
        }
        ASSERT_EQ(events, whole.at("events").as_array());
        for (const char* key : {"complete", "winner", "ticks", "known_ticks"}) ASSERT_EQ(message.at(key), whole.at(key));
      }
    }
  }
  EXPECT_GT(told, 1000);
}

TEST(MatchRunner, ManyMatchesShareAFewWorkers) {
  constexpr int kMatches = 100;
  std::mutex mutex;
  std::condition_variable changed;
  std::vector<json::object> results;
  asio::thread_pool workers(4);
  std::vector<std::shared_ptr<MatchRunner>> matches;
  const milliseconds none{0};
  for (int i = 0; i < kMatches; ++i) {
    matches.push_back(std::make_shared<MatchRunner>(
        workers, "m" + std::to_string(i), std::vector<HostedSeat>{{i + 1, "P", "t"}},
        MatchTiming{.join = none, .preparation = none, .combatInit = none, .settlement = none, .playback = 0}, [&](const std::string&, std::optional<MatchRunner::Outcome> outcome) {
          const std::lock_guard lock(mutex);
          results.push_back(outcome.value().report);
          changed.notify_one();
        }));
    matches.back()->open();
  }
  std::unique_lock lock(mutex);
  ASSERT_TRUE(changed.wait_for(lock, std::chrono::seconds(50), [&] { return results.size() == kMatches; }));
  std::set<AccountId> accounts;
  for (const auto& r : results) {
    std::set<std::int64_t> places;
    for (const auto& s : r.at("standings").as_array()) {
      places.insert(s.at("place").as_int64());
      if (const auto* a = s.as_object().if_contains("account")) accounts.insert(a->as_int64());
    }
    EXPECT_EQ(places.size(), 8u);
  }
  EXPECT_EQ(accounts.size(), static_cast<std::size_t>(kMatches));
  lock.unlock();
  workers.join();
}

// Waiting for players or timers must not occupy a thread or poll for anything.
TEST(MatchRunner, WaitingMatchesCostNothing) {
  asio::thread_pool workers(2);
  std::vector<std::shared_ptr<MatchRunner>> matches;
  for (int i = 0; i < 2000; ++i) {
    matches.push_back(std::make_shared<MatchRunner>(workers, "m", std::vector<HostedSeat>{{1, "P", "t"}},
                                                    MatchTiming{.join = milliseconds(0)},  // then 30 s of preparation
                                                    [](const std::string&, std::optional<MatchRunner::Outcome>) {}));
    matches.back()->open();
  }
  std::promise<void> started;  // behind everything the matches do to get going
  std::this_thread::sleep_for(milliseconds(500));
  asio::post(workers, [&] { started.set_value(); });
  started.get_future().wait();
  std::this_thread::sleep_for(milliseconds(1000));
  const std::clock_t before = std::clock();
  std::this_thread::sleep_for(milliseconds(1000));
  EXPECT_LT(double(std::clock() - before) / CLOCKS_PER_SEC, 0.05);  // CPU time of the whole process
  workers.stop();
  workers.join();
}

TEST(MatchRunner, CancellingMidMatchIsSafe) {
  asio::thread_pool workers(4);
  std::vector<std::shared_ptr<MatchRunner>> matches;
  const milliseconds none{0};
  for (int i = 0; i < 40; ++i) {
    matches.push_back(std::make_shared<MatchRunner>(workers, "m", std::vector<HostedSeat>{{1, "P", "t"}},
                                                    MatchTiming{.join = none, .preparation = none, .combatInit = none, .settlement = none, .playback = 0},
                                                    [](const std::string&, std::optional<MatchRunner::Outcome>) {}));
    matches.back()->open();
  }
  std::this_thread::sleep_for(milliseconds(5));
  for (auto& m : matches) m->cancel();
  matches.clear();
  workers.join();  // returns only once every timer and task has let go
}
