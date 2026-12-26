#include "matchserver/replication_manager.hpp"

#include <algorithm>

#include "matchserver/game_json.hpp"
#include "net/messages.hpp"

namespace wf {

ReplicationManager::LinkPtr ReplicationManager::attach(int seat, LinkPtr link) { return std::exchange(at(seat).link, std::move(link)); }

void ReplicationManager::detach(int seat, const LinkPtr& link) {
  if (at(seat).link == link) at(seat).link.reset();  // the seat stays theirs; they can rejoin
}

bool ReplicationManager::everyoneConnected() const {
  return std::all_of(seats_.begin(), seats_.end(), [](const Seat& s) { return s.link != nullptr; });
}

int ReplicationManager::connected() const {
  return static_cast<int>(std::count_if(seats_.begin(), seats_.end(), [](const Seat& s) { return s.link != nullptr; }));
}

void ReplicationManager::push(Seat& seat, std::string object) {
  if (seat.link) seat.link->sendLine(seat.feed.numbered(std::move(object)));
}

void ReplicationManager::reply(int seat, std::optional<std::int64_t> requestId, json::object body) {
  if (!at(seat).link) return;
  if (!body.contains("msg")) body["msg"] = wire::Ok;
  if (requestId) body["id"] = *requestId;
  at(seat).link->send(body);
}

void ReplicationManager::replyError(int seat, std::optional<std::int64_t> requestId, std::string_view code) {
  reply(seat, requestId, errorMessage(code));
}

void ReplicationManager::phase(const Match& match, int seat, milliseconds phaseLeft) {
  Seat& s = at(seat);
  if (s.link) s.link->sendLine(s.feed.phase(match, seat, phaseLeft));
}

void ReplicationManager::changes(const Match& match, int seat) {
  Seat& s = at(seat);
  if (s.link) s.link->sendLine(s.feed.changes(match, seat));
}

void ReplicationManager::everything(const Match& match, int seat, milliseconds phaseLeft) {
  Seat& s = at(seat);
  if (s.link) s.link->sendLine(s.feed.everything(match, seat, phaseLeft));
}

void ReplicationManager::battle(const Match& match, int seat, int of, const BattleWindow& window) {
  if (at(seat).link && inBattle(match, of)) push(at(seat), combatStartJson(match, of, window));
}

void ReplicationManager::battleEvents(const Match& match, int seat, int of, const BattleWindow& window) {
  if (at(seat).link && battleContinues(match, of, window)) push(at(seat), combatEventJson(match, of, window));
}

void ReplicationManager::roundResult(const Match& match, int seat) {
  Seat& s = at(seat);
  for (const Settlement& settlement : match.settlements()) {
    if (settlement.seat != seat) continue;
    std::string line = s.feed.numbered(json::serialize(roundResultJson(settlement)));  // takes a number even if unseen
    s.results.push_back({s.feed.seq(), settlement});
    if (s.link) s.link->sendLine(std::move(line));
  }
}

void ReplicationManager::missedResults(const Match& match, int seat, std::optional<std::int64_t> lastSeq) {
  Seat& s = at(seat);
  if (!lastSeq && match.phase() == Phase::Settlement && !s.results.empty()) lastSeq = s.results.back().first - 1;
  if (!lastSeq || !s.link) return;
  for (auto& [seq, settlement] : s.results) {
    if (seq <= *lastSeq) continue;
    push(s, json::serialize(roundResultJson(settlement)));
    seq = s.feed.seq();
  }
}

ReplicationManager::NumberedLines ReplicationManager::roundResults(int seat) const {
  NumberedLines lines;
  for (const auto& [seq, settlement] : seats_[static_cast<std::size_t>(seat)].results) {
    json::object message = roundResultJson(settlement);
    message["seq"] = seq;
    lines.push_back({seq, LineConn::toLine(message)});
  }
  return lines;
}

void ReplicationManager::flush() {
  for (auto& seat : seats_)
    if (seat.link) seat.link->flush();
}

void ReplicationManager::finish(const json::object& last) {
  for (auto& seat : seats_) {
    if (!seat.link) continue;
    push(seat, json::serialize(last));
    seat.link->closeAfterFlush();
    seat.link.reset();
  }
}

}  // namespace wf
