#include "matchserver/replay_recorder.hpp"

#include <algorithm>
#include <boost/beast/zlib.hpp>
#include <boost/crc.hpp>
#include <stdexcept>

#include "game/loot.hpp"
#include "matchserver/game_json.hpp"
#include "net/json_writer.hpp"

namespace wf {
namespace {

namespace zlib = boost::beast::zlib;

constexpr int kLevel = 4;  // of 9: about 140 KB and 12 ms a match; 6 saves another 20 KB, but takes twice as long
constexpr std::size_t kBlock = 96 * 1024;  // compressed by itself, so that nothing has to be kept in between

// Whoever watches wants to see something, even of phases that were skipped because only bots
// were left.
milliseconds atLeast(Phase phase) {
  switch (phase) {
    case Phase::Preparation: return milliseconds(2000);
    case Phase::CombatInit: return milliseconds(1000);
    case Phase::Settlement: return milliseconds(2000);
    default: return milliseconds(0);
  }
}

void putNumber(std::string& out, std::uint32_t n) {  // little-endian
  for (int shift = 0; shift < 32; shift += 8) out += static_cast<char>(n >> shift & 255);
}

std::string prefix(milliseconds at) { return "{\"t\":" + std::to_string(at.count()); }

}  // namespace

ReplayRecorder::ReplayRecorder() {
  static const std::string catalog = json::serialize(catalogJson());
  line("{\"t\":0,\"catalog\":" + catalog + "}");
  // What the numbers in battles stand for. Written into every file, so that they may change one day.
  JsonWriter w(400);
  w.beginObject().field("t", 0).key("events").beginArray();
  for (int i = 0; i < kEventTypes; ++i) w.value(eventName(static_cast<EventType>(i)));
  w.endArray().key("statuses").beginArray();
  for (std::size_t i = 0; i < kStatusKinds; ++i) w.value(statusName(static_cast<StatusKind>(i)));
  w.endArray().endObject();
  line(w.take());
}

void ReplayRecorder::line(std::string_view text) {
  pending_ += text;
  pending_ += '\n';
  if (pending_.size() >= kBlock) pack(false);
}

void ReplayRecorder::pack(bool last) {
  thread_local zlib::deflate_stream deflate;  // its tables are large, and needed only for a moment
  deflate.reset(kLevel, 15, 8, zlib::Strategy::normal);
  const std::size_t before = packed_.size();
  packed_.resize(before + pending_.size() + pending_.size() / 100 + 128);  // more than it can ever need
  zlib::z_params z{};
  z.next_in = pending_.data();
  z.avail_in = pending_.size();
  z.next_out = packed_.data() + before;
  z.avail_out = packed_.size() - before;
  boost::system::error_code ec;
  // A full flush ends on a whole byte and refers to nothing before it, so blocks can simply follow each other.
  deflate.write(z, last ? zlib::Flush::finish : zlib::Flush::full, ec);
  if ((ec && ec != zlib::error::end_of_stream) || z.avail_in != 0) throw std::runtime_error("cannot compress a replay");
  packed_.resize(before + z.total_out);
  pending_.clear();
}

// Never the very moment the phase began: what carries that time is how the phase found everyone.
milliseconds ReplayRecorder::within(milliseconds elapsed) const {
  return began_ + std::max(milliseconds(1), phase_ == Phase::Combat ? std::min(elapsed, length_) : elapsed);
}

void ReplayRecorder::phase(const Match& match, milliseconds elapsed) {
  if (started_) began_ += phase_ == Phase::Combat ? length_ : std::max(elapsed, atLeast(phase_));
  started_ = true;
  phase_ = match.phase();
  length_ = std::max(milliseconds(1), milliseconds(match.longestBattleTicks() * 1000 / kTicksPerSecond));

  JsonWriter w(900);
  w.beginObject()
      .field("t", began_.count())
      .field("phase", phaseName(phase_))
      .field("round", match.round())
      .field("loot", isLootRound(match.round()));
  w.key("pairs").beginArray();  // who fights whom; -1 for creatures, and whether the second is only a copy
  const auto pair = [&](const Pairing& p) { w.beginArray().value(p.seat0).value(p.seat1).value(p.echo).endArray(); };
  for (const auto& setup : match.combatSetups()) pair(setup.pairing);
  for (const auto& battle : match.battles()) pair(battle.pairing);
  w.endArray();
  writePlayers(w, match);
  w.endObject();
  line(w.take());

  for (int seat = 0; seat < static_cast<int>(match.players().size()); ++seat) playerLine(match, seat, began_, true);
  if (phase_ == Phase::Combat)
    for (const auto& battle : match.battles()) battleLine(match, battle);
  for (const Settlement& s : match.settlements())
    line(prefix(began_) + ",\"seat\":" + std::to_string(s.seat) + ",\"result\":" + json::serialize(roundResultJson(s)) + "}");
}

// Battles are more than half of a replay, so they are written tightly: for every event the ticks
// since the one before, twice the number of its type (plus one if critical), source, target and
// amount; for a status also its number and strength. All in one list.
void ReplayRecorder::battleLine(const Match& match, const Battle& battle) {
  const CombatResult& result = battle.result;
  JsonWriter w(512 + 64 * result.fighters.size() + 16 * result.events.size());
  w.beginObject()
      .field("t", began_.count())
      .key("battle")
      .beginObject()
      .field("round", match.round())
      .field("seat", battle.pairing.seat0)
      .field("side", 0)
      .field("opponent", battle.pairing.seat1)
      .field("loot", battle.pairing.loot())
      .field("echo", battle.pairing.echo)
      .field("tick_ms", 1000 / kTicksPerSecond)
      .field("move_ticks", kMoveTicks)
      .field("ticks", result.ticks)
      .field("winner", result.winner);
  writeFighters(w, result);
  w.key("events").beginArray();
  int tick = 0;
  for (const CombatEvent& e : result.events) {
    w.value(e.tick - tick).value(static_cast<int>(e.type) * 2 + e.crit).value(e.source).value(e.target).value(e.amount);
    if (e.type == EventType::Status) w.value(static_cast<int>(e.status)).value(e.strength);
    tick = e.tick;
  }
  w.endArray().endObject().endObject();
  line(w.take());
}

void ReplayRecorder::player(const Match& match, int seat, milliseconds elapsed) { playerLine(match, seat, within(elapsed), false); }

// At the beginning of a phase the whole state, so that nobody has to go back far to know it. In
// between, most actions change only a few characters of it: "change" has how many of the state
// before stay at the front and at the end, and what is new in the middle.
void ReplayRecorder::playerLine(const Match& match, int seat, milliseconds at, bool whole) {
  const auto i = static_cast<std::size_t>(seat);
  const std::string start = prefix(at) + ",\"seat\":" + std::to_string(seat);
  std::string now = playerStateJson(match, seat);
  std::string& known = players_[i];
  if (now != known) {
    if (whole) {
      line(start + ",\"player\":" + now + "}");
    } else {
      const std::size_t shorter = std::min(now.size(), known.size());
      const auto front = static_cast<std::size_t>(std::mismatch(now.begin(), now.begin() + static_cast<std::ptrdiff_t>(shorter), known.begin()).first - now.begin());
      std::size_t end = 0;
      while (end < shorter - front && now[now.size() - 1 - end] == known[known.size() - 1 - end]) ++end;
      JsonWriter w(now.size() - front - end + 64);
      w.beginObject().field("t", at.count()).field("seat", seat);
      w.key("change").beginArray().value(front).value(end).value(std::string_view(now).substr(front, now.size() - front - end));
      w.endArray().endObject();
      line(w.take());
    }
    known = std::move(now);
  }
  std::string shop = shopStateJson(match, seat);
  if (shop == shops_[i]) return;
  line(start + ",\"shop\":" + shop + "}");
  shops_[i] = std::move(shop);
}

std::string ReplayRecorder::finish(const Match& match, const std::string& matchId, std::int64_t endedAt,
                                   const std::vector<std::int64_t>& accounts) {
  json::array standings = standingsJson(match, true);
  for (std::size_t s = 0; s < accounts.size(); ++s) standings[s].as_object()["account"] = accounts[s];
  line(prefix(began_) + ",\"end\":" +
       json::serialize(json::object{{"match", matchId}, {"rounds", match.round()}, {"standings", std::move(standings)}}) + "}");
  pack(true);

  json::array players;
  for (int seat = 0; seat < static_cast<int>(match.players().size()); ++seat) {
    const Player& p = match.player(seat);
    json::object entry{{"seat", seat}, {"name", p.name()}, {"bot", p.isBot()}, {"place", p.place}};
    if (static_cast<std::size_t>(seat) < accounts.size()) entry["account"] = accounts[static_cast<std::size_t>(seat)];
    players.push_back(std::move(entry));
  }
  const std::string header = json::serialize(json::object{{"match", matchId},
                                                          {"ended_at", endedAt},
                                                          {"rounds", match.round()},
                                                          {"length_ms", began_.count()},
                                                          {"players", std::move(players)}});
  std::string file = "WFR1";
  putNumber(file, static_cast<std::uint32_t>(header.size()));
  file += header;
  file += packed_;
  boost::crc_32_type sum;
  sum.process_bytes(file.data(), file.size());
  putNumber(file, sum.checksum());
  return file;
}

}  // namespace wf
