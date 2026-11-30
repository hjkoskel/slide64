/* Cars: simplified top-down physics on the track's collision map, with the
 * original two-layer (bridge) rules. Positions are 1/64 pixel. */
#ifndef SLIDE64_CAR_H
#define SLIDE64_CAR_H

#define CAR_COUNT 4

/* Car state as one small array per field ("structure of arrays"): with an
 * unsigned char index cc65 reads car_x[i] with indexed absolute addressing,
 * no pointer helpers, record copies or index multiplies. */
extern int car_x[CAR_COUNT], car_y[CAR_COUNT];       /* 1/64 px */
extern int car_vx[CAR_COUNT], car_vy[CAR_COUNT];     /* world velocity, original units (top ~2860) */
extern int car_sfix[CAR_COUNT];                      /* original drive scalar (throttle) */
extern unsigned car_dir16[CAR_COUNT];                /* heading, 65536 per turn, 0 = east, clockwise */
extern unsigned car_speed[CAR_COUNT];                /* measured speed (|vx| + |vy|) / 2 */
extern unsigned char car_heading[CAR_COUNT];         /* car_dir16 >> 8 (sprites, AI, weapons) */
extern unsigned char car_layer[CAR_COUNT];           /* 0 upper (material map), 1 ground */
extern unsigned char car_next_cp[CAR_COUNT];         /* next checkpoint to pass */
extern unsigned char car_lap[CAR_COUNT];
extern unsigned char car_finished[CAR_COUNT];        /* finishing place, 0 = still racing */
extern unsigned char car_flags[CAR_COUNT];           /* CAR_* below */
extern unsigned char car_sprite_x[CAR_COUNT];        /* VIC sprite x, low 8 bits (CAR_SPRITE_X8 = bit 8) */
extern unsigned char car_sprite_y[CAR_COUNT];        /* VIC sprite y */
extern unsigned car_damage[CAR_COUNT];               /* weapon damage, 0..1000; lowers the drive limit */
#define CAR_ACTIVE    0x01
#define CAR_HIDDEN    0x02     /* under a bridge deck: behind its pixels */
#define CAR_BUMPED    0x04     /* surface 27 latch */
#define CAR_SPRITE_X8 0x08
#define CAR_DRIVE     0x10     /* original forward_drive_latch: braking stops first, then reverses */
#define CAR_OIL       0x20     /* on oil */
#define CAR_OIL_LEFT  0x40     /* oil spin direction */

void car_start(unsigned char index, unsigned char grid_slot);
/* Advance car `index` by dt frames (1, or 2 for computer cars, which move
 * every second frame) with joystick bits (hw.h PAD_*). Returns 1 when a lap
 * was completed. */
unsigned char car_update_c(unsigned char index, unsigned char joy, unsigned char dt);
#if defined(HOST_TEST)
#define car_update(i, joy, dt) car_update_c(i, joy, dt)
#elif defined(CU_DIFFTEST)
unsigned char car_update_diff(unsigned char i, unsigned char joy);
void cu_fuzz(unsigned n);
extern unsigned cu_calls, cu_bad;
#define car_update(i, joy, dt) car_update_diff(i, joy)
#else
/* The same step in assembly (car_step.s): arguments in cu_i / cu_joy. */
extern unsigned char cu_i, cu_joy;
unsigned char car_update_asm(void);
#define car_update(i, joy, dt) (cu_i = (i), cu_joy = (joy), car_update_asm())
#endif
/* Tables shared by the C and assembly steps (car.c). */
extern const signed char car_dir_x[16], car_dir_y[16];
extern const int car_drive_limit[16];
extern const unsigned car_steer_step[16];
extern const unsigned char car_surface_keep[16];
/* Push touching cars apart (once per frame, after all updates); hit = this
 * frame's VIC sprite collision bits ($D01E, read once by the caller). */
void car_collisions(unsigned char hit);

#endif
