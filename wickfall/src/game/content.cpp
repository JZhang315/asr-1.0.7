#include "game/content.hpp"

#include <cassert>

namespace wf {
namespace {

using enum Trait;

// Columns: id, name, traits, tier, health, attack, armor, resistance, ticks per attack, range, full mana;
// then the ability: kind, name, power by star, shape, side effect. Twelve heroes in every tier, and every
// kin has at least one of each. The numbers are tuned with `wickfall_sim heroes`.
constexpr UnitDef kUnits[] = {
    {0, "Ashpan Porter", {Cinder, Shieldhand, Trait::None}, 1, 640, 43, 28, 10, 24, 1, 80,
     {AbilityKind::Ward, "Bank the Coals", {170, 295, 520}, {.cooldown = 4}}},
    {1, "Soot Urchin", {Cinder, Prowler, Trait::None}, 1, 460, 63, 10, 5, 16, 1, 60,
     {AbilityKind::Leap, "Down the Chimney", {170, 295, 520}, {.cooldown = 3}}},
    {2, "Kiln Augur", {Cinder, Kindler, Breaker}, 2, 620, 52, 11, 10, 24, 3, 55,
     {AbilityKind::Burst, "Open the Flue", {200, 350, 620}, {.radius = 1, .cooldown = 3}}},
    {3, "Flint Tumbler", {Cinder, Cutter, Trait::None}, 3, 570, 69, 20, 5, 15, 1, 60,
     {AbilityKind::Strike, "Spark Roll", {280, 485, 860}, {}, SideEffect{StatusKind::Sunder, 15, 4}}},
    {4, "Salve Stoker", {Cinder, Mender, Trait::None}, 4, 780, 59, 21, 10, 24, 3, 45,
     {AbilityKind::Mend, "Warm Hands", {395, 695, 1230}, {.cooldown = 2}, SideEffect{StatusKind::Haste, 25, 4}}},
    {5, "Slagline Gunner", {Cinder, Longshot, Trait::None}, 5, 650, 80, 20, 0, 18, 4, 70,
     {AbilityKind::Burst, "Molten Volley", {330, 575, 1020}, {.radius = 1, .cooldown = 3}}},
    {6, "Thornpiper", {Moss, Longshot, Trait::None}, 1, 420, 49, 8, 0, 18, 4, 70,
     {AbilityKind::Venom, "Nettle Dart", {180, 320, 565}, {.seconds = 4}, SideEffect{StatusKind::Slow, 20, 4}}},
    {7, "Stump Sentry", {Moss, Shieldhand, Bruiser}, 2, 700, 48, 31, 10, 24, 1, 80,
     {AbilityKind::Daze, "Root Slam", {115, 205, 360}, {.seconds = 1, .cooldown = 6}}},
    {8, "Burr Wrestler", {Moss, Bruiser, Trait::None}, 2, 610, 54, 21, 5, 20, 1, 70,
     {AbilityKind::Drain, "Bear Hug", {135, 235, 415}, {.cooldown = 3}}},
    {9, "Rot Gardener", {Moss, Kindler, Trait::None}, 3, 810, 70, 14, 10, 24, 3, 55,
     {AbilityKind::Venom, "Compost", {410, 715, 1270}, {.seconds = 5}, SideEffect{StatusKind::Weaken, 25, 5}}},
    {10, "Bramble Thief", {Moss, Prowler, Trait::None}, 4, 690, 101, 19, 5, 16, 1, 60,
     {AbilityKind::Leap, "Snag and Tear", {365, 635, 1125}, {.cooldown = 3}, SideEffect{StatusKind::Disarm, 1, 2}}},
    {11, "Lichen Aunt", {Moss, Mender, Trait::None}, 5, 860, 65, 24, 10, 24, 3, 45,
     {AbilityKind::Ward, "Old Growth", {235, 410, 725}, {.radius = 2, .cooldown = 5}, SideEffect{StatusKind::Guard, 20, 5}}},
    {12, "Kelp Surgeon", {Tide, Mender, Trait::None}, 1, 570, 40, 12, 10, 24, 3, 45,
     {AbilityKind::Mend, "Wet Stitches", {200, 350, 620}, {.cooldown = 2}}},
    {13, "Brine Spitter", {Tide, Longshot, Trait::None}, 2, 430, 50, 11, 0, 18, 4, 70,
     {AbilityKind::Strike, "Salt Lance", {220, 385, 680}, {}, SideEffect{StatusKind::Sunder, 20, 4}}},
    {14, "Barnacle Doorman", {Tide, Shieldhand, Trait::None}, 3, 810, 58, 34, 10, 24, 1, 80,
     {AbilityKind::Ward, "Closed for the Night", {180, 315, 555}, {.radius = 1, .cooldown = 5}, SideEffect{StatusKind::Guard, 15, 5}}},
    {15, "Riptide Angler", {Tide, Bruiser, Trait::None}, 3, 730, 66, 24, 5, 20, 1, 70,
     {AbilityKind::Hook, "Long Line", {135, 240, 420}, {.seconds = 1, .cooldown = 6}}},
    {16, "Undertow Cantor", {Tide, Kindler, Breaker}, 4, 680, 60, 17, 10, 24, 3, 55,
     {AbilityKind::Burst, "Ninth Wave", {210, 365, 645}, {.radius = 2, .cooldown = 4}, SideEffect{StatusKind::Slow, 30, 3}}},
    {17, "Eel Fencer", {Tide, Cutter, Trait::None}, 5, 820, 103, 26, 5, 15, 1, 60,
     {AbilityKind::Daze, "Live Current", {255, 445, 790}, {.seconds = 1, .cooldown = 5}}},
    {18, "Spring Duelist", {Brass, Cutter, Trait::None}, 1, 450, 53, 14, 5, 15, 1, 60,
     {AbilityKind::Strike, "Overwound", {170, 300, 535}, {}}},
    {19, "Oilcan Tinker", {Brass, Mender, Trait::None}, 2, 790, 57, 15, 10, 24, 3, 45,
     {AbilityKind::Rally, "Fresh Oil", {0, 0, 0}, {.radius = 2, .cooldown = 5}, SideEffect{StatusKind::Haste, 30, 5}}},
    {20, "Rivet Slinger", {Brass, Longshot, Trait::None}, 3, 510, 61, 14, 0, 18, 4, 70,
     {AbilityKind::Daze, "Pin Down", {150, 260, 465}, {.seconds = 1, .cooldown = 5}}},
    {21, "Boiler Marshal", {Brass, Shieldhand, Trait::None}, 4, 1020, 73, 37, 10, 24, 1, 80,
     {AbilityKind::Quake, "Vent Steam", {245, 435, 765}, {.radius = 1, .cooldown = 4}, SideEffect{StatusKind::Weaken, 25, 4}}},
    {22, "Clockwork Shepherd", {Brass, Caller, Trait::None}, 4, 740, 61, 19, 10, 24, 3, 60,
     {AbilityKind::Summon, "Wind Up the Flock", {105, 105, 105}, {.count = 2, .cooldown = 4, .creature = 60}}},
    {23, "Dynamo Clerk", {Brass, Kindler, Hexer}, 5, 810, 72, 20, 10, 24, 3, 55,
     {AbilityKind::Burst, "Filed in Triplicate", {375, 650, 1155}, {.radius = 1, .cooldown = 4}, SideEffect{StatusKind::Silence, 1, 3}}},
    {24, "Wick Nibbler", {Dusk, Kindler, Hexer}, 1, 530, 43, 8, 10, 24, 3, 55,
     {AbilityKind::Strike, "Snuff", {215, 380, 675}, {}, SideEffect{StatusKind::Silence, 1, 3}}},
    {25, "Moth Ripper", {Dusk, Prowler, Leech}, 2, 540, 75, 13, 5, 16, 1, 60,
     {AbilityKind::Venom, "Dust Cloud", {250, 440, 780}, {.seconds = 3}}},
    {26, "Candle Widow", {Dusk, Mender, Trait::None}, 3, 660, 49, 18, 10, 24, 3, 45,
     {AbilityKind::Mend, "Last Inch of Wax", {300, 525, 930}, {.cooldown = 2}, SideEffect{StatusKind::Might, 30, 4}}},
    {27, "Gloam Fowler", {Dusk, Longshot, Trait::None}, 4, 580, 70, 17, 0, 18, 4, 70,
     {AbilityKind::Execute, "Shot in the Dark", {315, 555, 980}, {.count = 20}}},
    {28, "Shutter Knight", {Dusk, Shieldhand, Trait::None}, 5, 1220, 89, 40, 10, 24, 1, 80,
     {AbilityKind::Daze, "Lights Out", {290, 510, 905}, {.seconds = 2, .cooldown = 6}}},
    {29, "Last Lamplighter", {Dusk, Hexer, Breaker}, 5, 730, 65, 20, 10, 24, 3, 55,
     {AbilityKind::Barrage, "One by One", {260, 450, 800}, {.count = 5, .cooldown = 5}, SideEffect{StatusKind::Expose, 25, 4}}},
    {30, "Kite Runner", {Gale, Longshot, Trait::None}, 1, 350, 41, 8, 0, 18, 4, 70,
     {AbilityKind::Strike, "Cut the String", {160, 280, 495}, {}}},
    {31, "Draft Sprite", {Gale, Mender, Trait::None}, 1, 690, 48, 12, 10, 24, 3, 45,
     {AbilityKind::Rally, "Open Window", {0, 0, 0}, {.radius = 2, .cooldown = 5}, SideEffect{StatusKind::Renew, 22, 5}}},
    {32, "Weathercock", {Gale, Avenger, Trait::None}, 2, 560, 66, 17, 5, 15, 1, 60,
     {AbilityKind::Rally, "Change of Wind", {0, 0, 0}, {.radius = 2, .cooldown = 5}, SideEffect{StatusKind::Might, 20, 5}}},
    {33, "Squall Dancer", {Gale, Cutter, Avenger}, 3, 570, 70, 20, 5, 15, 1, 60,
     {AbilityKind::Quake, "Whirl", {165, 285, 505}, {.radius = 1, .cooldown = 2}}},
    {34, "Gust Courier", {Gale, Prowler, Trait::None}, 4, 690, 100, 19, 5, 16, 1, 60,
     {AbilityKind::Leap, "Special Delivery", {360, 630, 1115}, {.cooldown = 3}, SideEffect{StatusKind::Slow, 30, 3}}},
    {35, "Barometer Queen", {Gale, Kindler, Caller}, 5, 760, 64, 22, 10, 24, 3, 60,
     {AbilityKind::Summon, "Falling Pressure", {90, 90, 90}, {.count = 2, .cooldown = 5, .creature = 61}}},
    {36, "Rattle Drummer", {Bone, Avenger, Trait::None}, 1, 620, 54, 18, 5, 20, 1, 70,
     {AbilityKind::Rally, "Marching Beat", {0, 0, 0}, {.radius = 1, .cooldown = 5}, SideEffect{StatusKind::Haste, 20, 5}}},
    {37, "Grave Digger", {Bone, Caller, Trait::None}, 2, 520, 41, 13, 10, 24, 3, 60,
     {AbilityKind::Summon, "Loose Bones", {95, 95, 95}, {.count = 1, .cooldown = 4, .creature = 62}}},
    {38, "Marrow Knife", {Bone, Cutter, Leech}, 2, 470, 56, 17, 5, 15, 1, 60,
     {AbilityKind::Drain, "Taste of Iron", {130, 225, 400}, {.cooldown = 2}}},
    {39, "Ossuary Keeper", {Bone, Shieldhand, Avenger}, 3, 810, 58, 34, 10, 24, 1, 80,
     {AbilityKind::Ward, "Stacked Shelves", {180, 310, 550}, {.radius = 1, .cooldown = 5}}},
    {40, "Wishbone Witch", {Bone, Breaker, Trait::None}, 4, 790, 70, 17, 10, 24, 3, 55,
     {AbilityKind::Execute, "Make a Wish", {395, 695, 1230}, {.count = 25, .cooldown = 2}}},
    {41, "The Quiet Choir", {Bone, Leech, Trait::None}, 5, 870, 78, 20, 10, 24, 3, 55,
     {AbilityKind::Drain, "Held Note", {370, 650, 1155}, {.cooldown = 3}, SideEffect{StatusKind::Silence, 1, 2}}},
    {42, "Gravel Tosser", {Stone, Bruiser, Trait::None}, 1, 570, 49, 18, 5, 20, 1, 70,
     {AbilityKind::Daze, "Heads Up", {85, 150, 270}, {.seconds = 1, .cooldown = 6}}},
    {43, "Cobble Monk", {Stone, Bruiser, Trait::None}, 2, 640, 56, 21, 5, 20, 1, 70,
     {AbilityKind::Quake, "Stamp", {130, 225, 395}, {.radius = 1, .cooldown = 3}, SideEffect{StatusKind::Disarm, 1, 1}}},
    {44, "Gutter Gargoyle", {Stone, Prowler, Trait::None}, 3, 580, 82, 16, 5, 16, 1, 60,
     {AbilityKind::Leap, "Drop In", {270, 475, 835}, {.cooldown = 4}, SideEffect{StatusKind::Stun, 1, 1}}},
    {45, "Quarry Foreman", {Stone, Breaker, Trait::None}, 3, 650, 56, 14, 10, 24, 3, 55,
     {AbilityKind::Burst, "Fire in the Hole", {235, 415, 735}, {.radius = 1, .cooldown = 4}, SideEffect{StatusKind::Expose, 20, 5}}},
    {46, "Milestone Giant", {Stone, Bruiser, Trait::None}, 4, 830, 77, 27, 5, 20, 1, 70,
     {AbilityKind::Quake, "Right of Way", {210, 370, 660}, {.radius = 1, .cooldown = 5}, SideEffect{StatusKind::Stun, 1, 1}}},
    {47, "Old Foundation", {Stone, Shieldhand, Caller}, 5, 1010, 74, 40, 10, 24, 1, 80,
     {AbilityKind::Summon, "Raise the Wall", {95, 95, 95}, {.count = 2, .cooldown = 5, .creature = 63}}},
    {48, "Sequin Cheat", {Glimmer, Hexer, Trait::None}, 1, 430, 49, 14, 5, 15, 1, 60,
     {AbilityKind::Strike, "Sleight of Hand", {160, 285, 505}, {}, SideEffect{StatusKind::Disarm, 1, 2}}},
    {49, "Mirror Page", {Glimmer, Leech, Trait::None}, 2, 630, 56, 21, 5, 20, 1, 70,
     {AbilityKind::Drain, "Borrowed Face", {140, 245, 430}, {.cooldown = 2}}},
    {50, "Prism Reader", {Glimmer, Kindler, Breaker}, 3, 620, 54, 14, 10, 24, 3, 55,
     {AbilityKind::Chain, "Seven Colours", {190, 335, 595}, {.count = 3, .cooldown = 3}}},
    {51, "Moonlit Barber", {Glimmer, Cutter, Trait::None}, 4, 680, 85, 23, 5, 15, 1, 60,
     {AbilityKind::Execute, "A Little Off the Top", {315, 550, 975}, {.count = 18}}},
    {52, "Tinsel Hunter", {Glimmer, Longshot, Trait::None}, 4, 530, 65, 17, 0, 18, 4, 70,
     {AbilityKind::Barrage, "Glitter Shot", {180, 320, 565}, {.count = 4, .cooldown = 3}}},
    {53, "The Understudy", {Glimmer, Prowler, Cutter}, 5, 790, 117, 22, 5, 16, 1, 60,
     {AbilityKind::Leap, "Centre Stage", {475, 825, 1465}, {.cooldown = 2}}},
    {54, "Cat Herder", {Storm, Caller, Trait::None}, 1, 450, 35, 10, 10, 24, 3, 60,
     {AbilityKind::Summon, "Here Kitty", {95, 95, 95}, {.count = 1, .cooldown = 4, .creature = 64}}},
    {55, "Fuse Lighter", {Storm, Breaker, Trait::None}, 2, 600, 51, 11, 10, 24, 3, 55,
     {AbilityKind::Burst, "Short Circuit", {195, 340, 600}, {.radius = 1, .cooldown = 4}, SideEffect{StatusKind::Expose, 15, 4}}},
    {56, "Thunder Butcher", {Storm, Leech, Trait::None}, 3, 720, 66, 24, 5, 20, 1, 70,
     {AbilityKind::Strike, "Prime Cut", {285, 500, 880}, {}}},
    {57, "Rain Judge", {Storm, Hexer, Trait::None}, 4, 590, 52, 17, 10, 24, 3, 55,
     {AbilityKind::Barrage, "Sentence of Rain", {185, 325, 575}, {.count = 5, .cooldown = 5}, SideEffect{StatusKind::Silence, 1, 2}}},
    {58, "Switchboard Oracle", {Storm, Kindler, Trait::None}, 5, 790, 71, 20, 10, 24, 3, 55,
     {AbilityKind::Chain, "Party Line", {310, 540, 960}, {.count = 5, .cooldown = 4}}},
    {59, "Copper Saint", {Storm, Avenger, Bruiser}, 5, 1000, 95, 30, 5, 20, 1, 70,
     {AbilityKind::Quake, "Lightning Rod", {220, 380, 680}, {.radius = 2, .cooldown = 4}, SideEffect{StatusKind::Weaken, 25, 4}}},

    // Creatures: nobody can buy them. First those that heroes call...
    {60, "Wind-up Ram", {Trait::None, Trait::None, Trait::None}, 0, 520, 56, 20, 10, 20, 1, 100, {}},
    {61, "Whirlwind", {Trait::None, Trait::None, Trait::None}, 0, 620, 78, 10, 40, 16, 1, 100, {}},
    {62, "Bone Pile", {Trait::None, Trait::None, Trait::None}, 0, 430, 44, 10, 0, 20, 1, 100, {}},
    {63, "Wall Stone", {Trait::None, Trait::None, Trait::None}, 0, 1150, 24, 60, 20, 30, 1, 100, {}},
    {64, "Static Cat", {Trait::None, Trait::None, Trait::None}, 0, 330, 38, 5, 0, 16, 1, 100, {}},
    // ...then those that wait in loot rounds.
    {65, "Gutter Rat", {Trait::None, Trait::None, Trait::None}, 0, 260, 26, 0, 0, 20, 1, 100, {}},
    {66, "Lamp Moth", {Trait::None, Trait::None, Trait::None}, 0, 230, 30, 0, 0, 24, 3, 100, {}},
    {67, "Sewer Crab", {Trait::None, Trait::None, Trait::None}, 0, 560, 40, 40, 0, 24, 1, 100, {}},
    {68, "Street Golem", {Trait::None, Trait::None, Trait::None}, 0, 1500, 85, 30, 20, 26, 1, 80,
     {AbilityKind::Quake, "Loose Paving", {130, 230, 400}, {.radius = 1, .cooldown = 5}, SideEffect{StatusKind::Slow, 25, 3}}},
    {69, "Chimney Drake", {Trait::None, Trait::None, Trait::None}, 0, 1700, 115, 20, 30, 24, 3, 70,
     {AbilityKind::Burst, "Hot Draught", {220, 390, 680}, {.radius = 1, .cooldown = 5}}},
    {70, "Fog Beast", {Trait::None, Trait::None, Trait::None}, 0, 2700, 150, 30, 30, 22, 1, 80,
     {AbilityKind::Drain, "Swallow Whole", {380, 670, 1180}, {.cooldown = 4}}},
    {71, "Night Tram", {Trait::None, Trait::None, Trait::None}, 0, 4300, 230, 60, 40, 24, 1, 90,
     {AbilityKind::Quake, "No Stops", {420, 740, 1300}, {.radius = 2, .cooldown = 5}, SideEffect{StatusKind::Stun, 1, 1}}},
};
constexpr int kHeroes = 60;

constexpr TraitDef kTraitDefs[kTraits] = {
    {"Cinder", "Cinder attacks burn for {}% extra damage that ignores armor", {2, 4, 6}, {12, 25, 45}},
    {"Moss", "Moss heroes regrow {}% of maximum health each second", {2, 4, 0}, {2, 5, 0}},
    {"Tide", "Tide heroes enter battle with {}% of their mana", {2, 4, 6}, {25, 45, 70}},
    {"Brass", "Brass heroes gain {} armor", {2, 4, 0}, {20, 50, 0}},
    {"Dusk", "Dusk heroes dodge {}% of attacks", {2, 4, 0}, {15, 30, 0}},
    {"Gale", "Gale heroes attack {}% faster", {2, 4, 0}, {18, 40, 0}},
    {"Bone", "All enemies lose {} armor", {2, 4, 6}, {8, 18, 32}},
    {"Stone", "Everyone in your crew resists {}% of ability damage", {2, 4, 0}, {12, 28, 0}},
    {"Glimmer", "Glimmer attacks make their target {}% weaker for 3 seconds", {2, 4, 0}, {18, 35, 0}},
    {"Storm", "Storm attacks have a {}% chance to deal 80 damage to 2 more enemies", {2, 4, 0}, {25, 50, 0}},
    {"Shieldhand", "Shieldhands enter battle warded for {}% of maximum health", {2, 4, 6}, {15, 30, 50}},
    {"Cutter", "Cutters have a {}% chance to hit for double", {3, 6, 0}, {25, 50, 0}},
    {"Longshot", "Longshots have a {}% chance to shoot twice", {3, 6, 0}, {25, 50, 0}},
    {"Kindler", "Kindler abilities are {}% stronger", {3, 6, 0}, {35, 80, 0}},
    {"Mender", "All healing and wards on your crew are {}% stronger", {2, 4, 0}, {35, 80, 0}},
    {"Prowler", "Prowlers leap to the farthest enemy. They hit {}% harder below half health", {3, 6, 0}, {30, 70, 0}},
    {"Bruiser", "Bruisers have {}% more health", {2, 4, 6}, {15, 30, 50}},
    {"Leech", "Leeches heal for {}% of their attack damage", {2, 4, 0}, {20, 45, 0}},
    {"Caller", "Creatures called by your crew are {}% stronger", {2, 4, 0}, {30, 75, 0}},
    {"Avenger", "Avengers hit {}% harder for every ally that falls", {2, 4, 0}, {10, 22, 0}},
    {"Breaker", "All enemies resist {}% less ability damage", {3, 6, 0}, {18, 40, 0}},
    {"Hexer", "Hexer attacks have a {}% chance to silence for 2 seconds", {2, 4, 0}, {15, 30, 0}},
};

constexpr bool idsMatchIndices() {
  int i = 0;
  for (const auto& u : kUnits)
    if (u.id != i++ || isHero(u) != (u.id < kHeroes)) return false;
  return true;
}
static_assert(idsMatchIndices());
static_assert(kHeroes <= 64, "crews are counted with one bit per hero");

}  // namespace

std::span<const UnitDef> heroes() { return std::span(kUnits).first(kHeroes); }
std::span<const UnitDef> creatures() { return std::span(kUnits).subspan(kHeroes); }

const UnitDef& unitDef(int id) {
  assert(id >= 0 && id < static_cast<int>(std::size(kUnits)));
  return kUnits[id];
}

const TraitDef& traitDef(int index) {
  assert(index >= 0 && index < kTraits);
  return kTraitDefs[index];
}

std::string_view statusName(StatusKind kind) {
  static constexpr std::string_view kNames[kStatusKinds] = {"haste",  "might",  "guard",   "renew",  "slow", "weaken",
                                                            "sunder", "expose", "silence", "disarm", "stun", "venom"};
  return kNames[static_cast<std::size_t>(kind)];
}

std::string_view abilityName(AbilityKind kind) {
  static constexpr std::string_view kNames[] = {"none", "strike",  "burst", "quake", "chain", "barrage", "leap",  "hook",
                                                "drain", "execute", "mend",  "ward",  "daze",  "venom",   "rally", "summon"};
  return kNames[static_cast<std::size_t>(kind)];
}

}  // namespace wf
