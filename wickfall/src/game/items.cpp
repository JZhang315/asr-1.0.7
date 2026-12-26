#include "game/items.hpp"

#include <cassert>

namespace wf {
namespace {

using enum ItemKind;
using enum When;
using enum Effect;

// The texts repeat the numbers; ItemTexts in tests/items_test.cpp compares them.
constexpr ItemDef kItems[] = {
    // Tier 1: one plain advantage
    {0, "Whetstone", Offense, 1, "+20% attack", {.attack = 20}},
    {1, "Loose Gears", Offense, 1, "+15% attack speed", {.haste = 15}},
    {2, "Lucky Penny", Offense, 1, "18% chance to hit for double", {.crit = 18}},
    {3, "Tin Lid", Defense, 1, "+22 armor", {.armor = 22}},
    {4, "Wool Cloak", Defense, 1, "+30% resistance to abilities", {.resist = 30}},
    {5, "Hot Brick", Defense, 1, "+190 health", {.hp = 190}},
    {6, "Thistle Tea", Defense, 1, "Regrows 2% of maximum health each second", {.regrow = 2}},
    {7, "Spare Fuse", Support, 1, "+3 mana each second", {.flow = 3}},
    {8, "Paper Charm", Support, 1, "Abilities are 30% stronger", {.power = 30}},
    {9, "Small Change", Crew, 1, "+1 oil after every round", {}, {}, {}, {.oil = 1}},

    // Tier 2
    {10, "Garden Shears", Offense, 2, "+20% attack and 20% chance to hit for double", {.attack = 20, .crit = 20}},
    {11, "Nettle Whip", Offense, 2, "Attacks poison for 35 damage a second, for 3 seconds", {}, {},
     {.when = Hits, .effect = Inflict, .power = 35, .status = StatusKind::Venom, .seconds = 3}},
    {12, "Long Barrel", Offense, 2, "+35% attack and +1 range", {.attack = 35, .reach = 1}},
    {13, "Cold Tongs", Defense, 2, "+100 health. Attackers become 15% slower for 2 seconds", {.hp = 100}, {},
     {.when = Struck, .effect = Inflict, .power = 15, .status = StatusKind::Slow, .seconds = 2}},
    {14, "Barbed Vest", Defense, 2, "+15 armor. Attackers take 25 damage", {.armor = 15}, {},
     {.when = Struck, .effect = Harm, .power = 25}},
    {15, "Second Lunch", Defense, 2, "+360 health", {.hp = 360}},
    {16, "Candle Crown", Support, 2, "Everyone in your crew has +10% attack", {}, {.attack = 10}},
    {17, "Damp Blanket", Support, 2, "Everyone in your crew has +20% resistance", {}, {.resist = 20}},
    {18, "Warm Broth", Support, 2, "At the start, a ward of 160 for allies within 1 cell", {}, {},
     {.when = BattleStarts, .effect = Shield, .power = 160, .radius = 1}},
    {19, "Extra Shelf", Crew, 2, "Choose from 1 more item after loot rounds", {}, {}, {}, {.choices = 1}},

    // Tier 3: things begin to happen
    {20, "Red Thread", Offense, 3, "Heals for 45% of attack damage", {.leech = 45}},
    {21, "Acid Flask", Offense, 3, "+15% attack. Attacks take 25 armor away for 4 seconds", {.attack = 15}, {},
     {.when = Hits, .effect = Inflict, .power = 25, .status = StatusKind::Sunder, .seconds = 4}},
    {22, "Bottled Storm", Offense, 3, "30% of attacks also deal 90 damage to 3 enemies nearby", {}, {},
     {.when = Hits, .effect = Arc, .chance = 30, .power = 90, .count = 3}},
    {23, "Splitting Maul", Offense, 3, "Attacks deal 60% of their damage to everyone next to the target", {}, {},
     {.when = Hits, .effect = Splash, .power = 60}},
    {24, "Smoke Pellets", Defense, 3, "Dodges 25% of attacks", {.dodge = 25}},
    {25, "Door Chain", Defense, 3, "Enters battle with a ward of 30% of maximum health", {.ward = 30}},
    {26, "Alley Shortcut", Offense, 3, "+50% attack. Leaps to the farthest enemy when the battle starts", {.attack = 50}, {},
     {.when = BattleStarts, .effect = Leap}},
    {27, "Book of Debts", Support, 3, "+6 mana each second", {.flow = 6}},
    {28, "Night Whistle", Support, 3, "+150 health. Below half health: allies within 2 cells attack 40% faster for 5 seconds", {.hp = 150}, {},
     {.when = Wounded, .effect = Gift, .power = 40, .radius = 2, .status = StatusKind::Haste, .seconds = 5}},
    {29, "Savings Jar", Crew, 3, "Interest can reach 2 oil more", {}, {}, {}, {.interest = 2}},

    // Tier 4
    {30, "Overwound Heart", Offense, 4, "+50% attack speed", {.haste = 50}},
    {31, "Hush Money", Offense, 4, "+45% attack. 25% of attacks silence for 3 seconds", {.attack = 45}, {},
     {.when = Hits, .effect = Inflict, .chance = 25, .power = 1, .status = StatusKind::Silence, .seconds = 3}},
    {32, "Bell Hammer", Offense, 4, "+35% attack. 25% of attacks stun for 1 second", {.attack = 35}, {},
     {.when = Hits, .effect = Inflict, .chance = 25, .power = 1, .status = StatusKind::Stun, .seconds = 1}},
    {33, "Walking Fortress", Defense, 4, "+330 health and +28 armor", {.hp = 330, .armor = 28}},
    {34, "Mirror Coat", Defense, 4, "+340 health and +40% resistance", {.hp = 340, .resist = 40}},
    {35, "Hearthstone Plate", Defense, 4, "+250 health. Enemies within 1 cell take 32 damage every second", {.hp = 250}, {},
     {.when = EverySecond, .effect = Harm, .power = 32, .radius = 1}},
    {36, "Choir Candle", Support, 4, "Abilities are 15% stronger. After casting, heals allies within 2 cells by 230", {.power = 15}, {},
     {.when = Casts, .effect = Effect::Mend, .power = 230, .radius = 2}},
    {37, "Grease Trap", Support, 4, "+450 health. Enemies within 2 cells are 30% slower", {.hp = 450}, {},
     {.when = EverySecond, .effect = Inflict, .power = 30, .radius = 2, .status = StatusKind::Slow, .seconds = 2}},
    {38, "Marching Orders", Support, 4, "Everyone in your crew attacks 7% faster", {}, {.haste = 7}},
    {39, "Quartermaster's Seal", Crew, 4, "Everyone in your crew has 12% more health", {}, {.vigor = 12}},

    // Tier 5: enough to build a crew around
    {40, "Great Cleaver", Offense, 5, "+80% attack. Attacks deal 60% of their damage to everyone next to the target", {.attack = 80}, {},
     {.when = Hits, .effect = Splash, .power = 60}},
    {41, "Thunderhead", Offense, 5, "+30% attack. 40% of attacks also deal 140 damage to 4 enemies nearby", {.attack = 30}, {},
     {.when = Hits, .effect = Arc, .chance = 40, .power = 140, .count = 4}},
    {42, "Night Key", Offense, 5, "+45% attack, dodges 30% of attacks, 30% chance to hit for double", {.attack = 45, .dodge = 30, .crit = 30}},
    {43, "Everburning Heart", Defense, 5, "+600 health. Regrows 3% of maximum health each second", {.hp = 600, .regrow = 3}},
    {44, "Spare Life", Defense, 5, "The first time it would fall, it stands up again with 90% of its health", {}, {},
     {.when = Falls, .effect = Revive, .power = 90}},
    {45, "Last Word", Defense, 5, "+150 health. Below half health: stuns enemies within 3 cells for 2 seconds", {.hp = 150}, {},
     {.when = Wounded, .effect = Inflict, .power = 1, .radius = 3, .status = StatusKind::Stun, .seconds = 2}},
    {46, "Crown of Wicks", Support, 5, "Abilities are 110% stronger. +8 mana each second", {.power = 110, .flow = 8}},
    {47, "Endless Decanter", Support, 5, "Abilities are 70% stronger. After casting, regains 80% of its mana and needs no pause", {.power = 70}, {},
     {.when = Casts, .effect = Refill, .power = 80}},
    {48, "Conductor's Baton", Support, 5, "Everyone in your crew has +10% attack and attacks 9% faster", {}, {.attack = 10, .haste = 9}},
    {49, "City Charter", Crew, 5, "Room for 1 more hero on the board", {}, {}, {}, {.places = 1}},
};

constexpr bool idsMatchIndices() {
  int i = 0;
  for (const auto& item : kItems)
    if (item.id != i++) return false;
  return true;
}
static_assert(idsMatchIndices());

}  // namespace

std::span<const ItemDef> items() { return kItems; }

const ItemDef& itemDef(int id) {
  assert(id >= 0 && id < static_cast<int>(std::size(kItems)));
  return kItems[id];
}

std::string_view itemKindName(ItemKind kind) {
  static constexpr std::string_view kNames[] = {"offense", "defense", "support", "crew"};
  return kNames[static_cast<std::size_t>(kind)];
}

}  // namespace wf
