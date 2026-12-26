# Heroes and items

Everything there is, as the game describes it. All names, designs and numbers are original. How it
works inside, and how to change it, is in the guides to
[content](modules/match-server/content.md) and [items](modules/match-server/item-system.md).

- [Traits](#traits): 22
- [Heroes](#heroes): 60, twelve in every tier
- [Creatures](#creatures)
- [Items](#items): 50, ten in every tier

This list is written by hand from the tables in `src/game`; `tests/docs.py` fails if a hero, item,
trait or number is missing or differs.

## Traits

Enough **different** heroes with the same trait on the board make it active, and more of them make it
stronger. Copies of one hero count once.

| Trait | Heroes needed | Effect | Heroes there are |
| --- | --- | --- | --- |
| Cinder | 2 / 4 / 6 | Cinder attacks burn for 12 / 25 / 45% extra damage that ignores armor | 6 |
| Moss | 2 / 4 | Moss heroes regrow 2 / 5% of maximum health each second | 6 |
| Tide | 2 / 4 / 6 | Tide heroes enter battle with 25 / 45 / 70% of their mana | 6 |
| Brass | 2 / 4 | Brass heroes gain 20 / 50 armor | 6 |
| Dusk | 2 / 4 | Dusk heroes dodge 15 / 30% of attacks | 6 |
| Gale | 2 / 4 | Gale heroes attack 18 / 40% faster | 6 |
| Bone | 2 / 4 / 6 | All enemies lose 8 / 18 / 32 armor | 6 |
| Stone | 2 / 4 | Everyone in your crew resists 12 / 28% of ability damage | 6 |
| Glimmer | 2 / 4 | Glimmer attacks make their target 18 / 35% weaker for 3 seconds | 6 |
| Storm | 2 / 4 | Storm attacks have a 25 / 50% chance to deal 80 damage to 2 more enemies | 6 |
| Shieldhand | 2 / 4 / 6 | Shieldhands enter battle warded for 15 / 30 / 50% of maximum health | 7 |
| Cutter | 3 / 6 | Cutters have a 25 / 50% chance to hit for double | 7 |
| Longshot | 3 / 6 | Longshots have a 25 / 50% chance to shoot twice | 7 |
| Kindler | 3 / 6 | Kindler abilities are 35 / 80% stronger | 8 |
| Mender | 2 / 4 | All healing and wards on your crew are 35 / 80% stronger | 6 |
| Prowler | 3 / 6 | Prowlers leap to the farthest enemy. They hit 30 / 70% harder below half health | 6 |
| Bruiser | 2 / 4 / 6 | Bruisers have 15 / 30 / 50% more health | 7 |
| Leech | 2 / 4 | Leeches heal for 20 / 45% of their attack damage | 5 |
| Caller | 2 / 4 | Creatures called by your crew are 30 / 75% stronger | 5 |
| Avenger | 2 / 4 | Avengers hit 10 / 22% harder for every ally that falls | 5 |
| Breaker | 3 / 6 | All enemies resist 18 / 40% less ability damage | 7 |
| Hexer | 2 / 4 | Hexer attacks have a 15 / 30% chance to silence for 2 seconds | 5 |

Prowlers leap at the start of every battle, even alone.

## Heroes

The tier is also the price in oil. A hero with two stars has 180% of the health and attack and about
175% of the ability's strength; with three stars, 320% and about 310%. Damage by abilities is reduced by
the target's resistance.

### Tier 1

| Hero | Traits | Ability | With one star |
| --- | --- | --- | --- |
| Ashpan Porter | Cinder, Shieldhand | Bank the Coals | Shields itself for 170. |
| Cat Herder | Storm, Caller | Here Kitty | Calls Static Cat, at 95% strength. |
| Draft Sprite | Gale, Mender | Open Window | Inspires allies within 2. They heal by 22 a second for 5 s. |
| Gravel Tosser | Stone, Bruiser | Heads Up | Stuns its target for 1 s and deals 85 damage. |
| Kelp Surgeon | Tide, Mender | Wet Stitches | Heals the most wounded ally by 200. |
| Kite Runner | Gale, Longshot | Cut the String | Deals 160 damage to its target. |
| Rattle Drummer | Bone, Avenger | Marching Beat | Inspires allies within 1. They attack 20% faster for 5 s. |
| Sequin Cheat | Glimmer, Hexer | Sleight of Hand | Deals 160 damage to its target. They cannot attack for 2 s. |
| Soot Urchin | Cinder, Prowler | Down the Chimney | Leaps to the most wounded enemy and deals 170 damage. |
| Spring Duelist | Brass, Cutter | Overwound | Deals 170 damage to its target. |
| Thornpiper | Moss, Longshot | Nettle Dart | Poisons its target for 180 damage over 4 s. They attack 20% slower for 4 s. |
| Wick Nibbler | Dusk, Kindler, Hexer | Snuff | Deals 215 damage to its target. They cannot cast for 3 s. |

### Tier 2

| Hero | Traits | Ability | With one star |
| --- | --- | --- | --- |
| Brine Spitter | Tide, Longshot | Salt Lance | Deals 220 damage to its target. They lose 20 armor for 4 s. |
| Burr Wrestler | Moss, Bruiser | Bear Hug | Deals 135 damage to its target and heals for as much. |
| Cobble Monk | Stone, Bruiser | Stamp | Deals 130 damage to all enemies within 1. They cannot attack for 1 s. |
| Fuse Lighter | Storm, Breaker | Short Circuit | Deals 195 damage to all enemies within 1 of its target. They resist 15% less ability damage for 4 s. |
| Grave Digger | Bone, Caller | Loose Bones | Calls Bone Pile, at 95% strength. |
| Kiln Augur | Cinder, Kindler, Breaker | Open the Flue | Deals 200 damage to all enemies within 1 of its target. |
| Marrow Knife | Bone, Cutter, Leech | Taste of Iron | Deals 130 damage to its target and heals for as much. |
| Mirror Page | Glimmer, Leech | Borrowed Face | Deals 140 damage to its target and heals for as much. |
| Moth Ripper | Dusk, Prowler, Leech | Dust Cloud | Poisons its target for 250 damage over 3 s. |
| Oilcan Tinker | Brass, Mender | Fresh Oil | Inspires allies within 2. They attack 30% faster for 5 s. |
| Stump Sentry | Moss, Shieldhand, Bruiser | Root Slam | Stuns its target for 1 s and deals 115 damage. |
| Weathercock | Gale, Avenger | Change of Wind | Inspires allies within 2. They hit 20% harder for 5 s. |

### Tier 3

| Hero | Traits | Ability | With one star |
| --- | --- | --- | --- |
| Barnacle Doorman | Tide, Shieldhand | Closed for the Night | Shields allies within 1 for 180. They gain 15 armor for 5 s. |
| Candle Widow | Dusk, Mender | Last Inch of Wax | Heals the most wounded ally by 300. They hit 30% harder for 4 s. |
| Flint Tumbler | Cinder, Cutter | Spark Roll | Deals 280 damage to its target. They lose 15 armor for 4 s. |
| Gutter Gargoyle | Stone, Prowler | Drop In | Leaps to the most wounded enemy and deals 270 damage. They are stunned for 1 s. |
| Ossuary Keeper | Bone, Shieldhand, Avenger | Stacked Shelves | Shields allies within 1 for 180. |
| Prism Reader | Glimmer, Kindler, Breaker | Seven Colours | Deals 190 damage, and a little less to 3 more enemies in turn. |
| Quarry Foreman | Stone, Breaker | Fire in the Hole | Deals 235 damage to all enemies within 1 of its target. They resist 20% less ability damage for 5 s. |
| Riptide Angler | Tide, Bruiser | Long Line | Pulls the farthest enemy close, deals 135 damage and stuns for 1 s. |
| Rivet Slinger | Brass, Longshot | Pin Down | Stuns its target for 1 s and deals 150 damage. |
| Rot Gardener | Moss, Kindler | Compost | Poisons its target for 410 damage over 5 s. They hit 25% softer for 5 s. |
| Squall Dancer | Gale, Cutter, Avenger | Whirl | Deals 165 damage to all enemies within 1. |
| Thunder Butcher | Storm, Leech | Prime Cut | Deals 285 damage to its target. |

### Tier 4

| Hero | Traits | Ability | With one star |
| --- | --- | --- | --- |
| Boiler Marshal | Brass, Shieldhand | Vent Steam | Deals 245 damage to all enemies within 1. They hit 25% softer for 4 s. |
| Bramble Thief | Moss, Prowler | Snag and Tear | Leaps to the most wounded enemy and deals 365 damage. They cannot attack for 2 s. |
| Clockwork Shepherd | Brass, Caller | Wind Up the Flock | Calls up to 2 of Wind-up Ram, at 105% strength. |
| Gloam Fowler | Dusk, Longshot | Shot in the Dark | Deals 315 damage to its target, and finishes it below 20% health. |
| Gust Courier | Gale, Prowler | Special Delivery | Leaps to the most wounded enemy and deals 360 damage. They attack 30% slower for 3 s. |
| Milestone Giant | Stone, Bruiser | Right of Way | Deals 210 damage to all enemies within 1. They are stunned for 1 s. |
| Moonlit Barber | Glimmer, Cutter | A Little Off the Top | Deals 315 damage to its target, and finishes it below 18% health. |
| Rain Judge | Storm, Hexer | Sentence of Rain | Deals 185 damage to 5 random enemies. They cannot cast for 2 s. |
| Salve Stoker | Cinder, Mender | Warm Hands | Heals the most wounded ally by 395. They attack 25% faster for 4 s. |
| Tinsel Hunter | Glimmer, Longshot | Glitter Shot | Deals 180 damage to 4 random enemies. |
| Undertow Cantor | Tide, Kindler, Breaker | Ninth Wave | Deals 210 damage to all enemies within 2 of its target. They attack 30% slower for 3 s. |
| Wishbone Witch | Bone, Breaker | Make a Wish | Deals 395 damage to its target, and finishes it below 25% health. |

### Tier 5

| Hero | Traits | Ability | With one star |
| --- | --- | --- | --- |
| Barometer Queen | Gale, Kindler, Caller | Falling Pressure | Calls up to 2 of Whirlwind, at 90% strength. |
| Copper Saint | Storm, Avenger, Bruiser | Lightning Rod | Deals 220 damage to all enemies within 2. They hit 25% softer for 4 s. |
| Dynamo Clerk | Brass, Kindler, Hexer | Filed in Triplicate | Deals 375 damage to all enemies within 1 of its target. They cannot cast for 3 s. |
| Eel Fencer | Tide, Cutter | Live Current | Stuns its target for 1 s and deals 255 damage. |
| Last Lamplighter | Dusk, Hexer, Breaker | One by One | Deals 260 damage to 5 random enemies. They resist 25% less ability damage for 4 s. |
| Lichen Aunt | Moss, Mender | Old Growth | Shields allies within 2 for 235. They gain 20 armor for 5 s. |
| Old Foundation | Stone, Shieldhand, Caller | Raise the Wall | Calls up to 2 of Wall Stone, at 95% strength. |
| Shutter Knight | Dusk, Shieldhand | Lights Out | Stuns its target for 2 s and deals 290 damage. |
| Slagline Gunner | Cinder, Longshot | Molten Volley | Deals 330 damage to all enemies within 1 of its target. |
| Switchboard Oracle | Storm, Kindler | Party Line | Deals 310 damage, and a little less to 5 more enemies in turn. |
| The Quiet Choir | Bone, Leech | Held Note | Deals 370 damage to its target and heals for as much. They cannot cast for 2 s. |
| The Understudy | Glimmer, Prowler, Cutter | Centre Stage | Leaps to the most wounded enemy and deals 475 damage. |

## Creatures

Nobody can buy these. The first five are called by heroes, the others wait in
[loot rounds](modules/match-server/item-system.md#loot-rounds).

| Creature | Health | Attack | Ability |
| --- | --- | --- | --- |
| Wind-up Ram | 520 | 56 |  |
| Whirlwind | 620 | 78 |  |
| Bone Pile | 430 | 44 |  |
| Wall Stone | 1150 | 24 |  |
| Static Cat | 330 | 38 |  |
| Gutter Rat | 260 | 26 |  |
| Lamp Moth | 230 | 30 |  |
| Sewer Crab | 560 | 40 |  |
| Street Golem | 1500 | 85 | Loose Paving: Deals 130 damage to all enemies within 1. They attack 25% slower for 3 s. |
| Chimney Drake | 1700 | 115 | Hot Draught: Deals 220 damage to all enemies within 1 of its target. |
| Fog Beast | 2700 | 150 | Swallow Whole: Deals 380 damage to its target and heals for as much. |
| Night Tram | 4300 | 230 | No Stops: Deals 420 damage to all enemies within 2. They are stunned for 1 s. |

## Items

A hero can wear one item. **Crew** items work for everyone as long as you own them.

### Tier 1 items

| Item | Kind | Effect |
| --- | --- | --- |
| Whetstone | Offense | +20% attack |
| Loose Gears | Offense | +15% attack speed |
| Lucky Penny | Offense | 18% chance to hit for double |
| Tin Lid | Defense | +22 armor |
| Wool Cloak | Defense | +30% resistance to abilities |
| Hot Brick | Defense | +190 health |
| Thistle Tea | Defense | Regrows 2% of maximum health each second |
| Spare Fuse | Support | +3 mana each second |
| Paper Charm | Support | Abilities are 30% stronger |
| Small Change | Crew | +1 oil after every round |

### Tier 2 items

| Item | Kind | Effect |
| --- | --- | --- |
| Garden Shears | Offense | +20% attack and 20% chance to hit for double |
| Nettle Whip | Offense | Attacks poison for 35 damage a second, for 3 seconds |
| Long Barrel | Offense | +35% attack and +1 range |
| Cold Tongs | Defense | +100 health. Attackers become 15% slower for 2 seconds |
| Barbed Vest | Defense | +15 armor. Attackers take 25 damage |
| Second Lunch | Defense | +360 health |
| Candle Crown | Support | Everyone in your crew has +10% attack |
| Damp Blanket | Support | Everyone in your crew has +20% resistance |
| Warm Broth | Support | At the start, a ward of 160 for allies within 1 cell |
| Extra Shelf | Crew | Choose from 1 more item after loot rounds |

### Tier 3 items

| Item | Kind | Effect |
| --- | --- | --- |
| Red Thread | Offense | Heals for 45% of attack damage |
| Acid Flask | Offense | +15% attack. Attacks take 25 armor away for 4 seconds |
| Bottled Storm | Offense | 30% of attacks also deal 90 damage to 3 enemies nearby |
| Splitting Maul | Offense | Attacks deal 60% of their damage to everyone next to the target |
| Smoke Pellets | Defense | Dodges 25% of attacks |
| Door Chain | Defense | Enters battle with a ward of 30% of maximum health |
| Alley Shortcut | Offense | +50% attack. Leaps to the farthest enemy when the battle starts |
| Book of Debts | Support | +6 mana each second |
| Night Whistle | Support | +150 health. Below half health: allies within 2 cells attack 40% faster for 5 seconds |
| Savings Jar | Crew | Interest can reach 2 oil more |

### Tier 4 items

| Item | Kind | Effect |
| --- | --- | --- |
| Overwound Heart | Offense | +50% attack speed |
| Hush Money | Offense | +45% attack. 25% of attacks silence for 3 seconds |
| Bell Hammer | Offense | +35% attack. 25% of attacks stun for 1 second |
| Walking Fortress | Defense | +330 health and +28 armor |
| Mirror Coat | Defense | +340 health and +40% resistance |
| Hearthstone Plate | Defense | +250 health. Enemies within 1 cell take 32 damage every second |
| Choir Candle | Support | Abilities are 15% stronger. After casting, heals allies within 2 cells by 230 |
| Grease Trap | Support | +450 health. Enemies within 2 cells are 30% slower |
| Marching Orders | Support | Everyone in your crew attacks 7% faster |
| Quartermaster's Seal | Crew | Everyone in your crew has 12% more health |

### Tier 5 items

| Item | Kind | Effect |
| --- | --- | --- |
| Great Cleaver | Offense | +80% attack. Attacks deal 60% of their damage to everyone next to the target |
| Thunderhead | Offense | +30% attack. 40% of attacks also deal 140 damage to 4 enemies nearby |
| Night Key | Offense | +45% attack, dodges 30% of attacks, 30% chance to hit for double |
| Everburning Heart | Defense | +600 health. Regrows 3% of maximum health each second |
| Spare Life | Defense | The first time it would fall, it stands up again with 90% of its health |
| Last Word | Defense | +150 health. Below half health: stuns enemies within 3 cells for 2 seconds |
| Crown of Wicks | Support | Abilities are 110% stronger. +8 mana each second |
| Endless Decanter | Support | Abilities are 70% stronger. After casting, regains 80% of its mana and needs no pause |
| Conductor's Baton | Support | Everyone in your crew has +10% attack and attacks 9% faster |
| City Charter | Crew | Room for 1 more hero on the board |
