/* Machine gun and mine (C64PORTPLAN.md §9).
 *
 * Original values (slicks_original_weapon_rules): gun delay 10, damage 25,
 * force 15, speed 25; mine delay 175, damage 211, force 30. Rescaled to
 * 50 Hz frames: a shot every 8 frames at 4 px/frame for 48 frames; a mine
 * every 80 frames, armed after 30. Bullets and mines only touch cars on
 * their own layer (bridge decks vs. the ground below). Damage lowers a car's
 * top speed (car.c); it is reset every race.
 *
 * The race steps every second frame (25 Hz); timers below count steps
 * unless marked. Bullet k is sprite 4+k. The VIC's sprite collision register
 * (read once a step by the race loop; it collects both frames) filters the
 * bullet-car test: only a bullet whose sprite touched something is checked.
 * Mines are screen characters (a hi-res "*"), which flash when they go off
 * and then give the cell back. */
#include "hw.h"
#include "tables.h"
#include "track.h"
#include "car.h"
#include "fast.h"
#include "weapons.h"
#include "sound.h"

#define MAX_BULLETS 4           /* one sprite each (4-7): no flicker */
#define MAX_MINES 8
#define GUN_DELAY 8              /* frames */
#define BULLET_LIFE 24           /* steps (= 48 frames) */
#define BULLET_SPEED 2          /* x sin/cos (127) = 254 units = 4 px per frame */
#define BULLET_DAMAGE 25
#define MINE_DELAY 80             /* frames */
#define MINE_ARM 15              /* steps = 30 frames */
#define MINE_DAMAGE 200
#define BLAST_FRAMES 12          /* steps = 24 frames */
#define BULLET_SPRITE (SPRITE_BASE + 32)
#define MINE_CHAR (FONT_FIRST + 42)     /* "*" from the ROM font */

unsigned char car_bullets[CAR_COUNT], car_mines[CAR_COUNT];
static unsigned char cooldown[CAR_COUNT];

static int b_x[MAX_BULLETS], b_y[MAX_BULLETS], b_vx[MAX_BULLETS], b_vy[MAX_BULLETS];
static unsigned char b_life[MAX_BULLETS], b_owner[MAX_BULLETS], b_layer[MAX_BULLETS];

static unsigned m_cell[MAX_MINES];               /* screen cell index */
static unsigned char m_px[MAX_MINES], m_py[MAX_MINES];   /* centre / 2 (x) and y */
static unsigned char m_state[MAX_MINES];         /* 0 free, 1..MINE_ARM arming, MINE_ARM+1 live, >=200 blast */
static unsigned char m_layer[MAX_MINES], m_char[MAX_MINES], m_colour[MAX_MINES];
static unsigned char car_total;

void weapons_start(unsigned char enabled, unsigned char cars)
{
    unsigned char i;
    car_total = cars;
    for (i = 0; i < CAR_COUNT; ++i) {
        car_bullets[i] = enabled ? START_BULLETS : 0;
        car_mines[i] = enabled ? START_MINES : 0;
        cooldown[i] = 150;            /* no weapons for 3 s after GO (no minefield on the grid) */
        car_damage[i] = 0;
    }
    for (i = 0; i < MAX_BULLETS; ++i) b_life[i] = 0;
    for (i = 0; i < MAX_MINES; ++i) m_state[i] = 0;
}

