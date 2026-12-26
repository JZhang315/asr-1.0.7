#pragma once
#include "game/match.hpp"
#include "net/json_fields.hpp"

namespace wf {

struct MatchTiming {
  milliseconds join{15000};  // wait this long for everyone before starting
  milliseconds preparation{30000};
  milliseconds combatInit{2000};  // time to see who the opponent is
  milliseconds settlement{4000};
  // Battles are simulated in one go but told in pieces of this length, in battle
  // time, each sent `battleLead` before it is needed. So nobody can know how a
  // battle ends while they can still shop. 0 tells everything at the start.
  milliseconds battleChunk{3000};
  milliseconds battleLead{1000};
  double playback = 1.0;  // scales the combat phase; 0 skips it (tests)
};

// How long the current phase lasts. Once only bots are left nobody needs to watch,
// so the rest runs straight through to the standings.
inline milliseconds phaseLength(const Match& match, const MatchTiming& timing) {
  if (!match.humansAlive()) return milliseconds(0);
  switch (match.phase()) {
    case Phase::Preparation: return timing.preparation;
    case Phase::CombatInit: return timing.combatInit;
    case Phase::Combat:
      return milliseconds(static_cast<long>(match.longestBattleTicks() * (1000.0 / kTicksPerSecond) * timing.playback));
    case Phase::Settlement: return timing.settlement;
    case Phase::Finished: break;
  }
  return milliseconds(0);
}

}  // namespace wf
