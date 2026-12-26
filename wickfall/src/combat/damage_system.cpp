#include "combat/damage_system.hpp"

#include <algorithm>

#include "combat/triggers.hpp"

namespace wf {
namespace {

constexpr int kManaPerAttack = 10;
constexpr int kMaxManaPerHit = 10;
// From this tick the lanterns gutter: everyone loses a growing share of max
// health each second. By the 13th step it exceeds 100%, so battles always end.
constexpr int kGutterTick = 30 * kTicksPerSecond;
constexpr int kGutterStepPercent = 8;

int supported(const BattleState& b, int target, int amount) {
  return percentOf(amount, b.supportPower[static_cast<std::size_t>(b.at(target).side)]);
}

bool reviveWithItem(BattleState& b, int i) {
  Fighter& f = b.at(i);
  const Proc& p = f.procs.back();
  if (p.when != When::Falls || f.revived) return false;
  f.revived = true;
  f.hp = std::max(1, percentOf(f.maxHp, p.power));
  f.ward = 0;
  f.venom = {};
  f.statuses = {};
  f.waiting = false;
  f.nextAct = b.tick + kTicksPerSecond;  // it takes a moment to get up
  b.emit(EventType::Item, i, i, f.item);
  b.emit(EventType::Revive, -1, i, f.hp);
  return true;
}

}  // namespace

void strike(BattleState& b, int attacker, int target) {
  Fighter& f = b.at(attacker);
  f.mana = std::min(f.def->manaMax, f.mana + kManaPerAttack);
  if (b.rng.percent(b.at(target).mods.dodge)) {
    b.emit(EventType::Attack, attacker, target, 0);
    return;
  }
  const bool crit = b.rng.percent(f.mods.crit);
  int swing = f.attackNow(b.turnsOf(attacker)) * (crit ? 2 : 1);
  if (b.at(target).hp * 2 < b.at(target).maxHp) swing += percentOf(swing, f.mods.hunt);
  const int damage =
      std::max(1, swing * 100 / (100 + b.at(target).armorNow(b.turnsOf(target))) + percentOf(swing, f.mods.burn));
  hurt(b, attacker, target, damage, EventType::Attack, crit);
  if (f.mods.leech > 0) heal(b, attacker, attacker, percentOf(damage, f.mods.leech));
  trigger(b, attacker, When::Hits, target, damage);
  if (b.at(target).standing()) trigger(b, target, When::Struck, attacker, damage);
}

void scorch(BattleState& b, int source, int target, int power) {
  const int damage = percentOf(power, 100 - b.at(target).resistNow(b.turnsOf(target)));
  hurt(b, source, target, std::max(1, damage), EventType::Damage);
}

void hurt(BattleState& b, int source, int target, int amount, EventType type, bool crit) {
  Fighter& t = b.at(target);
  b.emit(type, source, target, amount, crit);
  const int absorbed = std::min(t.ward, amount);
  t.ward -= absorbed;
  t.hp -= amount - absorbed;
  if (t.hp <= 0) b.someoneDown = true;
  t.mana = std::min(t.def->manaMax, t.mana + std::min(kMaxManaPerHit, amount * 50 / t.maxHp));
  if (!t.wounded && t.hp > 0 && t.hp * 2 < t.maxHp) {
    t.wounded = true;
    trigger(b, target, When::Wounded);
  }
}

void heal(BattleState& b, int source, int target, int amount) {
  Fighter& t = b.at(target);
  if (!t.standing()) return;
  amount = std::min(supported(b, target, amount), t.maxHp - t.hp);
  if (amount <= 0) return;
  t.hp += amount;
  b.emit(EventType::Heal, source, target, amount);
}

void addWard(BattleState& b, int source, int target, int amount) {
  amount = supported(b, target, amount);
  b.at(target).ward += amount;
  b.emit(EventType::Ward, source, target, amount);
}

void applyOngoingEffects(BattleState& b) {
  const int gutterStep = b.tick >= kGutterTick ? (b.tick - kGutterTick) / kTicksPerSecond + 1 : 0;
  for (int i = 0; i < b.count(); ++i) {
    Fighter& f = b.at(i);
    if (!f.alive) continue;
    if (f.venom.secondsLeft > 0) {
      --f.venom.secondsLeft;
      hurt(b, f.venom.source, i, f.venom.perSecond, EventType::Damage);
    }
    if (f.mods.regrow > 0) heal(b, i, i, percentOf(f.maxHp, f.mods.regrow));
    if (const int renew = f.strengthOf(StatusKind::Renew, b.turnsOf(i)); renew > 0) heal(b, i, i, renew);
    if (f.mods.flow > 0) {
      f.mana = std::min(f.def->manaMax, f.mana + f.mods.flow);
      b.stirred = true;
    }
    if (f.standing()) trigger(b, i, When::EverySecond);
    if (gutterStep > 0) {
      const int loss = percentOf(f.maxHp, gutterStep * kGutterStepPercent);
      f.hp -= loss;  // the dark ignores wards
      if (f.hp <= 0) b.someoneDown = true;
      b.emit(EventType::Damage, -1, i, loss);
    }
  }
}

void removeFallen(BattleState& b) {
  if (!b.someoneDown) return;
  b.someoneDown = false;
  std::array<int, 2> mourned{};
  for (int i = 0; i < b.count(); ++i) {
    Fighter& f = b.at(i);
    if (!f.alive || f.hp > 0 || reviveWithItem(b, i)) continue;
    f.alive = false;
    --b.aliveCount[static_cast<std::size_t>(f.side)];
    if (!f.creature) ++mourned[static_cast<std::size_t>(f.side)];
    b.grid.clear(f.cell);
    b.emit(EventType::Death, -1, i, 0);
  }
  for (Fighter& f : b.fighters)
    if (f.alive) f.fury += f.mods.rage * mourned[static_cast<std::size_t>(f.side)];
}

}  // namespace wf
