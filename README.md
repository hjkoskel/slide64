# slide64: Slicks 'n' Slide for the Commodore 64

A cut-down C64 version of the game, written in C with cc65. PAL only,
multicolour character mode, one shared character set, tracks loaded from disk
one file each.

This directory stands on its own: everything the C64 build and its tests need
is in it. The Linux port (`../linux` in the full repository) is only the
reference the tracks were converted from and the physics is checked against;
see [Optional: the Linux port](#optional-the-linux-port). The design notes are
in `C64PORTPLAN.md` next to this directory, when it is there.

## Building

The C64 build is standalone: it needs cc65 (`cl65`) and VICE (`c1541`, plus
`x64sc` for `make test`). The converted tracks, the shared charset and the car
sprites are kept in `data/`, so no other port is needed. The host tests need
gcc and node.

```
make             # program + disk image: build/slide64.d64
make test        # headless VICE run of a scripted race (screenshot)
make hosttest    # PC run of the race logic on every track (computer-car laps)
make edittest    # the track editor's file codec on every track in data/ (node)
make preview     # previews/: a PNG of every .trk in data/, as the C64 shows it
```

`make clean` removes the programs, disk images and screenshots from `build/`.

### Optional: the Linux port

These targets use the Linux port's code and game data, and raylib. The port
is looked for in `../linux`; `make tracks LINUX=<dir>` uses another path.
Without it they stop with a message. Nothing above depends on them.

```
make tracks      # convert the original tracks again: data/*.trk, chars.prg,
                 # sprites.prg, report.txt; converter previews in build/previews/
make importtest  # the editor's import of the original .SS tracks vs. data/
make physcompare # the C64 car model vs. the original race engine, same manoeuvres
```

`make tracks` rewrites `data/`. It leaves `tracks64/` alone. The current
`data/` is exactly what it produces.

`tracks.txt` lists the tracks in the order they go on the disk. The disk
script adds them while they fit. A side holds at most 144 files; the program
needs 3 of them (program, charset, sprites).

## Files

| Path | What |
|---|---|
| `data/` | The disk's data, kept in the tree: 195 converted tracks (`.trk`), the shared charset `chars.prg`, the car sprites `sprites.prg`, and `report.txt` (size, colours and character match per track). |
| `tracks.txt` | The tracks in disk order. |
| `tools/trackconv.c` | PC converter, `make tracks` (optional, needs the Linux port). Builds each track with the Linux port's `track_scene.c` and reduces it for the C64 (see below). |
| `tools/mkdisk.sh` | Writes a d64: program, `chars`, `sprites`, then USR track files. |
| `src/main.c` | Start-up (PAL check, VIC bank 3, font from ROM), menu from the disk directory, race loop, HUD. |
| `src/track.c` | Track loader: reads the USR file as it arrives and unpacks straight into map, screen and colour RAM. |
| `src/car.c` | Car physics, walls, layers (bridges), checkpoints, laps, car-to-car contact. |
| `src/ai.c` | Computer drivers: follow the track's AI zones; back off and use recovery points when stuck. |
| `src/fast.s` | Assembly: quarter-square signed multiply; raster interrupt that counts frames during a race. |
| `src/weapons.c` | Machine gun and mines: bullets, mine cells, hits, damage. |
| `src/sound.s` | SID player: two engine voices and an effects voice, run from the raster interrupt. |
| `src/car_step.s` | The car step in assembly; must equal `car_update_c` bit for bit (checked by the CU_DIFFTEST build). |
| `src/tables.c` | Sine table. |
| `tests/host_race.c` | The race logic compiled for the PC with 16-bit `int`, run on a converted track. |
| `tools/hosttest.sh` | Runs `host_race` on every track and summarises the computer cars' laps. |
| `track64edit.html` | Track editor for the C64 `.trk` files (see below). |
| `tools/trkpreview.js` | `make preview`: renders every `.trk` in a folder to PNG with the shared charset (node, no extra modules). |
| `previews/` | Output of `make preview`, made again on every run. |
| `tracks64/` | Hand-tuned tracks from the editor; they replace the converted ones on the disk. |
| `tests/track64edit_test.js` | Round-trip test of the editor's file codec. |
| `tests/track64import_test.js` | `make importtest`: the editor's import of original `.SS` tracks against `data/` (needs the Linux port). |
| `tests/physprobe_orig.c` | `make physcompare`: the manoeuvres through the original race engine (links the Linux port). |
| `tests/physcompare.c`, `tools/physcompare.py` | `make physcompare`: the same manoeuvres through `car.c`, and the comparison. |
| `build/` | Everything the Makefile makes; created by it. |

## Memory map

| Range | Use |
|---|---|
| `$0040–$007F`, `$00FB–$00FE` | zero-page scratch: car step, sound pointer |
| `$0801–$BFFF` | program, data, C stack (top `$C000`; BASIC ROM stays off) |
| `$C000–$C3FF` | screen |
| `$C400–$CBFF` | car sprites, 32 headings |
| `$CC00–$CC3F` | bullet sprite |
| `$E000–$E5FF` | shared track characters 0–191 (RAM under the Kernal) |
| `$E600–$E7FF` | font: screen codes 0–63 copied from the character ROM at start |

## Track conversion

- **Collision map:** 80×48 cells of 4×4 px. Each byte is an index into a
  per-track table of info bytes, one for each layer:
  - upper layer (material map): wall, drop to ground (material 0), finish
    line (17), handling class;
  - ground layer (surface map): wall, climb to upper (19), hidden under a
    deck (material ≥ 2), handling class.

  Walls (2, 22–26), the finish line and ramps (19) win over a plain majority.
- **Display:**
  - The original pixels are matched to the C64 palette by hue, so dithered
    grass becomes flat green.
  - Each 8×8 cell becomes a multicolour character: background plus two
    per-track shared colours, plus the cell's own colour (0–7).
  - The shared colours favour colours 8–15, which a cell cannot show on its
    own.
  - Bridge-deck pixels must use the foreground codes, so a car under a deck
    hides behind it (sprite priority).
- **Character set:** one set for all tracks (192 characters), chosen
  greedily to minimise mismatched pixels. Measured: 57 % of cells match a
  shared character exactly; the rest use the nearest one.

## Editing tracks

`track64edit.html` fine-tunes a converted track for the C64. It works in the
same way as the PC game's track editor (`trackedit.html` in the repository
root) and runs in any browser.

