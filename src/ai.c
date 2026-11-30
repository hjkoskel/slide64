/* Computer drivers, after the original's route: each zone is a rectangle
 * with a target point. The car steers toward the current zone's target and
 * moves on to the next zone when it enters the current zone's rectangle
 * (wrapping after the last). A car that stops making progress backs off and
 * then heads for the nearest recovery point before rejoining the route.
 *
 * Steering needs no angles: with the heading vector (co, si) and the
 * vector to the target (dx, dy), the cross product co*dy - si*dx says
 * whether the target is to the right (positive: clockwise on screen) and
 * the dot product co*dx + si*dy whether it is ahead. Distances are scaled
 * by 1/4 so every product fits in 16 bits. */
#include "hw.h"
#include "tables.h"
#include "track.h"
#include "car.h"
#include "ai.h"
#include "fast.h"
#include "weapons.h"

static unsigned char zone[CAR_COUNT];
static unsigned char stuck[CAR_COUNT];      /* frames with little speed */
static unsigned char reverse[CAR_COUNT];    /* frames left backing off */
static unsigned char recover[CAR_COUNT];    /* 1 + recovery point, 0 = route */
static unsigned char held[CAR_COUNT];       /* last decision, kept between decisions */
static unsigned char tick;

void ai_start(unsigned char index)
{
    zone[index] = 0;
    stuck[index] = reverse[index] = recover[index] = 0;
    held[index] = PAD_UP;
}

static unsigned char nearest_alternate(int px, int py)
{
    unsigned char i, best = 0;
    unsigned best_d = 0xffff;
    for (i = 0; i < track_alternate_count; ++i) {
        int dx = (int)track_alternates[i].x - px, dy = (int)track_alternates[i].y - py;
        unsigned d;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        d = (unsigned)dx + (unsigned)dy;
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static unsigned char decide(unsigned char index);
/* A computer car is called every race step (two frames); its driver thinks
 * on every second call (every 4th frame) and keeps its last decision in
 * between. Zone progress is checked on every call. */
unsigned char ai_joy(unsigned char index)
{
    ++tick;
    if ((tick & 1) == 0 || reverse[index]) held[index] = decide(index);
    else {
        const struct Zone *z = &track_zones[zone[index]];
        unsigned px = (unsigned)car_x[index] >> 6;
        unsigned char py = (unsigned char)(car_sprite_y[index] - 40);
        if (track_zone_count && px >= z->x1 && px <= z->x2 && py >= z->y1 && py <= z->y2)
            if (++zone[index] >= track_zone_count) zone[index] = 0;
    }
    return held[index];
}

static unsigned char decide(unsigned char index)
{
    int px = (unsigned)car_x[index] >> 6, py = (unsigned)car_y[index] >> 6;
    unsigned speed = car_speed[index];
    unsigned char heading = car_heading[index];
    int tx, ty, dx, dy, cross, dot;
    signed char co, si;
    unsigned char joy;
    const struct Zone *z;

    if (!track_zone_count) return PAD_UP;
    z = &track_zones[zone[index]];
    /* Entered the current zone: on to the next one. */
    if (px >= (int)z->x1 && px <= (int)z->x2 && py >= z->y1 && py <= z->y2) {
        if (++zone[index] >= track_zone_count) zone[index] = 0;
        z = &track_zones[zone[index]];
    }

    /* Backing off after getting stuck. */
    if (reverse[index]) {
        --reverse[index];
        return (unsigned char)(PAD_DOWN | ((index & 1) ? PAD_LEFT : PAD_RIGHT));
    }
    if (speed < 270) {                     /* original units: ~10 % of top speed */
        if (++stuck[index] > 15) {          /* ~60 frames: decisions every 4th frame */
            stuck[index] = 0;
            reverse[index] = 15;            /* calls (= 30 frames) while reversing */
            if (track_alternate_count) recover[index] = (unsigned char)(1 + nearest_alternate(px, py));
        }
    } else stuck[index] = 0;

    if (recover[index]) {
        const struct Point *p = &track_alternates[recover[index] - 1];
        tx = (int)p->x; ty = p->y;
        dx = tx - px; dy = ty - py;
        if (dx > -8 && dx < 8 && dy > -8 && dy < 8) recover[index] = 0;
    } else {
        tx = (int)z->tx; ty = z->ty;
    }
    dx = (tx - px) >> 2;
    dy = (ty - py) >> 2;
    co = sintab[(unsigned char)(heading + 64)];
    si = sintab[heading];
    /* |dx|, |dy| <= 80 after the scaling above */
    mula = dy; mulb = co; cross = smul();
    mula = dx; mulb = si; cross -= smul();
    mula = dx; mulb = co; dot = smul();
    mula = dy; mulb = si; dot += smul();

    joy = 0;
    if (cross > (dot >> 3) + 40) joy |= PAD_RIGHT;
    else if (cross < -(dot >> 3) - 40) joy |= PAD_LEFT;
    /* Throttle unless the target is well off to the side at speed, or
     * behind: then lift and turn. */
    if (dot < 0) {
        if (speed > 1300) joy |= PAD_DOWN;
        else joy |= PAD_UP;
        if (!(joy & (PAD_LEFT | PAD_RIGHT))) joy |= PAD_RIGHT;
    } else if ((cross > dot || cross < -dot) && speed > 1900) {
        /* sharp corner: coast */
    } else {
        joy |= PAD_UP;
    }

    /* Weapons: shoot at a car ahead within ~48 px and a narrow cone; drop a
     * mine on a car close behind. Same layer only. */
    if ((car_bullets[index] || car_mines[index]) && (tick & 2)) {   /* every 8th frame */
        unsigned char j;
        for (j = 0; j < CAR_COUNT; ++j) {
            int ox, oy, ahead, side;
            if (j == index || !(car_flags[j] & CAR_ACTIVE) || car_layer[j] != car_layer[index]) continue;
            ox = (int)(((unsigned)car_x[j] >> 6) - (unsigned)px) >> 2;
            oy = (int)(((unsigned)car_y[j] >> 6) - (unsigned)py) >> 2;
            if (ox > 12 || ox < -12 || oy > 12 || oy < -12) continue;   /* ~48 px */
            mula = ox; mulb = co; ahead = smul();
            mula = oy; mulb = si; ahead += smul();
            mula = oy; mulb = co; side = smul();
            mula = ox; mulb = si; side -= smul();
            if (side < 0) side = -side;
            if (ahead > 0 && side < (ahead >> 2) && car_bullets[index]) { joy |= PAD_FIRE; break; }
            if (ahead < 0 && ahead > -6 * 127 && side < 4 * 127 && car_mines[index] && (tick & 6) == 2) {
                joy = (unsigned char)((joy & ~PAD_UP) | PAD_DOWN | PAD_FIRE);
                break;
            }
        }
    }
    return joy;
}
