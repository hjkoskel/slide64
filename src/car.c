/* Car physics, following the original race engine as converted in the Linux
 * port (linux/src/game/race_runtime.c: prepare_car_motion,
 * integrate_car_motion, apply_throttle, apply_brake, update_surface_physics,
 * resolve_track_velocity), for vehicle 0.
 *
 * The original model, per physics tick (~91 per second at speed 100%):
 *   - a drive scalar sfix: throttle adds 160 up to maximum_speed * 100;
 *     coasting multiplies it by 0.9677; braking first stops the drive and
 *     damps velocity, then (once slow) sets reverse drive -3300;
 *   - world velocity v: v = force + v * k, where force points along the
 *     heading (16 directions) with size sfix * 200 / (99 * 103 * 10 * 38)
 *     (23 instead of 38 when coasting) and k = 0.98194 under drive,
 *     0.96696 when coasting. There is NO sideways grip: turning only aims
 *     the new force, the old velocity keeps going and decays slowly. That
 *     is the long slide of the original;
 *   - steering adds ~106/19200 of a turn per tick while held (also when
 *     standing still);
 *   - surfaces change the drive limit, steering and multiply v each tick.
 *
 * The C64 runs one step per two PAL frames (25 Hz) = 3.64 original ticks.
 * The step applies the same model in closed form: for a constant force over
 * n ticks, v = v * k^n + force * (1 - k^n) / (1 - k). Constants below are
 * those values for n = 3.64 (per-step factors x/256). Velocity is kept in
 * the original's units (top speed ~2860), position in 1/64 px. Moving a step
 * goes in two halves so walls and finish lines are never jumped over.
 */
#include "hw.h"
#include "tables.h"
#include "track.h"
#include "car.h"
#include "fast.h"
#include "sound.h"

int car_x[CAR_COUNT], car_y[CAR_COUNT], car_vx[CAR_COUNT], car_vy[CAR_COUNT], car_sfix[CAR_COUNT];
unsigned car_dir16[CAR_COUNT], car_speed[CAR_COUNT];
unsigned char car_heading[CAR_COUNT], car_layer[CAR_COUNT], car_next_cp[CAR_COUNT], car_lap[CAR_COUNT];
unsigned char car_finished[CAR_COUNT], car_flags[CAR_COUNT], car_sprite_x[CAR_COUNT], car_sprite_y[CAR_COUNT];
unsigned car_damage[CAR_COUNT];
#ifdef HOST_TEST
int mula, fr_v;
signed char mulb;
unsigned char fr_k;
#endif

/* Original force directions (DS:06c3 / DS:06d3), 16 headings. */
const signed char car_dir_x[16] = { 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38, 0, 38, 71, 92 };
const signed char car_dir_y[16] = { 0, 38, 71, 92, 100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38 };

/* Per handling class (trackconv surface_class), vehicle 0's surface table
 * (original update_surface_limits): 0 road, 1 = surface 3, 2 = 4, 3 = 5,
 * 4 = 6, 5 = ice 7/8, 6 = mud 11/12, 7/8 jumps, 9 finish, 10 oil, 11 bump. */
const int car_drive_limit[16] = {         /* maximum_speed * 100 */
    10000, 8000, 12000, 7500, 12000, 3300, 6500, 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000, 10000
};
const unsigned car_steer_step[16] = {      /* heading16 per step: 106/19200 turn x 3.64 x scale */
    1318, 1054, 1318, 923, 1252, 1845, 791, 1318, 1318, 1318, 2636, 1318, 1318, 1318, 1318, 1318
};
/* Extra per-step velocity factor of the surface (x/256, 0 = none):
 * 3/4 0x7dd4, 5/6 0x7ee9, 11/12 0x7c31 per tick. Ice (0x8118 > 1) is done
 * as v += v/32. */
const unsigned char car_surface_keep[16] = {
    0, 241, 241, 248, 248, 0, 229, 0, 0, 0, 0, 0, 0, 0, 0, 0
};
#define CLASS_ICE 5
#define CLASS_OIL 10
#define CLASS_BUMP 11

#define K_DRIVE 240         /* 0.98194^3.64 */
#define K_COAST 227         /* 0.96696^3.64 */
#define K_BRAKE 224         /* drive decay and brake damping 0.98209^3.64 */
#define K_SFIX_COAST 227    /* 0.9677^3.64 */
#define THROTTLE_STEP 582   /* 160 x 3.64 */
#define REVERSE_DRIVE (-3300)
#define WALL_KEEP 160       /* 10/16 */
#define X_LIMIT 20480u      /* 320 px */
#define Y_LIMIT 12160u      /* 190 px */