**Start it** by serving this directory over HTTP, e.g.
`python3 -m http.server` here, then open
`http://localhost:8000/track64edit.html`.
- It loads `data/chars.prg` and `sprites.prg` by itself and lists the
  tracks from `tracks.txt`. `track64edit.html#CITY` opens CITY directly.
- Editing C64 tracks needs nothing else.
- Opening an original `.SS` track also needs the game data (`SLICKS.DAT`,
  `SLICKS.000`). Load or drop them on the page. If the repository root is
  served instead (`http://localhost:8000/slide64/track64edit.html`), they are
  loaded from `linux/data/` by themselves.
- Opened as a file (no server), `chars.prg` and `sprites.prg` have to be
  loaded by hand too.

**Opening tracks.** "Open track…" (or dropping a file on the page) takes
both formats and tells them apart by content, not by file name:
- a C64 track (`.trk`, starts with `S6`) opens as it is;
- an original Slicks 'n' Slide track (`.SS`, `SS~` signature) is converted
  in the browser, exactly as `tools/trackconv` does.
  - The steps: the scenery from `SLICKS.DAT`, the material and surface
    maps from the masks in `SLICKS.000`, the collision pairs, the
    hue-matched colours, and the nearest shared character for each cell.
  - It needs `chars.prg` and both game files. If one is missing, the
    track is converted as soon as it is loaded.
  - A track made with the PC editor can go straight into the C64
    editor this way.
  - "Show → Original" puts the original scenery behind the overlays for
    comparison.
  - The conversion cannot add characters: a new track uses the nearest of
    the existing 192. Cells that match badly can be fixed by hand.

The "C64 tracks…" list opens converted tracks from `tracks.txt` (a copy in
`tracks64/` first, else `data/`).

**What it edits:**

| Mode | What |
|---|---|
| 1 Characters | Which of the 192 shared characters each 8×8 cell shows, with its own colour. The characters themselves are shared by all tracks and are not edited. |
| 2 Cell colour | The cell's own colour (0–7, colour RAM). |
| 3 Collision | The 80×48 collision map (4×4 px cells) and the pair table: for each pair, the upper-layer and ground-layer bits (wall, drop to ground / climb to deck, finish, hidden) and the handling class. Presets for common pairs; "Tidy table" merges identical pairs and drops unused ones. |
| 4–6 | Checkpoints, AI zones (with targets and the route), AI recovery points. |
| 7 Start | Position, heading (0–255), layer; the four cars are drawn where `car_start()` puts them. |

Also the three track colours (`$D021–$D023`), brush sizes, box fill
(Shift+drag), picking (Alt+click), undo/redo. The **Check** panel flags what
the game would refuse or mishandle, and shows the file's size in disk blocks.

