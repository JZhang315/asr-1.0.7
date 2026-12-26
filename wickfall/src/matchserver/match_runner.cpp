#include "matchserver/match_runner.hpp"

#include <algorithm>
#include <atomic>
#include <ctime>
#include <random>
#include <stdexcept>

#include "matchserver/game_json.hpp"
#include "net/messages.hpp"

namespace wf {
namespace {

std::uint64_t unpredictableSeed() {  // so nobody can work out upcoming shops
  std::random_device device;
  return (static_cast<std::uint64_t>(device()) << 32) ^ device();
}

void sendOff(const MatchRunner::LinkPtr& replaced, std::string_view code = "joined_elsewhere") {
  if (!replaced) return;
  replaced->send(errorMessage(code));
  replaced->closeAfterFlush();
}

void reply(PlayerLink& link, std::optional<std::int64_t> requestId, json::object body) {
  if (!body.contains("msg")) body["msg"] = wire::Ok;
  if (requestId) body["id"] = *requestId;
  link.send(body);
}

}  // namespace

MatchRunner::MatchRunner(asio::thread_pool& workers, std::string id, std::vector<HostedSeat> seats,
                         MatchTiming timing, OnFinished onFinished, std::shared_ptr<Stopwatches> waits, bool record)
    : id_(std::move(id)),
      seats_(std::move(seats)),
      timing_(timing),
      workers_(workers),
      strand_(asio::make_strand(workers.get_executor())),
      phaseAlarm_{asio::steady_timer(strand_)},
      battleAlarm_{asio::steady_timer(strand_)},
      onFinished_(std::move(onFinished)),
      waits_(std::move(waits)),
      replication_(seats_.size()),
      actions_(seats_.size()),
      seatedFrom_(seats_.size()),
      expelled_(seats_.size()) {
  if (record) replay_.emplace();
}

// A fault in one match must not take down the others in this process.
template <class F>
void MatchRunner::guarded(F&& task) {
  if (stopped_) return;
  try {
    task();
    replication_.flush();
    spectators_.flush();
  } catch (const std::exception& e) {
    logLine("match " + id_ + " failed: " + e.what());
    stopped_ = true;
    phaseAlarm_.timer.cancel();
    battleAlarm_.timer.cancel();
    closeEveryone({{"msg", wire::MatchCancelled}, {"match", id_}});
    onFinished_(id_, std::nullopt);
  }
}

template <class F>
void MatchRunner::onStrand(F task) {
  asio::post(strand_, [self = shared_from_this(), task = std::move(task)]() mutable { self->guarded(task); });
}

void MatchRunner::set(Alarm& alarm, milliseconds delay, Step then) {
  // Rescheduling cannot recall a wait that has already completed and is sitting
  // in the queue, so each one checks that it is still the current one.
  alarm.timer.expires_after(delay);
  alarm.timer.async_wait([self = shared_from_this(), &alarm, then, turn = ++alarm.turn](boost::system::error_code ec) {
    if (!ec && turn == alarm.turn) self->guarded([&] { ((*self).*then)(); });
  });
}

milliseconds MatchRunner::phaseLeft() const {
  return std::max(std::chrono::duration_cast<milliseconds>(phaseAlarm_.timer.expiry() - Clock::now()), milliseconds(0));
}

BattleWindow MatchRunner::battleWindow() const {
  if (timing_.playback <= 0) return {};
  // In battle time, so scaled like the playback.
  const std::chrono::duration<double, std::milli> real = Clock::now() - combatStarted_;
  return {milliseconds(static_cast<long>(real.count() / timing_.playback)), 0, toldUntil_};
}

// ---------------------------------------------------------------- players

void MatchRunner::open() {
  onStrand([this] { setTimer(timing_.join, &MatchRunner::begin); });
}

void MatchRunner::cancel() {
  onStrand([this] {
    stopped_ = true;
    phaseAlarm_.timer.cancel();
    battleAlarm_.timer.cancel();
    closeEveryone({{"msg", wire::MatchCancelled}, {"match", id_}});
  });
}

void MatchRunner::closeEveryone(const json::object& last) {
  replication_.finish(last);
  spectators_.finish(last);
}

void MatchRunner::join(Participant who, LinkPtr link, std::optional<std::int64_t> requestId,
                       std::optional<std::int64_t> lastSeq) {
  asio::post(strand_, [self = shared_from_this(), who, link = std::move(link), requestId, lastSeq] {
    if (self->stopped_) {  // over a moment ago: they get the result on their next try
      reply(*link, requestId, errorMessage("match_over"));
      return link->closeAfterFlush();
    }
    self->guarded([&] {
      if (who.plays())
        self->seatPlayer(who, link, requestId, lastSeq);
      else
        self->admitSpectator(who, link, requestId);
    });
  });
}

void MatchRunner::seatPlayer(const Participant& who, const LinkPtr& link, std::optional<std::int64_t> requestId,
                             std::optional<std::int64_t> lastSeq) {
  const int seat = who.seat;
  Origin& seatedFrom = seatedFrom_[static_cast<std::size_t>(seat)];
  if (who.from.isOlderThan(seatedFrom)) {
    reply(*link, requestId, errorMessage("superseded"));
    return link->closeAfterFlush();
  }
  seatedFrom = who.from;
  sendOff(replication_.attach(seat, link));
  replication_.reply(seat, requestId,
                     {{"match", id_}, {"seat", seat}, {"last_n", actions_[static_cast<std::size_t>(seat)].last()}});
  if (match_) {  // resuming: the state is complete, plus whatever is on right now
    replication_.everything(*match_, seat, phaseLeft());
    replication_.missedResults(*match_, seat, lastSeq);
    replication_.battle(*match_, seat, seat, battleWindow());
    spectators_.showPlayer(*match_, seat, battleWindow(), replication_);
  } else if (replication_.everyoneConnected()) {
    begin();
  }
  publish();
}

void MatchRunner::admitSpectator(const Participant& who, const LinkPtr& link, std::optional<std::int64_t> requestId) {
  sendOff(spectators_.join(who.spectator, link, who.seat));
  reply(*link, requestId, {{"match", id_}, {"watching", who.seat}});
  if (match_) spectators_.showSpectator(*match_, who.spectator, phaseLeft(), battleWindow());
  publish();
}

void MatchRunner::leave(Participant who, LinkPtr link) {
  onStrand([this, who, link = std::move(link)] {
    if (who.plays())
      replication_.detach(who.seat, link);
    else
      spectators_.leave(who.spectator, link);
    publish();
  });
}

void MatchRunner::expel(std::int64_t account) {
  onStrand([this, account] {
    for (std::size_t seat = 0; seat < seats_.size(); ++seat)
      if (seats_[seat].account == account) {
        sendOff(replication_.attach(static_cast<int>(seat), nullptr), "banned");
        expelled_[seat] = true;
      }
    sendOff(spectators_.expel(account), "banned");
    readyForExpelled();
    publish();
  });
}

// They will not come back, so nobody has to wait for them.
void MatchRunner::readyForExpelled() {
  if (!match_ || match_->phase() != Phase::Preparation || std::find(expelled_.begin(), expelled_.end(), true) == expelled_.end()) return;
  for (std::size_t seat = 0; seat < expelled_.size(); ++seat)
    if (expelled_[seat]) match_->act(static_cast<int>(seat), Action{.type = ActionType::Ready, .slot = 0, .uid = 0, .to = {}, .on = true, .item = 0, .meant = -1});
  if (match_->humansReady()) setTimer(milliseconds(0), &MatchRunner::nextPhase);
}

void MatchRunner::submit(Participant who, LinkPtr link, Command command, std::optional<std::int64_t> requestId) {
  onStrand([this, who, link = std::move(link), command = std::move(command), requestId, asked = Clock::now()] {
    if (waits_) waits_->add(Clock::now() - asked);
    // Ignore connections that a newer one has replaced.
    if (who.plays() ? !replication_.isCurrent(who.seat, link) : !spectators_.isCurrent(who.spectator, link)) return;
    if (!match_) return reply(*link, requestId, errorMessage("not_started"));
    if (who.plays())
      executePlayer(who.seat, command, requestId);
    else
      executeSpectator(who, *link, command, requestId);
  });
}

void MatchRunner::executePlayer(int seat, const Command& command, std::optional<std::int64_t> requestId) {
  if (std::holds_alternative<StateRequest>(command)) {
    replication_.everything(*match_, seat, phaseLeft());
    return replication_.reply(seat, requestId, {});
  }
  if (const auto* scout = std::get_if<ScoutRequest>(&command))
    return replication_.reply(seat, requestId, crewJson(*match_, scout->seat));
  if (const auto* watch = std::get_if<WatchRequest>(&command)) {
    if (watch->seat == seat) return replication_.replyError(seat, requestId, "bad_request");
    if (watch->seat && match_->player(*watch->seat).place != 0)
      return replication_.replyError(seat, requestId, "eliminated");
    spectators_.watch(seat, watch->seat);
    spectators_.showPlayer(*match_, seat, battleWindow(), replication_);
    return replication_.reply(seat, requestId, {});
  }

  executeAction(seat, std::get<ActionRequest>(command), requestId);
}

void MatchRunner::executeAction(int seat, const ActionRequest& request, std::optional<std::int64_t> requestId) {
  ActionLog& log = actions_[static_cast<std::size_t>(seat)];
  const Action& action = request.action;
  std::string_view code;
  if (const auto before = request.number > 0 ? log.outcome(request.number) : std::nullopt) {
    if (before->empty()) return replication_.reply(seat, requestId, {});
    return replication_.replyError(seat, requestId, *before);
  }
  // Meant for a round that is over, but held up on its way: slot 2 of the shop is
  // something else by now.
  if (request.round > 0 && request.round != match_->round())
    code = "too_late";
  else if (const Err err = match_->act(seat, action); err != Err::None)
    code = errCode(err);
  if (request.number > 0) log.record(request.number, code);
  if (!code.empty()) return replication_.replyError(seat, requestId, code);
  // The new state goes first: when a client sees `ok`, its view is up to date.
  replication_.changes(*match_, seat);
  replication_.reply(seat, requestId, {});
  record([&](ReplayRecorder& r, milliseconds passed) { r.player(*match_, seat, passed); });
  if (action.type == ActionType::Ready && match_->phase() == Phase::Preparation && match_->humansReady())
    setTimer(milliseconds(0), &MatchRunner::nextPhase);
}

void MatchRunner::executeSpectator(const Participant& who, PlayerLink& link, const Command& command,
                                   std::optional<std::int64_t> requestId) {
  if (const auto* scout = std::get_if<ScoutRequest>(&command))
    return reply(link, requestId, crewJson(*match_, scout->seat));
  if (const auto* watch = std::get_if<WatchRequest>(&command); watch != nullptr && watch->seat) {
    if (match_->player(*watch->seat).place != 0) return reply(link, requestId, errorMessage("eliminated"));
    spectators_.turnTo(who.spectator, *watch->seat);
  } else if (!std::holds_alternative<StateRequest>(command)) {
    return reply(link, requestId, errorMessage("spectating"));  // look, do not touch
  }
  spectators_.showSpectator(*match_, who.spectator, phaseLeft(), battleWindow());
  reply(link, requestId, {});
}

// ---------------------------------------------------------------- state machine

void MatchRunner::begin() {
  std::vector<SeatConfig> config;
  for (const auto& s : seats_) config.push_back({s.name, false});
  for (int n = 1; config.size() < kSeats; ++n) config.push_back({"Bot " + std::to_string(n), true});
  match_.emplace(std::move(config), unpredictableSeed());
  enterPhase();
}

void MatchRunner::nextPhase() {
  match_->advance();
  enterPhase();
}

void MatchRunner::publish() {
  connected_ = replication_.connected();
  watching_ = spectators_.connected();
  if (!match_) return;
  round_ = match_->round();
  phase_ = static_cast<int>(match_->phase());
  alive_ = static_cast<int>(std::count_if(match_->players().begin(), match_->players().end(), [](const Player& p) { return p.place == 0; }));
}

MatchRunner::Glance MatchRunner::glance() const { return {round_, static_cast<Phase>(phase_.load()), connected_, alive_, watching_}; }

// The match matters more than its recording: if that fails, there is none.
template <class F>
void MatchRunner::record(F&& write) {
  if (!replay_) return;
  const bool scaled = match_->phase() == Phase::Combat && timing_.playback > 0;
  const std::chrono::duration<double, std::milli> passed = (Clock::now() - phaseBegan_) / (scaled ? timing_.playback : 1);
  try {
    write(*replay_, milliseconds(static_cast<long>(passed.count())));
  } catch (const std::exception& e) {
    logLine("match " + id_ + ": no replay: " + e.what(), Level::Warning);
    replay_.reset();
  }
}

void MatchRunner::enterPhase() {
  publish();
  record([&](ReplayRecorder& r, milliseconds passed) { r.phase(*match_, passed); });
  phaseBegan_ = Clock::now();
  const milliseconds length = phaseLength(*match_, timing_);
  switch (match_->phase()) {
    case Phase::CombatInit:
      setTimer(length, &MatchRunner::combatInitOver);
      startCombat();
      break;
    case Phase::Combat:
      startTelling();
      [[fallthrough]];
    case Phase::Preparation:
    case Phase::Settlement:
      setTimer(length, &MatchRunner::nextPhase);
      readyForExpelled();
      break;
    case Phase::Finished:
      return finish();
  }
  for (int seat = 0; seat < replication_.people(); ++seat) {
    replication_.phase(*match_, seat, phaseLeft());
    replication_.battle(*match_, seat, seat, battleWindow());
    replication_.roundResult(*match_, seat);
  }
  spectators_.update(*match_, phaseLeft(), battleWindow(), replication_);
}

// ---------------------------------------------------------------- telling the battles

void MatchRunner::startTelling() {
  combatStarted_ = Clock::now();
  const auto ticks = [](milliseconds d) { return static_cast<int>(d.count() * kTicksPerSecond / 1000); };
  const bool atOnce = timing_.battleChunk <= milliseconds(0) || timing_.playback <= 0 || !match_->humansAlive();
  toldUntil_ = atOnce ? BattleWindow::kWholeBattle : ticks(timing_.battleChunk + timing_.battleLead);
  scheduleTelling();
}

void MatchRunner::scheduleTelling() {
  if (match_->longestBattleTicks() <= toldUntil_) return;  // all told
  // Counted from the start of combat, so that delays do not add up.
  const milliseconds told(static_cast<long>(toldUntil_) * 1000 / kTicksPerSecond);
  const std::chrono::duration<double, std::milli> due = (told - timing_.battleLead) * timing_.playback;
  const auto at = combatStarted_ + std::chrono::duration_cast<Clock::duration>(due);
  set(battleAlarm_, std::max(milliseconds(0), std::chrono::duration_cast<milliseconds>(at - Clock::now())),
      &MatchRunner::tellMore);
}

void MatchRunner::tellMore() {
  if (match_->phase() != Phase::Combat) return;
  BattleWindow window = battleWindow();
  window.from = toldUntil_;
  toldUntil_ += std::max(1, static_cast<int>(timing_.battleChunk.count() * kTicksPerSecond / 1000));
  window.until = toldUntil_;
  for (int seat = 0; seat < replication_.people(); ++seat) replication_.battleEvents(*match_, seat, seat, window);
  spectators_.continueBattles(*match_, window, replication_);
  scheduleTelling();
}

// Fan the round's battles out over the pool while opponents are introduced. The
// strand is free meanwhile, so players can keep shopping.
void MatchRunner::startCombat() {
  struct Batch {
    std::vector<CombatSetup> setups;
    std::vector<CombatResult> results;
    std::atomic<std::size_t> left;
    std::atomic<bool> failed = false;
  };
  simulated_ = introduced_ = false;
  auto batch = std::make_shared<Batch>();
  batch->setups = match_->combatSetups();
  batch->results.resize(batch->setups.size());
  batch->left = batch->setups.size();
  for (std::size_t i = 0; i < batch->setups.size(); ++i)
    asio::post(workers_, [self = shared_from_this(), batch, i] {
      try {
        batch->results[i] = batch->setups[i].run();
      } catch (const std::exception&) {  // must not get out: it would end the whole process
        batch->failed = true;
      }
      if (batch->left.fetch_sub(1) == 1)  // last one in
        self->onStrand([runner = self.get(), batch] {
          if (batch->failed) throw std::runtime_error("a battle could not be simulated");
          runner->combatSimulated(std::move(batch->results));
        });
    });
}

void MatchRunner::combatSimulated(std::vector<CombatResult> results) {
  results_ = std::move(results);
  simulated_ = true;
  beginCombatIfReady();
}

void MatchRunner::combatInitOver() {
  introduced_ = true;
  beginCombatIfReady();
}

void MatchRunner::beginCombatIfReady() {
  if (!simulated_ || !introduced_) return;
  match_->completeCombat(std::move(results_));
  enterPhase();
}

void MatchRunner::finish() {
  for (int seat = 0; seat < replication_.people(); ++seat) replication_.phase(*match_, seat, milliseconds(0));
  json::array standings = standingsJson(*match_, true);
  for (std::size_t s = 0; s < seats_.size(); ++s) standings[s].as_object()["account"] = seats_[s].account;
  const json::object result{
      {"msg", wire::MatchResult}, {"match", id_}, {"rounds", match_->round()}, {"standings", std::move(standings)}};
  closeEveryone(result);
  stopped_ = true;
  Outcome outcome{resultMessage(), {}, LineConn::toLine(result), {}};
  std::vector<std::int64_t> accounts;
  for (const auto& s : seats_) accounts.push_back(s.account);
  record([&](ReplayRecorder& r, milliseconds) { outcome.replay = r.finish(*match_, id_, std::time(nullptr), accounts); });
  for (int seat = 0; seat < replication_.people(); ++seat) outcome.roundResults.push_back(replication_.roundResults(seat));
  onFinished_(id_, std::move(outcome));
}

// For the coordinator, which only needs to know who came where.
json::object MatchRunner::resultMessage() const {
  json::array standings = standingsJson(*match_, false);
  for (std::size_t s = 0; s < seats_.size(); ++s) standings[s].as_object()["account"] = seats_[s].account;
  return {{"op", "result"}, {"match", id_}, {"rounds", match_->round()}, {"standings", std::move(standings)}};
}

}  // namespace wf