static unsigned char layer_now;   /* layer of the car being moved */
static int at_x, at_y;            /* info_at() arguments (no stack passing) */
static unsigned char at_pair;     /* info_at(): the cell's pair index */

/* Info byte of the cell at (at_x, at_y) for layer_now; outside = wall. */
static unsigned char info_at(void)
{
    if ((unsigned)at_x >= X_LIMIT || (unsigned)at_y >= Y_LIMIT) return L0_WALL;
    at_pair = track_map[map_row[(unsigned char)((unsigned)at_y >> 8)] + (unsigned char)((unsigned)at_x >> 8)];
    return layer_now ? track_info1[at_pair] : track_info0[at_pair];
}
#define INFO_AT(x, y) (at_x = (x), at_y = (y), info_at())
#define FRAC(v, k) (fr_v = (v), fr_k = (k), mulfrac())

void car_start(unsigned char index, unsigned char grid_slot)
{
    /* Original grid: 2x2 around the start point, ~4.3 px sideways and
     * forwards (TRACKFORMAT.md). Offsets rotate with the start heading. */
    static const signed char side[4] = { 1, -1, 1, -1 }, ahead[4] = { 1, 1, -1, -1 };
    signed char co = sintab[(unsigned char)(track_start_heading + 64)], si = sintab[track_start_heading];
    int s = side[grid_slot & 3] * 2, f = ahead[grid_slot & 3] * 2;   /* 2 x 127 x 69 / 64 = 274 = 4.3 px */
    car_x[index] = (int)(track_start_x << 6) + ((f * co - s * si) * 69 >> 6);
    car_y[index] = (int)(track_start_y << 6) + ((f * si + s * co) * 69 >> 6);
    car_vx[index] = car_vy[index] = car_sfix[index] = 0;
    car_speed[index] = 0;
    car_dir16[index] = (unsigned)track_start_heading << 8;
    car_heading[index] = track_start_heading;
    car_layer[index] = track_start_layer;
    car_flags[index] = CAR_ACTIVE;
    car_next_cp[index] = 0;
    car_lap[index] = 0;
    car_finished[index] = 0;
    {
        unsigned sx = ((unsigned)car_x[index] >> 6) + 24 - 11;
        car_sprite_x[index] = (unsigned char)sx;
        car_sprite_y[index] = (unsigned char)(((unsigned)car_y[index] >> 6) + 50 - 10);
        if (sx & 0x100) car_flags[index] |= CAR_SPRITE_X8;
    }
}

#if defined(HOST_TEST) || defined(CU_DIFFTEST)   /* the C64 release uses car_step.s */
/* The reference car step in C. The race on the C64 runs the same step in
 * assembly (car_step.s, car_update_asm), which must give identical
 * results; the CU_DIFFTEST build checks that on every call. The PC tests
 * (host_race, physcompare) use this version. */
