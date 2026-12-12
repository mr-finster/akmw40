<!--
  The pictures are game pictures (made from the ROM), so they aren't in the repository. The site serves them
  from build/readme_media (tools/site/build.py copies them to akmw40.pages.dev/readme/).
-->

<h1 align="center">Alex Kidd in Miracle World: 40 Year Edition</h1>

<p align="center">
  <b>The 1986 Sega Master System classic, recompiled to run natively on your computer, your phone and in your browser,
  and remastered for his 40th birthday.</b><br>
  Redrawn 16-bit art · widescreen to 32:9 · FM music · rewind and fast forward · Miracle Run · a four-player Arena · 13 languages
</p>

<p align="center">
  <a href="https://github.com/mr-finster/akmw40/releases/latest"><b>Download</b></a> ·
  <a href="https://akmw40.pages.dev/play/"><b>Play in your browser</b></a> ·
  <a href="https://akmw40.pages.dev"><b>akmw40.pages.dev</b></a> ·
  <a href="https://youtu.be/niXKqPb9cEs"><b>Trailer</b></a>
</p>

<p align="center"><a href="https://youtu.be/niXKqPb9cEs"><img src="https://akmw40.pages.dev/readme/trailer.png" alt="Watch the trailer on YouTube" width="720"></a></p>

> [!IMPORTANT]
> **No game files are included.** You'll need your own copy of **Alex Kidd in Miracle World (USA, Europe) (Rev 1)**,
> as a `.sms` file (or a `.zip` with one inside). Everything made from it, the recompiled code and the 40 Year art,
> gets made on your own computer from your copy and never leaves it. This is an unofficial fan project, and it isn't
> made, approved or supported by Sega.

