# slide64: Slicks 'n' Slide for the Commodore 64 (PAL), cc65.
#
# Standalone: needs only cc65 and VICE's c1541. The converted tracks, charset
# and sprites are kept in data/, so no other port is needed to build.
#   make            program + disk image (build/slide64.d64)
#   make test       headless VICE run with a scripted joystick (screenshot)
#   make hosttest   PC run of the race logic on every track (gcc)
#   make edittest   the track editor's file codec on every track (node)
#   make preview    previews/: a PNG of every .trk in data/, as the C64 shows it
#
# Optional, only with the Linux port (LINUX=<dir>, default ../linux) and raylib:
#   make tracks      convert the original tracks again into data/
#   make importtest  the editor's import of original tracks vs. data/
#   make physcompare the C64 car model vs. the original race engine
CL65    = cl65
CFLAGS  = -t c64 -Oirs -Cl
# Program and data end below $C000: the VIC bank lives at $C000-$FFFF.
LDFLAGS = -t c64 -Wl -D,__HIMEM__=0xC000 -m build/slide64.map
SRC     = src/main.c src/track.c src/car.c src/ai.c src/weapons.c src/tables.c src/fast.s src/sound.s src/car_step.s
HDR     = $(wildcard src/*.h)
DATA    = data/chars.prg data/sprites.prg $(wildcard data/*.trk) $(wildcard tracks64/*.trk) tracks.txt
HOSTCC  = gcc
NODE    = node
VICE    = env -u DISPLAY -u WAYLAND_DISPLAY x64sc -console -default +sound -warp

all: build/slide64.d64

build:
	mkdir -p build

build/slide64.prg: $(SRC) $(HDR) | build
	$(CL65) $(CFLAGS) $(LDFLAGS) -o $@ $(SRC)

build/slide64t.prg: $(SRC) $(HDR) | build
	$(CL65) $(CFLAGS) -g -DSLIDE_TEST -t c64 -Wl -D,__HIMEM__=0xC000 -Ln build/slide64t.lbl -m build/slide64t.map -o $@ $(SRC)

build/slide64.d64: build/slide64.prg tools/mkdisk.sh $(DATA)
	sh tools/mkdisk.sh build/slide64.prg $@

build/slide64t.d64: build/slide64t.prg tools/mkdisk.sh $(DATA)
	sh tools/mkdisk.sh build/slide64t.prg $@

test: build/slide64t.d64
	$(VICE) -limitcycles 120000000 -exitscreenshot build/test_race.png -autostart build/slide64t.d64 > build/test.log 2>&1 || true
	@echo "screenshot: build/test_race.png"

# Differential test on the C64: the assembly car step against the C
# reference, on 3000 random states and every call of a scripted race.
build/slide64d.prg: $(SRC) $(HDR) | build
	$(CL65) $(CFLAGS) -g -DSLIDE_TEST -DCU_DIFFTEST -t c64 -Wl -D,__HIMEM__=0xC000 -Ln build/slide64d.lbl -o $@ $(SRC)

build/slide64d.d64: build/slide64d.prg tools/mkdisk.sh $(DATA)
	sh tools/mkdisk.sh build/slide64d.prg $@

# C64 previews of exactly the tracks in data/ (converted or hand-made):
# previews/ is removed and made again, so it never holds stale images.
preview:
	rm -rf previews
	$(NODE) tools/trkpreview.js data previews

# The track editor: every track in data/ must round-trip byte for byte.
edittest:
	$(NODE) tests/track64edit_test.js

# PC test of the race logic (car.c, ai.c with 16-bit int) on every track in
# data/: 2 minutes of racing, laps of the three computer cars per track.
build/host_race: tests/host_race.c src/car.c src/ai.c src/weapons.c src/tables.c $(HDR) | build
	$(HOSTCC) -std=c99 -O1 -w -c -DHOST_TEST -Dint=short -o build/h_car.o src/car.c
	$(HOSTCC) -std=c99 -O1 -w -c -DHOST_TEST -Dint=short -o build/h_ai.o src/ai.c
	$(HOSTCC) -std=c99 -O1 -w -c -DHOST_TEST -Dint=short -o build/h_weapons.o src/weapons.c
	$(HOSTCC) -std=c99 -O1 -w -DHOST_TEST -o $@ tests/host_race.c build/h_car.o build/h_ai.o build/h_weapons.o src/tables.c

hosttest: build/host_race
	sh tools/hosttest.sh

# ---- Optional: targets that use the Linux port ------------------------------
# Nothing above depends on these. They stop with a message when the Linux
# port is not found.
LINUX   = ../linux
HAVE_LINUX = $(wildcard $(LINUX)/src/game/race_runtime.c)
NEED_LINUX = $(if $(HAVE_LINUX),,$(error the Linux port was not found in '$(LINUX)': set LINUX=<dir> (only needed for $@)))
LINUX_ABS  = $(abspath $(LINUX))
HOSTFLAGS = -std=c99 -O2 -march=native -Wall -Wno-unused-function -Wno-format-overflow \
	-I$(LINUX)/src -I$(LINUX)/src/game -I$(LINUX)/src/ui -I$(LINUX)/src/graphics \
	-I$(LINUX)/src/gen -I$(LINUX)/src/platform/raylib
HOSTSRC = $(LINUX)/src/game/race_runtime.c $(LINUX)/src/game/track_scene.c \
	$(LINUX)/src/game/particle_runtime.c $(LINUX)/src/ui/font_text.c \
	$(LINUX)/src/platform/raylib/archive.c $(LINUX)/src/platform/raylib/storage.c
TRACKDIR = $(LINUX_ABS)/tests/replay_data/TRACKS

build/trackconv: tools/trackconv.c | build
	$(NEED_LINUX)
	$(HOSTCC) $(HOSTFLAGS) -o $@ $< $(HOSTSRC) $$(pkg-config --cflags --libs raylib) -lm

# Writes data/ (tracks, chars.prg, sprites.prg, report.txt); converter
# previews go to build/previews/. Hand-tuned tracks in tracks64/ are kept.
tracks: build/trackconv
	$(NEED_LINUX)
	mkdir -p data build/previews
	cd $(TRACKDIR) && $(CURDIR)/build/trackconv $(LINUX_ABS)/data $(CURDIR)/data \
		-p $(CURDIR)/build/previews $$(ls *.SS)

importtest:
	$(NEED_LINUX)
	LINUX=$(LINUX_ABS) $(NODE) tests/track64import_test.js

# The C64 car model against the original race engine (Linux port), same
# manoeuvres on an open field: speed, heading, slip and position every 0.2 s.
build/physprobe_orig: tests/physprobe_orig.c | build
	$(NEED_LINUX)
	$(HOSTCC) -std=c99 -O1 -w $(filter -I%,$(HOSTFLAGS)) -o $@ $< \
		$(LINUX)/src/ui/font_text.c $(LINUX)/src/game/race_runtime.c $(LINUX)/src/game/track_scene.c \
		$(LINUX)/src/game/particle_runtime.c $(LINUX)/src/platform/raylib/archive.c \
		$(LINUX)/src/platform/raylib/storage.c -lm

build/physcompare: tests/physcompare.c src/car.c src/tables.c $(HDR) | build
	$(HOSTCC) -std=c99 -O1 -w -c -DHOST_TEST -Dint=short -o build/hp_car.o src/car.c
	$(HOSTCC) -std=c99 -O1 -w -DHOST_TEST -o $@ tests/physcompare.c build/hp_car.o src/tables.c -lm

physcompare: build/physprobe_orig build/physcompare
	$(NEED_LINUX)
	cd $(TRACKDIR) && $(CURDIR)/build/physprobe_orig $(LINUX_ABS)/data 1 CITY.SS | grep "^ticks" > $(CURDIR)/build/phys_orig.txt
	build/physcompare > build/phys_c64.txt
	python3 tools/physcompare.py build/phys_orig.txt build/phys_c64.txt

clean:
	rm -f build/*.prg build/*.d64 build/*.map build/*.lbl build/*.png build/test.log

.PHONY: all test preview edittest hosttest tracks importtest physcompare clean