unsigned char car_update_c(unsigned char i, unsigned char joy, unsigned char dt)
{
    int vx = car_vx[i], vy = car_vy[i], sfix = car_sfix[i], sfix0 = sfix, x = car_x[i], y = car_y[i], nx, ny, mx, my, limit;
    unsigned dir = car_dir16[i];
    unsigned char info, cls, flags = car_flags[i], layer = car_layer[i], lap_done = 0, half, keep, d, active;
    (void)dt;   /* always a 25 Hz step (two frames) */

    layer_now = layer;
    info = INFO_AT(x, y);
    cls = info & INFO_CLASS;

    /* Drive limit: surface, lowered by damage (1/8 per 256 points, at
     * most half). */
    limit = car_drive_limit[cls];
    {
        unsigned char level = (unsigned char)(car_damage[i] >> 8);
        if (level > 4) level = 4;
        while (level--) limit -= car_drive_limit[cls] >> 3;
    }

    /* Throttle, brake, coast (original apply_throttle / apply_brake). */
    active = (unsigned char)(joy & (PAD_UP | PAD_DOWN));
    keep = K_DRIVE;
    if (joy & PAD_UP) {
        sfix += THROTTLE_STEP;
        if (sfix > limit) sfix = limit;
        flags |= CAR_DRIVE;
    }
    if (joy & PAD_DOWN) {
        if (flags & CAR_DRIVE) {
            keep = K_BRAKE;                 /* brake: damp velocity, no drive */
            sfix = 0;
            if (car_speed[i] < 100) flags &= (unsigned char)~CAR_DRIVE;
        } else sfix = REVERSE_DRIVE;
    }
    if (!active) {
        sfix = FRAC(sfix, K_SFIX_COAST);
        keep = K_COAST;
    }

    /* Steering (original steering_delta: also when standing still). */
    if (joy & PAD_LEFT) dir -= car_steer_step[cls];
    if (joy & PAD_RIGHT) dir += car_steer_step[cls];
    if (cls == CLASS_OIL) {
        /* Oil spin: heading turns with speed, one random way per entry. */
        if (!(flags & CAR_OIL)) {
            flags |= CAR_OIL;
            if (car_speed[i] & 1) flags |= CAR_OIL_LEFT; else flags &= (unsigned char)~CAR_OIL_LEFT;
        }
        if (flags & CAR_OIL_LEFT) dir -= car_speed[i] + (car_speed[i] >> 2);
        else dir += car_speed[i] + (car_speed[i] >> 2);
    } else flags &= (unsigned char)~CAR_OIL;

    /* Velocity: v = v * k^n + force * (1 - k^n) / (1 - k). The force is
     * the step's mean sfix along one of 16 directions; per step it is
     * dir * sfix / 5590 under drive (so the top speed is the original's
     * 2857) and dir * sfix / 3366 when coasting. With p = dir * sfix / 64:
     * (p / 32) * 47 / 128 and (p / 32) * 39 / 64. */
    d = car_surface_keep[cls];
    if (d) keep = (unsigned char)FRAC(keep, d);   /* surface drag folded into the decay */
    vx = FRAC(vx, keep);
    vy = FRAC(vy, keep);
    if (sfix || sfix0) {
        unsigned char sector = (unsigned char)(dir >> 12) & 15;   /* 16 directions */
        signed char dx = car_dir_x[sector], dy = car_dir_y[sector];
        int s = ((sfix >> 1) + (sfix0 >> 1)) >> 6, fx, fy;
        mula = s; mulb = dx; fx = smul() >> 5;
        mulb = dy; fy = smul() >> 5;
        if (active) { vx += FRAC(fx, 94); vy += FRAC(fy, 94); }     /* x 47/128 */
        else { vx += FRAC(fx, 156); vy += FRAC(fy, 156); }          /* x 39/64 */
    }
    /* The ice push (other surfaces' drag is in the decay above). */
    if (cls == CLASS_ICE) { vx += vx >> 5; vy += vy >> 5; }
    if (cls == CLASS_BUMP) {
        if (!(flags & CAR_BUMPED)) { vx >>= 1; vy >>= 1; flags |= CAR_BUMPED; }
    } else flags &= (unsigned char)~CAR_BUMPED;

    /* Move in two halves. Per original tick the car moves v / 20 hundredths
     * of a pixel; per half step (1.82 ticks) that is v * 15 / 256 in 1/64 px.
     * Into a wall (original resolve_track_velocity): the velocity part
     * into the wall reverses, both parts keep 10/16; the car stays put. */
    mx = FRAC(vx, 15);
    my = FRAC(vy, 15);
    for (half = 0; half < 2; ++half) {
        unsigned char hx, py, xh, yh, i0, i1, cp;
        nx = x + mx;
        ny = y + my;
        layer_now = layer;
        if (INFO_AT(nx, ny) & L0_WALL) {
            unsigned char bx = (unsigned char)((INFO_AT(nx, y) & L0_WALL) != 0);
            unsigned char by = (unsigned char)((INFO_AT(x, ny) & L0_WALL) != 0);
            if (vx > 300 || vx < -300 || vy > 300 || vy < -300) sound_car_effect(i, SFX_CRASH);
            if (bx && !by) { vx = -FRAC(vx, WALL_KEEP); vy = FRAC(vy, WALL_KEEP); y = ny; }
            else if (by && !bx) { vy = -FRAC(vy, WALL_KEEP); vx = FRAC(vx, WALL_KEEP); x = nx; }
            else { vx = -FRAC(vx, WALL_KEEP); vy = -FRAC(vy, WALL_KEEP); }
            mx = my = 0;                         /* no second half-step after a hit */
            at_pair = track_map[map_row[(unsigned char)((unsigned)y >> 8)] + (unsigned char)((unsigned)x >> 8)];
        } else {
            x = nx;                              /* at_pair is already this cell */
            y = ny;
        }
        /* Position as bytes: x / 2 and y in pixels. */
        xh = (unsigned char)((unsigned)x >> 8);
        yh = (unsigned char)((unsigned)y >> 8);
        hx = (unsigned char)((xh << 1) | ((unsigned char)x >> 7));
        py = (unsigned char)((yh << 2) | ((unsigned char)y >> 6));
        i0 = track_info0[at_pair];
        i1 = track_info1[at_pair];
        /* Layers: material 0 drops an upper-layer car to the ground layer;
         * surface 19 lifts a ground car back up. */
        if (!layer && (i0 & L0_TOGROUND)) layer = 1;
        else if (layer && (i1 & L1_TODECK)) layer = 0;
        /* Laps: every checkpoint in order, then the finish line: surface
         * 17 on the car's layer, or material 17 (original 2a61..2a8e). */
        cp = car_next_cp[i];
        if (cp < track_checkpoint_count) {
            if (hx >= cp_hx1[cp] && hx <= cp_hx2[cp] && py >= cp_y1[cp] && py <= cp_y2[cp]) car_next_cp[i] = (unsigned char)(cp + 1);
        } else if ((i0 & L0_FINISH) || ((layer ? i1 : i0) & INFO_CLASS) == 9) {
            car_next_cp[i] = 0;
            ++car_lap[i];
            lap_done = 1;
        }
        if (layer && (i1 & L1_HIDDEN)) flags |= CAR_HIDDEN; else flags &= (unsigned char)~CAR_HIDDEN;
    }
    {
        /* Sprite position for the VIC: car centre at the track pixel,
         * sprite 24x21 with the car drawn around (11, 10). */
        unsigned sx = ((unsigned)x >> 6) + 24 - 11;
        car_sprite_x[i] = (unsigned char)sx;
        car_sprite_y[i] = (unsigned char)(((unsigned char)((unsigned)y >> 8) << 2 | (unsigned char)y >> 6) + 50 - 10);
        if (sx & 0x100) flags |= CAR_SPRITE_X8; else flags &= (unsigned char)~CAR_SPRITE_X8;
    }
    /* Measured speed (original: (|vx| + |vy|) / 2). */
    car_speed[i] = ((unsigned)(vx < 0 ? -vx : vx) + (unsigned)(vy < 0 ? -vy : vy)) >> 1;
    car_x[i] = x; car_y[i] = y; car_vx[i] = vx; car_vy[i] = vy; car_sfix[i] = sfix;
    car_dir16[i] = dir; car_heading[i] = (unsigned char)(dir >> 8);
    car_flags[i] = flags; car_layer[i] = layer;
    return lap_done;
}

