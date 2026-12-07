# The engine: generated routines, patches, the checker, and the way to a real widescreen

## The rule: no game code in this repository

This is a recomp: everything made from the game is made from the player's own ROM at build time, in `build/`,
never committed (the README promises it: no ROM and nothing made from it). That goes for code too:

- **No hand-written copies of the game's routines.** A C++ transcription of a routine (its logic, its tables, its
  constants, its sprite pointers) is the game's code, whatever language it is in. It does not go in `src/`.
- **Readable game logic is a generator's job.** `tools/akgen` turns the player's ROM and the disassembly (an outside
  submodule) into C++ at build time: the blocks the game runs on (`build/gen/ak_rec.cpp`) and the same code as
  readable routines (`build/gen/ak_routines.cpp`). Developers read and debug those on their own machine.
- **What we change is our own code**, in `src/engine/hooks.*`, reached through small patch descriptors in
  `tools/akgen/patches/*.patch` that name places by the disassembly's labels ("at label X call our hook", "the N
  instructions at label X are ours to do"), applied when the code is generated, each switchable at run time with
  the original kept beside it.
- Names are fine: labels and RAM variables by name (`sym::v_horizontalScroll`, `spawnEntityAt`), as the renderer
  already uses them. Values, logic and data from the ROM are not.

The first batch of this work was hand-written routines (an entity updater, the collision test, spawnEntityAt and
others). They passed the checker with no mismatch over the whole-game movie, which proved the method, but they were
transcriptions: they live only in `build/engine-experiment/` (never committed) and the build doesn't use them.

## What there is

