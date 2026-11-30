/* A loaded track: collision map, surface rules, navigation. The screen and
 * colour cells are unpacked straight into screen and colour RAM. */
#ifndef SLIDE64_TRACK_H
#define SLIDE64_TRACK_H

#define MAP_W 80
#define MAP_H 48
#define MAX_PAIRS 64
#define MAX_CHECKPOINTS 100
#define MAX_ZONES 64
#define MAX_ALTERNATES 100

/* info byte for the upper layer (material map) */
#define L0_WALL    0x80
#define L0_TOGROUND 0x40
#define L0_FINISH  0x20
/* info byte for the ground layer (surface map) */
#define L1_WALL    0x80
#define L1_TODECK  0x40
#define L1_HIDDEN  0x20
#define INFO_CLASS 0x0f

struct Checkpoint { unsigned x1, x2; unsigned char y1, y2; };
struct Zone { unsigned x1, x2, tx; unsigned char y1, y2, ty; };
struct Point { unsigned x; unsigned char y; };

extern unsigned char track_map[MAP_W * MAP_H];
extern const unsigned map_row[MAP_H];    /* row * MAP_W */
extern unsigned char track_info0[MAX_PAIRS], track_info1[MAX_PAIRS];
extern unsigned char track_colours[3];
extern unsigned track_start_x, track_start_y;
extern unsigned char track_start_heading, track_start_layer;
extern unsigned char track_checkpoint_count, track_zone_count, track_alternate_count;
extern struct Checkpoint track_checkpoints[MAX_CHECKPOINTS];
/* The same rectangles as bytes for the per-step test: x / 2, y. */
extern unsigned char cp_hx1[MAX_CHECKPOINTS], cp_hx2[MAX_CHECKPOINTS], cp_y1[MAX_CHECKPOINTS], cp_y2[MAX_CHECKPOINTS];
extern struct Zone track_zones[MAX_ZONES];
extern struct Point track_alternates[MAX_ALTERNATES];

/* Load a track file (USR) by its directory name. 0 = ok. */
unsigned char track_load(const char *name);

#endif