**Workflow:** "Download .trk" saves the track as its own file. Put it in
`tracks64/` and run `make`. The disk build uses `tracks64/NAME.trk` instead
of `data/NAME.trk`, and `make tracks` never touches `tracks64/`. The
disk is full, so a larger track can push the last tracks in `tracks.txt`
off it.

**Previews of the tracks.** `make preview` removes `previews/` and makes it
again, with one PNG per `.trk` in `data/`.
- Each image is the C64 screen only (320×192, scaled 2×): the shared
  characters, colour RAM and the track's three colours.
- It reads whatever `.trk` files are there, converted or hand-made. For
  other folders, run `node tools/trkpreview.js <track dir> <out dir>`
  (the folder needs `chars.prg` too). Stale images never remain.
- A file that cannot be read is reported and gets no image.
- Checked: for the 195 converted tracks, the images are pixel-identical to
  the C64 half of `make tracks`' previews in `build/previews/`.

**Checked:**
- `make edittest`: all 195 converted tracks parse and rebuild byte
  for byte, so the editor's RLE equals the converter's. An edit survives a
  save and a reload.
- `make importtest` (Linux port): importing all 195 original `.SS` tracks
  in the editor's code gives files identical to those in `data/`, about
  80 ms each under Node.
- An edited CITY (other background colour, repainted cells) in `tracks64/`
  went onto the test disk and raced in VICE.

The checks also flag 11 tracks where an AI zone's target lies on a wall on
both layers, and one whose start is on a wall. These are candidates for the
computer-driver problems in the Status section.

## Physics

The car model follows the original race engine, as converted in the Linux
port: `race_runtime.c`, functions `integrate_car_motion`, `apply_throttle`,
`apply_brake`, `update_surface_physics` and `resolve_track_velocity`. It uses
vehicle 0's constants.

- **Drive scalar:**
  - throttle adds 160 per tick, up to the surface's limit;
  - coasting decays it;
  - braking first damps the car, then reverses.
- **World velocity:** `v = push + v·k`. The push points along one of 16
  headings, and `k` is 0.982 under drive and 0.967 coasting.
- **No sideways grip.** Turning only re-aims the push, and the old velocity
  keeps going. This is the original's long slide.
- **Steering:** about 181° a second, also when standing still.
- **Surfaces:** they change the drive limit, the steering and the drag. Ice
  speeds the car up; oil spins it.
- **Walls:** the velocity into the wall reverses at 10/16, and the velocity
  along it keeps 10/16.

The original runs about 91 ticks a second. A C64 step covers 3.64 of them,
done in closed form: `v·kⁿ + push·(1−kⁿ)/(1−k)`.

**Checked** with `make physcompare` (needs the Linux port). The same manoeuvres were run on an open
field through the original (Linux race code, vehicle 0) and through the C64
model: full throttle, a throttle turn, a lift-off slide, coasting and
braking.

| Measure | Original | C64 model |
|---|---|---|
| Top speed | ~130 px/s | ~130 px/s |
| Slip during the turn | −60…−86° | −57…−88° |
| Slip after the turn | −49° → −26° → −20° | −44° → −28° → −17° |
| Position difference | — | 3.7 px mean, 10.7 px max over 6.7 s |

## Speed

The race runs in steps of two PAL frames (25 Hz), the plan's CPU budget:
each step has about 39,000 cycles. Race time still counts in 1/50 s.

**Measured** in VICE with four cars, weapons and sound, during the busy
start of the race (pack combat): 1000 frames of race time take exactly 1000
PAL frames, i.e. full speed. VICE's profiler shows the race loop waiting
for the next frame about 45 % of the time, so there is room to spare. The
test build records the speed at `$02A6/$02A7`.

**The car step in assembly.** The car step (`src/car_step.s`) is the
assembly version of `car_update_c` in `car.c`.

- **Cost:** it uses about a third of the CPU in a race, against two thirds
  for the C version.
- **The C version stays** as the reference. The PC tests and
  `make physcompare` use it.
- **Bit-exact match.** `build/slide64d.d64` (`make build/slide64d.d64`)
  runs both on every call and compares every output, including the rounding
  of `mulfrac` and of cc65's shifts.
  - Result: 0 mismatches in 16,268 calls: 3000 random states (positions
    anywhere, including walls; every surface, flag, layer and input), then a
    scripted race.
  - The counters `cu_calls` / `cu_bad` are read with the VICE monitor; the
    first mismatch is copied to `$0340`.