```
tools/akgen/akgen.py       the recompiler: blocks (ak_rec.cpp), names (ak_syms.h: RAM variables, routines, constants
                           incl. struct fields as Entity_flags), costs (ak_cost.h), routines (via routines.py),
                           patches (via patches.py)
tools/akgen/routines.py    the game's routines as functions: build/gen/ak_routines.cpp
tools/akgen/routines.txt   routines left as blocks (`skip LABEL  # why`): labels only
tools/akgen/patches.py     the patch format; tools/akgen/patches/*.patch the patches
src/engine/engine.*        the override layer: a registry keyed by entry (ROM offset + CPU address, as rec.cpp),
                           the runner, the line clock, safe(), roll back
src/engine/verify.cpp      the checker
src/engine/state.h         machine snapshots (the VDP and PSG copied only once a routine touches a port)
src/engine/cost.h          a block's cost (T-states, taken extra, R increments, next, target, how it ends)
src/engine/hooks.*         our code behind the patches
```

### The override layer

A replacement is a `void fn(engine::Ctx&)` registered with its routine's entry. When the CPU (with replacements on)
reaches that entry at a block boundary, the replacement runs the routine to its `ret`; whatever it calls runs as
that routine's replacement if it has one, else as the original's blocks (`run_routine`). Its result must be
exactly the original's: every RAM byte (the stack included), the VDP, the paging, every register (F and WZ
included), the cycle count and R.

The replacements today are all generated: `build/gen/ak_routines.cpp` registers one per routine it could turn into
a function. On and off at run time: `AK_ENGINE=1` (every one), `AK_ENGINE=name,name` (those), or akrun
`--engine SPEC`; default off. `game::Game::engine` picks the runner.

### Cycles and R: the cost scheme

The game reads the R register for randomness (`ld a, r` in spawnEntityAt, entity0x42) and the frame's timing
depends on the cycle count, so a replacement must leave both exactly as the original. Two parts:

- **Costs per block.** akgen knows every block's T-states and R increments; it writes them (`build/gen/ak_cost.h`,
  `k::label`, `k::label_child`, `k::label_xNN` for a block NN bytes past a label, with its instructions in a comment):
  T-states with the branch not taken, the extra when taken, R increments, the address after it, its target. The
  generated routines carry each instruction's own cycles inline; our own code that stands in for instructions
  (a `replace` patch) pays for the blocks it replaces with `Ctx::pay(k::name, taken)`. A block now also ends after
  every `ld a, r`, so a replacement has paid exactly for everything before the read when it reads R.
- **The line clock.** The machine runs the CPU a line at a time: each line's run stops at the first block boundary
  at or past the line's end, and the next line's end is counted from where it stopped. So when a block straddles
  two line ends (some do: clearEntity's is 369 T-states) the line grid shifts, and that is part of the game's
  timing here. A replacement runs whole across lines, so it ticks a `LineClock` at the end of each of the
  original's blocks (`NEXT()` in the generated code, `Ctx::pay` in ours, `run_routine` for blocks): how many line
  runs the original would have ended inside it. The machine then skips that many line runs but one
  (`Machine::cpu_lines_ahead`) and is exactly where the original would have been. (Without this the first lockstep
  run drifted by a line at frame 757.)

### Interrupts and roll back

The game's logic runs with interrupts on; when a frame's logic overruns, the frame interrupt lands mid-routine. A
replacement only stands if nothing could have come in while the original ran (`engine::safe`): no line run started
at or after line 193 (the frame's end and the frame interrupt), none at line 0 when the pause NMI is due, none at
all when line interrupts are on or when it touched a port (the VDP draws and the PSG plays a line at a time: a
write must land in its own line). Otherwise the machine is put back (a snapshot taken before every replacement:
CPU and RAM, the VDP and PSG once a port is touched) and the original's blocks run, interrupts and all. A
replacement gives up as soon as it is unsafe (`Ctx::stop`), so a routine that waits for the interrupt doesn't
spin; one that has given up 16 times without ever standing is retired for the session (waitForInterrupt and the
state routines that call it).

A routine that leaves by another way than its `ret` (the sound driver's commands drop their return address) is
handled as the original's run would see it: a replacement ends when the stack rises above its entry frame at a
block boundary, and a caller whose callee came back elsewhere goes on from there as blocks in its own frame.

### The checker: `akrun --verify-engine SPEC`

Every time the machine reaches a replacement's entry, the checker snapshots the machine, runs the ORIGINAL's blocks
to the routine's return (no replacements inside), keeps that result (all RAM, VRAM, CRAM, VDP registers and
address latch, the PSG and I/O control, the paging, every register, WZ, PC, SP, cycles, R, the line runs ended, the
port writes in order), puts the machine back, runs the replacement, compares, reports the first mismatches with the
entry registers and the differences (`engine: MISMATCH frame F, NAME (...): RAM c305 01 vs 02 (was 00); r 29 vs
2a ...`), and goes on from the original's result, so a mistake doesn't spill into the next check. If the original
couldn't have run whole (`safe()`), nothing is compared ("deferred") and the original runs as it would.
`AK_ENGINE_REPORT=1` lists every routine's counts. A deliberately broken replacement (an animation timer of 2, one
extra R increment) is caught on its first call.

### The lockstep: `akrun --engine-lock SPEC` and `--patch-lock SPEC`

Two machines over the same inputs (and pokes), the replacements (or the patches) on in one and off in the other,
compared after every frame: RAM, VRAM, CRAM, the VDP's registers, address and status, every Z80 register, the
cycle count, the paging, the PSG (its timing state too). The first difference is reported; must be none to the end.

### Running them

```
make akrun AKRUN_EGL=1 ROM=disasm CXX=g++
A="--rom build/disasm/rev1.sms --movie build/route16/e2/play.movie $(cat build/route16/e2/play.args) --frames 256998"
build/bin/akrun $A --verify-engine all          # every call of every routine against the original
build/bin/akrun $A --engine-lock all            # frame by frame, the engine on and off
build/bin/akrun $A --patch-lock observe         # frame by frame, the observe patch on and off
AK_ENGINE=1 build/bin/akrun $A --patch-lock observe   # both: the generated routines and the patch on, vs plain
```

Results (rev 1, the bot's whole-game movie, power-on to the ending, 256998 frames): `--verify-engine all`: 549
generated routines, 88 of them reached, 9,333,116 calls compared, 0 mismatches; `--engine-lock all`: identical every
frame to the end; `--patch-lock observe`, with and without AK_ENGINE=1: identical every frame, the same 3549 entity
events either way.

## The generated routines (tools/akgen/routines.py)

One C++ function per routine (every call target, rst vector and jump-table entry whose code it can follow), with:
its blocks in ROM order and the disassembly's labels as C++ labels (`updateRiceBall_skipInit:`), branches inside it
as gotos (the target of a backward one marked `// (a loop)`), calls as calls (`if (e.call_to(0x7cc2, 0x5bf2, sp0))
return;   // checkEntityCollision`), jumps into other routines as tail calls, the source line over each
instruction, and the names the source uses in place of the numbers: RAM variables (`wr8(v_gameState, c.a)`), struct
fields (`c.ix + (Entity_isOffScreenFlags_low)`), constants (`c.l = SCORE_1000`). The instruction semantics are
z80tab.py's, the same as the blocks'. Left as blocks: routines with halt/ei/di/reti/retn/ld sp, ones that run into
data, over 400 blocks, ones with a `replace` patch in them, and the names in routines.txt.

Where it goes next (each step verified the same way): structured control flow (if/else and while from the gotos
where the graph allows), flags computed only where something reads them (a liveness pass over the routine and its
callers; the checker keeps it honest), struct access as `ent.xPos.high` from the disassembly's .STRUCT (generated,
like ak_syms.h), and 16-bit pairs as one value.

## Patches (tools/akgen/patches.py)

```
patch NAME                    AK_PATCH=NAME (or all), akrun --patch NAME; off by default
hook  PLACE FN                before the instruction at PLACE, engine::hooks::FN(Ctx&, const PatchSite&) runs
replace PLACE COUNT FN        the COUNT instructions from PLACE are FN's to do (pc at PLACE in, where the game goes
                              on out: normally PatchSite::end; it pays for them with Ctx::pay to keep the timing)
PLACE: label | label@child, optionally +N bytes, at an instruction's start
```

Each place starts a block; with the patch off the block runs the game's own instructions, so the original is
always there to verify against. Hooks are called from the generated routines too; a routine with a `replace` in it
stays blocks. `tools/akgen/patches/observe.patch` is the demonstration: two hooks that record every entity placed
(spawnEntityAt, at its slot choice) and cleared (clearEntity) without touching the machine, and a replace over the
two instructions where an entity crossing the screen's edge is destroyed or counted off it (`_LABEL_27D0_+0x1d`,
the place the widescreen work changes), stood in for by our generic `interpret` hook (the instructions run through
the interpreter): the patch path end to end, with the game's own behaviour. `--patch-lock observe` holds it to the
original frame by frame.
`tools/akgen/patches/spawn.patch` is the first that changes the game (below, "Spawn earlier"); the app turns it on
with the wide view (main.cpp set_spawn), akrun with `--patch spawn`.

## Converting the rest

There is nothing to convert by hand any more: every routine the generator can follow is already a function, and
the checker covers whatever the movies reach. The order for making the generated code better, most used first:
the entity engine (updateEntities and the routines it calls every frame: _LABEL_27D0_, _LABEL_273A_,
updateEntitySprites, handleEntityAnimation, checkEntityCollision), the entity updaters (one per type through the
jump table), Alex, the scroll and name table (updateScroll_LABEL_67C4_, updateNametable_LABEL_6B49_, the scroll flag
updaters), the entity loaders (loadNewEntities), then the state machines, text boxes and shop, the sound driver.
Each improvement to routines.py is checked over the whole movie (`--verify-engine all`, `--engine-lock all`) and
the stage movies in build/play*/ before it goes in.