#endif

/* Car-to-car contact (cars on the same layer only). The VIC's sprite
 * collision register is a cheap first test; then a box check in track
 * pixels. The cars swap part of their velocity and are pushed apart,
 * unless that would put one into a wall. */
void car_collisions(unsigned char hit)
{
    unsigned char i, j;
    if (!hit) return;
    for (i = 0; i < CAR_COUNT; ++i) {
        if (!(car_flags[i] & CAR_ACTIVE) || !(hit & (1 << i))) continue;
        for (j = (unsigned char)(i + 1); j < CAR_COUNT; ++j) {
            int dx, dy, push, t;
            if (!(car_flags[j] & CAR_ACTIVE) || !(hit & (1 << j)) || car_layer[i] != car_layer[j]) continue;
            dx = car_x[j] - car_x[i];
            dy = car_y[j] - car_y[i];
            if (dx <= -448 || dx >= 448 || dy <= -384 || dy >= 384) continue;   /* 7 x 6 px */
            t = (car_vx[i] - car_vx[j]) >> 2; car_vx[i] -= t; car_vx[j] += t;
            t = (car_vy[i] - car_vy[j]) >> 2; car_vy[i] -= t; car_vy[j] += t;
            layer_now = car_layer[i];
            push = dx < 0 ? -48 : 48;
            if (!(INFO_AT(car_x[j] + push, car_y[j]) & L0_WALL)) car_x[j] += push;
            if (!(INFO_AT(car_x[i] - push, car_y[i]) & L0_WALL)) car_x[i] -= push;
            push = dy < 0 ? -48 : 48;
            if (!(INFO_AT(car_x[j], car_y[j] + push) & L0_WALL)) car_y[j] += push;
            if (!(INFO_AT(car_x[i], car_y[i] - push) & L0_WALL)) car_y[i] -= push;
        }
    }
}

