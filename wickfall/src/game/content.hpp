#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace wf {

inline constexpr int kTicksPerSecond = 20;
inline constexpr int kTiers = 5;
inline constexpr int kMaxStar = 3;

// What a hero is and what it does. Everyone has two or three; enough different heroes
// sharing one make it active. See traitDef.
enum class Trait : std::uint8_t {
  // Kin
  Cinder, Moss, Tide, Brass, Dusk, Gale, Bone, Stone, Glimmer, Storm,
  // Trade
  Shieldhand, Cutter, Longshot, Kindler, Mender, Prowler, Bruiser, Leech, Caller, Avenger, Breaker, Hexer,
  None
};
inline constexpr int kTraits = static_cast<int>(Trait::None);
constexpr int traitIndex(Trait t) { return static_cast<int>(t); }

// Timed effects on a fighter. A fighter has at most one of each kind.
enum class StatusKind : std::uint8_t {
  // Buffs
  Haste,  // attacks faster, percent
  Might,  // attacks harder, percent
  Guard,  // extra armor
  Renew,  // heals every second
  // Debuffs
  Slow,     // attacks slower, percent
  Weaken,   // attacks softer, percent
  Sunder,   // less armor
  Expose,   // less resistance to abilities
  Silence,  // cannot cast
  Disarm,   // cannot attack
  Stun,     // cannot do anything
  Venom,    // damage every second
};
inline constexpr std::size_t kStatusKinds = 12;
constexpr bool isBuff(StatusKind k) { return k <= StatusKind::Renew; }

enum class AbilityKind : std::uint8_t {
  None,
  Strike,   // damage the current target
  Burst,    // damage every enemy within radius of the target
  Quake,    // damage every enemy within radius of the caster
  Chain,    // damage the target, then jump to `count` more enemies nearby
  Barrage,  // damage `count` random enemies, wherever they are
  Leap,     // jump to the most wounded enemy and damage it
  Hook,     // pull the farthest enemy close, damage and stun it
  Drain,    // damage the target and heal for as much
  Execute,  // damage the target; if less than `count` percent of its health is left, it falls
  Mend,     // heal the most wounded ally
  Ward,     // shield every ally within radius of the caster
  Daze,     // damage and stun the target
  Venom,    // damage over time on the target
  Rally,    // only the side effect, on every ally within radius of the caster
  Summon,   // call up to `count` creatures to fight along
};

// A status an ability leaves on everyone it touches.
struct SideEffect {
  StatusKind kind;
  int strength;
  int seconds;
};

struct Shape {
  int radius = 0;
  int count = 0;
  int seconds = 0;
  int cooldown = 0;   // seconds between casts, however much mana there is
  int creature = -1;  // Summon: which
};

struct Ability {
  AbilityKind kind = AbilityKind::None;
  std::string_view name{};
  std::array<int, kMaxStar> power{};  // by star
  Shape shape{};
  std::optional<SideEffect> side = std::nullopt;
};

struct UnitDef {
  int id;
  std::string_view name;
  std::array<Trait, 3> traits;
  int tier;  // 1-5, also the cost in oil; 0 for creatures, which nobody can buy
  int hp;
  int attack;
  int armor;   // against attacks
  int resist;  // against abilities, percent
  int attackTicks;
  int range;
  int manaMax;
  Ability ability;
};

struct TraitDef {
  std::string_view name;
  std::string_view effect;    // "{}" stands for the value at the active level
  std::array<int, 3> needs;   // different heroes for level 1, 2 and 3; 0 if there is no such level
  std::array<int, 3> value;
};

std::span<const UnitDef> heroes();     // what shops sell; ids from 0
std::span<const UnitDef> creatures();  // summoned, or met in loot rounds; ids continue
const UnitDef& unitDef(int id);        // either
constexpr bool isHero(const UnitDef& u) { return u.tier > 0; }
const TraitDef& traitDef(int index);
std::string_view statusName(StatusKind kind);
std::string_view abilityName(AbilityKind kind);
constexpr bool hasTrait(const UnitDef& u, Trait t) { return u.traits[0] == t || u.traits[1] == t || u.traits[2] == t; }

// HP and attack multiplier in percent.
constexpr int starPercent(int star) { return star == 1 ? 100 : star == 2 ? 180 : 320; }
// Number of single copies merged into a unit of this star.
constexpr int starCopies(int star) { return star == 1 ? 1 : star == 2 ? 3 : 9; }

}  // namespace wf