- **Memory:** the step uses zero page `$40–$7F` and `$FD/$FE` as scratch.
  That is BASIC's area; BASIC doesn't run and the Kernal interrupt is off
  during a race.

- **Every car moves twice per step,** in two halves, so walls, checkpoints
  and finish lines are never jumped over. Bullets do the same (2 × 4 px).
- **No Kernal interrupt during races.** A raster interrupt counts frames
  instead. A slow step is caught up at once rather than costing extra
  frames.
- **Cheap data access:**
  - Car state is one small array per field, so cc65 reads it with indexed
    absolute addressing.
  - A map cell's column and row are the high bytes of the car's x and y.
  - Positions are compared as bytes (x/2, y). cc65 widens signed byte
    compares to `int`, so the tests are written as unsigned
    `d -= b; d += r; d < 2r+1`.
- **Fast multiply:** an assembly quarter-square multiply, about 60 cycles
  instead of about 440.
- **Free collision filter:** the VIC sprite collision register picks which
  bullets need a hit test at all.
- **Compiler flags:** `cl65 -Oirs -Cl`. `-Oirs` (inlining) gave the last 11 %.

These are measured with VICE's profiler: load the cc65 labels with
`ll "build/slide64t.lbl"`, then use `prof on` / `prof flat`.

**cc65 2.18 bug to avoid:** it can miscompile
`CONSTANT_POINTER[constant] = value` into a store through a stale `ptr1`. It
hit a test-only counter here and corrupted a car's position. Fixed addresses
are therefore written with `POKE(literal, value)`.

## Status

Working, tested headlessly in VICE:
- boot;
- the menu: players 1–2, computer cars 0–3, laps 1–9, tracks from the disk
  directory;
- track loading and the multicolour display;
- up to 4 cars:
  - player 1 on joystick port 2, player 2 on port 1;
  - computer cars following the original AI zones;
- a ready stage, "READY? PRESS FIRE", with the cars on the grid:
  - it waits for a fresh fire press on either joystick, so an emulator's
    fast mode can be switched off before the start;
  - Run/Stop goes back to the menu;
- then 3-2-1-GO start lights;
- walls, bridges (layer switching and sprite priority), car-to-car
  contact;
- checkpoints, laps, finish, positions, HUD, results screen.

Computer drivers, PC test over all 195 tracks, two minutes of racing, weapons
off (`WEAPONS=0 tools/hosttest.sh`; `make hosttest` runs with weapons on):

| Result | Tracks |
|---|---|
| All three cars do at least 3 laps | 111 |
| At least one car does | 174 |
| No car completes a lap | 11 (they get stuck; the driver needs tuning) |

Weapons (menu: WEAPONS ON/OFF):

- **Load-out:** 60 bullets and 4 mines per car. The weapons work from 3 s
  after GO, so no minefield forms on the starting grid.
- **Controls:** fire shoots the gun; down + fire drops a mine behind.
- **Hits** push the car and add damage. Each 256 points of damage cost 1/8
  of top speed, at most half. Damage is reset every race.
- **Bridges:** bullets and mines only touch cars on their own layer.
- **Bullets** are sprites 4–7. **Mines** are screen characters that flash
  when they go off.
- **Computer cars** shoot at a car close ahead and drop mines on one close
  behind.

PC test with weapons on (`WEAPONS=1 tools/hosttest.sh`): all three computer
cars complete at least 3 laps on 120 tracks; at least one car does on 176;
no car completes a lap on 12.

Sound (SID, `src/sound.s`), played from the race's raster interrupt every
frame:

| Voice | Use |
|---|---|
| 1 | Player 1's engine: pulse wave, pitch from speed (about 42 Hz idle, 230 Hz flat out). |
| 2 | Player 2's engine, or in one-player races the nearest computer car's, quieter. |
| 3 | Effects, by priority. **Heard for the human players' own cars:** gun, mine drop, crash, lap, finish. **Always heard:** mine explosions, the 3-2-1 beeps and GO. |

The effects are tables of (waveform, frequency, frames) steps.

**Checked** with VICE's `dump` sound driver (every SID register write, with
timing):
- countdown beeps at 1, 2 and 3 s, then GO at 4 s;
- engine pitch from idle 700 up to 3516 at full throttle;
- noise bursts on crashes and explosions.

Nobody has listened to it yet.

Not done yet, in plan order:
- **Game structure:** championship (several races).
- **Tuning:** the handling, the computer drivers, the weapon balance.
- **Disk fit:** more tracks on one side (better compression).