static void drop_mine(unsigned char i)
{
    unsigned char k, cx, cy;
    signed char co = sintab[(unsigned char)(car_heading[i] + 64)], si = sintab[car_heading[i]];
    /* 8 px behind the car */
    int x = (int)((unsigned)car_x[i] >> 6) - (co >> 4), y = (int)((unsigned)car_y[i] >> 6) - (si >> 4);
    unsigned cell;
    if (x < 0 || x >= 320 || y < 0 || y >= 190) return;
    cx = (unsigned char)(x >> 3);
    cy = (unsigned char)(y >> 3);
    cell = cy * 40 + cx;
    for (k = 0; k < MAX_MINES; ++k) if (m_state[k] && m_cell[k] == cell) return;   /* one per cell */
    for (k = 0; k < MAX_MINES && m_state[k]; ++k) ;
    if (k == MAX_MINES) return;
    m_cell[k] = cell;
    m_px[k] = (unsigned char)(x >> 1);
    m_py[k] = (unsigned char)y;
    m_layer[k] = car_layer[i];
    m_char[k] = SCREEN[cell];
    m_colour[k] = COLOUR_RAM[cell];
    SCREEN[cell] = MINE_CHAR;
    COLOUR_RAM[cell] = 1;             /* hi-res cell, white while arming */
    m_state[k] = 1;
    --car_mines[i];
    cooldown[i] = MINE_DELAY;
    sound_car_effect(i, SFX_MINE);
}

static void fire_gun(unsigned char i)
{
    unsigned char k;
    signed char co = sintab[(unsigned char)(car_heading[i] + 64)], si = sintab[car_heading[i]];
    for (k = 0; k < MAX_BULLETS && b_life[k]; ++k) ;
    if (k == MAX_BULLETS) return;
    b_vx[k] = co * BULLET_SPEED;
    b_vy[k] = si * BULLET_SPEED;
    b_x[k] = car_x[i] + b_vx[k] + b_vx[k];      /* start 8 px ahead of the car */
    b_y[k] = car_y[i] + b_vy[k] + b_vy[k];
    b_life[k] = BULLET_LIFE;
    b_owner[k] = i;
    b_layer[k] = car_layer[i];
    --car_bullets[i];
    cooldown[i] = GUN_DELAY;
    sound_car_effect(i, SFX_GUN);
}

void weapons_trigger(unsigned char i, unsigned char joy, unsigned char dt)
{
    if (cooldown[i]) {
        cooldown[i] = cooldown[i] > dt ? (unsigned char)(cooldown[i] - dt) : 0;
        return;
    }
    if (!(joy & PAD_FIRE)) return;
    if (joy & PAD_DOWN) { if (car_mines[i]) drop_mine(i); }
    else if (car_bullets[i]) fire_gun(i);
}

/* Push car i along (vx, vy) (|v| <= 255) by about force/64 px per frame and
 * add damage. */
static void hit_car(unsigned char i, int vx, int vy, unsigned char shift, unsigned damage)
{
    signed char co = sintab[(unsigned char)(car_heading[i] + 64)], si = sintab[car_heading[i]];
    int along, across;
    mula = vx; mulb = co; along = smul();
    mulb = si; across = -smul();
    mula = vy; along += smul();
    mulb = co; across += smul();
    /* along/across are only used for their direction here: the push goes
     * straight into the world velocity. */
    (void)along; (void)across;
    car_vx[i] += vx << (11 - shift);
    car_vy[i] += vy << (11 - shift);
    car_damage[i] = car_damage[i] + damage > 1000 ? 1000 : car_damage[i] + damage;
}

/* Car positions as bytes for this frame: x / 2 and y in track pixels. */
static unsigned char car_hx[CAR_COUNT], car_py[CAR_COUNT];

