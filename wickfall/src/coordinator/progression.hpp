#pragma once

namespace wf {

// Account progression: what a finished match is worth outside of it. Separate from
// rating, which measures skill and can go down; this only ever goes up.

struct AccountLevel {
  int level;   // from 1
  int xp;      // into this level
  int needed;  // for the next one
};
AccountLevel accountLevel(int totalXp);

struct Reward {
  int xp;
  int wax;  // the account's currency, including level-up gifts
  int levelsGained;
};
// `people` counts human players: beating only bots pays half.
Reward rewardFor(int place, int people, int totalXpBefore);

}  // namespace wf
