#pragma once
#include <array>
#include <string>
#include <vector>

#include "game/match.hpp"
#include "matchserver/match_timing.hpp"

namespace wf {

// Writes down a whole match so that it can be watched again: every phase, what each player
// had and did, every battle. Not how it came about, but what there was to see, together with
// the catalog of that day. So it can be watched even after the rules have changed.
//
// The file: "WFR1", the length of the header (4 bytes, little-endian), the header as JSON,
// one JSON object per line, compressed (raw deflate), and the CRC-32 of all that. See
// docs/replays.md.
class ReplayRecorder {
 public:
  ReplayRecorder();
  // Keep up with the match. `elapsed` is how long the phase that is ending, or going on, has
  // lasted. Nothing is written about a player whose state is still the same.
  void phase(const Match& match, milliseconds elapsed);
  void player(const Match& match, int seat, milliseconds elapsed);

  // The finished file. `accounts` are those of the first seats; bots have none.
  std::string finish(const Match& match, const std::string& matchId, std::int64_t endedAt,
                     const std::vector<std::int64_t>& accounts);

 private:
  void line(std::string_view text);
  void battleLine(const Match& match, const Battle& battle);
  void playerLine(const Match& match, int seat, milliseconds at, bool whole);
  void pack(bool last);
  milliseconds within(milliseconds elapsed) const;  // the current phase

  std::string pending_;  // not compressed yet
  std::string packed_;
  milliseconds began_{0};   // the current phase, in the time of the replay
  milliseconds length_{0};  // of the current phase, if that is known in advance
  Phase phase_ = Phase::Finished;
  bool started_ = false;
  std::array<std::string, kSeats> players_;  // as last written
  std::array<std::string, kSeats> shops_;
};

}  // namespace wf
