/* slide64: Slicks 'n' Slide for the Commodore 64 (PAL).
 * Boot: PAL check, VIC bank 3, shared charset + font, car sprites.
 * Menu: players, computer cars, laps, and the track files (USR) in the disk
 * directory.
 * Race: 1-2 human cars on joysticks (port 2 = player 1, port 1 = player 2)
 * plus computer cars, 3-2-1-GO start, laps over the original checkpoints,
 * positions, results. See ../C64PORTPLAN.md. */
#include <cbm.h>
#include <string.h>
#include "hw.h"
#include "track.h"
#include "car.h"
#include "ai.h"
#include "fast.h"
#include "weapons.h"
#include "sound.h"

unsigned char sound_listeners;

/* Fixed car colours: red, light blue, yellow, green. */
static const unsigned char car_colour[CAR_COUNT] = { 2, 14, 7, 5 };

#ifndef TEST_WEAPONS
#define TEST_WEAPONS 1
#endif
#ifndef TEST_COMPUTERS
#define TEST_COMPUTERS 3
#endif
static unsigned char opt_players = 1, opt_computers = TEST_COMPUTERS, opt_laps = 3, opt_weapons = TEST_WEAPONS;

/* ---------------------------------------------------------------- */
/* Test build (make test): a scripted joystick on port 2, and a CPU-time
 * meter. Results are left in memory for the VICE monitor (see Makefile). */
#ifdef SLIDE_TEST
struct Step { unsigned frames; unsigned char joy; };
static const struct Step script[] = {
#ifdef TEST_STAY_MENU
    { 30, 0 }, { 2, PAD_UP }, { 10, 0 }, { 2, PAD_UP },  /* menu: cursor up to "laps", stay */
    { 0xfffe, 0 },
#endif
    { 10, 0 }, { 2, PAD_FIRE }, { 20, 0 },               /* menu: start first track */
#ifndef TEST_STAY_READY
    { 2, PAD_FIRE }, { 10, 0 },                          /* ready: press fire */
#endif
    { 200, 0 },                                          /* countdown */
    { 60, PAD_UP }, { 25, PAD_UP | PAD_RIGHT }, { 90, PAD_UP }, { 30, PAD_UP | PAD_LEFT },
    { 3000, PAD_UP }, { 0xffff, 0 }
};
static unsigned script_at, script_left;
static unsigned char script_joy;
static unsigned char test_done;
/* Results for the VICE monitor: $02A0 stage, $02A1 max raster lines / 2,
 * $02A2 frames over budget. Written with POKE on literal addresses: cc65
 * 2.18 can miscompile CONSTANT_POINTER[constant] stores (stale ptr1). */
static unsigned char read_joy(unsigned char port)
{
    if (port != 2) return 0;
    if (!script_left) {
        script_left = script[script_at].frames;
        script_joy = script[script_at].joy;
        if (script[script_at].frames != 0xffff) ++script_at;
        else test_done = 1;
    }
    --script_left;
    return script_joy;
}
#define STAGE(n) POKE(0x02a0, n)
static unsigned vic_frames, vic_frames_base;
static unsigned char frame_base;
#else
static unsigned char read_joy(unsigned char port)
{
    return (unsigned char)(~PEEK(port == 2 ? CIA1_PRA : CIA1_PRB) & 0x1f);
}
#define STAGE(n)
#endif

/* ---------------------------------------------------------------- */
/* Frame sync at the top of the screen (raster line 0). */
static void wait_frame(void)
{
    while (!(PEEK(VIC_CTRL1) & 0x80) || PEEK(VIC_RASTER) < 0x10) ;
    while (PEEK(VIC_CTRL1) & 0x80) ;
}

/* PAL has 312 lines: the raster counter passes line 272 ($110). NTSC
 * (263 lines) never does. */
static unsigned char is_pal(void)
{
    unsigned char max = 0;
    unsigned n;
    for (n = 0; n < 30000; ++n)
        if ((PEEK(VIC_CTRL1) & 0x80) && PEEK(VIC_RASTER) > max) max = PEEK(VIC_RASTER);
    return max > 0x10;
}

