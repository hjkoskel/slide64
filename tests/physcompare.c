/* Drives the C64 car model (car.c, 16-bit int) through a fixed script on an
 * open field and prints position, speed, heading and slip every 0.2 s, in
 * the same format as the probe of the original race engine, so the two can
 * be compared (tools/physcompare.py). */
#include <stdio.h>
#include <math.h>
#define int short
#include "../src/hw.h"
#include "../src/track.h"
#include "../src/car.h"
#undef int
unsigned char track_map[MAP_W * MAP_H];
const unsigned map_row[MAP_H] = { 0,80,160,240,320,400,480,560,640,720,800,880,960,1040,1120,1200,1280,1360,1440,1520,1600,1680,1760,1840,1920,2000,2080,2160,2240,2320,2400,2480,2560,2640,2720,2800,2880,2960,3040,3120,3200,3280,3360,3440,3520,3600,3680,3760 };
unsigned char track_info0[MAX_PAIRS], track_info1[MAX_PAIRS], track_colours[3];
unsigned track_start_x = 30, track_start_y = 40;
unsigned char track_start_heading, track_start_layer = 1;
unsigned char track_checkpoint_count, track_zone_count, track_alternate_count;
struct Checkpoint track_checkpoints[MAX_CHECKPOINTS];
unsigned char cp_hx1[MAX_CHECKPOINTS], cp_hx2[MAX_CHECKPOINTS], cp_y1[MAX_CHECKPOINTS], cp_y2[MAX_CHECKPOINTS];
struct Zone track_zones[MAX_ZONES];
struct Point track_alternates[MAX_ALTERNATES];
unsigned char fake_io[65536], sound_listeners;

int main(void)
{
    static const int script[][2] = { {80, 1}, {50, 1 | 8}, {30, 1}, {25, 8}, {50, 0}, {50, 1}, {50, 2}, {0, 0} };
    int k, n, t = 0;
    double px, py;
    track_info0[0] = L0_TOGROUND;       /* open field: material 0 (ground layer), road */
    track_info1[0] = 0;
    car_start(0, 0);
    car_x[0] = 30 * 64; car_y[0] = 40 * 64;
    px = car_x[0] / 64.0; py = car_y[0] / 64.0;
    for (k = 0; script[k][0]; ++k)
        for (n = 0; n < script[k][0]; ++n, ++t) {
            /* original controls: 1 accelerate, 2 brake, 4 left, 8 right */
            int c = script[k][1];
            unsigned char joy = (unsigned char)((c & 1 ? PAD_UP : 0) | (c & 2 ? PAD_DOWN : 0) | (c & 4 ? PAD_LEFT : 0) | (c & 8 ? PAD_RIGHT : 0));
            if (t & 1) continue;            /* one C64 step per two 1/50 s frames */
            car_update(0, joy, 2);
            {
                double x = car_x[0] / 64.0, y = car_y[0] / 64.0, dx = x - px, dy = y - py;
                double head = car_dir16[0] * 360.0 / 65536.0, vdir = atan2(dy, dx) * 180.0 / 3.14159265, slip = vdir - head;
                while (slip > 180) slip -= 360;
                while (slip < -180) slip += 360;
                printf("t %.2f ctl %d x %.1f y %.1f speed %.1f head %.1f vdir %.1f slip %.1f\n", (t + 1) / 50.0, c, x, y,
                       sqrt(dx * dx + dy * dy) * 25.0, head, vdir, dx * dx + dy * dy > 1e-6 ? slip : 0.0);
                px = x; py = y;
            }
        }
    return 0;
}