## Step 2: widening the game's own view (feasibility)

Today the wings are the renderer's guesswork: akwide.cpp reads the VDP back, matches the visible name table against
the level map to find the camera, and draws enemies that the game keeps frozen off its 256 pixels. The plan is to
make the wings the game's: entities alive and updated there, the camera and the level read from the engine's state,
the VDP left to draw the middle 256 pixels as ever.

### Where the 256-pixel screen is assumed

- **The camera and the column loader**: `updateScroll_LABEL_67C4_` adds the scroll speed to v_horizontalScroll,
  every 8 pixels loads the next column (v_levelData_C0B4_/C0B5_ index the decompressed layout,
  v_columnsToLoadToNametable, v_columnToDraw), and at each 256-pixel boundary changes v_horizontalScreenNumber and
  sets bit 7 of v_currentScreenNumber ("a new screen is coming in"), decompressing the next screen's layout
  (`_LABEL_6BEF_` into v_decompressedLevelLayoutData). `updateNametable_LABEL_6B49_` writes the column into the
  name table's mirror at $C800 (32 entries a row: the VDP's name table is 32 tiles wide, 256 pixels, and can't hold
  more). The scroll flag updaters (scrollFlagsUpdaters.asm, per level) stop the scroll at v_levelWidth.
- **Spawning**: `loadNewEntities` (per level through v_entityLoaderPointer; loadEntitiesNormal_LABEL_6F48_) runs
  when bit 7 of v_currentScreenNumber is set: the new screen's entity descriptors go into free slots among
  v_entities.7-16 (ten), x placed relative to the scroll (xPos.high = scroll + descriptor x - offset), already
  flagged off the screen (isOffScreenFlags = v_addedEntitiesShouldBeOffscreenHorizontally: +1 to the right, -1 left,
  by scroll direction). So enemies exist only from the moment their screen starts to scroll in.
