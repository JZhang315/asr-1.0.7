# Bots

Play for empty seats, on the server and in offline matches.

| | |
| --- | --- |
| Files | `src/game/bot.hpp`, `bot.cpp` |
| Runs on | The match's strand, at the start of each preparation |
| Used by | `Match::beginPreparation` |
| Tests | `Match.BotMatchesRunToCompletion` in `tests/match_test.cpp` |

`botTurn(match, seat)` plays a whole preparation at once. Bots use `Match::act` like everyone else, with
the same prices and limits, and look only at their own state. They do not scout and do not cheat.

## What a bot does

1. **Buy** what it wants from the shop: units it already has, anything while its crew is small, and dear
   units that fit its traits. If the bench is full, it sells the least useful unit first.
2. **Use a free reroll,** if there is one.
3. **Buy experience,** as long as enough oil is left, up to a level that rises with the rounds.
4. **Reroll and buy again,** up to ten times, as long as enough oil is left.
5. **Arrange the board:** the best units on it, short range in front, the rest behind, from the middle
   outwards.
6. **Choose and hand out items:** the one of the highest tier; the best ones to the most valuable heroes they suit.

"Enough" is 3 oil per round, at most 32: the amount with the highest interest. With less than 30 health
it saves nothing.

How useful a unit is depends on its tier, its star and how many units of its traits the bot owns.

## Good to know

- The coordinator does not know about bots. The match server fills the seats when a match begins.
- They are called "Bot 1", "Bot 2" and so on, and are marked with `bot: true`.
- They have no effect on rating, and playing against bots alone pays half.
- When no human is left, the bots play the rest at once.

## Changing it

- **Difficulty:** change how much they save, or let them take a random offer now and then. Use the match's
  random numbers for that, or matches can no longer be repeated from their seed.
- **Taking over from players who leave** is not done today: their crew keeps fighting, but buys nothing. To
  add it, mark the seat as a bot after some time in the match runner, and undo it on return.
- `./build/wickfall_sim` plays bots only, so its numbers change with them.