#ifdef CU_DIFFTEST
/* Differential test of the assembly step (car_step.s) against the C
 * reference: every call runs both from the same state and compares every
 * output. cu_calls / cu_bad are read through the VICE monitor; the first
 * mismatch is copied to $0340 (input, C result, assembly result). */
#include <string.h>
extern unsigned char cu_i, cu_joy;
unsigned char car_update_asm(void);
unsigned cu_calls, cu_bad;
struct CuState {
    int x, y, vx, vy, sfix;
    unsigned dir, speed, damage;
    unsigned char heading, layer, next_cp, lap, flags, sprite_x, sprite_y, snd, ret, joy;
};
static void cu_save(unsigned char i, struct CuState *s)
{
    s->x = car_x[i]; s->y = car_y[i]; s->vx = car_vx[i]; s->vy = car_vy[i]; s->sfix = car_sfix[i];
    s->dir = car_dir16[i]; s->speed = car_speed[i]; s->damage = car_damage[i];
    s->heading = car_heading[i]; s->layer = car_layer[i]; s->next_cp = car_next_cp[i]; s->lap = car_lap[i];
    s->flags = car_flags[i]; s->sprite_x = car_sprite_x[i]; s->sprite_y = car_sprite_y[i];
    s->snd = snd_request;
}
static void cu_load(unsigned char i, const struct CuState *s)
{
    car_x[i] = s->x; car_y[i] = s->y; car_vx[i] = s->vx; car_vy[i] = s->vy; car_sfix[i] = s->sfix;
    car_dir16[i] = s->dir; car_speed[i] = s->speed; car_damage[i] = s->damage;
    car_heading[i] = s->heading; car_layer[i] = s->layer; car_next_cp[i] = s->next_cp; car_lap[i] = s->lap;
    car_flags[i] = s->flags; car_sprite_x[i] = s->sprite_x; car_sprite_y[i] = s->sprite_y;
    snd_request = s->snd;
}
unsigned char car_update_diff(unsigned char i, unsigned char joy)
{
    static struct CuState in, out_c, out_a;
    /* The sound player (raster interrupt) consumes snd_request: keep it
     * out while both steps run and are compared. */
    __asm__("php");
    __asm__("sei");
    snd_request = 0;
    cu_save(i, &in);
    in.joy = joy;
    out_c.ret = car_update_c(i, joy, 2);
    cu_save(i, &out_c);
    cu_load(i, &in);
    cu_i = i; cu_joy = joy;
    out_a.ret = car_update_asm();
    cu_save(i, &out_a);
    __asm__("plp");
    out_c.joy = out_a.joy = joy;
    ++cu_calls;
    if (memcmp(&out_c, &out_a, sizeof out_c)) {
        if (!cu_bad) {
            memcpy((void *)0x0340, &in, sizeof in);
            memcpy((void *)(0x0340 + sizeof in), &out_c, sizeof out_c);
            memcpy((void *)(0x0340 + 2 * sizeof in), &out_a, sizeof out_a);
        }
        ++cu_bad;
    }
    return out_a.ret;
}
/* Random states for car 0 on the loaded track, n cases; car 0 is restored. */
void cu_fuzz(unsigned n)
{
    static struct CuState keep;
    static unsigned long seed = 12345;
    unsigned k;
    cu_save(0, &keep);
#define RND() (seed = seed * 1103515245UL + 12345UL, (unsigned)(seed >> 16))
    for (k = 0; k < n; ++k) {
        car_x[0] = (int)(RND() % 20480u); car_y[0] = (int)(RND() % 12160u);
        car_vx[0] = (int)(RND() % 6001u) - 3000; car_vy[0] = (int)(RND() % 6001u) - 3000;
        car_sfix[0] = (int)(RND() % 15301u) - 3300;
        car_dir16[0] = RND(); car_speed[0] = RND() % 3200u; car_damage[0] = RND() % 1100u;
        car_flags[0] = (unsigned char)((RND() & 0x7e) | CAR_ACTIVE);
        car_layer[0] = (unsigned char)(RND() & 1);
        car_next_cp[0] = (unsigned char)(RND() % (track_checkpoint_count + 1u));
        car_lap[0] = (unsigned char)(RND() & 7);
        sound_listeners = (unsigned char)(RND() & 15);
        car_update_diff(0, (unsigned char)(RND() & 15));
    }
    cu_load(0, &keep);
}
#endif