- **The activation window**: Entity.isOffScreenFlags (C309/C30A for the first slot) counts screens off to the side
  and up/down. `_LABEL_27D0_` / `_LABEL_273A_` move every entity against the scroll in 8-bit screen coordinates: when
  x wraps past 0 or 255 the count changes, or the entity is destroyed if its flags bit 1 says so (the "destroyed at
  the edge" that the renderer's ghosts paper over). Nearly every updater returns early while the flags are non-zero
  (frozen), and `updateEntitySprites` / `_LABEL_283B_` draw only on-screen entities, clipping each piece by the
  carry of its 8-bit x. `checkEntityCollision` compares 8-bit x positions (with a clamp at 255). `_LABEL_6671_`
  (a vertical level's screen change) destroys every entity that is off the screen.

### What to change, as patches (our code, none of the game's)

1. **Publish the camera** (a hook at the end of updateScroll_LABEL_67C4_ and of the vertical scroll): the world
   position = screen number x 256 + v_horizontalScroll, and the level layout pointers. The renderer draws the
   whole wide view from the level map at that camera (akwide's map unpacking stays; its content matching and its
   tracking heuristics go), the VDP's picture in the middle.
2. **A wider activation window**: keep a 16-bit world x per entity slot in a table of ours (outside game RAM,
   saved with the state), kept by a `replace` at the edge test in `_LABEL_27D0_` (the observe patch's place):
   inside W pixels of the screen (W = the wing for the window's aspect: about 85 for 16:9) the entity stays
   "on screen" (isOffScreenFlags left 0, not destroyed); beyond, the original rule. The same for `_LABEL_273A_` in
   vertical levels.
3. **8-bit positions in the wings**: an entity at x -20 has xPos.high 236, so anything that compares x in 8 bits
   is wrong there: `checkEntityCollision` (replace its x test with ours on the world x), updaters that compare
   their x with Alex's (the scorpion, frog, bird: to be listed by reading each through the generated code; each a
   small replace), and the sprite writers (their carry clip already hides wing pieces from the SAT; the renderer
   draws wing entities from our table and their sprite descriptors, as it does now from the RAM).
4. **Spawn earlier** (done: `tools/akgen/patches/spawn.patch`, `patch spawn`, our code in hooks.cpp
   spawn_before/spawn_after; the app turns it on with the wide view, see below). While the camera scrolls right and
   is within W pixels (`engine::hooks::spawn_window`, AK_SPAWN_W; the app: the view's side past 256 + 21, 64 at
   16:9) of the next screen's load, the game's own loader runs for that screen (v_currentScreenNumber set to the
   next screen with bit 7 for the call, put back after). The coordinates: v_horizontalScroll is 8.8 (C0AF the
   fraction, C0B0 the scroll register, going down as the camera goes right) and the loader writes xPos = (desc x +
   C0B0 - v_newEntityHorizontalOffset).C0AF with isOffScreenFlags low $FF, high 0 (one screen to the right) when
   scrolling right; every frame _LABEL_27D0_ moves the entity by the scroll's speed and counts $FF up to 0 as xPos
   goes below 0. So one loaded d units of scroll early has xPos d larger and reaches exactly the boundary load's
   place at the boundary; frozen (the updaters wait while off the screen), it goes live when it would have. d is
   at least the scroll accumulator (C0AD, 0-$7FF) + 1 plus $800 for each column event before the loading one
   (v_levelData_C0B7_ counts 2 a column; the load is at the event where it's 0), and at most a frame's scroll more.
   An enemy whose xPos would be below d had wrapped (two screens to the right: the flag can't say it); it, and one
   within a frame's scroll ($500) of that, waits for a later frame or the boundary. Not for: a screen past the
   level's end (v_horizontalScreenNumber reaching v_levelWidth at the loading event takes the load back), special
   descriptors (bit 7 of the count: octopus arms, entity 28/29, the always-present one, the byte copy), other
   loaders (castles, Janken), other scroll directions (the Swamp, vertical stages), and when the free slots
   (v_entities.7-16) can't take the whole screen (the loader always places all of it; the unwanted ones are put
   back, their slots as they were). At the boundary every early one still there (a record of slots; by place after
   a saved state) is held aside, its slot made as it was, the game's own load runs with the same free slots as the
   original's, and each held one then takes its fresh copy's place in its own slot: the load places exactly what
   the original's would, nothing twice. AK_SPAWN_DEBUG=1 prints each decision; akrun prints the counts.
   Scrolling left (the Swamp, level 13): mirrored. The next screen is one less, loaded at the column event where
   v_levelData_C0B4_ goes below 0 (taken back when v_horizontalScreenNumber is 0), d at least $800 - the
   accumulator plus $800 an event before it; the loader gives page $01 (one screen to the left), C0B0 goes up as the
   camera goes left, so an early one's xPos is d smaller; one whose xPos + d would pass $FFFF (two screens left)
   waits. Special descriptors: the chain ($81 and $84: 5 bytes, one entity into slot 29/30 or 6; the byte copy to
   D8A0: 2 + its count; $82 the octopus's arms: 2 bytes) is read to its plain group, and an early load goes on
   from there (a hook at `_LABEL_6F86_`, the loader's descriptor loop, sets hl to the plain group the first time):
   the special ones (and the D8A0 copy) run only at the boundary, as ever. The octopus's arms are left alone (they
   take slots 7-14 whatever is in them). Not done: loads while scrolling down (level 1's descent, the drops to a
   lower screen in Lake Fathom 2 and the River): the wide view adds nothing above or below the 192 rows, so
   nothing pops in there; the loader doesn't place them by the scroll (y = the descriptor's, page high +1), so an
   early one would need a y of ours; and `_LABEL_6671_` (a drop to the screen below) destroys every off-screen
   entity, early ones included (the record then finds their slots empty and the game's load places them).
   Found: the game never loads a screen to the left while scrolling right; the left loads are the Swamp's (scroll
   flag left: page $01) and the castles' (their own loader); the descriptors are per screen number either way.
5. **Columns**: nothing to change in the game; the wings' tiles come from the level map in the renderer. Broken
   blocks: the renderer keeps copying visible tiles into its map (as now) so changes made on screen persist.

### Risks

- **It changes the game** (by design): with the window wider, cycles and R change, so randomness and slowdown
  differ from the original and recorded movies desync. Keep it a mode (patch on/off) and record the bot's movies
  with it off; the checker and the locksteps run with it off.
- **More entities alive, more CPU**: the real game slows down when logic overruns a frame; ours would too, sooner.
  Options: give the CPU more cycles per frame in widescreen mode (a machine setting), or accept it.
- **Fairness**: enemies hitting Alex from the wings, projectiles from enemies the player couldn't see before. Wings
  could be "alive but harmless" (collision only inside the 256 pixels) as a choice.
- **Slots**: ten for screen entities; with lookahead and wings both sides, loaders may find none free and drop
  enemies the original would have had.
- **Per-entity 8-bit logic**: every updater that compares positions needs a look; the generated routines and the
  checker make finding them mechanical, but it is the bulk of the work.
- **Special levels**: the Swamp scrolls left, the peticopter and boat levels force the scroll, castles and vertical
  levels change screens differently (`_LABEL_6671_`), bosses and Janken use fixed screens: each needs a check with
  the patch on.
