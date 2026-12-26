#include <gtest/gtest.h>

#include <map>
#include <set>

#include "offline/offline_match.hpp"

using namespace wf;

namespace {

std::vector<json::object> drain(OfflineMatch& m) {
  std::vector<json::object> out;
  while (const std::string* line = m.receive()) out.push_back(json::parse(*line).as_object());
  return out;
}

std::string kind(const json::object& m) { return std::string(m.at("msg").as_string()); }

// Buys something every round, watches seat 3, and otherwise lets time pass.
std::vector<json::object> playThrough(std::uint64_t seed, milliseconds step) {
  OfflineMatch m("Ann", seed);
  m.send(R"({"msg":"JoinMatch","id":1})");
  m.send(R"({"msg":"WatchPlayer","seat":3})");
  std::vector<json::object> all;
  std::int64_t acted = 0;
  for (int i = 0; i < 100000; ++i) {
    for (auto& message : drain(m)) {
      if (kind(message) == "MatchState" && message.at("phase") == "preparation" && message.at("round").as_int64() != acted) {
        acted = message.at("round").as_int64();
        m.send(R"({"msg":"BuyHero","slot":1})");
      }
      all.push_back(std::move(message));
      if (kind(all.back()) == "MatchResult") return all;
    }
    m.advance(step);
  }
  return all;
}

}  // namespace

TEST(Offline, PlaysAWholeMatchWithTheServersMessages) {
  const auto all = playThrough(7, milliseconds(250));
  std::map<std::string, int> count;
  std::int64_t seq = 0;
  std::set<std::int64_t> watched;
  for (const auto& m : all) {
    ++count[kind(m)];
    if (m.contains("seq")) {
      EXPECT_EQ(m.at("seq").as_int64(), ++seq);
    }
    if (kind(m) == "CombatStart") watched.insert(m.at("seat").as_int64());
  }
  ASSERT_EQ(count["MatchResult"], 1);
  EXPECT_GT(count["CombatStart"], 10);
  EXPECT_GT(count["RoundResult"], 5);
  EXPECT_TRUE(watched.contains(0) && watched.contains(3));
  EXPECT_EQ(all.back().at("standings").as_array().size(), 8u);
}

TEST(Offline, SameSeedSameMatchHoweverTimeIsCut) {
  const auto a = playThrough(99, milliseconds(250)), b = playThrough(99, milliseconds(250)), c = playThrough(98, milliseconds(250));
  EXPECT_EQ(a, b);
  EXPECT_NE(a.back(), c.back());
  EXPECT_EQ(playThrough(99, milliseconds(1700)).back(), a.back());
  EXPECT_EQ(playThrough(99, milliseconds(1000000)).back(), a.back());
}

TEST(Offline, NoPhaseIsSkippedHoweverMuchTimePasses) {
  OfflineMatch m("Ann", 1);
  m.send(R"({"msg":"JoinMatch"})");
  drain(m);
  for (const char* phase : {"combat_init", "combat", "settlement", "preparation", "combat_init"}) {
    m.advance(milliseconds(10000000));
    const auto messages = drain(m);
    EXPECT_EQ(messages.at(0).at("phase").as_string(), phase);
  }
}

TEST(Offline, TimeStandsStillUnlessAdvanced) {
  OfflineMatch m("Ann", 1);
  m.advance(milliseconds(100000));  // before joining, nothing runs
  EXPECT_TRUE(drain(m).empty());
  m.send(R"({"msg":"StateRequest","id":5})");
  EXPECT_EQ(drain(m).at(0).at("code"), "not_started");
  m.send(R"({"msg":"JoinMatch"})");
  drain(m);
  m.advance(milliseconds(29999));
  EXPECT_TRUE(drain(m).empty());
  m.advance(milliseconds(1));
  EXPECT_EQ(drain(m).at(0).at("phase"), "combat_init");
}

TEST(Offline, TheRecordingIsReadyWhenTheMatchIsOver) {
  OfflineMatch m("Ann", 7);
  m.send(R"({"msg":"JoinMatch"})");
  EXPECT_TRUE(m.replay().empty());
  bool over = false;
  for (int i = 0; i < 100000 && !over; ++i) {
    EXPECT_TRUE(m.replay().empty());
    m.advance(milliseconds(5000));
    for (const auto& message : drain(m)) over = over || kind(message) == "MatchResult";
  }
  const std::string& file = m.replay();
  ASSERT_GT(file.size(), 10000u);
  EXPECT_LT(file.size(), 640u * 1024);
  EXPECT_EQ(file.substr(0, 4), "WFR1");
  std::size_t size = 0;
  for (std::size_t i = 0; i < 4; ++i) size |= std::size_t{static_cast<unsigned char>(file[4 + i])} << 8 * i;
  const auto header = json::parse(file.substr(8, size)).as_object();
  EXPECT_EQ(header.at("match").as_string().size(), 16u);
  EXPECT_GT(header.at("rounds").as_int64(), 10);
  EXPECT_GT(header.at("length_ms").as_int64(), 100000);
  std::set<std::int64_t> places;
  for (const auto& p : header.at("players").as_array()) {
    places.insert(p.at("place").as_int64());
    EXPECT_FALSE(p.as_object().contains("account"));
  }
  EXPECT_EQ(places.size(), 8u);
}

TEST(Offline, ReadyEndsPreparationAndBadRequestsAreAnswered) {
  OfflineMatch m("Ann", 1);
  m.send(R"({"msg":"JoinMatch"})");
  drain(m);
  for (const auto& [request, code] : std::map<std::string, std::string>{{"nonsense", "bad_json"}, {"[1]", "bad_json"},
           {R"({"msg":"BuyHero","slot":9})", "bad_request"}, {R"({"msg":"dance"})", "unknown_message"}, {R"({"msg":"SellHero","uid":77})", "no_such_unit"},
           {R"({"msg":"WatchPlayer","seat":0})", "bad_request"}}) {
    m.send(request);
    const auto replies = drain(m);
    ASSERT_EQ(replies.size(), 1u) << request;
    EXPECT_EQ(replies[0].at("code").as_string(), code) << request;
  }
  m.send(R"({"msg":"SetReady","id":2})");
  m.advance(milliseconds(0));
  EXPECT_EQ(drain(m).back().at("phase"), "combat_init");
}
