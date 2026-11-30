/* Track loader: reads a .trk file as it arrives from the drive (no load
 * buffer) and unpacks the RLE stream straight into the collision map,
 * screen RAM and colour RAM. Format: tools/trackconv.c write_track(). */
#include <cbm.h>
#include <string.h>
#include "hw.h"
#include "track.h"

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

#define LFN 2
static unsigned char buf[64];
static unsigned char buf_len, buf_at, failed;

static unsigned char next(void)
{
    if (buf_at == buf_len) {
        int n = cbm_read(LFN, buf, sizeof buf);
        if (n <= 0) { failed = 1; return 0; }
        buf_len = (unsigned char)n;
        buf_at = 0;
    }
    return buf[buf_at++];
}
static unsigned next16(void)
{
    unsigned lo = next();
    return lo | ((unsigned)next() << 8);
}

/* Output of the RLE stream: map, then screen rows 0-23, then colour. */
static unsigned out_at;
static void emit(unsigned char v)
{
    if (out_at < MAP_W * MAP_H) track_map[out_at] = v;
    else if (out_at < MAP_W * MAP_H + 960) SCREEN[out_at - MAP_W * MAP_H] = v;
    else if (out_at < MAP_W * MAP_H + 1920) COLOUR_RAM[out_at - MAP_W * MAP_H - 960] = v;
    ++out_at;
}

unsigned char track_load(const char *name)
{
    static char open_name[24];
    unsigned char i, n;
    strcpy(open_name, name);
    strcat(open_name, ",u,r");
    buf_len = buf_at = 0;
    failed = 0;
    if (cbm_open(LFN, 8, 2, open_name)) { cbm_close(LFN); return 1; }
    /* "S6" in ASCII: cc65 would turn 'S' into PETSCII */
    if (next() != 0x53 || next() != 0x36 || next() != 1) { failed = 1; goto done; }
    for (i = 0; i < 3; ++i) track_colours[i] = next();
    n = next();
    if (n > MAX_PAIRS) { failed = 1; goto done; }
    for (i = 0; i < n; ++i) { track_info0[i] = next(); track_info1[i] = next(); }
    track_start_x = next16();
    track_start_y = next16();
    track_start_heading = next();
    track_start_layer = next();
    track_checkpoint_count = next();
    if (track_checkpoint_count > MAX_CHECKPOINTS) { failed = 1; goto done; }
    for (i = 0; i < track_checkpoint_count; ++i) {
        struct Checkpoint *c = &track_checkpoints[i];
        c->x1 = next16(); c->y1 = next(); c->x2 = next16(); c->y2 = next();
        cp_hx1[i] = (unsigned char)(c->x1 >> 1); cp_hx2[i] = (unsigned char)(c->x2 >> 1);
        cp_y1[i] = c->y1; cp_y2[i] = c->y2;
    }
    track_zone_count = next();
    if (track_zone_count > MAX_ZONES) { failed = 1; goto done; }
    for (i = 0; i < track_zone_count; ++i) {
        struct Zone *z = &track_zones[i];
        z->x1 = next16(); z->y1 = next(); z->x2 = next16(); z->y2 = next(); z->tx = next16(); z->ty = next();
    }
    track_alternate_count = next();
    if (track_alternate_count > MAX_ALTERNATES) { failed = 1; goto done; }
    for (i = 0; i < track_alternate_count; ++i) { track_alternates[i].x = next16(); track_alternates[i].y = next(); }
    /* RLE: 0x00-0x7f copy c+1 literal bytes; 0x80-0xff repeat next byte c-0x7e times. */
    out_at = 0;
    while (out_at < MAP_W * MAP_H + 1920 && !failed) {
        unsigned char c = next(), k;
        if (c & 0x80) {
            unsigned char v = next();
            for (k = (unsigned char)(c - 0x7e); k; --k) emit(v);
        } else {
            for (k = (unsigned char)(c + 1); k; --k) emit(next());
        }
    }
done:
    cbm_close(LFN);
    return failed;
}