/* Text in hi-res cells using the ROM font copied to chars 192..255. */
static unsigned char font_char(unsigned char c)
{
    if (c >= 0x41 && c <= 0x5a) return (unsigned char)(FONT_FIRST + c - 0x40);   /* PETSCII letters */
    if (c >= 0xc1 && c <= 0xda) return (unsigned char)(FONT_FIRST + c - 0xc0);
    if (c >= 0x20 && c < 0x40) return (unsigned char)(FONT_FIRST + c);
    return FONT_FIRST + 0x20;
}
static void text(unsigned char row, unsigned char col, const char *s, unsigned char colour)
{
    unsigned at = row * 40 + col;
    while (*s && col < 40) {
        SCREEN[at] = font_char((unsigned char)*s++);
        COLOUR_RAM[at] = colour;   /* < 8: hi-res cell */
        ++at; ++col;
    }
}
static void number(unsigned char row, unsigned char col, unsigned value, unsigned char digits, unsigned char colour)
{
    unsigned at = row * 40 + col + digits;
    while (digits--) {
        --at;
        SCREEN[at] = font_char((unsigned char)('0' + value % 10));
        COLOUR_RAM[at] = colour;
        value /= 10;
    }
}
/* Time in 1/50 s as seconds with tenths, 5 columns: "123.4". */
static void race_time(unsigned char row, unsigned char col, unsigned frames, unsigned char colour)
{
    unsigned tenths = frames / 5;
    number(row, col, tenths / 10, 3, colour);
    text(row, (unsigned char)(col + 3), ".", colour);
    number(row, (unsigned char)(col + 4), tenths % 10, 1, colour);
}
static void clear_screen(void)
{
    memset((void *)SCREEN, FONT_FIRST + 0x20, 1000);
    memset((void *)COLOUR_RAM, 1, 1000);
}

static void copy_font(void)
{
    volatile unsigned char *dst = CHARSET + FONT_FIRST * 8;
    unsigned char port = PEEK(0x01);
    unsigned i;
    /* $32: character ROM at $D000, Kernal on, BASIC ROM still off. BASIC must
     * stay off: cc65 keeps the C stack at $B800-$BFFF, under BASIC ROM. */
    __asm__("sei");
    POKE(0x01, 0x32);
    for (i = 0; i < 64 * 8; ++i) dst[i] = PEEK(0xd000 + i);
    POKE(0x01, port);
    __asm__("cli");
}

static void vic_setup(void)
{
    POKE(CIA2_PRA, PEEK(CIA2_PRA) & 0xfc);     /* VIC bank 3: $C000-$FFFF */
    POKE(VIC_ADDR, 0x08);                       /* screen $C000, charset $E000 */
    POKE(VIC_CTRL2, 0x18);                      /* multicolour, 40 columns */
    POKE(VIC_BORDER, 0);
    POKE(VIC_SPR_MCOLOR, 0);
    POKE(VIC_SPR_EXP_X, 0);
    POKE(VIC_SPR_EXP_Y, 0);
    POKE(VIC_SPR_ENA, 0);
}

/* ---------------------------------------------------------------- */
/* Menu. Track names come from the directory and are kept in the (idle)
 * collision-map buffer, so no RAM is reserved for them. */
#define MAX_TRACKS 144
static char (*names)[17] = (char (*)[17])track_map;
static unsigned char track_count;

static void read_directory(void)
{
    struct cbm_dirent e;
    track_count = 0;
    if (cbm_opendir(1, 8)) return;
    while (!cbm_readdir(1, &e) && track_count < MAX_TRACKS)
        if (e.type == CBM_T_USR) strcpy(names[track_count++], e.name);
    cbm_closedir(1);
}

