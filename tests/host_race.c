/* Host test of the C64 race logic: car.c and ai.c compiled with gcc, int
 * forced to 16 bits like cc65, on a converted .trk file. Usage:
 *   host_race <file.trk> [frames]
 * Prints car positions; fails if a car leaves the track or no computer car
 * completes a lap. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define int short
#include "../src/hw.h"
#include "../src/track.h"
#include "../src/car.h"
#include "../src/ai.h"
#include "../src/weapons.h"
#undef int

/* track.c data (the loader itself needs the C64 Kernal) */
unsigned char track_map[MAP_W * MAP_H];
const unsigned map_row[MAP_H] = { 0, 80, 160, 240, 320, 400, 480, 560, 640, 720, 800, 880, 960, 1040, 1120, 1200, 1280, 1360, 1440, 1520, 1600, 1680, 1760, 1840, 1920, 2000, 2080, 2160, 2240, 2320, 2400, 2480, 2560, 2640, 2720, 2800, 2880, 2960, 3040, 3120, 3200, 3280, 3360, 3440, 3520, 3600, 3680, 3760 };
unsigned char track_info0[MAX_PAIRS], track_info1[MAX_PAIRS];
unsigned char track_colours[3];
unsigned track_start_x, track_start_y;
unsigned char track_start_heading, track_start_layer;
unsigned char track_checkpoint_count, track_zone_count, track_alternate_count;
struct Checkpoint track_checkpoints[MAX_CHECKPOINTS];
unsigned char cp_hx1[MAX_CHECKPOINTS], cp_hx2[MAX_CHECKPOINTS], cp_y1[MAX_CHECKPOINTS], cp_y2[MAX_CHECKPOINTS];
struct Zone track_zones[MAX_ZONES];
struct Point track_alternates[MAX_ALTERNATES];
unsigned char fake_io[65536];
unsigned char sound_listeners;

static int load(const char *path)
{
    static unsigned char b[16384]; FILE *f = fopen(path, "rb"); size_t n, o = 6, i, out = 0;
    if (!f) return -1;
    n = fread(b, 1, sizeof b, f); fclose(f); (void)n;
    for (i = 0; i < 3; ++i) track_colours[i] = b[3 + i];
    { unsigned np = b[o++]; for (i = 0; i < np; ++i) { track_info0[i] = b[o]; track_info1[i] = b[o + 1]; o += 2; } }
    track_start_x = (unsigned short)(b[o] | b[o + 1] << 8); track_start_y = (unsigned short)(b[o + 2] | b[o + 3] << 8);
    track_start_heading = b[o + 4]; track_start_layer = b[o + 5]; o += 6;
    track_checkpoint_count = b[o++];
    for (i = 0; i < track_checkpoint_count; ++i) { struct Checkpoint *c = &track_checkpoints[i];
        c->x1 = (unsigned short)(b[o] | b[o+1] << 8); c->y1 = b[o+2]; c->x2 = (unsigned short)(b[o+3] | b[o+4] << 8); c->y2 = b[o+5]; o += 6;
        cp_hx1[i] = (unsigned char)(c->x1 >> 1); cp_hx2[i] = (unsigned char)(c->x2 >> 1); cp_y1[i] = c->y1; cp_y2[i] = c->y2; }
    track_zone_count = b[o++];
    for (i = 0; i < track_zone_count; ++i) { struct Zone *z = &track_zones[i];
        z->x1 = (unsigned short)(b[o] | b[o+1] << 8); z->y1 = b[o+2]; z->x2 = (unsigned short)(b[o+3] | b[o+4] << 8); z->y2 = b[o+5];
        z->tx = (unsigned short)(b[o+6] | b[o+7] << 8); z->ty = b[o+8]; o += 9; }
    track_alternate_count = b[o++];
    for (i = 0; i < track_alternate_count; ++i) { track_alternates[i].x = (unsigned short)(b[o] | b[o+1] << 8); track_alternates[i].y = b[o+2]; o += 3; }
    while (out < 3840) {
        unsigned char c = b[o++], k;
        if (c & 0x80) { unsigned char v = b[o++]; for (k = (unsigned char)(c - 0x7e); k; --k) { if (out < 3840) track_map[out] = v; ++out; } }
        else for (k = (unsigned char)(c + 1); k; --k) { if (out < 3840) track_map[out] = b[o]; ++o; ++out; }
    }
    return 0;
}

int main(int argc, char **argv)
{
    long frames = argc > 2 ? atol(argv[2]) : 3000, f;
    int i, fail = 0, best_lap = 0;
    if (argc < 2 || load(argv[1])) { fprintf(stderr, "usage: host_race file.trk [frames]\n"); return 2; }
    for (i = 0; i < CAR_COUNT; ++i) { car_start((unsigned char)i, (unsigned char)i); if (i) ai_start((unsigned char)i); }
    weapons_start(argc > 3 ? (unsigned char)atoi(argv[3]) : 1, CAR_COUNT);
    for (f = 0; f < frames; ++f) {
        for (i = 0; i < CAR_COUNT; ++i) {
            unsigned char joy;
            if (f & 1) continue;                   /* race step every second frame, double step */
            joy = i ? ai_joy((unsigned char)i) : (f < 60 ? PAD_UP : f < 85 ? PAD_UP | PAD_RIGHT : PAD_UP);
            car_update((unsigned char)i, joy, 2);
            weapons_trigger((unsigned char)i, joy, 2);
            if (car_x[i] < 0 || car_x[i] >= 20480 || car_y[i] < 0 || car_y[i] >= 190 * 64) {
                printf("frame %ld: car %d left the track at %d,%d (vx %d vy %d)\n", f, i, car_x[i], car_y[i], car_vx[i], car_vy[i]);
                fail = 1; f = frames; break;
            }
        }
        if (!(f & 1)) { car_collisions(0x0f); weapons_update(0xff); }
        if (f % 500 == 0 || f == frames - 1)
            for (i = 0; i < CAR_COUNT; ++i)
                printf("frame %5ld car %d at %3d,%3d lap %d cp %d/%d\n", f, i, car_x[i] >> 6, car_y[i] >> 6, car_lap[i], car_next_cp[i], track_checkpoint_count);
    }
    for (i = 1; i < CAR_COUNT; ++i) if (car_lap[i] > best_lap) best_lap = car_lap[i];
    for (i = 0; i < CAR_COUNT; ++i)
        printf("weapons car %d: bullets left %d, mines left %d, damage %d\n", i, car_bullets[i], car_mines[i], car_damage[i]);
    if (!best_lap) { printf("no computer car completed a lap\n"); fail = 1; }
    return fail;
}
