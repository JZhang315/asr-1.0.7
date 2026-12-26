#include "offline/offline_match.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "matchserver/game_json.hpp"
#include "net/messages.hpp"

namespace wf {
namespace {

std::vector<SeatConfig> seatsFor(std::string playerName) {
  std::vector<SeatConfig> seats{{std::move(playerName), false}};
  for (int n = 1; seats.size() < kSeats; ++n) seats.push_back({"Bot " + std::to_string(n), true});
  return seats;
}

}  // namespace

OfflineMatch::OfflineMatch(std::string playerName, std::uint64_t seed, MatchTiming timing)
    : timing_(timing), match_(seatsFor(std::move(playerName)), seed) {}

const std::string* OfflineMatch::receive() {
  if (outbox_.empty()) return nullptr;
  current_ = std::move(outbox_.front());
  outbox_.pop_front();
  return &current_;
}

void OfflineMatch::pushLines(std::string lines) {
  for (std::size_t start = 0, end; start < lines.size(); start = end) {
    end = lines.find('\n', start) + 1;
    outbox_.push_back(lines.substr(start, end - start));
  }
}

void OfflineMatch::send(std::string_view request) {
  boost::system::error_code ec;
  const json::value parsed = json::parse(request, ec);
  const json::object* m = ec ? nullptr : parsed.if_object();
  if (m == nullptr) return out({{"msg", wire::Error}, {"code", "bad_json"}});

  json::object reply;
  std::string_view error;
  const std::string type = getString(*m, "msg", 32).value_or("");
  const bool joins = type == wire::JoinMatch;
  bool ready = false;
  if (type == wire::CatalogRequest) {
    reply = catalogIfNew(catalogJson(), *m);
  } else if (joins) {  // no ticket needed
    reply = {{"match", "offline"}, {"seat", kPlayer}};
  } else if (type != wire::Ping) {
    const auto command = parseCommand(type, *m);
    if (const auto* malformed = std::get_if<std::string_view>(&command)) {
      error = *malformed;
    } else if (!joined_) {
      error = "not_started";
    } else {
      error = execute(std::get<Command>(command), reply);
      const auto* act = std::get_if<ActionRequest>(&std::get<Command>(command));
      ready = act != nullptr && act->action.type == ActionType::Ready;
    }
  }
  if (!error.empty()) reply = {{"code", error}};
  reply["msg"] = error.empty() ? wire::Ok : wire::Error;
  if (const auto id = getInt(*m, "id")) reply["id"] = *id;
  out(reply);

  if (joins && !joined_) {
    joined_ = true;
    enterPhase();
  } else if (ready && match_.phase() == Phase::Preparation && match_.humansReady()) {
    phaseLength_ -= left_;    // it has lasted only until now
    left_ = milliseconds(0);  // takes effect with the next advance()
  }
}

std::string_view OfflineMatch::execute(const Command& command, json::object& reply) {
  if (const auto* scout = std::get_if<ScoutRequest>(&command)) {
    reply = crewJson(match_, scout->seat);
    return {};
  }
  if (const auto* watch = std::get_if<WatchRequest>(&command)) {
    if (watch->seat == kPlayer) return "bad_request";
    if (watch->seat && match_.player(*watch->seat).place != 0) return "eliminated";
    watching_ = watch->seat;
    showWatched();
    return {};
  }
  if (const auto* request = std::get_if<ActionRequest>(&command))  // nothing gets lost in here, so its number does not matter
    if (const Err err = match_.act(kPlayer, request->action); err != Err::None) return errCode(err);
  recorder_.player(match_, kPlayer, phaseLength_ - left_);
  pushLines(std::holds_alternative<StateRequest>(command) ? feed_.everything(match_, kPlayer, left_)
                                                          : feed_.changes(match_, kPlayer));
  return {};
}

void OfflineMatch::showWatched() {
  if (watching_ && inBattle(match_, *watching_))
    push(combatStartJson(match_, *watching_, {.elapsed = phaseLength_ - left_}));
}

void OfflineMatch::advance(milliseconds elapsed) {
  if (!joined_) return;
  while (match_.phase() != Phase::Finished) {
    left_ -= std::min(elapsed, left_);
    if (left_ > milliseconds(0)) return;
    match_.advance();
    enterPhase();
    if (match_.humansAlive()) return;
  }
}

void OfflineMatch::enterPhase() {
  recorder_.phase(match_, phaseLength_ - left_);
  phaseLength_ = left_ = phaseLength(match_, timing_);
  if (watching_ && match_.phase() == Phase::Preparation) watching_ = match_.nextToWatch(*watching_, kPlayer);
  pushLines(feed_.phase(match_, kPlayer, left_));
  if (inBattle(match_, kPlayer)) push(combatStartJson(match_, kPlayer, {}));
  showWatched();
  for (const auto& s : match_.settlements())
    if (s.seat == kPlayer) push(json::serialize(roundResultJson(s)));
  if (match_.phase() != Phase::Finished) return;
  const std::int64_t now = std::time(nullptr);
  // Offline there are no match numbers, but recordings need to be told apart: when, and how it went.
  std::uint64_t id = static_cast<std::uint64_t>(now) << 24;
  for (const Player& p : match_.players()) id = id * 31 + static_cast<std::uint64_t>(p.health() + 100 * p.place);
  char name[17];
  std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(id));
  replay_ = recorder_.finish(match_, name, now, {});
  push(json::serialize(json::object{{"msg", wire::MatchResult},
                                      {"match", "offline"},
                                      {"rounds", match_.round()},
                                      {"standings", standingsJson(match_, true)}}));
}

}  // namespace wf