#define MENU_OPTIONS 4
#define LIST_ROW MENU_OPTIONS     /* the cursor row value for the track list */
#define LIST_ROWS 11
static void draw_options(unsigned char row)
{
    static const char *const labels[MENU_OPTIONS] = { "players", "computers", "laps", "weapons" };
    unsigned char i, value[MENU_OPTIONS];
    value[0] = opt_players; value[1] = opt_computers; value[2] = opt_laps; value[3] = opt_weapons;
    for (i = 0; i < MENU_OPTIONS; ++i) {
        unsigned char colour = row == i ? 1 : 11;
        text((unsigned char)(5 + i), 8, row == i ? ">" : " ", 7);      /* cursor */
        text((unsigned char)(5 + i), 10, labels[i], colour);
        if (i == 3) text((unsigned char)(5 + i), 22, value[i] ? "< on  >" : "< off >", colour);
        else {
            text((unsigned char)(5 + i), 22, "< >", colour);
            number((unsigned char)(5 + i), 23, value[i], 1, colour);
        }
    }
}

static unsigned char menu(unsigned char *choice)
{
    /* row 0..3: options, LIST_ROW: track list (sel = chosen track) */
    unsigned char row = LIST_ROW, sel = *choice, top = 0, i, joy, last = 0xff, held = 0;
    STAGE(5);
    POKE(VIC_BG0, 0);
    clear_screen();
    text(1, 16, "slide 64", 7);
    text(2, 9, "slicks n slide for c64", 15);
    text(23, 1, "up/down: choose  left/right: change", 12);
    text(24, 12, "fire: start race", 12);
    if (!track_count) text(15, 9, "no tracks on this disk", 2);
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + LIST_ROWS) top = (unsigned char)(sel - LIST_ROWS + 1);
        draw_options(row);
        for (i = 0; i < LIST_ROWS; ++i) {
            unsigned char t = (unsigned char)(top + i);
            text((unsigned char)(11 + i), 10, row == LIST_ROW && t == sel ? ">" : " ", 7);   /* cursor */
            text((unsigned char)(11 + i), 12, "                ", 1);
            if (t < track_count) text((unsigned char)(11 + i), 12, names[t], t == sel ? (row == LIST_ROW ? 1 : 7) : 11);
        }
        wait_frame();
        joy = read_joy(2) | read_joy(1);
        if ((joy & PAD_FIRE) && track_count) { *choice = sel; return 1; }
        if (joy == last && ++held < 12) continue;
        held = joy == last ? 8 : 0;
        last = joy;
        if (joy & PAD_DOWN) { if (row < LIST_ROW) ++row; else if (sel + 1 < track_count) ++sel; }
        if (joy & PAD_UP) { if (row == LIST_ROW && sel) --sel; else if (row) --row; }
        if (joy & (PAD_LEFT | PAD_RIGHT)) {
            signed char d = (joy & PAD_LEFT) ? -1 : 1;
            if (row == 0) opt_players = (unsigned char)(opt_players == 1 ? 2 : 1);
            if (row == 1) opt_computers = (unsigned char)((opt_computers + 4 + d) % 4);
            if (row == 2) opt_laps = (unsigned char)(opt_laps + d < 1 ? 9 : opt_laps + d > 9 ? 1 : opt_laps + d);
            if (row == 3) opt_weapons = (unsigned char)!opt_weapons;
            if (opt_players + opt_computers > CAR_COUNT) opt_computers = (unsigned char)(CAR_COUNT - opt_players);
        }
    }
}

/* ---------------------------------------------------------------- */
/* Race. */
static unsigned char car_count, place_of[CAR_COUNT], finished_count;
static unsigned finish_time[CAR_COUNT];

static void update_sprites(void)
{
    unsigned char i, hi = 0, prio = 0, bit = 1;
    for (i = 0; i < car_count; ++i, bit <<= 1) {
        POKE(VIC_SPR_X(0) + 2 * i, car_sprite_x[i]);
        POKE(VIC_SPR_Y(0) + 2 * i, car_sprite_y[i]);
        SPRITE_PTRS[i] = (unsigned char)(SPRITE_BASE + (((unsigned char)(car_heading[i] + 4)) >> 3));
        if (car_flags[i] & CAR_SPRITE_X8) hi |= bit;
        if (car_flags[i] & CAR_HIDDEN) prio |= bit;
    }
    POKE(VIC_SPR_HI_X, hi);
    POKE(VIC_SPR_PRIO, prio);
}

