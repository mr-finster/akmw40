# Testing by playing: akplay and the checks over its playthroughs

The scripted runs (`--press` lists in tools/pack) only ever see the first stretch of each stage. To find the
subtle bugs the game is played through by a program, and the checks run over what it played.

## akplay: the player (src/tools/akplay.cpp, `make akplay ROM=disasm`)

No renderer, no window: the game alone, about 3600 frames a second. From where it stands it tries bursts of
input (a second or two: walking, jumping, punching, walking while punching through walls, walking with up pressed
now and then for doors) from an in-memory snapshot, scores each, takes the best and goes on.

- The score: the screen scrolled (the VDP's own scroll), places in the stage not reached before (16-pixel
  squares), a stage cleared far above, a life lost far below (Alex's ALEX_DEAD state 0x0F, or the game's state 6:
  a burst that leaves him falling to his death 12 frames on counts too). In a shop, on a vehicle: a bonus.
- Every burst dies: back a step (and further while the steps behind keep failing). No headway for 150 steps
  (a wall the stage needs something for): back to three fifths of the way, to try that stretch again.
- `--money`: the purse kept full (stage 2's motorcycle is bought in its shop). akrun needs the same pokes to
  replay it: OUT/play.args.
- `--explore`: after what hasn't been seen more than getting on: each new (stage, game state, Alex's state) and
  each new area (the stage's layout pointers and bank: shops, rooms, castles, secret places). Each one found is
  saved where it was reached (OUT/find_NNNN.state and .movie) and listed in OUT/finds.txt.
- Writes OUT/play.movie (a byte a frame: the pad bits, 0x80 pause), OUT/stageNN.state and .movie as each stage
  starts; `--resume OUT/stageNN.state` goes on from one.

    build/bin/akplay --rom build/disasm/rev1.sms --out build/play --money [--explore] [--resume build/play/stage02.state]

## Replaying: akrun --movie

    build/bin/akrun --rom build/disasm/rev1.sms --movie build/play/play.movie $(cat build/play/play.args) \
      --frames N --gl --aspect 1.7778 --size 640x360 --art build/pack/alexkidd16.pack --shot A-B --out DIR

The enhanced frame is only built in the 2000 frames before a shot (unless a trace, video or bench needs every
one), so a long playthrough replays in under a minute. A saved state (stageNN.state, find_NNNN.state) loads in the
app too: copy it over its quicksave.state and press F8.

## The checks over a playthrough

- `tools/check/wings.py MOVIE OUT [--args play.args] [--every N] [--art PACK]`: every scene change (the game's
  state changing: the map, a stage's start and end, rooms, shops) and windows of play, frame by frame,
  widescreen. Each frame against the one before moved by the VDP's real scroll: a wing that changes more than the
  game's screen is a glitch. And with the game's own art, the middle against the game's own picture, two frames
  running: a sprite missing or doubled, a tile wrong. OUT/report.txt and OUT/bad_F.png.
- `tools/check/sprite_sheet.py OUT [--movie M]`: every sprite shown, the game's and the 40 Year one side by side.
- `tools/pack/tiles_check.sh`, `tools/pack/gradients.py`: the pack's see-through tiles and the sky's gradients.

## What it has found so far

- As stage 2 began the left wing showed stage 1's wall for a frame (a blank screen matched to the old map):
  fixed in akwide.cpp.
