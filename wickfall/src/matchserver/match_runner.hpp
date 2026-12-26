#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "matchserver/action_log.hpp"
#include "matchserver/command_validator.hpp"
#include "matchserver/match_timing.hpp"
#include "matchserver/replay_recorder.hpp"
#include "matchserver/replication_manager.hpp"
#include "matchserver/spectator_manager.hpp"
#include "net/usage.hpp"

namespace wf {

struct HostedSeat {
  std::int64_t account;
  std::string name;
  std::string ticket;
};

// Someone connected to a match: a player in their seat, or an outside spectator.
struct Participant {
  int seat = -1;               // for a spectator, the seat to watch first
  std::int64_t spectator = 0;  // account of a spectator; 0 for players
  Origin from{};               // of the connection
  bool plays() const { return spectator == 0; }
};

// Runs one match in real time on the shared worker pool.
//
// Everything that touches the match runs on its strand: one task at a time, in
// order, on whichever worker is free. So a match needs no locks, and thousands of
// them share a few threads. Combat is the exception by design: each battle of a
// round is its own task on the pool, working on copied inputs.
//
// Public methods may be called from any thread.
class MatchRunner : public std::enable_shared_from_this<MatchRunner> {
 public:
  using LinkPtr = ReplicationManager::LinkPtr;
  struct Outcome {
    json::object report;     // for the coordinator
    std::string replay;      // likewise; empty if none was recorded
    // For players who only come back when it is over:
    std::string lastMessage;                                       // the MatchResult
    std::vector<ReplicationManager::NumberedLines> roundResults;  // by seat
  };
  // Called on a worker when the match is over, or with nullopt if it broke down.
  // What there is to see from outside, at any time and from any thread.
  struct Glance {
    int round = 0;  // 0 while waiting for players
    Phase phase = Phase::Preparation;
    int connected = 0;  // people in their seats
    int alive = 0;      // seats still in the match
    int spectators = 0;
  };
  using OnFinished = std::function<void(const std::string& matchId, std::optional<Outcome> outcome)>;

  // `waits` collects how long requests wait until a worker has time for them.
  MatchRunner(asio::thread_pool& workers, std::string id, std::vector<HostedSeat> seats, MatchTiming timing,
              OnFinished onFinished, std::shared_ptr<Stopwatches> waits = nullptr, bool record = false);

  void open();    // start waiting for players
  void cancel();  // called off by the coordinator: disconnect everyone
  // `lastSeq` is the last message a returning player has seen, if they say so.
  void join(Participant who, LinkPtr link, std::optional<std::int64_t> requestId, std::optional<std::int64_t> lastSeq);
  void leave(Participant who, LinkPtr link);
  void expel(std::int64_t account);  // hang up on them; the seat stays empty
  void submit(Participant who, LinkPtr link, Command command, std::optional<std::int64_t> requestId);

  const std::string& id() const { return id_; }
  const std::vector<HostedSeat>& seats() const { return seats_; }
  Glance glance() const;

 private:
  using Step = void (MatchRunner::*)();
  template <class F>
  void onStrand(F task);
  template <class F>
  void guarded(F&& task);

  // All of these run on the strand.
  void begin();
  void publish();  // for glance()
  template <class F>
  void record(F&& write);
  void nextPhase();
  void enterPhase();
  void startCombat();
  void combatInitOver();
  void combatSimulated(std::vector<CombatResult> results);
  void beginCombatIfReady();
  void finish();
  void closeEveryone(const json::object& last);
  void seatPlayer(const Participant& who, const LinkPtr& link, std::optional<std::int64_t> requestId,
                  std::optional<std::int64_t> lastSeq);
  void admitSpectator(const Participant& who, const LinkPtr& link, std::optional<std::int64_t> requestId);
  void readyForExpelled();
  void executePlayer(int seat, const Command& command, std::optional<std::int64_t> requestId);
  void executeAction(int seat, const ActionRequest& request, std::optional<std::int64_t> requestId);
  void executeSpectator(const Participant& who, PlayerLink& link, const Command& command,
                        std::optional<std::int64_t> requestId);
  struct Alarm {
    asio::steady_timer timer;
    std::uint64_t turn = 0;
  };
  void set(Alarm& alarm, milliseconds delay, Step then);
  void setTimer(milliseconds delay, Step then) { set(phaseAlarm_, delay, then); }
  void startTelling();
  void tellMore();
  void scheduleTelling();
  milliseconds phaseLeft() const;
  BattleWindow battleWindow() const;  // for someone who has seen nothing yet
  json::object resultMessage() const;

  const std::string id_;
  const std::vector<HostedSeat> seats_;  // people hold the first seats, bots the rest
  const MatchTiming timing_;
  asio::thread_pool& workers_;
  asio::strand<asio::thread_pool::executor_type> strand_;
  Alarm phaseAlarm_;
  Alarm battleAlarm_;
  int toldUntil_ = 0;  // battle tick up to which everyone has been told
  OnFinished onFinished_;
  const std::shared_ptr<Stopwatches> waits_;
  std::atomic<int> round_{0}, phase_{0}, connected_{0}, alive_{0}, watching_{0};
  std::optional<Match> match_;  // empty until everyone joined or time ran out
  ReplicationManager replication_;
  std::vector<ActionLog> actions_;  // by seat, and so is this:
  std::vector<Origin> seatedFrom_;
  std::vector<bool> expelled_;
  SpectatorManager spectators_;
  std::vector<CombatResult> results_;
  Clock::time_point combatStarted_;
  Clock::time_point phaseBegan_ = Clock::now();
  std::optional<ReplayRecorder> replay_;
  bool simulated_ = false;
  bool introduced_ = false;
  bool stopped_ = false;
};

}  // namespace wf
