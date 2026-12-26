#pragma once
#include <cstdint>

#include "game/content.hpp"

namespace wf {

// What traits and items add to a fighter. Everything adds up.
struct Stats {
  int hp = 0;
  int vigor = 0;    // more health, percent
  int attack = 0;   // harder attacks, percent
  int haste = 0;    // faster attacks, percent
  int armor = 0;
  int resist = 0;
  int dodge = 0;    // chance to avoid an attack, percent
  int crit = 0;     // chance to hit for double
  int twice = 0;    // chance to attack a second time at once
  int burn = 0;     // extra attack damage that ignores armor, percent
  int hunt = 0;     // harder attacks against anyone below half health, percent
  int leech = 0;    // heals for this share of attack damage
  int regrow = 0;   // percent of maximum health each second
  int power = 0;    // stronger abilities, percent
  int mana = 0;     // to begin with, percent
  int flow = 0;     // mana each second
  int reach = 0;    // range
  int rage = 0;     // harder attacks for every ally that falls, percent
  int calling = 0;  // stronger creatures, percent
  int ward = 0;     // to begin with, percent of maximum health

  constexpr Stats& operator+=(const Stats& o) {
    hp += o.hp, vigor += o.vigor, attack += o.attack, haste += o.haste, armor += o.armor, resist += o.resist;
    dodge += o.dodge, crit += o.crit, twice += o.twice, burn += o.burn, hunt += o.hunt, leech += o.leech;
    regrow += o.regrow, power += o.power, mana += o.mana, flow += o.flow, reach += o.reach, rage += o.rage;
    calling += o.calling, ward += o.ward;
    return *this;
  }
  bool operator==(const Stats&) const = default;
};

// Something that happens by itself when something else does.
enum class When : std::uint8_t {
  Never,
  BattleStarts,
  Hits,         // the bearer's attack lands
  Struck,       // an attack lands on the bearer
  Casts,        // the bearer has used its ability
  Wounded,      // the bearer drops below half of its health; once per battle
  EverySecond,
  Falls,        // the bearer would fall; once per battle
};
enum class Effect : std::uint8_t {
  Inflict,  // `status` on the other one; for EverySecond and Wounded, on every enemy within radius
  Gift,     // `status` on every ally within radius, the bearer included
  Harm,     // `power` damage to the other one; for EverySecond and Wounded, to every enemy within radius
  Arc,      // `power` damage to `count` enemies near the other one
  Splash,   // `power` percent of the attack's damage to every enemy next to the other one
  Mend,     // heals every ally within radius by `power`
  Shield,   // a ward of `power` for every ally within radius
  Refill,   // `power` percent of full mana, and the ability can be used again at once
  Leap,     // jumps to the farthest enemy
  Revive,   // stands up again with `power` percent of its health
};
struct Proc {
  When when = When::Never;
  Effect effect = Effect::Inflict;
  int chance = 100;
  int power = 0;
  int radius = 0;
  int count = 0;
  StatusKind status = StatusKind::Slow;
  int seconds = 0;
  int cooldown = 0;  // seconds
};

}  // namespace wf