/* Race progress for positions: laps, then checkpoints, then nearness to
 * the next checkpoint. Finished cars keep their finishing order. */
static unsigned progress(unsigned char i)
{
    unsigned closeness = 0;
    if (car_next_cp[i] < track_checkpoint_count) {
        const struct Checkpoint *k = &track_checkpoints[car_next_cp[i]];
        int dx = (int)((k->x1 + k->x2) >> 1) - (int)((unsigned)car_x[i] >> 6);
        int dy = (int)((k->y1 + k->y2) >> 1) - (int)((unsigned)car_y[i] >> 6);
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        closeness = (unsigned)(dx + dy) >> 4;               /* 0..31 */
        if (closeness > 31) closeness = 31;
        closeness = 31 - closeness;
    }
    return ((unsigned)car_lap[i] << 11) | ((unsigned)car_next_cp[i] << 5) | closeness;
}
static void update_places(void)
{
    unsigned char i, j;
    unsigned prog[CAR_COUNT];
    for (i = 0; i < car_count; ++i) prog[i] = progress(i);
    for (i = 0; i < car_count; ++i) {
        unsigned char p;
        if (car_finished[i]) { place_of[i] = car_finished[i]; continue; }
        p = (unsigned char)(finished_count + 1);
        for (j = 0; j < car_count; ++j)
            if (j != i && !car_finished[j] && prog[j] > prog[i]) ++p;
        place_of[i] = p;
    }
}

/* HUD row 24: "1 L1/3 012.3 P1" for player 1 (col 0), player 2 at col 20. */
static void hud_static(void)
{
    unsigned char p;
    memset((void *)(SCREEN + 960), FONT_FIRST + 0x20, 40);
    memset((void *)(COLOUR_RAM + 960), 1, 40);
    for (p = 0; p < opt_players; ++p) {
        unsigned char col = (unsigned char)(p * 20);
        number(24, col, p + 1, 1, car_colour[p]);
        text(24, (unsigned char)(col + 2), "l /", 1);
        number(24, (unsigned char)(col + 5), opt_laps, 1, 1);
        text(24, (unsigned char)(col + 13), "p", 1);
    }
}
/* The race clock as decimal digits (hundreds, tens, ones, tenths of a
 * second), advanced by the race step: no divisions in the race loop (a
 * division-based redraw cost ~27,000 cycles, most of a step). */
static unsigned char clock_digit[4], clock_sub, clock_changed;
static void clock_reset(void)
{
    clock_digit[0] = clock_digit[1] = clock_digit[2] = clock_digit[3] = 0;
    clock_sub = 0;
    clock_changed = 1;
}
static void clock_advance(unsigned char frames)
{
    unsigned char d;
    clock_sub += frames;
    while (clock_sub >= 5) {              /* 5 frames = 1/10 s */
        clock_sub -= 5;
        clock_changed = 1;
        for (d = 4; d--; ) {
            if (++clock_digit[d] < 10) break;
            clock_digit[d] = 0;
        }
    }
}
static void put_digit(unsigned char col, unsigned char d, unsigned char colour)
{
    SCREEN[960 + col] = (unsigned char)(FONT_FIRST + 0x30 + d);
    COLOUR_RAM[960 + col] = colour;
}
/* Each field is redrawn only when its value changes (0xff = redraw all). */
static unsigned char hud_cache[2][4];
static void hud_invalidate(void) { memset(hud_cache, 0xff, sizeof hud_cache); clock_changed = 1; }
static void hud_update(void)
{
    unsigned char p, v, t, col;
    for (p = 0; p < opt_players; ++p) {
        col = (unsigned char)(p * 20);
        if (clock_changed && !car_finished[p]) {        /* a finished player's time stays */
            put_digit((unsigned char)(col + 7), clock_digit[0], 1);
            put_digit((unsigned char)(col + 8), clock_digit[1], 1);
            put_digit((unsigned char)(col + 9), clock_digit[2], 1);
            SCREEN[960 + col + 10] = font_char(0x2e);
            put_digit((unsigned char)(col + 11), clock_digit[3], 1);
        }
        v = (unsigned char)(car_lap[p] + 1);
        if (v > opt_laps) v = opt_laps;
        if (v != hud_cache[p][0]) { hud_cache[p][0] = v; put_digit((unsigned char)(col + 3), v, 1); }
        v = place_of[p];
        if (v != hud_cache[p][1]) { hud_cache[p][1] = v; put_digit((unsigned char)(col + 14), v, 7); }
        if (opt_weapons) {
            v = car_bullets[p];
            if (v != hud_cache[p][2]) {
                hud_cache[p][2] = v;
                for (t = 0; v >= 10; v -= 10) ++t;
                put_digit((unsigned char)(col + 16), t, 15);
                put_digit((unsigned char)(col + 17), v, 15);
            }
            v = car_mines[p];
            if (v != hud_cache[p][3]) { hud_cache[p][3] = v; put_digit((unsigned char)(col + 19), v, 2); }
        }
    }
    clock_changed = 0;
}