**Jump to** [Why](#why-this-exists) · [How it was made](#how-it-was-made) · [What's new](#whats-new) ·
[From 8-bit to 16-bit](#from-8-bit-to-16-bit-how-the-new-art-was-made) · [Everything, in detail](#everything-in-detail) ·
[Download](#download-and-play) · [Platforms](#platforms) · [Controls](#controls) · [Settings](#settings) ·
[The ROM](#the-rom) · [The art, from your ROM](#how-the-40-year-art-is-made-from-your-rom) · [How it works](#how-it-works) ·
[Testing](#how-its-tested) · [Build](#build-from-source) ·
[Known issues](#known-issues-and-limits) · [Thanks](#thanks)

---

## Why this exists

<img align="right" src="https://akmw40.pages.dev/readme/gold-cartridge.jpg" alt="My boxed Japanese Gold Cartridge of Alex Kidd, bought in Japan" width="300">

Alex Kidd was the very first game I ever played. In Australia he came built into the Master System II, so you
turned it on and there he was, punching rocks and eating hamburgers (the western versions swapped out the rice balls).
For months he was the only game my brother and I had, so we played it constantly. Every level, every shop, every
round of paper-scissors-rock against Janken's goons. It's where games started for me, and it's always been special.

Years later I bought the Japanese Gold Cartridge in Japan (that's mine in the photo), and I'd always wanted a
version of the game that really did it justice. So for his 40th birthday in 2026, here it is. The original, playing
exactly the way it always has and untouched underneath, with everything a proper modern remaster should bring wrapped
around it, plus a few things nobody asked for. Think of it as a birthday present from one big kid(d) to another.

Under the hood, the game's own Z80 program is **recompiled to native code**, instruction by instruction, so it plays
just like it always did, and all the new stuff is built around it. I've checked every single frame of the recompiled
game against an interpreter running right beside it. Same memory, same video memory, same registers, same cycle count.

<br clear="right">

### Isn't there already a remake?

Yep, *Alex Kidd in Miracle World DX* (2021). I bought it, and honestly it just wasn't for me. The new art was a bit
too cartoony for my taste, and it didn't feel like the game I grew up with. That's just me though, plenty of people
love it.

I love the original. The way Alex moves, the music, even the way it kills you. So I didn't want to remake it, I
wanted to keep the real thing and add to it. This is the original game's own code, so it plays exactly like it
always has. The 40 Year art is how I always pictured a 16-bit Mega Drive version looking, and one button flips you
back to the 1986 look on the same game. It's my love letter to the one I grew up with.

## How it was made

This project has taken every spare hour I've had for over two months. I've been at it nearly every day, with more than
1,100 commits and a work log of about 250 entries, each one a problem I found, chased down to its root cause and
fixed. I've put **hundreds of hours into play testing it myself**, on Windows, macOS, Linux and the Steam Deck,
playing every level over and over in both arts, every aspect ratio from 4:3 to 32:9, at 60, 120 and 240 Hz, rewinding
through every awkward moment I could find, and running Miracle Run seed after seed.

Most of what's in here came straight out of that play. A line of pixels on one frame of a lava pit. A cloud doubled
at the end of a row of scenery. The water losing its depth after one particular fall. Alex's face flashing when it
shouldn't. The picture shaking for one refresh after a rewind on the motorbike. Every one of them got written down,
pictured before and after, fixed, and checked again against the original game so nothing else changed. Every fix keeps
the old behavior behind a switch too, so I could always flip back and compare.

It's made with the help of AI coding tools, and every build is checked against the original: the recompiled code
runs side by side with an interpreter of the game's own Z80 code, and the two are compared frame by frame.

It's a labor of love for a game that means a lot to me, and I think it shows. I hope you have as much fun with it
as I did making it.

## What's new

<table>
<tr>
<td width="50%"><img src="https://akmw40.pages.dev/readme/art-flip.gif" alt="The 1986 picture and the 40 Year art"></td>
<td>

### 40 Year art

I've redrawn every tile and sprite 16-bit style in the Mega Drive's colors, with drop shadows and layered parallax
skies. **Flip between the 1986 look and the remaster whenever you like** with a shoulder button (or the tilde key, F6
or F9). Each side keeps its own settings, so if you like the 1986 art in widescreen with shadows, it's one flip away.

The art gets made from **your own ROM** the first time you start the game (a few seconds), so none of it ships
with the download. In the default picture every pixel on screen is one of the Mega Drive's 512 colors.

</td>
</tr>
<tr>
<td width="50%"><img src="https://akmw40.pages.dev/readme/widescreen.gif" alt="Ultra widescreen"></td>
<td>

### As wide as your screen

16:9, 16:10, 21:9, 32:9, or whatever shape your window happens to be. The extra view comes from the game's own
levels, unpacked from the ROM and drawn past the original 256 pixels, enemies and all.

**Smooth motion** at your screen's rate (120, 144, 240 Hz or more), while the game itself still runs at its
own 60.

</td>
</tr>
<tr>
<td width="50%"><img src="https://akmw40.pages.dev/readme/rewind.gif" alt="Rewind"></td>
<td>

### Rewind any moment

Hold a trigger and the whole game runs backwards for up to 20 seconds. Alex, the enemies, the money, the music, the
whole thing. Let go and keep playing.

The other trigger fast forwards, with the sound sped up to match. It's perfect for getting through the long Janken
matches and the dialog boxes you've read a hundred times.

</td>
</tr>
<tr>
<td width="50%"><img src="https://akmw40.pages.dev/readme/miracle-run.gif" alt="Miracle Run"></td>
<td>

### Miracle Run

**A new adventure every time you play.** A run of brand new stages built from the game's own pieces (its ground, its
boxes, its trees, its enemies), laid out fresh from a seed. Mountains, caves, castles, lakes, boat rides, the sky,
shafts, stages that run right to left, and a finale with a brand new ending. Share your seed and a friend gets the
exact same run.

</td>
</tr>
<tr>
<td width="50%"><img src="https://akmw40.pages.dev/readme/arena-trap.gif" alt="The Arena: a castle with trapdoors"></td>
<td>

### The Arena

**Up to four players**, people or CPUs (easy, normal or hard), in arenas made from every corner of Miracle World.
Lava, water, storms, and castles with trapdoors and chain crushers. There are motorbikes and peticopters, the Power
Bracelet, magic capsules, the cane of flight, the teleport powder and a big fist. Play for lives or time, in teams if
you like, and everyone walks away with a title on the results screen.

</td>
</tr>
</table>

### And

- **FM music.** The game never used the Master System's FM Sound Unit, not even the 1986 Japanese release. Here its
  music plays on an emulated YM2413 the way the FM-era games did it, and **every level gets its own arrangement**. A
  brass band on Mt Eternal, flute and bell on the lake, an organ in Mt Kave, a harpsichord in the castles. Or stick
  with the original sound chip.
- **13 languages** for the menus and **the game's own messages**. The Japanese uses the 1986 Mark III release's own
  words.
- **A redrawn title screen**, where every mode gets its own pictures and its own sky.
- **Menu sounds** taken from the game's own sound effects. A punch as the title's modes slide by, a shot to pick
  one, a swish to go back.
- **Rice ball or hamburger.** The original Japanese food or the western one, your call.
- **Shaders.** Sharp pixels, CRT scanlines, a curved CRT, LCD and composite. 3D drop shadows on or off.
- **Rumble** on every hit, harder the bigger it is, and **screen shake** when Alex dies and in the Arena.
- Save states, a run timer, a HUD, gamepads, fullscreen and a continue screen.
- **The Hirotta Stone's tablet**, carved in stone at last.

<p align="center"><img src="https://akmw40.pages.dev/readme/title.png" alt="The title screen" width="49%"> <img src="https://akmw40.pages.dev/readme/tablet.png" alt="The Hirotta Stone" width="49%"></p>

## From 8-bit to 16-bit: how the new art was made

<p align="center"><img src="https://akmw40.pages.dev/readme/art-steps.png" alt="One screen of Mt Eternal, step by step, the 1986 tiles, the Mega Drive's colors, the shading, the variants, the scenery behind, the shadows" width="720"></p>

The 40 Year art isn't a filter, and it isn't made by an image model either. It's the game's own 8-bit art, every
tile and sprite of it, taken one step at a time toward how Sega's own 16-bit games looked. I did it with rules written
just for this game, tuned by eye over hundreds of rounds of looking, tweaking and looking again. Because it's all rules
worked from the original pixels, your computer can make it again from your own copy of the game, so none of it has to
ship.

**1. Start from what the game really draws.** The pack maker plays all 17 levels, the shop, the map, the pause screen
and the Hirotta Stone's close-up with a scripted Alex, and keeps every screen exactly as the game drew it, tiles and
colors, plus each level's whole map so even the bits the run never reaches are covered. Every redrawn tile is keyed by
the game's own pattern and palette, so the art lands back on screen in exactly the spot the game put the original.

**2. A bigger box of colors.** The Master System has four levels of each color (64 colors all up). The Mega Drive has
eight (512), and I used its real measured output levels (0, 52, 87, 116, 144, 172, 206, 255). Each of the game's
levels maps to the Mega Drive's 0, 2, 5 and 7, which leaves a spare shade between each one for shading. A few of the
Master System's harsh pure colors lean a little toward Sonic 2's, with the sky a touch more cyan, the grass a little
yellower and the reds a bit warmer.

**3. Light and shape.** Each patch of one color (a stone, a brick, a leaf) gets a step lighter along its top and left
and a step darker along its bottom and right, so it reads as lit from the top left and nicely rounded, the way Aquatic
Ruin's bricks and Emerald Hill's rocks are. Outlines, the sky and specks too small to shade stay as they were. Stones
are shaded round with their shines redrawn as a spot and a ring, bricks get a lit chip, and grass is softened with a
lit lip and a shadow under it.

**4. Materials, not copies.** The original repeats the same tile right across a wall. Here 840 variants (lighter and
darker stones, cracks, worn spots) are picked by place, so a wall looks built rather than stamped, 1,871 tiles in all.
Ground corners get rounded off where the level allows it, never on steps and never in castles, where the hard edges
belong.

<p align="center"><img src="https://akmw40.pages.dev/readme/art-tile-zoom.png" alt="A few tiles zoomed in, the 1986 pixels beside the redrawn ones" width="720"></p>

**5. The liquids, frame by frame.** The game animates its water, slime, lava and boiling water by copying frames from
the ROM into a handful of tiles. Every one of those frames is colored with the stage's palette and redrawn. Lava runs
along a hot ramp from deep red to near white so it properly glows, the swamp's slime is softened into more in-between
tones so it blends, and the water gets real **depth**, a gradient that darkens as it goes down, with its sparkle specks
kept and stepping along with the game's own color cycle. Janken's Castle's deep pits borrow the lake's water and
sparkle all the way down.

**6. A world behind the world.** Wherever the original has a plain color behind the level, there's now scenery in
parallax, and every bit of it is built from the game's own pieces. Its clouds, hills, pines, huts, houses, castles,
crags, weed, cave roof and trees, all cut out of the dumped screens. They follow a designer's rules so it all reads as
one game. Only Mega Drive colors, and skies dithered one way only (solid bands with short runs of 2x2 patterns, a
staircase with no color skipped, which a checker tool confirms for every layer). Far things are flat, in three hazy
tones of one color, so they never look like something you could stand on. Everything stands on something, and there
are no lone pixels or thin lines. Each stage leans its whole picture toward its key color, so the swamp's greener, Mt
Kave glows hot from below, the lake's cool, and Janken's Castle is a starry night with a crescent moon. I lifted the
game's own clouds onto a layer of their own too, so they drift along at their own speed.

<p align="center"><img src="https://akmw40.pages.dev/readme/backdrop-layers.gif" alt="The title screen's scenery layers pulled apart one by one" width="720"></p>

**7. Sprites, live.** The sprites aren't in the pack at all. They're shaded on the graphics card every frame from the
game's own sprites. Each part gets a four-step ramp down it (warm at the top, cool at the bottom), inner lines turn
into a dark shade of their own color, whites go gray along the bottom and right, the black outline stays crisp, and
Alex's face is left flat the way the game draws it. The pause screen's inventory gets the same treatment, baked into
the pack.

**8. Shadows and weather.** A drop shadow three game pixels down and right falls on the background, with a contact
shadow under feet. Embers rise in Mt Kave, bubbles in the lakes, leaves fall in the Blakwoods, fog hangs over the
swamp, and Bingoo Lowland gets a storm with far-off lightning.

**9. By hand, where rules weren't enough.** Some places deserved their own drawing. Nibana's throne hall has round,
lit gold pillars and a red carpet with real steps. Cragg Lake's castle rooms have beveled Mega Drive bricks. The shops
have teal velvet curtains with gold trim. The Hirotta Stone is carved stone at last. And I touched up the world map's
lake pixel by pixel to get rid of dark bands of water above the islands.

**10. Wider than the original ever was.** Past the original 256 pixels, the wings out to 32:9 aren't stretched or
guessed. The level map is unpacked from the ROM and the extra columns are drawn from it, tile for tile, in the same
16-bit art, with the enemies that live there.

**Then, checking all of it.** Every change to the art got looked at as a before and after, at real size and zoomed in,
and compared pixel for pixel so only what was meant to change did. The pack the game makes on your computer is made by
code written to give exactly the same pictures as the original art scripts, step for step, right down to their random
numbers. Hundreds of fixes came out of play testing, like a notch on one frame of a lava flame, the king's robe
showing a hole, a cloud doubled at a row's end, or the water flashing at the end of a dither. Each one was found by
playing, pictured, fixed and checked again.

<p align="center"><img src="https://akmw40.pages.dev/readme/art-flip.gif" alt="The 1986 picture and the 40 Year art" width="720"></p>

## Everything, in detail

<details>
<summary><b>40 Year art</b>, and how the remaster's drawn</summary>

<img src="https://akmw40.pages.dev/readme/sixteen-bit.gif" alt="16-bit art in Mt Eternal, Lake Fathom, the Blakwoods, Mt Kave, the Radactian Castle, Nibana, Janken's Castle" width="480">

**Made from your ROM.** The program's own pack maker plays all 17 levels with a scripted Alex, takes in every screen,
redraws it and packs it all into `alexkidd16.pack` (about 7.8 MB). It happens once, on the first start, with a
progress screen. That's about 30 seconds on a modern machine and up to a minute and a half on a slow one. Nothing made
from the game is in the download.

**Background tiles** are redrawn by rule, in the style of Sega's own 16-bit games.
- Shapes are lit from the top left and shaded to the bottom right. Small shapes (stones, bricks) are shaded round.
- The stones' shines are redrawn as a spot and a ring, and each brick gets a lit chip.
- Grass is softened, with a lit lip and a shadow under it.
- 840 variants (lighter and darker stones, cracks, worn spots) are picked by place so walls don't repeat. That's
  1,871 tiles in all.
- Ground corners are rounded off where the level allows it (never on steps, never in castles).

**Sprites** are shaded live on the GPU. Each part gets a four-step ramp down it (warm at the top, cool at the bottom),
inner lines become a dark shade of their own color, whites go gray along the bottom and right, and the black outline
stays crisp. Alex's face stays flat, just like in the game. Big skin-colored figures (the bull) get the ramp.

**Drop shadows.** A silhouette three game pixels down and right, on the background only, and a contact shadow under
feet.

**Skies with parallax** sit behind every plain background, built from the game's own scenery. Cloud ceilings in
perspective, far ridges, dithered gradients through every Mega Drive level, hills, sea and islands, lake shores, huts,
treelines, pines, towns, dead trees in mist, castles and pinnacles. Under water there's light, weed, kelp, far-off fish
and bubbles. Mt Kave gets a hot sky, the cave roof, lava glow and embers. Janken's Castle gets night, stars and a
crescent moon.

**Weather** is drawn live. Embers in Mt Kave, bubbles in the lakes, falling leaves in the Blakwoods, low fog in the
swamp, and Bingoo Lowland's storm with far-off lightning under the clouds and a lilac flash on each strike (no
full-screen flashes).

**Water** has a seamless surface, with the background swaying underneath, kelp swaying, and dives that dissolve from
one scenery to the other. Boiling water, lava, slime and bog are redrawn as ramps. Each stage is tinted toward its own
key color (swamp green, Mt Kave hot, the lake cool).

**The Hirotta Stone's tablet**, the close-up from the pause screen, is redrawn as carved stone. Bands, bevels, pits,
cracks, inset signs, shaded gold.

**The Mega Drive palette.** In the default (sharp) picture every pixel is snapped to the nearest of the Mega Drive's
512 colors, using its measured output levels. The CRT, LCD and composite shaders blend on purpose, so they aren't
snapped.

**Flip any time** (F6, F9, ` or a shoulder button) between the Remastered and Original presets, which out of the box
means the 40 Year art and the 1986 art, with a quick dither between them.

</details>

<details>
<summary><b>Widescreen</b>, and where the extra view comes from</summary>

<img src="https://akmw40.pages.dev/readme/widescreen.gif" alt="Widescreen" width="480">

The game only ever draws 256 pixels across. Everything past that comes from the game itself.

- **The level map is unpacked from the ROM**, and the camera is tracked by matching what the game has drawn against
  it, so the sides line up exactly (over the whole game, with no camera snaps).
- **Castle rooms** are drawn the way Alex left them.
- **Enemies past the edge** are drawn from the game's own memory and sprite tables, and fade in only if they were born
  in view. An enemy destroyed at the edge carries on as a ghost until it's out of view.
- **Enemies spawn earlier.** A patch runs the game's own enemy loader earlier so they don't pop in at the old edge. It
  works in both scrolling directions (the swamp scrolls left). 191 enemies are placed early across the game, none
  doubled, none missing.
- **Past a level's ends** the ground repeats at its own period and the sky carries on. Vertical rooms and shafts get
  the level's own wall blocks. The 8-pixel column the game blanks at its left gets filled in, in 4:3 too.
- It goes all the way up to 32:9, with either art. The pause and game over screens stay 4:3 with black sides.

**Smooth motion.** At 90 Hz and up, the background and every sprite are drawn part of the way to where they're headed
next, matched sprite by sprite (pose changes snap). At 120 Hz that's one in-between picture for each game frame, at
240 Hz it's three. It adds at most one frame of lag. You can set it to Off, Auto or On.

</details>

<details>
<summary><b>Smooth play</b>, frame pacing, the frame rate, low-power PCs</summary>

- **No judder.** The picture is built on a second core a frame ahead, and each in-between is timed from the game frame
  it really shows, so scrolling stays even after a late frame, a fast forward or a rewind. The widescreen wings are
  remembered for the last 24 seconds too, so rewinding gives you exactly the pictures you saw going forward.
- **Frame pacing.** A missed refresh shows as a held picture, never a double step, and the game keeps its own 60
  frames a second whatever the screen does.
- **Frame rate.** Screen > Frame rate is either your screen's rate (say `120 (SCREEN)`, with smooth in-betweens) or
  `60 (ORIGINAL)`, every game frame shown once and held across the refreshes, just like the Master System did it.
- **Light on the graphics card.** The 16-bit scene is drawn at 4x at most and scaled up from there (at 1080p it looks
  the same as 5x for a lot less work), and it steps down on its own if the game falls behind, so small PCs and
  handhelds keep full speed.
- **Made to run on small machines.** The graphics card only gets the parts of the picture that changed, shadows need
  an eighth of the texture reads they used to, and on Windows the game's threads are kept off power throttling. It's
  been tuned for low-power PCs and handhelds like the Steam Deck as well as desktops.
- **Fast forward.** Hold Tab or the right trigger to run the game four times faster, with sound, like rewind but the
  other way. Great for the long rounds of paper-scissors-rock against Janken's goons and for skipping through dialog boxes.

</details>

<details>
<summary><b>Sound and FM music</b></summary>

- **The original sound** is the Master System's PSG, emulated, at 48 kHz stereo.
- **FM** lives under Sound > Music > FM. The game's music is read from its own sound engine line by line and played on
  an emulated YM2413 (emu2413), with the music on FM and the effects on the PSG, the way the FM-era Master System games
  did it.
  - Every level's main theme has its own three-voice arrangement, most of them with one voice from Nuke.YKT's VRC7
    presets. A brass band on Mt Eternal, flute and soft bell at the lake, organ and chorus in Mt Kave, clarinet and
    bells in the Blakwoods, electric piano on the river, horn and harpsichord at the castle gate, electric guitar and
    bass on the rock, and reed organ and harpsichord in Janken's Castle.
  - The other songs have instruments of their own (under water, the castle, the bike, Janken, the peticopter...).
  - The drums are on the rhythm section, an octave down and softer, with a kick under the snare. A low-pass and a soft
    limiter keep it easy on the ears. Every voice is leveled by measurement.
  - FM changes nothing in the game. Save states are byte-identical with it on or off.
- **Rewind has sound.** The frames you step back through play backwards, faster and higher.

</details>

<details>
<summary><b>Rewind, save states, the HUD</b></summary>

- **Rewind.** Hold C (or L or R) or the left trigger. It goes back up to 20 seconds, stored as compact deltas. A `<<`
  icon shows bottom right, and it goes gray at the oldest point. It's not in the Arena, the title or the demo, and it's
  cleared on a new level, a load or a reset.
- **Save state.** F7 / F8, a click of the left / right stick, or the menu, with one quicksave. It remembers its mode
  (Classic, or a Miracle Run's seed and length) and won't load into another. A message box that's mid-type is saved in
  its language.
- **HUD.** Small windows top right in the game's own menu style, showing lives, money, the Power Bracelet while you've
  got it on, and the stage in a Miracle Run. It's on by default in Remastered and off in Original (each mode has its
  own setting).
- **Run timer** (off by default). `TIME m:ss.t` top left, from the first frame, across continues, stopping at the
  ending.
- **Continue.** GAME OVER now gives you `CONTINUE 400` or `END`, using the game's own secret continue (it costs 400
  baums). If you don't have the money it tells you.

</details>

<details>
<summary><b>Miracle Run</b>, and how the stages are made</summary>

<img src="https://akmw40.pages.dev/readme/miracle-run.gif" alt="Miracle Run" width="480">

Pick **Miracle Run** on the title. You get a six-digit seed (a new one each time, or type your own), a length (6, 9,
12, 16 or 24 stages before the finale) and lives (1 to 9).

- **The stages are written into the game's own memory**, in the format its own loader reads, so the game plays them
  as if they were its own. Its physics, its enemies, its boxes.
- **Biomes.** Mt Eternal, the Island of St Nurari, the Village of Namui, Mt Kave, the Blakwoods, Bingoo Lowland and
  Nibana. You won't get the same biome twice within two stages.
- **Ground stages.** A ground line drawn fresh, then about 2,000 set pieces cut from the real levels, placed to a
  shape (a calm opening, a build, a climax two thirds of the way along, a calm run-out). Tunnels, mesas, ledges with ?
  boxes, arches, steps up to money bags, and the levels' own pits, trees, huts, clouds and enemies.
- **Stage styles** from stage 2. The sky (chains of floating islands, half of them flown in the peticopter), caves and
  forts. **Shafts** to climb. **Castles** from stage 3, with rooms on a grid in every direction, spikes, crushers,
  vaults and sometimes water. **Right-to-left stages**. **Water stages** from the lakes and the river, with the
  octopus. **Boat stages** like the River, where you ride the surface to the rice ball (or hamburger) hanging over the
  water at the end. Crash and you swim on underneath from where you fell. **Shops** at the start of a stage.
- **Every stage can be finished.** A check walks every stage and carves passages where needed (3,900 stages checked on
  every build, none blocked). The creatures that walk get played out too, so none of them gets stuck.
- **The finale** is Janken's Castle, with Janken the Great at the end, and then **a new ending**. The princess thanks
  Alex and gives him a crown to take to his brother Igul, the true king, before the game's own THE END.
- **The same seed is the same run**, so you can race a friend on it.

</details>

<details>
<summary><b>The Arena</b>, everything in it</summary>

<img src="https://akmw40.pages.dev/readme/arena-trap.gif" alt="The Arena" width="480">

- **Up to four players**, any mix of people and CPUs, on keyboard and pads. Press jump or punch on any pad to join.
  The CPU has three levels and a personality each match (brawler, sneak, runner, all-rounder). Easy is slow on the
  trigger and misses, Normal (the default) is in between, and Hard lines up and fires straight away. CPUs climb to
  items, dig out boxes walled in by blocks, fire the Power Bracelet from range and shoot from the peticopter.
- **Off the picture**, an arrow at the edge shows where a fighter is, and one points down while they fall.
- **Stages** are made by the Miracle Run generator, one wide screen each (at least 16:9). Mt Eternal, Namui, Mt Kave,
  the Blakwoods, Bingoo, Nibana, Lake Fathom (under water) and the castles, or Any.
- **Movement is the game's own.** Walk, jump, crouch, the duck slide. A punch pushes, and you're only out off the sides
  or down a pit. Your lives show as dots over your head.
- **Items** come from ? boxes and star boxes. The Power Bracelet (shock waves), a rice ball (+1 life), a 1-up (all
  your lives back), a money bag (it bursts and throws everyone near it), the teleport powder (untouchable), magic
  capsule A (little Alexes run at your opponents), magic capsule B (a zapping shield), the cane of flight (you float)
  and the big fist (every hit takes a life). And the skull box, which is poison.
- **Rides.** The motorbike, and the peticopter (it flies and shoots). Three knocks and they're wrecked.
- **Hazards.** The ghost, lava, stakes, pits, Bingoo's storm cloud, castle spikes, chain crushers, skull blocks, the
  shower in Janken's Castle, and **trapdoors you open by punching the sun button**.
- **Rules.** Lives (1-9) or time (1, 2, 3 or 5 minutes), teams (no friendly hits), first to up to 99 round wins (20 by
  default), and the level's enemies on or off.
- **Matches.** 3, 2, 1, GO, the level's song, screen shake when someone goes out (you can turn it off), and the map
  jingle for the winner. Three minutes into a lives match it's MOST LIVES WINS, with ten seconds counted down.
- **Results.** The title slams in, the crown drops, fireworks go off, and everyone gets a title stamped on them. KO
  King, Bracelet Boss, Zap Master, Pit Pusher, Box Basher, Item Hoarder, Road Rider, Ghost Bait, Pit Diver, Sure
  Footed, Trier.

</details>

<details>
<summary><b>Languages</b></summary>

English, Japanese, Korean, Chinese (simplified and traditional), Spanish, Brazilian Portuguese, French, Russian,
German, Italian, Polish and Turkish. Auto picks your system's.

- **What's translated.** The menus, the setup screens, the results, the words written on the picture, and **the game's
  own 20 messages** (plus the Miracle Run princess's). The game still draws, types and sounds its own message box, and
  a patch puts the translated words in it. Accents are made from the game's own letters, Cyrillic is drawn in its
  style, and Chinese, Japanese and Korean use Fusion Pixel in two-row boxes.
- **The ending's scrolling story** and THE END are translated too. The game still scrolls it. The translated story is
  written where the game reads it while the ending plays, padded to the original's length so THE END lands on the same
  beat.
- **The Japanese messages are the 1986 Mark III release's own text**, with its kana, box for box as the Japanese game
  shows it. Its ending is a new translation for now (I haven't tracked down the 1986 ending's text in that ROM yet).
- **Not translated.** The place names on the map, P1-P4, CPU and KO.
- The translations haven't been checked by native speakers yet, so corrections are very welcome.

</details>

<details>
<summary><b>The title screen, the food, rumble, fixes to the original</b></summary>

- **Title.** Any button brings up the modes (Classic, Miracle Run, Arena, Options, Quit), each with its own five
  pictures and sky, in both arts, and its own transition. "40 YEAR EDITION" types itself into the sky. The logo stops
  flashing after two seconds (the original flashes for as long as you look at it).
- **Food.** The rice ball (the original) or the hamburger (from the western Master System II version). It changes the
  item, Alex eating it on the map, the Arena item and the HUD icon.
- **Rumble** on every hit the game makes a sound for, from a light tap for money to a long one when Alex dies.
- **Fixes to the original.** The dead Alex's angel doesn't wobble anymore (a tile was a pixel off), the pause screen's
  money is the right color and its bag lines up, the sprite flicker on crowded lines is gone, and the mouse pointer
  hides.

</details>

## Download and play

Grab the latest from **[Releases](https://github.com/mr-finster/akmw40/releases/latest)** or
**[akmw40.pages.dev](https://akmw40.pages.dev)**.

**In your browser:** open **[akmw40.pages.dev/play](https://akmw40.pages.dev/play/)** in Chrome, Edge, Firefox or
Safari (iPhone and iPad included) and pick your ROM. It stays in your browser and is never uploaded. The first visit makes the 40 Year art (about
20 seconds), and each visit prepares the graphics for a few seconds before the title. Touch controls on phones.
It's great for a quick go anywhere; for the smoothest play, especially on an older or low-power machine, grab the
download for your system.

| | Download | Runs on |
| --- | --- | --- |
| Mac | `AlexKidd-mac.zip` | macOS 10.13 or later, Apple silicon and Intel |
| Windows | `AlexKidd-windows.zip` | Windows 10 (1903) or 11, 64-bit |
| Linux | `AlexKidd-linux-x86_64.tar.gz` | x86-64, glibc 2.35+ (Ubuntu 22.04, Debian 12, Fedora 36, SteamOS 3, Arch) |
| Android | `AlexKidd-android.apk` | Android 8.0 or later (64-bit or 32-bit), phones and tablets, touch or a controller |
| Linux ARM | `AlexKidd-linux-arm64.tar.gz` | ARM64 (a Raspberry Pi 5, ARM laptops and boards), glibc 2.35+ (Ubuntu 22.04, Debian 12, Raspberry Pi OS bookworm) |

1. Unpack it anywhere you can write to.
2. Start it. It asks for your ROM once. You can also drop the `.sms` (or a `.zip` with it inside) in the `roms` folder next to it, or drag it onto
   the window.
3. The first start makes the 40 Year art from your ROM (a few seconds). Then you're all set.

**Everything stays in the game's folder.** Your settings, the quicksave, the 40 Year art and a copy of the ROM you
picked (in `roms`). Every download comes with a `portable.txt` that makes that happen. Delete it if you'd rather keep
them in your user data folder (`%APPDATA%\mr-finster\alexkidd-recomp` on Windows,
`~/.local/share/mr-finster/alexkidd-recomp` on Linux, `~/Library/Application Support/mr-finster/alexkidd-recomp` on a
Mac).

## Platforms

<details>
<summary><b>Mac</b></summary>

You get an `AlexKidd` folder with `Alex Kidd.app` (universal, Apple silicon and Intel, macOS 10.13 or later, Metal)
and `portable.txt` and `roms` beside it. Keep the folder wherever you like (Applications is fine) and open the app
inside it. **Move the folder out of Downloads with Finder before you open the app the first time.** If you open the app
where it was unzipped, macOS runs it from a hidden copy (App Translocation) that can't see `roms` and `portable.txt`
beside it, so your settings and the 40 Year art would end up in your Library and a ROM in `roms` wouldn't be found. It
isn't notarized, so the first time you'll need to right-click it and choose Open. On macOS 15 or later, open it once,
then head to System Settings > Privacy & Security and choose Open Anyway.
</details>

<details>
<summary><b>Windows</b></summary>

`AlexKidd.exe` with `SDL3.dll`, for Windows 10 (1903) or 11, 64-bit, on Vulkan (or OpenGL 3.3). It isn't signed, so
if SmartScreen stops it, choose More info, then Run anyway.
</details>

<details>
<summary><b>Linux and the Steam Deck</b></summary>

`alexkidd` with its own SDL 3 beside it, on Vulkan or OpenGL 3.3. Unpack it on the Linux machine itself
(`tar xzf AlexKidd-linux-x86_64.tar.gz`) so the files keep their permissions, put your ROM in `AlexKidd/roms` and
run `AlexKidd.sh`.

**Steam Deck.** In Desktop Mode, extract it and put the ROM in `AlexKidd/roms`. Then go Steam > Add a Non-Steam Game >
Browse, set the file type to All files and pick `AlexKidd.sh`. Leave Proton off, since it's a native Linux game. Play
it in Game Mode with the default Gamepad layout.
</details>

<details>
<summary><b>Linux ARM</b></summary>

The same thing for 64-bit ARM Linux (aarch64), like a Raspberry Pi 5 or ARM laptops and boards, with Vulkan or OpenGL
3.3 drivers. `tar xzf AlexKidd-linux-arm64.tar.gz`, put your ROM in `AlexKidd/roms` and run `AlexKidd.sh`.
</details>

<details>
<summary><b>Android</b></summary>

`AlexKidd-android.apk`, for Android 8.0 or later (64-bit or 32-bit phones), on Vulkan (or OpenGL ES 3). Open the APK on your phone or tablet,
allow installs from your browser when Android asks, and install it. Open **Alex Kidd 40** and pick your ROM with
Android's file picker; it's copied into the app's own folder, with your settings and the 40 Year art, and nothing is
sent anywhere. The on-screen D-pad and buttons change with what's on screen (OK and Back in the menus), and go away
when you use a controller. It works held either way up. The phone vibrates with the game's rumble and a light tick on
the touch buttons; turn that off in the menu under Controls > Rumble.
</details>

<details>
<summary><b>In your browser</b></summary>

[akmw40.pages.dev/play](https://akmw40.pages.dev/play/) runs the same game, compiled to WebAssembly, in Chrome, Edge,
Firefox and Safari, on computers and phones. Your ROM, settings and saves stay in the browser's own storage for the
site. On Windows, Chrome and Edge show a short "Preparing the graphics" bar each visit while Windows builds the
graphics.

**Loading the ROM from a link** (handy on an Xbox or another console browser, where picking a file is awkward): put
your ROM in Dropbox, copy its share link, and open `https://akmw40.pages.dev/play/?rom=` with the link pasted on the
end, for example `https://akmw40.pages.dev/play/?rom=https://www.dropbox.com/scl/fi/…/Alex.sms?rlkey=…&dl=0`. The page
downloads it once, straight from Dropbox to your browser, and keeps it like a picked file. Only Dropbox links are
taken.
</details>

## Controls

| | Keyboard | Gamepad |
| --- | --- | --- |
| Move | Arrow keys or WASD | D-pad or left stick |
| Punch | Z or J | X / B (Xbox), Square / Circle |
| Jump | X, K or Space | A / Y (Xbox), Cross / Triangle |
| Pause (items) | Enter or P | Start |
| Rewind (hold) | C, L or R | Left trigger (LT / L2) |
| Fast forward (hold) | Tab | Right trigger (RT / R2) |
| Remastered / Original (40 Year art / 1986 art) | ` (under Esc), F6 or F9 | Either shoulder |
| Save / load state | F7 / F8 | Left stick click (L3) / right stick click (R3) |
| Menu | Esc | Back (View) or Guide |
| Fullscreen | F, F11 or Alt+Enter | |

F2 next shader · F3 shadows · F4 widescreen · F5 smooth motion · F10 show the frame rate.

Every row but fullscreen can be changed in Controls. Esc and Guide always open the menu, whatever's set there.

It's the same in the story and the Arena. Jump is X or the south button, punch is Z or the west button. **In the
Arena** rewind, save and load states, and a controller's fast forward are off.

**Players.** Controls in the menu has a tab for each player, P1 to P4. Player 1 is the first controller connected,
player 2 the second, and so on, in the story and in the Arena (wherever a controller joins). A controller keeps its
player while it's plugged in, so unplugging one doesn't shuffle anyone else, and plugging it back in gives it its spot
again. The keyboard belongs to player 1. Each player has their own punch and jump (Standard, or Swapped, which is the
other way round like the original game's layout), their own rumble, and their own buttons. You set each one by
pressing the key (player 1) or button you want, and the rows always show what each key or button does for that player.

## Settings

Everything's in the menu (Esc) and saved in `settings.ini`.

| Menu | Setting | Choices (default first) |
| --- | --- | --- |
| Picture | Mode | **Remastered**, Original. Two presets, each keeping its own Art, Widescreen, Smooth motion, Shadows, HUD and Death screen shake (any combination). A shoulder button or F6 switches between them |
| | Art | Remastered **40 Year**, Original **8-bit** |
| | Widescreen | Remastered **Auto (the window)**, Original **Off (4:3)**, also 16:10, 16:9, 21:9, 32:9 |
| | Smooth motion | Remastered **Auto** (on at 90 Hz and up), Original **Off**, also On |
| | Shadows | Remastered **On**, Original **Off** |
| | HUD | Remastered **On**, Original **Off** |
| | Death screen shake | Remastered **On**, Original **Off** (when Alex dies, and when a fighter goes out in the Arena) |
| | Food | **Rice ball**, Hamburger |
| | Shader | **Sharp**, CRT scanlines, CRT curved, LCD, Composite, each with its own settings |
| Screen | Fullscreen, Integer scaling, Show frame rate, Run timer | **Off** |
| | Fullscreen mode (Windows) | **Borderless** (a window over the whole screen), Standard (Windows' own fullscreen) |
| | Frame rate | **The screen's** (for example `120 (SCREEN)`), `60 (ORIGINAL)` |
| Sound | Volume | **100%**, in steps of 10 |
| | Music | **Original (PSG)**, FM (YM2413) |
| Controls (a tab each, P1-P4) | Punch and jump | **Standard** (Z / west punch, X / south jump), Swapped |
| | Rumble | **On** (each player's controller) |
| | Up, down, left, right, punch, jump, pause, rewind, fast forward, Original / Remastered, save state, load state, menu | Each one set by pressing it (the player's controller button or trigger, and on P1 the keyboard key too). Reset to defaults resets that player's |
| The menu itself | Language | **Auto**, or any of the 13 |
| | Rewind | **On** |

## The ROM

- **What it plays.** *Alex Kidd in Miracle World (USA, Europe) (Rev 1)*, SHA-1
  `6d052e0cca3f2712434efd856f733c03011be41c`. If the file has a 512-byte copier header it gets stripped, and so does
  padding after the game's 128 KB (an overdump to 256 KB, bytes added at the end) if it's all 0x00 or all 0xFF. A
  `.zip` holding the ROM is opened in memory (stored or deflated, with macOS's `__MACOSX` copies skipped, and if
  there are several ROMs inside, it picks the one that's this game).
- **The first release** (USA, Europe, no Rev) is recognized and refused, with a message naming it and the ROM you
  need. A build from source can be made for it though.
- **Any other file is refused**, the 1986 Japanese release included, with a message saying it isn't this game and
  giving the file's SHA-1. The Master System II's built-in version isn't played either, but its own hamburger art is
  kept for Picture > Food > Hamburger (the first time you open it, the message tells you that instead).
- **Where it looks.** The command line, the last ROM you played, any `.sms` or `.zip` in a `roms` folder next to the
  program, then a file dialog. Or just drag it onto the window.
- **Nothing from the ROM is in this repository or in any download**, apart from the program's icon (the star box, in
  the 40 Year art). The recompiled code is generated at build time from the disassembly (which assembles back to the
  ROM byte for byte) and never committed. The packages were checked for any 32-byte stretch of the ROM. The 40 Year
  art is made on your computer.
- **Sealed pictures.** A few things that are Sega's (the hamburger art, the 1986 Japanese messages and their kana,
  the title screen's mode pictures, the icon's star box) are in the code only **sealed**, XORed with a key made from
  the ROM itself. They only open with the real game. Without it they're just noise.

### How the 40 Year art is made from your ROM

None of the 40 Year art is in the download. It's made on your computer, from your copy of the game, the first time you
start it. A progress screen shows you each step.

1. **Play the game.** The program runs the game's own recompiled code in the background and plays all 17 levels, the
   shop and the map screens with a scripted Alex, keeping every screen's tiles and colors as the game draws them.
2. **Redraw the tiles.** Every background tile is redrawn by rule, in code. Lit from the top left, shaded to the
   bottom right, snapped to the Mega Drive's colors, with variants so walls don't repeat.
3. **Paint the scenery.** The parallax skies, hills, lakes and castles behind the levels are built from the game's
   own scenery tiles.
4. **Water, slime, lava, clouds and items** are redrawn from the ROM's own tiles the same way.
5. **Write the pack.** `alexkidd16.pack` (about 7.8 MB) goes in the data folder (next to the program in the
   downloads), with `alexkidd16.pack.id` saying which version made it.

It takes about 30 seconds on a modern machine, up to a minute and a half on a slow one, and it only happens once. A new
version of the program makes it again, since the rules may have changed. Delete `alexkidd16.pack` if you want it made
again. If the program's folder can't be written to (say it's unzipped somewhere read-only), it uses your user data
folder instead. If the pack can't be kept (a full disk, a folder that can't be written to), it isn't made again for a
minute at every start. The next start asks first, and Not now leaves it until Picture > Art asks for it.

The sprites aren't in the pack. They're shaded live on the graphics card from the game's own sprites, every frame.
The menus' sound effects are the game's own too, played by its own sound engine from your ROM when it loads.

## How it works

The recompiler is built on [lhsazevedo/akmw](https://github.com/lhsazevedo/akmw), a disassembly of the
game that assembles back to the original ROM byte for byte.

1. **Assemble.** `tools/akasm`, a small WLA-DX-compatible assembler, builds the disassembly (checked by SHA-1) and
   writes a map of every label and exactly which bytes are code and which are data.
2. **Recompile.** `tools/akgen` turns all 13,208 of the game's instructions into C++, one function per basic block
   (3,830 of them), named after the disassembly's labels with its source in comments, each block carrying its exact
   cycle count. The Z80's behavior comes from one table that also generates an interpreter, checked against an
   independent Z80 core on every opcode.
3. **Run.** The recompiled game runs on a Master System written just for it, with the VDP (keeping a record of every
   line), the PSG, the mapper and the pads. `akrun --lock` runs it beside the interpreter and compares RAM, video
   memory, registers and cycle counts every frame, and they're identical. A bot's run of the whole game, power-on to
   the ending (256,998 frames), is checked the same way.
4. **Change it without touching it.** New behavior goes in through patches that name places by the disassembly's
   labels (`tools/akgen/patches`). Early enemy loading for widescreen, the translated messages, and the hooks Miracle
   Run and the Arena use. Each one can be switched off at run time, and with them off the game is the original, cycle
   for cycle.
5. **Draw it again.** The renderer reads the game's video memory every frame and draws it fresh. The 40 Year art, the
   widescreen sides from the level map, the in-between frames, shadows, skies and weather, through SDL_GPU (Metal on a
   Mac, Vulkan on Windows and Linux) or OpenGL 3.3. The shaders are written once in GLSL and compiled for every API
   into a committed header, so building needs no shader tools.

Miracle Run and the Arena are built on the game's own engine. Its level format, its loader, its enemies, its physics,
its sounds. There's more in [docs/ENGINE.md](docs/ENGINE.md), [docs/RANDOM-LEVELS.md](docs/RANDOM-LEVELS.md),
[docs/i18n-design.md](docs/i18n-design.md) and [docs/TESTING.md](docs/TESTING.md).

## How it's tested

- **Hundreds of hours of play**, by me, across every level, both arts, every aspect ratio and every frame rate I could
  get a screen to do, on Windows, macOS, Linux and the Steam Deck.
- **Identical to the original, every frame.** `akrun --lock` runs the recompiled game beside an interpreter and
  compares the memory, the video memory, the registers and the cycle count on every frame. A bot's run of the whole
  game from power-on to the ending, 256,998 frames, is checked the same way. With the patches off, it's the 1986 game
  cycle for cycle.
- **Every Z80 instruction** is checked against an independent Z80 core.
- **Rewind.** A check rewinds over and over through a long recorded run and makes sure every picture, wings included,
  is exactly what the straight run gave.
- **Miracle Run.** Every stage is walked by a checker and has to be winnable, 3,900 stages over 300 seeds on every
  build, none blocked. Rules taken from the game's own levels are counted against the made stages too.
- **The Arena.** Matches of four CPUs are played out and logged, every pickup, hit and fall.
- **Translations.** A check goes through every string in all 13 languages and flags any problem, like a letter the
  font hasn't got.
- **The art.** The pack made on your computer is compared with the art scripts' own, and every art fix comes with
  pixel-exact before and after pictures.
- **Nothing from the ROM** in the code or the downloads, checked for any 32-byte stretch of it.

## Build from source

You'll need a C++20 compiler, Python 3, SDL 3 and your ROM.

```sh
git clone --recursive https://github.com/mr-finster/akmw40.git
cd akmw40
make -j8 ROM=~/path/to/alex-kidd.sms          # or put the ROM in roms/ and just: make
build/bin/alexkidd
```

- **Mac.** `brew install sdl3` first.
- **Linux.** SDL 3 from your distribution (or from source), then `make -j8 CXX=g++ ROM=...`.
- **Windows** is cross-built with mingw-w64 (`tools/win/build.sh`). The Mac and Linux releases come from
  `tools/mac/package.sh`, `tools/linux/build.sh` (x86-64) and `tools/linux/build_arm64.sh` (ARM64), the Linux ones in
  Docker.
- **Direct3D 12.** Builds with `DXC=...` (the DirectX shader compiler) get D3D12 shaders too. The releases don't.

`make ROM=disasm` builds Rev 1 from the disassembly alone. A Rev 0 ROM builds a Rev 0 game.

### Tools

- `build/bin/akrun` runs the game headless, for tests and recordings. `--frames`, `--press`, `--shot`, `--video`,
  `--lock` (against the interpreter), `--gl` (the remastered picture), `--arena`, `--miracle`, `--langtest`.
- `build/bin/akplay` is a bot that plays the game at about 3,600 frames a second.
- `build/bin/akpack` is the 40 Year art maker, the same one the game runs on first start.
- `tests/run_z80_diff.sh` checks the Z80 table against an independent core, every opcode.

## Known issues and limits

- If the picture looks off, `AK_GFX=opengl` switches to OpenGL. Please let me know what you see.
- If it slows down on an older or low-power PC, press **F3** to turn shadows off first, that's the quickest win. If it
  still struggles, start it with `AK_SCENE_SCALE=2` (or `3`) to draw the picture smaller before it's scaled up. It looks
  the same with the sharp filter and takes a lot less work.
- Rumble hasn't been tried on every pad.
- In widescreen, enemies out at the sides stand still until they reach the original 256 pixels, since the game only
  moves what it can see. Some screens (going down, the octopus, castles, Janken) don't load enemies early.
- No save states or rewind in the Arena.
- The translations are machine-assisted and haven't been reviewed by native speakers yet.

## Thanks

- **[lhsazevedo/akmw](https://github.com/lhsazevedo/akmw)**, the disassembly all of this stands on, and everyone it
  thanks. SMS Power!, Calindro, Paul Baker's research, Emulicious.
- [superzazu/z80](https://github.com/superzazu/z80) (MIT), the reference core the tests check against.
- [emu2413](https://github.com/digital-sound-antiques/emu2413) by Mitsutaka Okazaki (MIT), the YM2413 the FM music
  plays on, and Nuke.YKT's VRC7 voices in it.
- [SDL](https://libsdl.org) (zlib).
- puff by Mark Adler (zlib, from [zlib](https://github.com/madler/zlib)'s contrib), the inflate that opens a zipped ROM.
- [Fusion Pixel](https://github.com/TakWolf/fusion-pixel-font) by TakWolf (SIL OFL 1.1), for the Chinese, Japanese and
  Korean letters.
- Sega and the original team, for Alex. Happy 40th, Alex.

## License

The code in this repository is [MIT](LICENSE). Third-party code keeps its own license (`third_party/`). Alex Kidd,
Miracle World and Sega are trademarks of Sega. No game data is included or distributed (the icon is the game's star
box, redrawn), and you need your own copy of the game to play.