void weapons_update(unsigned char hits)
{
    unsigned char k, i;
    for (i = 0; i < car_total; ++i) {
        car_hx[i] = (unsigned char)((unsigned)car_x[i] >> 7);
        car_py[i] = (unsigned char)(car_sprite_y[i] - 40);
    }
    for (k = 0; k < MAX_BULLETS; ++k) {
        unsigned char half;
        if (!b_life[k]) continue;
        --b_life[k];
        /* A step is two frames: move in two halves (4 px each), so a wall
         * or a car is never jumped over. */
        for (half = 0; half < 2 && b_life[k]; ++half) {
            int x, y;
            unsigned char hx, py, pair, layer;
            x = b_x[k] += b_vx[k];
            y = b_y[k] += b_vy[k];
            /* Wall on the bullet's layer (or off the track): gone. */
            if ((unsigned)x >= 20480u || (unsigned)y >= 12160u) { b_life[k] = 0; break; }
            pair = track_map[map_row[(unsigned char)((unsigned)y >> 8)] + (unsigned char)((unsigned)x >> 8)];
            layer = b_layer[k];
            if ((layer ? track_info1[pair] : track_info0[pair]) & L0_WALL) { b_life[k] = 0; break; }
            if (!(hits & (0x10 << k))) continue;           /* sprite touched nothing */
            hx = (unsigned char)((unsigned)x >> 7);
            py = (unsigned char)((unsigned)y >> 6);
            for (i = 0; i < car_total; ++i) {
                unsigned char d;
                if (car_layer[i] != layer) continue;
                if (i == b_owner[k] && b_life[k] > BULLET_LIFE - 3) continue;   /* leaving the gun */
                /* |dx| <= 3 (x/2 units) and |dy| <= 6, a little more than
                 * the sprites. Byte arithmetic only (a signed compare makes
                 * cc65 widen to int). */
                d = car_hx[i]; d -= hx; d += 3;
                if (d >= 7) continue;
                d = car_py[i]; d -= py; d += 6;
                if (d < 13) {
                    hit_car(i, b_vx[k], b_vy[k], 11, BULLET_DAMAGE);
                    b_life[k] = 0;
                    break;
                }
            }
        }
    }
    for (k = 0; k < MAX_MINES; ++k) {
        unsigned char s = m_state[k];
        if (!s) continue;
        if (s >= 200) {                            /* exploding: flash, then restore */
            if (++s >= 200 + BLAST_FRAMES) {
                SCREEN[m_cell[k]] = m_char[k];
                COLOUR_RAM[m_cell[k]] = m_colour[k];
                s = 0;
            } else COLOUR_RAM[m_cell[k]] = (s & 2) ? 7 : 2;   /* yellow / red */
            m_state[k] = s;
            continue;
        }
        if (s <= MINE_ARM) {                       /* arming */
            if (++s > MINE_ARM) COLOUR_RAM[m_cell[k]] = 2;   /* live: red */
            m_state[k] = s;
            continue;
        }
        for (i = 0; i < car_total; ++i) {
            unsigned char dx, dy;
            if (car_layer[i] != m_layer[k]) continue;
            dx = car_hx[i]; dx -= m_px[k]; dx += 3;           /* |dx| <= 3 (2 px units) */
            if (dx >= 7) continue;
            dy = car_py[i]; dy -= m_py[k]; dy += 5;           /* |dy| <= 5 */
            if (dy < 11) {
                /* Blast: big shove away from the mine, a spin, damage. */
                hit_car(i, ((int)dx - 3) << 6, ((int)dy - 5) << 5, 7, MINE_DAMAGE);
                car_dir16[i] += 48 << 8;
                m_state[k] = 200;
                sound_effect(SFX_BLAST);
                break;
            }
        }
    }
}

unsigned char weapons_sprites(void)
{
    unsigned char k, enable = 0, hi = PEEK(VIC_SPR_HI_X) & 0x0f;
    for (k = 0; k < MAX_BULLETS; ++k) {
        unsigned sx;
        if (!b_life[k]) continue;
        sx = ((unsigned)b_x[k] >> 6) + 24 - 11;
        POKE(VIC_SPR_X(0) + 8 + 2 * k, (unsigned char)sx);
        POKE(VIC_SPR_Y(0) + 8 + 2 * k, (unsigned char)(((unsigned)b_y[k] >> 6) + 50 - 10));
        SPRITE_PTRS[4 + k] = BULLET_SPRITE;
        if (sx & 0x100) hi |= (unsigned char)(0x10 << k);
        enable |= (unsigned char)(0x10 << k);
    }
    POKE(VIC_SPR_HI_X, hi);
    return enable;
}

void weapons_clear(void)
{
    unsigned char k;
    for (k = 0; k < MAX_MINES; ++k)
        if (m_state[k]) {
            SCREEN[m_cell[k]] = m_char[k];
            COLOUR_RAM[m_cell[k]] = m_colour[k];
            m_state[k] = 0;
        }
}
