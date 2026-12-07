# Random level mode ("Miracle Run"): design notes

A seeded run of new stages built from the game's own pieces, with the shops turned into the spine of a light
roguelike: money carries over, the shops sell what the next stretch needs, and every stage the generator makes is
played through by the bot (akplay) before it's offered, so it is always beatable. Status: a first playable version
in the game (below); the rest of this note is the design it grows toward. Mockups: build/randlevel/ (tools/randlevel).

## In the game now (2026-11-13): src/host/miracle.cpp

- **Picked on the title.** The start button on the title opens a mode selector in place of PUSH START BUTTON
  (CLASSIC, MIRACLE RUN, OPTIONS, QUIT; left/right, a button picks; build.cpp draws it in the game's letters, main.cpp
  runs it, the title's demo timer held while it's open). Miracle Run takes a new seed each time (shown as a toast).
- **A stage is new ground in a level's tiles** (2026-11-14): the level
  (Mt Eternal 2, the Village of Namui, Mt Kave, the Blakwoods, Bingoo Lowland, Nibana 2, each round of them in an
  order of the run's own, so a run can start on any; not St Nurari, whose island stands on the sea, nor Nibana 1 or
  the City of Radactian, which end in a scene (the king's throne room, a Janken match)). St Nurari joined later
  (2026-11-27): see the note at the end. akplay cleared stages of
  every one of the six gives only its pieces: its background, its ground's blocks and every pair of them
  it has side by side and one above the other, its pit blocks, its trees and bushes, its clouds, its enemies. The
  stage: a ground line drawn fresh (steps up one or two blocks, down any, plateaus, pits up to the level's own widest
  and never past 4), every ground cell a block that meets its neighbours as the level has them (the mockups'
  synthesis, tools/randlevel/proc.py, in C++); then boxes on it from the game's own block table (rows of star and
  ? boxes, a skull among them, stairs of stars, walls of the level's breakable rocks two to five high, rock caves
  with a ? box to punch into, star boxes floating over pits, money bags where the level has them), the level's
  trees and bushes where the ground is flat under them, clouds; the level's enemies, a few a screen and more as the
  run goes on, walkers kept as high over the new ground as over the old, and one that walks the ground given five
  blocks of it level, no pit and nothing standing in the way. Bingoo Lowland's storm clouds ($40) never one over another: each
  at least 120 across from the next (the level's own closest two), at any height within a screen's of it (in a shaft
  too); AK_STORM_STACK_OLD=1 as before. A pit is filled with one of the level's own pits, column for column (its ends
  its ends, its middle repeated), as deep under the floor beside it as the level has it (filled a block at a time from
  every pit block the level has, from the highest row any of them sat in, pits came out overflowing and repeating:
  one column taller than the next, over the floor, a black block that belongs only at the bottom of some). The first
  screen is clear; the last is the
  level's own (its rice ball and end; not two: Nibana 2's second-last, a rock stair under a hanging column, stopped
  the bot).