/* Run/Stop without the Kernal: keyboard column 7 ($DC00 bit 7 low), row 7
 * ($DC01 bit 7). Joystick 1 only drives rows 0-4, so it cannot fake this
 * key. $DC00 goes back to $FF so joystick 2 reads cleanly. */
static unsigned char run_stop(void)
{
    unsigned char pressed;
    POKE(CIA1_PRA, 0x7f);
    pressed = (unsigned char)!(PEEK(CIA1_PRB) & 0x80);
    POKE(CIA1_PRA, 0xff);
    return pressed;
}

/* Engine voices: player 1, and player 2 or (one player) the nearest
 * computer car, re-chosen every 16 frames. Pitch rises with speed. */
static unsigned char second_engine;
static unsigned engine_pitch(unsigned char i)
{
    return 700 + car_speed[i];          /* ~42 Hz idle .. ~210 Hz flat out */
}
static void engine_sound(unsigned frames)
{
    unsigned a, b;
    if (frames & 2) return;              /* pitch every 4 frames is plenty */
    if (opt_players == 2) second_engine = 1;
    else if (car_count < 2) second_engine = 0xff;
    else if ((frames & 15) == 0) {
        unsigned char k, best = 1;
        unsigned best_d = 0xffff;
        for (k = 1; k < car_count; ++k) {
            int dx = (int)(car_sprite_x[k] - car_sprite_x[0]), dy = (int)(car_sprite_y[k] - car_sprite_y[0]);
            unsigned d;
            if (dx < 0) dx = -dx;
            if (dy < 0) dy = -dy;
            d = (unsigned)dx + (unsigned)dy;
            if (d < best_d) { best_d = d; best = k; }
        }
        second_engine = best;
    }
    a = engine_pitch(0);
    b = second_engine == 0xff ? 0 : engine_pitch(second_engine);
    __asm__("sei");
    snd_engine[0] = a;
    snd_engine[1] = b;
    __asm__("cli");
}

/* Ready stage before the start lights: the cars wait on the grid until a
 * fresh fire press on either joystick (or Run/Stop: back to the menu).
 * A player whose emulator runs in fast mode can switch it off here instead
 * of missing the start. Returns 0 for Run/Stop. */
static unsigned char ready_wait(void)
{
    unsigned char released = 0, seen = frame_count, blink = 0;
    memset((void *)(SCREEN + 960), FONT_FIRST + 0x20, 40);
    for (;;) {
        unsigned char joy;
        while (frame_count == seen) ;
        seen = frame_count;
        if (!(++blink & 15)) text(24, 11, "ready? press fire", (blink & 16) ? 7 : 1);
        joy = read_joy(2) | read_joy(1);
        if (!(joy & PAD_FIRE)) released = 1;    /* the fire that started the race must be let go first */
        else if (released) break;
        if (run_stop()) return 0;
    }
    hud_static();
    hud_invalidate();
    hud_update();
    return 1;
}

