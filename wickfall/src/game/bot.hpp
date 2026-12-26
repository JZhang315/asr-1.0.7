#pragma once

namespace wf {

class Match;

// Play one prep phase for a bot seat. Bots use the same Match::act interface as
// remote players and look only at their own state.
void botTurn(Match& match, int seat);

}  // namespace wf