- **Set pieces**: each level's middle screens
  cut into set pieces, stretches of 4, 6, 8, 10, 12 or 16 of its own columns from every place where the ground is
  level to another, with something in them (a step, a pit, blocks over the ground: a rock cave, a wall of boxes, a
  ledge over a pit, a tree), none with a door: 129 (Mt Kave) to 843 (Mt Eternal 2) a level, about 2,000 in all. Four
  times in ten the ground line takes one, fixed as the level has it (its own enemies with it), raised or lowered to
  the ground there, or at its own height with a step to it (down any way, up two blocks at most) when moving it
  would cut it (the Blakwoods' trees reach the top). A stage has six to fifteen; the blocks around them are made to
  meet them. Each stage's line says how many (akrun --miracle-check).
- **Interludes**: the fourth, eighth and eleventh stage of
  a run are made under water (miracle::interlude_level: Lake Fathom or its second part; its second part or the River;
  any of the three), as the arena's water stages are: the level's lower row of screens read as a castle's row (as far
  as it goes: the lake is an L), its descriptor made one row, its scroll flags its own ($28, $48); the top three rows
  kept open water all along (the lake's rocks reach the top of its lower row; its surface is in the row above); the
  end the game's floating rice ball ($84 $44, as Lake Fathom ends) in the last screen's middle, high in the open
  water. Checked: seed 1's stage 4 swum through (akrun --press weave) and cleared on the rice ball (stage 5 starts).
  Mt Eternal's shaft (vertical) isn't one any more until stages can be made vertical.
- **Stage ends**: every stage walled at its right end, floor to top, in the level's commonest solid block under its
  ground (a bought motorbike rode off the level's end); the
  Village of Namui's end (the bull and the old man who gives the rice ball once it's gone: met early, he gave it and
  walked past it was lost for good) made a floating rice ball.
- **One Janken match a run, at its end**: four of the six
  levels end with one of Janken's men (Gooseka on Mt Eternal 2, Chokkinna on Mt Kave, Parplin on Bingoo Lowland and
  Nibana 2: the last screen's special entry $84, type $1D-$1F); a stage made from one ends with the rice ball floating
  there instead, at head height over the ground (the game's own entry, $84 $44 y x 0, as Lake Fathom ends). akplay
  cleared such stages by touching it (seed 0 stages 4 and 6). A run is 12 stages, then the finale, made too: from a row of Janken's Castle's rooms (level 16, make_stage's finale), no screen of the
  castle kept (its "shop" is a door into another room, its last room walls; both made, as an arena's), Janken the
  Great at its end, his own entry ($84 $1C y x 1) on the last screen's floor; its banner FINAL STAGE; cleared, the
  game's own from there.
- **Times of day**: each stage's
  from the run's seed, about half as drawn, the rest morning, sunset or night (Game: options.time_of_day; build.cpp
  Frame::grade_mul/add; composite.frag timeOfDay()). A palette swap, as a 16-bit game has it, and in the 16-bit look
  only: each of the stage's
  Mega Drive colours (backdrop and playfield) to the Mega Drive colour nearest it times grade_mul plus grade_add; the
  figures' kept as drawn; the original art untouched (uGradeMul.a 0 when there's no grade). akrun AK_TIME=0-3.
  Then off: every stage as drawn; AK_TIME still shows one.
- **Under water, on foot**: a stage made under water starts Alex swimming and plays the lake's song whatever level
  its look came from (levelSpawnStates and levelSongs for that level patched in the run's image): Lake Fathom part 2
  (5) starts him in the peticopter, the River (9) in the boat, and a stage made from 5 began him flying under water,
  back to the title.
- **Shops between stages**: from the second stage on, a stage opens on its level's shop screen, as the level has it
  (Alex starts beside the door, as on Mt Eternal 2): up at the door goes in, up at the shop's door comes out to the
  same stage (the game restores the screen from its copy; nothing is reloaded). Checked in all four (akrun: in at
  the door, out again, on into the stage). A run starts with no money (it had 400 baums).
- **How it gets in, without touching the game's code**: the ROM image is padded to 256 KB at load (the game never maps
  past its 8 banks, and the mapper takes the bank number modulo the bank count, so the classic game is unchanged:
  checked against the bot's movie). At each level-start screen (state 3), a stage is written into a copy of the
  pristine image: the layout (a row table, then each screen in the game's run-length code) in bank 8; the enemy
  lists in the free end of bank 2 (378 bytes); the level's descriptor (bank, layout pointers, width) and its
  entry in entitiesDescriptorsPointers pointed at them; v_level set to the stage's level. The game's loader does the
  rest, and the widescreen tracker reads the new layout as it reads any.
- **A run's end**: back on the title (a game over), the ROM image is put back as the game has it (the title's demos
  play their own levels) and the title says RUN OVER  STAGE N in turn with PUSH START BUTTON.
- **The stage number lives in the game's RAM** (the high byte of v_level, $C024: a word the game only reads the low
  byte of; kept as $80 | the stage, since the title leaves 0 there and a new game 1), so saved states and the search player's steps back carry it; the ROM image is made again to match
  whenever it differs. It moves on only when the game has gone to the level after the stage's (cleared); the title
  clears it (a new game is a new run from stage 1, same seed).
- **Checks**: `akrun --miracle-check 200` (1200 stages made, none failing or falling back to the plain level);
  `akrun --miracle SEED [--miracle-from N]` and `akplay --miracle SEED [--miracle-from N]` play a run headless.
  akplay cleared seed 7's first six stages in a row, and seed 0's Namui and Blakwoods remixes. The level-start
  screen names the stage (MIRACLE RUN  STAGE N, over the map).

Next: the shop between stages (money carried, stock for what's ahead), more source levels (Namui, Blakwoods,
Kave: their specials mid-level), the terrain grammar of tools/randlevel/proc.py ported so stages are new, not
remixes, stages vetted by akplay before they're offered, a run's end and score.

## The run

- A seed gives a run of 12-16 stages on a small branching map (two or three routes, joining again). The map shows
  each stage's kind before Alex picks: walk, bike, sky, water, climb, castle, Janken match.
- Money, lives and items carry from stage to stage. A game over ends the run (the score: stages, money, time).
  One continue for 1000 baums, bought only at a shop: the game's own continue screen, priced.
- Difficulty climbs with the stage number (see "Difficulty" below), and with the route: the bike or sky route is
  quicker and safer if the vehicle was bought, the walk route is longer and gives more money.
- The last stage is a castle with Janken (or a rotating boss: Gooseka, Chokkinna, Parplin, their match then fight).

## Shops: the spine

Every 2-3 stages a shop node, and some stages have a shop door inside them (the game's door, shopDoorsConfigs) —
including **at the top of a vertical climb**: reach it and the stock is better or cheaper (a reward for the hard
way up, and a reason to climb rather than skip).

Stock is drawn from the game's real items, priced up as the run goes on, with what the *next* stages need weighted
in (the map is known, so the shop can lean toward it):

| Item (RAM flag) | Use in a run |
|---|---|
| Sukopako Motorcycle | the next bike stage is ridden (fast, breaks rocks); without it that route is walked, longer |
| Peticopter | the next sky stage is flown; without it the stage's low road (harder) |
| Power Bracelet (C04D) | ring shots: enemies and blocks at range; strongest pick for a hard stretch |
| Cane of Flight (C049) | fly for ~25 s, invincible: a skip of one hard climb or gap (the castle's high ladder) |
| Teleport Powder (C04A) | invincible for ~25 s (the game's "Alex invincible" state) |
| Magic Capsule A / B (C046/7) | the game's capsules: one-shot helpers |
| Telepathy Ball (C048) | shows the opponent's thought in Janken: matches become fair bets |
| Extra life | price doubles each time bought |

Shops can also offer a **gamble** (a Janken match at the counter: win and the item is free, lose and pay double)
and a **sell-back** (half price) so money and items are one currency.

## Stage kinds (from the game's own sets)

- **Walk** (Mt Eternal, Bingoo Lowland, Nibana tiles): the base, built from chunks.
- **Bike** (stage 2's plains): long, fast, rocks to break, jumps timed at speed. Needs the motorcycle.
- **Sky** (the peticopter stages, 13): columns of red balls with gaps; flying left or right.
- **Water** (Lake Fathom, Cragg Lake): swim, currents (new), mermen, octopus arms.
- **Climb** (vertical: Mt Kave-style shafts, the castles' ladders): up to a shop door or the exit at the top.
- **Castle** (rooms, the 7x6 grid as in Janken's castle): switches, crushers, falling floors, ladders.
- **Janken node**: a match only, money staked.

## Making stages beatable (from the bot's playthroughs)

The bot's runs gave hard numbers and failure cases; the generator's rules come from them:

- Alex's jump tops out at **49 px (3 blocks)** above his feet; gaps and ledges are sized from his reach, walking
  and running, and get tighter with difficulty but never past what akplay clears in its search budget.
- Every stage is **played by akplay before it's offered** (its search, waypoints from the generator's own critical
  path). A stage the bot can't clear in N frames is thrown away and regenerated. The frames it took and the lives
  its search lost give the stage's measured difficulty (used to place it in the run).
- Things the bot found that a generator must never make: a ladder that leaves a room by its top with a sidestep
  (the ladder glitch), skull tiles on the only path (a ghost that walks through walls), a peticopter gap narrower
  than the copter, a crusher with no time to reach the exit, a column of red balls with no gap.
- Hidden things are **never required** unless the stage gives a hint (a cracked block, a missing tile, a money
  bag trail). The critical path is checked with hidden blocks left closed.

## New mechanics (built from what the engine already does)

- **Hidden blocks with tells**: invisible ? boxes over a gap (punched from below: a bridge), a star block that is a
  door (the castle's wall-opening switch, punched twice, as in Janken's castle (2,1)).
- **Switch rooms**: the castles' floor switch that drops a floor, generalised: a switch somewhere opens the exit.
- **Spike ceilings and safe tops** (the maze's top spikes don't hurt): routes along spike tops are a
  learnable trick.
- **Shop on a tower**: climb levels end in a shop door; the run's best stock is up there.
- **Money rain rooms**: a bonus room behind a hidden block, a clock to grab bags.
- **Janken toll gates**: a henchman bars the way; a match, or pay.
- **Item-shaped routes**: a gap only the Cane crosses leads to a shortcut; a wall of rocks the bike breaks.

## Difficulty

Tier 1-5 by stage index and route: enemy density and kinds, gap sizes, timer pressure (crushers, falling floors),
fewer ? boxes, more skull boxes off the path. Measured afterwards by the bot's clear (frames, near-misses, lives
its search lost) and placed in the run so the curve is smooth.

## How it would be built

1. A chunk library: screen-sized pieces of the real levels (their metatile grids), tagged with floor heights at
   their edges, ceilings, kind, difficulty. Hand-made new chunks in the same metatiles.
2. A generator (seeded) that stitches chunks along a critical path, places entities from the game's entity types,
   and mutates (hidden blocks, gaps, enemies) within the reach rules.
3. Loading: the recompiled game reads levels from the ROM's layout tables; a run's stages are written into a
   level slot's data in memory (the layout, screen descriptors, entity lists) before the stage starts.
4. Validation by akplay, headless, many stages at once; rejects regenerated.
5. The map and run state in the host (C++), shops through the game's own shop screen with its stock set per visit.

## The arena, in the game now (2026-11-14): src/host/arena.cpp

- **Picked on the title** (ARENA in the mode selector). Up to four players, any mix: Options, Arena players (Auto: a
  person for the keyboard and each controller, the computer for the rest of four; or 1P + 1 CPU, 1P + 3 CPU, 2P,
  2P + 2 CPU, 3P + 1 CPU, 4P). Controllers: south jumps, west punches, east or north uses the item held; the
  keyboard X, Z, C. Esc for the menu; Back to title (the menu's item, Reset before) leaves.
- **The arena** is three screens made by the Miracle Run generator (make_stage's arena), loaded by the game from power
  on (the title pressed through, the level set on its map screen) standing on the middle screen (the descriptor's
  startScreenX, the next screen to draw, 1 on every level, set to 2), then the game is held still (its CPU runner a
  no-op): the console goes on drawing what's in its video memory, the widescreen draws the screens either side from the
  level, and the arena writes the sprites. The floor is 16 or 18 blocks across the middle screen, open at both ends,
  well inside 16:9, its ends tapering underneath
  to a ledge (the end column keeps its top block, the next its top two...; the boat skims at the floor's highest top, Stage::floor_y,
  so it isn't caught under a raised end; the computer never stops to think in the air or over the edge); the view is always at least
  16:9 in the arena, whatever widescreen is set to, a narrower window (or Widescreen Off, 4:3) letterboxed above and
  below. Over the floor, one of six shapes (two low and one high; steps up; a mound with a ledge each side; stairs up
  to a bridge; islands; low walls and high ledges), built of the level's own breakable blocks (its rocks, bricks, star
  and question boxes: any solid block flagged 6 or 7 that the level has), one kind or two an arena. What's solid comes from the stage's blocks (each block's four name-table words, bit
  15: Stage::solid8, all three screens), checked against the name table where the screen shows (`--arena-log` says if
  any tile differs). The blast zones are past 32:9's edges (screen x -232 and 488).
- **Breaking**: a punch's fist or
  any shot meeting a tile the game flags solid and breakable (bits 15 and 14) breaks its block as the game does: the
  game's backgroundMetatile written into the name table (the widescreen copies it from there), the game's sound
  (SOUND_BLOCK, or SOUND_STAR_BOX for the first kind), and four pieces of the level's own debris (sprite tiles
  0x3E-0x43, saved before the poses go over them; the kind by the block's first tile, as requestBlockSound picks it).
  The computer punches through a breakable block in its way.
- **Boxes**: each arena has three or four question boxes on top of its shape, a side open where it can (a fist
  reaches them jumping beside), and one skull box; no star boxes (a money bag is no use there). A question box gives a Power Bracelet, a rice ball or a 1-up; one of them, picked as the
  arena starts, has the ghost in it instead (the game's own question boxes have the ghost among their items,
  questionMarkBoxItems). The skull box is the game's poison (_LABEL_45F1_: whoever breaks it is held shaking on the
  spot for 60 frames); the computer doesn't punch it. Boxes are known by their
  name-table words (Stage::box_words, the level's own). An item lasts eight seconds, blinking the last two; the rice
  ball takes the damage back to 0% (it took 40% off before). A broken box comes
  back after twelve seconds (the ghost's after thirty), once no fighter, item or ride is in its place. The rides
  still come from the sky. The computer goes for a box when nothing better is near.
- **The ghost**: out of its question box, the game's ghost (_DATA_1EFC9_ and mirrored, its left and right animation
  descriptors), still a second, then after the nearest fighter at 1.1 pixels a frame through anything; touching it is
  out at once (a point to whoever broke the box, or a point off if it was them). The computer runs from it. It lasts
  twenty seconds.
- **Rides wreck**: riding into a wall at speed breaks it if the game breaks it and goes on; anything else wrecks the ride (its
  pieces, the puff's sound) and the rider goes on on foot.
- **Out**: every knock-out (off an edge, or the ghost) plays the game's dead Alex, its angel (alexDeadAnimationDescriptor's
  three frames), rising from where it went out (brought into sight) at 1.25 pixels a frame until it's gone off the top;
  only then does it come back.
- **Movement as the game's**:
  constants/alex.asm and updateAlexWalking/InAir: on the ground 0.25 a frame faster up to 2, braking 0.25 pushing the
  other way, sliding to a stop 0.125 a frame when let go; in the air a quarter of each; the jump rises at a steady
  2 a frame (and a quarter of the speed across) while the button's held, 21 frames at most, then gravity 0.25, falling
  4 a frame at most. The walking animation is the game's (alexWalkingLeft/RightAnimationDescriptor, four frames, a
  frame every 6 - speed frames); it was the swimming one before. The computer
  holds its jumps as a person does, brakes before a ledge (the slide is v*v/0.5 pixels), never jumps where it would
  come down over the void, and turns back in the air early (the game's air control is slight).
- **Calmer**: the computer pauses every second and a half or so,
  punches, shoots and jumps about half as often, hits throw a little less far (2.2 + power x 0.12 + damage x 0.035, at
  most 6.5 a frame), a money bag throws less and nearer. Rounds of four computers take about a minute.
- **Score cards** in the middle, side by side, three game pixels apart, all the same width (Frame::Label group and
  min_s).
- **Sound**: the game's own sound engine (audioEngine.update in bank 2) runs once a frame while the game is held, as its
  frame interrupt does, so the level's music plays on; sounds are asked for through v_soundControl, one a frame:
  punch (SOUND_PUNCH), the bracelet's punch (SOUND_SHOCK_WAVE), a ride's shot (SOUND_BULLET), a person's jump, a
  pickup (SOUND_POWERUP, the bag's SOUND_COINS), a knock-out (SOUND_SMOKE_PUFF). `akrun --wav FILE` writes the sound.
- **The Power Bracelet's shot** is the game's own shock wave: _DATA_1C3A9_ and the same tile mirrored (as the map screen loads it), four pixels a frame,
  from the fist.
- **Fighters**: Alex's own poses from the ROM (the pose layouts in bank 2's sprite descriptors and the 3-plane tile
  sets in bank 4 they name: standing, walking, in the air, punching, on the bike, the peticopter, the boat), each
  place's suit recoloured (the reddest of Alex's colours to palette entries 8-10: blue, green, yellow). Damage counts
  up; knock-back grows with it; off the sides or the bottom is a stock lost (three each); the last one in wins, and the
  next arena (the next seed, another level's tiles) starts. Everyone comes in at the top in the middle (Smash's way),
  side by side when several do at once; fighters shove each other apart (no standing inside one another); every hit
  knocks back (2.6 pixels a frame at 0%, growing with the damage, capped at 7.5 with the rest made a longer flight).
  Fighters, items and rides are handed to the enhanced picture as they are (Options::arena_sprites), not through the
  console's sprite table: drawn anywhere (into the widescreen's sides, above the top), never faded, each with its
  motion for smooth motion's in-between frames; the sprite table is still written for the original picture. Out is
  past the blast lines: the bottom, 72 above the top, 112 out to either side (so a fighter is seen flying off across
  the widescreen). No blinking when hit; back from a knock-out, a 3-frame dip every 24 while it can't be hurt.
- **The scores**: one row across the top, half size, P1-P4 in their suits' colours (damage %, a star a stock), drawn by
  the renderer at the window's resolution (Frame::labels), so sharp at any size, in the app and in akrun's pictures
  and videos alike. `akrun --arena SEED --gl --art PACK --video OUT.mp4` records a match.
- **Items** drop from the sky now and then as the game's own sprites (the Power Bracelet and the 1-up from the tiles a
  level loads for them, tiles_alexStates with a mirrored tile and _DATA_17191_; the rice ball; the money bag) and act
  the moment they're touched: the bracelet makes punches fire rings for ten seconds (worn over the head meanwhile,
  blinking its last second), a rice ball heals 40%, a 1-up is a stock (five at most), a money bag bursts and throws
  everyone near. **Rides** drop too and are got on by touching them on foot; 12 seconds each, or the third button to
  get off: the motorbike (fast, high jumps, runs others down), the peticopter (flies while jump is held, punch fires),
  the boat (skims the gaps, punch fires). Rides face the way they're going: the peticopter by its own left and right
  poses, the bike and the boat (right-facing only in the ROM) mirrored, tiles and layout, as the game mirrors its
  tiles; shots go the way the rider faces (the computer turns to its target to fire). A ride lying about has a light
  grey rider (nobody's). `akrun --arena-ride bike|copter|boat` puts place 1 on one to try it. A hard hit knocks a rider off. `akrun --arena-showcase` drops one of each in turn.
- **Lives, not scores (2026-11-14)**: each fighter has five lives, drawn as dots in its
  colour over its head (a sprite tile made per place: its suit's colour inside the darkest sprite colour). A hit pops
  one (thrown the same way each time, harder for the motorbike's ram, 1.5 s unhurtable with the dots blinking); a fall
  out, the ghost or anything that kills pops one with the angel; the last one gone, out. A rice ball gives one back, a
  1-up all five. No scores across the top; the win is still said in the middle. Held items (bracelet, capsule, cane)
  are drawn over the dots.
- **Layout (2026-11-14)**: the platforms mix in the level's own unbreakable block (its commonest solid block above the
  ground that the game doesn't break; else its ground's): a mound mostly of it, a bar a third of the time; each question box gets the breakable blocks either side of it where
  there's room, two times in three; the computer goes for a
  box walled by a breakable block from beyond it, punching through.
- **Pace (2026-11-14)**: after a hit, 2.5 s unhurtable (its dots blinking); the computer doesn't swing at one that
  can't be hurt, swings less often, and after popping a life goes after boxes, items or the middle for 6-12 s before
  the next fight. Four computers: a round in 30-45 s (it was 13-15 s with five lives at the old pace).
- **Traps (2026-11-14)**:
  - **Castle arenas**: one arena in three is built from a castle's blocks, the Radactian Castle's (level 11) or
    Janken's (16), a row of its rooms read for them (the castles are several rows of screens: read_source takes a row;
    the descriptor's height and its second byte set to one row; no clouds or other stamps). Their unbreakable blocks
    are plain solids only (flag 4): a castle's ladder top (block E3, flag 5, the game's climb-down spot) was being
    used.
  - **The skull block (block 8)**: its tiles $1D-$20 are the castles' pink skull; interactWithFloor answers standing on
    it with a ghost from under Alex (_LABEL_3DBF_, again every 128 frames). Two in the floor's top of every castle
    arena; stood on, a ghost comes out under the one standing there and goes after it (quiet five seconds after).
  - **Spikes (Janken's)**: its floor spikes, block 54 (flag 3, tiles under $70: interactWithShopDoor kills there), a
    pair standing on the floor: touching them is out (a life and the angel); the computer takes them as no floor and
    jumps them.
  - **The shower (Janken's)**: five shower heads (block 55) up under the top; now and then (10-20 s) its sound ($9F,
    as entity 0x15 plays it), a second and a quarter later the water (block 56) pours down from them a block every 5
    frames to whatever is under each, stays three seconds and stops from the top down; in it is out. The arena writes
    the blocks' words into the name table (put_block). The computer gets out from under it once the sound starts.
  - **The shower, as the game's (2026-11-14, second pass)**: three of the hall's own shower heads (59, a pipe's nozzle) hang from the top, their
    pipes run straight up to it (the arena writes the head's upper half above it; the jointed pipe 58 read as a chain). The water is what entity 0x15 writes (request $86, _LABEL_4BF3_): 8 pixels a row, the leading edge
    tile $44 on the newest row and the body $43 behind it, words $70xx (in front of the figures), only into empty
    cells (tile 0), so it runs on down past a platform; one row every 5 frames, three seconds, then off from the top,
    each cell's word put back. In it is out (by the cells it wrote).
  - **The Radactian Castle**: its floor spikes (E6) a pair on the floor, and one or two crushers: a spiked plate (E5)
    on its chain (E4) at the top, let down on whoever comes under it (the sound $A0, a block every 4 frames, to the
    first solid block: a platform or the floor), a moment there, wound back up a block every 10 frames; its plate is out.
    The computer gets out from under one coming down.
  - **Level hazards**: each level's deadly floor as the level
    has it, three wide, sunk into the floor near the middle in place of the plain pit: Mt Kave's lava (BE its flames
    over BF), the Blakwoods' stakes (DF their points over E0). (The levels' only other deadly blocks are castles'.)
  - **The ghost**: it went after the one nearest when it came out
    and nobody else; now whoever is nearest, looked at twice a second, and touching anyone takes them (not one that
    can't be hurt: just back, the powder, capsule B).
  - **Invisible blocks**: the castles'
    invisible wall (4D: tile 0, the background's, made solid) had been picked as a platform block; any block drawn
    only with the background's tiles is left out now.
  - **The castles' wings**: the widescreen
    took any level 11 or 16 for a castle of rooms and ran the screen's edge on to the right: floor and platforms in
    the right wing that weren't there. Only a castle more than one screen tall is taken for one now.
  - **The trapdoor**: in a castle arena, three
    blocks of the floor and all under them slide away, an 8-pixel column every 3 frames (the sound $A0), when the
    button is punched: one of the castles' pink floor-puzzle blocks (09, the sun) on the floor two blocks off it. Open
    four seconds (or punched again), then it slides shut the same way, a column not shut while someone's down in it.
    The cunning computers punch it when someone's on it and they're near. `AK_TRAP_AT=F` presses it at frame F.
  - **The computer, smarter**: a character each (keen on fights 0.55-0.95, on items or not, cunning or not);
    picks whom to go after every third of a second: the fewest lives first, whoever hit it lately, a person a little
    before a computer, not one armed unless armed itself, never one that can't be hurt; gives up on one it gets no
    nearer to in two seconds and leaves it alone five; stands on the side of its target away from the nearer edge or
    hazard (so the punch throws it in), going over its head to get there; punches at once in reach, jumps a punch or a
    bracelet's ring coming at it, fires rings, throws capsules and shoots from the peticopter when lined up; low on
    lives, rice balls and 1-ups are worth a longer way; no pauses to think; nobody to hit, it shadows the nearest a few
    steps off; three quarters of a second stood still, somewhere else it can get to. Way-finding: a drop more than two
    blocks across is a jump, running jumps across up to eight blocks (a hazard three wide). Four computers: stood
    still 0-12% of the time in most arenas (it was up to 74%), rounds of 20-25 s.
  - **Round wins**: counted from one arena to the next; four looks (`AK_HUD_STYLE` 1-4), off
    until one's picked: a top strip (each colour and count), corners (the 1-up face, colour, count), by each one's
    lives, faces with a white pip a win. The digits are the pause screen's (tiles_numbers, 1bpp), white, outlined;
    a place's colour is its lives dot. Sprite tiles from 192 are the name table (sprites at $2000, the names at
    $3800): the HUD fits the last eleven free (181-191); forty coloured digits had scrambled the screen.
  - **The duck**: down held on the ground, as the game's crouch
    (updateAlexIdle/Walking to ALEX_CROUCHED, updateAlexCrouched): its crouching poses; no walking, jumping or punching;
    going along it slides on, slowed 0x20 (an eighth) a frame to a stop; left or right only turns it; up again when
    down's let go unless there's no room overhead; ducked, only its knees meet a wall (it slides under a block a body's
    height up). A shot hits one ducked only coming in low (about y - 4): a ring fired from standing on the same ground
    goes over. The computer ducks a ring or shot coming at it at standing height.
  - **The ghost** spares only one just back (two seconds), the powder and capsule B's shield; one blinking from a hit is
    taken.
  - **Sound between rounds**: a round starts with the arena's sound queue emptied and the sound chip reset.
  - **The powder's look, as the game's**:
    the game steps Alex's clothes colour (sprite colour 4) through the table at _DATA_10DA_ ($33 magenta, $3F white,
    $33, $3F) every five frames while he's invincible (paletteUpdaters, _LABEL_10B0_), and puts it back after; the arena
    does the same to that place's own suit colour (its lives dots, the same colour, flash with it). Not see-through any
    more: that's now how one that can't be hurt after a hit (or just back) is drawn, steady, half there (the dither in
    original art). `AK_POWDER_AT=F` gives place 1 the powder at frame F.
  - **Enemies**: the setup screen's ENEMIES (off at first, kept):
    the level's own walker ($3E: a scorpion with param 0, else a flame) and its bats ($20), as make_stage finds them
    in its lists (a castle: flames and bats); two of each kind, the walkers along whatever they stand on at half a
    pixel a frame (xSpeed $0080), round at a wall or where it ends, the bats in a wave; the game's animations
    (scorpion _DATA_826B_ / _DATA_8286_, flame _DATA_85A6_, bat _DATA_8BBD_, a frame each 16 (8 for the bat)). Their
    pictures are the level's own tiles as it loaded them, kept as the arena begins (before its own go over them) and
    copied into the sprite tiles the parked rides had (64-111); a kind the level didn't load is left out. Touched: a
    life gone, thrown off it; a scorpion or a bat punched goes in a puff and is back ten seconds later (a flame can't
    be). `AK_ARENA_ENEMIES=1` turns them on in akrun.
  - `AK_SOLID_DUMP=FILE` writes an arena's collision map (24 rows of 96: '#' solid, 'b' breakable).
  - **Pits**: two of three other arenas have a two-block pit across the floor (not under the middle, where everyone
    comes back): down it is out.
  `AK_BLOCK_ROW=4e,4f,...` lays those blocks along an arena's third row (how these were identified);
  `AK_KINDS_DEBUG=1` prints an arena's block kinds.
- **Widescreen (2026-11-14)**: the 8-pixel column the console blanks was
  drawn from the stage's map, which keeps a block the arena has broken: half of it stayed at the screen's left edge.
  In the arena it's drawn from the live name table.
- **The score (before 2026-11-14)**: a point for each knock-out a fighter causes (the last to hit it in the four seconds before it fell),
  a point off for falling alone. The scores across the top: each place's name and stats (P1 34% ***) over its points
  at twice their size, centred, on a black box whose corners are cut by a pixel.
- **The computer**: after one opponent a while (another now and then), to a fist's length and facing it (one standing
  right on top of it is in reach too), punches; finds its way to one up on a platform or across a gap with a little
  route search over the places to stand (walks, drops onto anything, jumps of up to five blocks up and six across, a
  hop up taken from where nothing's overhead); never steps or drifts out over the void (only the void kills: drops of
  any height are fine); picks up items and rides it passes and uses them: the bracelet lined up (or after seven
  seconds), the bag thrown at range or after six seconds, the rice ball once hurt past 35% (or any damage, held five
  seconds); heads back to the middle when knocked out over the edge.
- **Checked over 16 matches of four computers** (`akrun --arena SEED --arena-log`: each pickup, use, hit and fall,
  and whose a fall was: a hit in the four seconds before it): every first round over in 18-57 s; of 579 knock-outs
  5 by falling alone (it was 92 of 240 before: steps back off a platform, drops it wouldn't take, drifting in the
  air); bracelets used 50 of 53, bags 41 of 52, rice balls 28 of 41. Fixed on the way: a hard hit's speed held under a
  block a frame (the rest made into a longer flight, lighter, bouncing up off walls), so no one is trapped in a dip at
  999%; arena platforms at most two blocks over the one below. `AK_ARENA_TRACE=N` prints place N's every frame.
- **Checks**: `akrun --arena SEED [--arena-who HCCC]` plays one from power on (H a person on pad 1, C the computer,
  - none; '3' in --press is the third button) and prints each place's damage and stocks every 1200 frames and the
  winner; matches of four computers end in 35-85 seconds and the next arena starts.
- Not yet: the enemies as fighters (their own graphics and moves), a pick of characters, sounds (the game's sound
  driver is held with the game).

## Another mode: the arena (2026-11-13)

- **Arenas**: one screen each, made the way Miracle Run's stages are (a stage's own screens, written into the ROM image
  with the level one screen wide, so the game's own drawing and collision hold). Picked from several stages (Mt
  Eternal's rocks, Lake Fathom under water, Janken's castle rooms, the Radactian streets).
- **Drops**: items fall in at random (the Power Bracelet's ring shots, the capsules, the Cane of Flight's float,
  Teleport Powder's invincibility, money), as the game's own item entities, placed by the host in free slots.
- **Fighters**: Alex as he is; the enemies played by taking over their entity slot each frame (pad -> speed, their own
  animation descriptors, their attack on a button: the bird's swoop, the scorpion's sting, the frog's leap, the
  merman's charge, the monkey's throw, a Janken henchman's punch). New code per fighter, on the engine layer
  (src/engine), the game's own routines kept for drawing them.
- **Hits between fighters**: new (the game has only enemy-on-Alex and Alex-on-enemy): damage and knock-back instead
  of the game's one-hit deaths; stocks or a timer; the second pad (the app reads two) for two players, the bot
  (akplay's search) as a CPU fighter: both, two players on two pads or one against the CPU.
- **Order**: an arena with Alex alone and drops (the bot as a moving target); then one enemy playable; then two
  players; then the rest of the roster.

## The checks over many runs (2026-11-14)

- akrun --miracle-check N builds every stage of N runs (the twelve, the interludes under water, the finale) and counts,
  per stage (Stage::floating, Stage::cut; AK_CHECK_LIST=1 lists them): enemies of a kind that stands in its level with
  nothing under their feet; scenery left hanging (a group of blocks that only ever stand in the level, nothing under
  any of it). 100 runs, 1300 stages: 0 and 0 (before: 131 enemies in 84 stages; the Blakwoods' canopies and branches
  without trunks).
- The fixes: an enemy that stands in its level (a frog on its pile, a flame on the ground) is put on the first thing
  under it, after the stage is whole (a set piece's own enemies kept the height they had in the level), over a pit
  left out. The level's scenery is labelled as objects (joined scenery blocks, the columns and rows they span, and
  whether any of it stands on something); a copy of part of the level (a set piece, the kept screens) takes a small
  object (six blocks across at most: a tree, a house) only whole, a wide one (the Blakwoods' roof of leaves) only
  where its piece in the copy stands on something; clouds are only taken from scenery that never stands.
- Under water: no pits and no money-bag blocks (the lake's are on the sky of its stretch above the water: squares of
  sky in the bed).
- Looked at too: whole-stage maps (akrun --dump-map) of a dozen stages across the levels.
- Mt Kave: a level with a roof along most of its top gets one along all of every stage and arena made
  from it (its roofed columns copied in order); the roof's top row always, its lower rows only with four rows clear
  between them and the ground or a lava pit under them, so a jump is never shut. Then the way through is checked
  (walk, fall, jump: three up, five across at most, room for the head on the rise; breakable blocks open): where it
  fails, the solid blocks of the next five columns, three rows over where Alex got to, are taken out, again until it
  passes (not a block holding scenery up). A standing piece (a hut) left a row or two over the ground gets the ground
  raised under it. The checks count scenery hung from rock or a pipe (stalactites, the castle's shower) as held.
  100 runs, 1300 stages: 0 enemies on nothing, 0 scenery hanging, 0 stages blocked (239 ways carved in 143 stages).
- Corners capped: each level's round end pieces found in its own map (a solid block, not one to break, not
  the ground's own, most often at a top corner with the sky above and beside it; one for a left end, one for a right:
  the grey stone of the stone levels, the island's bush ends, Mt Kave's rock ends, the lake bed's) put on every top
  corner of the ground with the sky beside it and ground under it, in stages and arenas alike (not on a lip over the
  sky, not in the castle).

## St Nurari, a seventh land look (2026-11-27)
It was picked from two prototypes (its own fire pits, or gaps down to the sea: the first). Its grass is two rows,
the top (7E) solid and the tall grass under it (7D) only drawn, so nothing was joined to the bottom row and it had
"no ground". make_stage (nurari) reads 7D as ground while making the stage only (the game still has it unsolid), keeps
the ground one height (no hills, ground shapes or islands of it: raised, its tall grass would be walked into), draws
the ground from the grass alone (not the house's stone 8F, not the balls on it), uses its own fire pits (7F over 80),
money bags from its block table (none in its map), its house only at the end, and no corner caps (its round piece is
a red ball). Arenas keep the six looks as they were (arena_levels): every arena seed the same arena.
Its walkers: the grass's top (7E) is solid only in its lower half, the blades over it open; the island stands its
scorpions ($3E) at y 152, in the grass. Put down by the block (on a pile in the level, moved down onto the ground)
they stood at 144, on the blades' tips, a tile up (some walked in the grass, others floated a tile over it): now 8 lower wherever one is put or moved down onto the grass (AK_GRASS_OLD=1: as before). The checks know
the grass as the game has it: buried only deeper than the island's own (2C sunk at y 168), floating with its feet over
the solid half (before the fix: 347 floating in 40 stages; after: 0 in 300).
AK_NURARI_FIRST=1 makes it a run's first stage, to look at it.


## Steps and pits under a low roof (2026-11-28)
Two stages the search player never finished (the sweep after St Nurari joined): seed 2's second (Namui), a ledge of
the structure "steps up to a bag" hung two rows over the ground just before a one-block step whose corner was a rock
(the cap, a block the fist doesn't break): under the ledge no room to jump, before it too far; and seed 1's 26th of
30 (Mt Kave), a rock ledge two rows over the floor at a three-wide lava pit's near side: no jump across under it. The
check passed both by ways over the top (platforms behind the ledge and a run's jump from a two-block perch; a jump
three up beside the ledge onto it), which the bot never made. foot_walk now lists (low_steps) each place stood on
where the way on along the floor stops: a step up a block (not one the fist breaks) or a pit (nothing to land on down
the next column) with no jump onto it, or across to anything two rows up at most, from there or the floor three
columns back. The check fails a stage with one ("a step up or a pit under a low roof"); make_stage's way-through loop
takes out what hangs over it (the two rows a jump needs, three columns either side), as for a trap. 300 seeds with the
check and not the fix (AK_LOW_STEP_NOFIX=1): 178 of 3,900 stages flagged; with both: 0, 195 opened in 181 stages
(AK_LOW_STEP_OLD=1: neither). Both stages cleared by the bot after (seed 2's second in 8,892 frames).


## Things a run never has, and where things go in a list (2026-12-05)
- No boss among the creatures: the swordsman $25 (the Blakwoods' end), $26-$28, their hit states $49 $4A (is_boss);
  a level's end only, as Janken's men, the bull and the old man (ends_level).
- No Saint Nurari ($45) at St Nurari's end: his message stops the game; the rice ball there instead.
- No storm clouds in a shaft.
- Janken's Castle's floor spikes are its block 54 (its rooms have none; the pools' deep water 57 came out as lone blocks).
- Nothing at x under 16 in a sideways stage's lists: the game's loader puts such a thing a screen further on (the
  game's own levels have none under 35). A walker never put on a box or rock the fist breaks, nor a set piece's with
  nothing under its own body.


## Rules from the game's own levels, checked against the made stages (2026-12-05)
AK_CHECK_DUMP=DIR with --miracle-check writes each stage (and the game's own levels) as text: blocks, tiles, every
screen's list as the game reads it; tools/check/rules.py counts the rules below for each kind of stage. 300 seeds.
- Two things never on one spot (fixed): the game's own levels on land have no two whose 16 by 16 boxes overlap. The
  makers put each creature at a random place with no look at the ones already there: two or three scorpions on the
  same pixel (one walks on after the other's punched), frogs half on one another. Now none (make_stage's creatures,
  its pass that puts walkers down onto the ground, the shafts' both makers): land 24,885 in 1,595 of 1,928 stages -> 0,
  leftward 3,099 -> 1 (a set piece's own), flown 1,218 -> 0, water 1,522 -> 0, boat 1,355 -> 0, shafts 645 -> 0.
  AK_STACK_OLD=1. Castles (160 in 121) and the finale (571 in 203) not done: the castle maker's.
- A flier never starts in solid tiles (fixed): every 8 by 8 tile its box covers open, not only the block at its top
  left. Land 901 in 538 stages -> 183 (Namui's and Mt Kave's own flames, in set pieces, where the level has them),
  water 375 -> 1, boat 478 -> 4, leftward 48 -> 23, flown 18 -> 4. AK_FLY_IN_OLD=1. Castles' bats (241) not done.
- Mt Kave's $63 is not a creature (fixed): no picture and a hit box of nothing, a leftover the level has once. It was
  put in as one of the level's creatures 1,177 times. AK_KAVE63_OLD=1.
- Six a screen at most, and ten for a screen and the one beside it (fixed): the loader has ten slots for
  a screen's things (v_entities.7-16), the last screen's still in them; once they're full the rest of the list is
  never loaded. The game's levels: at most 4 a screen, 8 for two side by side. The made stages had up to 7-9 a screen
  and 16 for two: past 10 in 718 of 1,928 land stages, 241 boat, 233 water, 93 leftward, 34 flown; now 0 in all of
  them (most a screen 6, most two 10; the shafts' both makers too, up and down). Screens with four or more on one line
  (8 sprites a line, the game flickers past it): land 7,738 screens in 1,106 stages -> 3,664 in 981.
  AK_SCREEN_CAP_OLD=1. Castles and the finale (up to 9, and 16 for two) not done: the castle maker's.
- The level's own mix (fixed): a kind is drawn as the level has it and tried at two dozen places; with no
  place for it, another kind still under its share of the stage so far, else one fewer. Drawn afresh each try, the ones
  that go anywhere in the air came out far more than the level has them. Share of a land stage's creatures, before ->
  after (the level's): Namui's circling flame 41% -> 19% (13%), Bingoo Lowland's 50% -> 31% (24%), Mt Kave's bats
  35% -> 26% (24%), St Nurari's monster bird 34% -> 30% (20%). And a flier isn't put down onto what's under it nor
  into St Nurari's grass: its monster bird was at y 136/144, on the grass at Alex's head, now 112 as the level has it
  (48 over the grass). AK_KIND_MIX_OLD=1.
- As busy as before, within the cap and the mix (AK_FILL_OLD=1 as the mix had it, which
  thinned the stages to 1.29-2.50 a screen): a kind tried at forty places; with none for it on a screen, a kind still
  under its share, and a fresh draw of a kind that already had no place there is one fewer; what a screen had no place
  for is carried on to the next (within the cap). Scenery (a hut, a tree: not solid, no flag) counts as open for a
  walker's ground and body, as the levels walk theirs in front of their huts, and a set piece's columns aren't shut to
  new ones (Namui's huts and the pieces left its walkers next to no room: the flames had filled it). The plants ($2C)
  put in as the levels have them: up out of a pit (Bingoo Lowland's thorns, St Nurari's fire, Nibana 2's), as far
  under its top as the level has them, a pit three wide at least, not at its ends, one a pit; kept there by the pass
  that puts walkers down. Creatures a screen on land, by stage 1 to 12: before 1.85 1.49 1.79 1.84 2.49 2.47 2.67 2.81
  3.56 3.68 3.48 3.27; now 1.86 1.52 1.84 1.90 2.50 2.44 2.53 2.67 2.91 3.01 2.86 2.66 (the later stages want 6-7 a
  screen: the cap holds them to 6, 10 for two). Share of each level's creatures, the level's / before / now: Mt Eternal
  2 frog 62/76/60, scorpion 37/23/39; St Nurari scorpion 60/65/70, bird 20/34/27, plant 20/0/1; Namui $55 60/40/57,
  scorpion 26/17/25, flame 13/41/16; Mt Kave scorpion 41/30/41, bat 25/37/25, $54 25/16/22, flame 8/15/10; Blakwoods as
  it was (bats 44, monkeys 55: in its own trees); Bingoo storm 24/18/21, flame 24/50/31, scorpion 21/16/24, plant
  15/0/4, $57 15/14/17; Nibana 2 scorpion 66/63/70, frog 19/36/24, plant 14/0/5 (plants need a pit three wide).
  Screens with four or more on a line go back up with the walkers (land 6,426 in 1,233 stages; 7,738 in 1,106 before
  any of this). Making a stage: the same time as before (19.4 ms mean, 100 seeds, against 19.3).
- Kept, as the game has them: nothing on a stage's start screen, nothing but the end on its last, one $84 a screen.
- Right to left stages load the other way, so that wrap would be at the right edge (past x 245); their lists' x are
  the mirror's, 240 at most, and come in where listed (traced). Nothing to take out there.
- Once the stage is whole, every walker with nothing under the columns its own body covers comes down to the first
  thing under it (the column before it isn't its feet). Bingoo Lowland's still flame ($57) comes down too: the level
  hangs one 16 over its ground (its ninth screen) and sits the rest on the ground or on boxes; a run puts them all down.



## The castles' design (2026-12-05; make_castle, AK_CASTLE_DESIGN_OLD=1 for the old)
The castles were plain. Against the game's own castles (level 11's rooms, 16's): every
made room was the same empty box with a few floating ledges, the way snaked through nearly every room (no dead ends,
nothing off it), money sprinkled anywhere, the game's trap rooms tried 80% of the time (the same one twice a castle).
Now, both castles (the run's mid castle, level 11 tiles, and the finale, 16):
- The way: the first 8-13 rooms of a walk (finale 13-18), about two steps in five up or down, the ones with the most
  rooms a side room can go off picked from.
- Side rooms (3-5 a castle): off a way room come into or left through its ceiling, or dropped out of (its hole then
  four across in the middle, jumped over), one or two rooms deep. The dead end holds the reward: one of the castle's
  own treasure rooms laid whole (its rooms with two or more money bags: the brick houses, Janken's bags along his
  walls), each once, or a brick vault at the far wall with the bags inside and boxes on its roof. Each is walked back
  out of from anywhere in it (room_back_ok, the game's jumps), and the end is got to on foot from its farthest place
  (foot_walk), else the castle is made again. A guard or two in it.
- A room neither on the way nor a side room is solid wall, as the game's castles' thick walls.
- Rooms crossed: the game's trap rooms once each, more likely the further along (15% to 65%), always tried for the room
  before the end (the set piece; the finale's shower likelier there); the game's own rooms once each; made layouts at
  most twice and never two running, the easy ones early, not the brick vault across the floor (the side rooms have
  the vaults): plus the new ones from the castles' own blocks: Janken's pools
  as pits in a raised floor (55 over 56 over 57, two or three wide, wall between to land on; the Radactian Castle's with
  its floor spikes at the bottom), a tooth hall (the floor stepped up and down, the ceiling hung low in places), a loft
  off a wall with the castle's ladder up to it and the reward on it, a spike maze (blocks two across at two heights over
  a floor of spikes), a hall of the ceiling's spikes with a low brick ledge. Each kept only if crossed both ways (flow
  and walkable); the game's own rooms and trap rooms without
  punching through bricks or a jump three up (walkable's up_most 2, bricks_hard).
- Rooms dropped or climbed through without a stair: their side walls jagged, row by row (rows 1-6, out of the hole's
  and the doorways' way).
- Building up: ceiling and floor spikes more likely along the way; creatures from a few a room to the room's six at the
  end; one bag and one box at most in a room on the way (the money is in the side rooms). No floor spikes beside a
  block of the fist's (Alex would stand in them to punch it). No crushers over a pit's landings, a maze's blocks or a
  tooth hall's floor.
- The run's things rules: no two things overlapping where they start, six at most a room (the traps' own parts
  kept first), no flier starting inside the wall, the creatures kept to the castle's own lists' mix.
- Checks: AK_CASTLE_SIDES=1 lists the side rooms; akrun --stage-png FILE with --art writes FILE.art.png (the stage in
  the 16-bit pack) and FILE.txt (its things and route), for whole-castle maps.