/* Start lights: three red lights in the HUD, then green for GO. */
static void lights(unsigned char lit, unsigned char go)
{
    unsigned char i;
    for (i = 0; i < 3; ++i) {
        unsigned at = 24 * 40 + 34 + i * 2;
        SCREEN[at] = font_char(lit || go ? 0x4f : 0x20);   /* "O", or cleared once racing */
        COLOUR_RAM[at] = go ? 5 : (i < lit ? 2 : 11);
    }
}

static void results(void)
{
    unsigned char i, row;
    POKE(VIC_SPR_ENA, 0);
    POKE(VIC_BG0, 0);
    clear_screen();
    text(2, 16, "results", 7);
    for (row = 0; row < car_count; ++row) {
        unsigned char car = 0;
        for (i = 0; i < car_count; ++i) if (place_of[i] == row + 1) car = i;
        number((unsigned char)(5 + row * 2), 8, row + 1, 1, 1);
        text((unsigned char)(5 + row * 2), 11, car < opt_players ? (car ? "player 2" : "player 1") : "computer", car_colour[car]);
        if (car_finished[car]) race_time((unsigned char)(5 + row * 2), 22, finish_time[car], 1);
        else text((unsigned char)(5 + row * 2), 22, "  ---", 11);
    }
    text(22, 13, "fire: continue", 12);
    while (read_joy(2) & PAD_FIRE) wait_frame();
    while (!((read_joy(2) | read_joy(1)) & PAD_FIRE)) {
        wait_frame();
#ifdef SLIDE_TEST
        if (test_done) return;
#endif
    }
}

static void race(void)
{
    unsigned char i, done = 0, quit = 0, lap_done;
    unsigned frames = 0, countdown = 200;
    car_count = (unsigned char)(opt_players + opt_computers);
    finished_count = 0;
    POKE(VIC_BG0, track_colours[0]);
    POKE(VIC_BG1, track_colours[1]);
    POKE(VIC_BG2, track_colours[2]);
    for (i = 0; i < CAR_COUNT; ++i) car_flags[i] = 0;
    for (i = 0; i < car_count; ++i) {
        car_start(i, i);
        finish_time[i] = 0;
        place_of[i] = (unsigned char)(i + 1);
        if (i >= opt_players) ai_start(i);
        POKE(VIC_SPR_COLOR(i), car_colour[i]);
    }
#ifdef CU_DIFFTEST
    cu_fuzz(3000);                         /* random states through both car steps */
#endif
    weapons_start(opt_weapons, car_count);
    for (i = 4; i < 8; ++i) POKE(VIC_SPR_COLOR(i), 1);   /* bullets: white */
    hud_static();
    clock_reset();
    hud_invalidate();
    hud_update();
    update_sprites();
    POKE(VIC_SPR_ENA, (unsigned char)((1 << car_count) - 1));
    /* No Kernal interrupt during the race: it would take 1-2k cycles at
     * random points of the frame. A raster interrupt counts frames instead,
     * and input is read directly from the CIA. */
    POKE(CIA1_PRA, 0xff);
    sound_listeners = (unsigned char)((1 << opt_players) - 1);
    snd_engine[0] = snd_engine[1] = 0;
    sound_start();
    irq_install();
    if (!ready_wait()) done = quit = 1;
    (void)PEEK(VIC_SPR_COLL);
#ifdef SLIDE_TEST
    frame_base = frame_count; vic_frames_base = 0;
#endif
    {
        unsigned char seen = frame_count;
    while (!done) {
        /* One game step per two PAL frames (25 Hz; C64PORTPLAN.md §10 CPU
         * budget). Wait while ahead; when behind, run the next step at once,
         * so a slow step does not cost extra frames. `frames` keeps race
         * time in 1/50 s. */
        while ((unsigned char)(frame_count - seen) < 2) ;
        seen += 2;
#ifdef SLIDE_TEST
        vic_frames = vic_frames_base + (unsigned char)(frame_count - frame_base);
        if ((unsigned char)(frame_count - frame_base) > 200) { vic_frames_base = vic_frames; frame_base = frame_count; }
#endif
        update_sprites();
        POKE(VIC_SPR_ENA, (unsigned char)(((1 << car_count) - 1) | weapons_sprites()));
        if (countdown) {
            /* 3-2-1 (one light per second), then GO. */
            unsigned char lit_before = (unsigned char)(3 - countdown / 50 > 3 ? 3 : 3 - countdown / 50), lit;
            countdown -= 2;
            lit = (unsigned char)(3 - countdown / 50 > 3 ? 3 : 3 - countdown / 50);
            lights(lit, !countdown);
            if (!countdown) sound_effect(SFX_GO);
            else if (lit != lit_before && lit) sound_effect(SFX_COUNT);
            for (i = 0; i < opt_players; ++i) (void)read_joy(i ? 1 : 2);
            continue;
        }
        for (i = 0; i < car_count; ++i) {
            unsigned char joy = car_finished[i] ? 0 : i < opt_players ? read_joy(i ? 1 : 2) : ai_joy(i);
            lap_done = car_update(i, joy, 2);
            weapons_trigger(i, joy, 2);
            if (lap_done) {
                if (!car_finished[i] && car_lap[i] >= opt_laps) {
                    car_finished[i] = ++finished_count;
                    finish_time[i] = frames;
                    sound_car_effect(i, SFX_FINISH);
                } else sound_car_effect(i, SFX_LAP);
            }
        }
        engine_sound(frames);
        {
            unsigned char hits = PEEK(VIC_SPR_COLL);   /* reading clears it */
            car_collisions(hits);
            weapons_update(hits);
        }
        frames += 2;
#ifdef SLIDE_TEST
        POKE(0x02a4, frames); POKE(0x02a5, frames >> 8);
        {
            /* Speed check: PAL frames used for game steps 200..1199,
             * stored at $02A6/$02A7 (1000 = full speed). */
            static unsigned vic_frames_start;
            if (frames == 200) vic_frames_start = vic_frames;
            if (frames == 1200) { unsigned used = vic_frames - vic_frames_start; POKE(0x02a6, used); POKE(0x02a7, used >> 8); }
        }
#endif
        clock_advance(2);
        if ((frames & 15) == 0) update_places();
        hud_update();
        if (frames == 50) lights(0, 0);   /* frames is even: 50 is reached */
        /* The race ends when every human has finished; cars still racing
         * are placed by their progress. */
        {
            unsigned char humans_done = 1;
            for (i = 0; i < opt_players; ++i) if (!car_finished[i]) humans_done = 0;
            if (humans_done) done = 1;
        }
#ifdef SLIDE_TEST
        if (test_done) { done = 1; break; }
#endif
        if (run_stop()) { quit = 1; break; }   /* back to the menu */
    }
    }
    sound_stop();
    irq_remove();
    weapons_clear();
    update_places();
    hud_update();
    if (!quit) results();
    POKE(VIC_SPR_ENA, 0);
}

int main(void)
{
    unsigned char choice = 0;
    if (!is_pal()) {
        /* Still on the Kernal's own screen: print through the Kernal. */
        const char *m = "\rpal c64 required\r";
        while (*m) cbm_k_bsout((unsigned char)*m++);
        for (;;) ;
    }
    STAGE(1);
    POKE(VIC_BORDER, 0);
    if (cbm_load("chars", 8, 0) == 0 || cbm_load("sprites", 8, 0) == 0) return 1;
    STAGE(2);
    copy_font();
    vic_setup();
    read_directory();
    STAGE(4);
    for (;;) {
        if (!menu(&choice)) break;
        clear_screen();
        text(12, 16, "loading", 1);
        STAGE(6);
        if (track_load(names[choice])) {
            text(12, 10, "track failed to load", 2);
            continue;
        }
        STAGE(7);
        race();
        STAGE(8);
#ifdef SLIDE_TEST
        POKE(VIC_BORDER, 5);
        for (;;) ;
#endif
        read_directory();   /* the map buffer held the names */
    }
    return 0;
}
