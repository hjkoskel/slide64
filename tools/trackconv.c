/* trackconv: converts Slicks 'n' Slide tracks for the C64 port (slide64).
 *
 * Builds every track exactly as the game does (the Linux port's
 * track_scene.c: visuals, material map, surface map, navigation), then
 * reduces it for the C64:
 *   - collision map: 80x48 cells of 4x4 px, one byte = index into a per-track
 *     table of (material, surface) pairs, with wall/finish/ramp priority;
 *   - display: 40x24 multicolour cells drawn from surface types ("important
 *     parts only"), using ONE character set shared by all tracks;
 *   - navigation: checkpoints, AI zones, recovery points, start.
 * Also writes the shared charset, the car sprites (32 headings) and preview
 * PNGs. See ../../C64PORTPLAN.md for the format decisions.
 *
 * Usage: trackconv <linux data dir> <out dir> [-p preview dir] TRACK.SS...
 * Output: <out>/<NAME>.trk (C64 track), <out>/chars.prg, <out>/sprites.prg,
 *         <out>/report.txt
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "raylib.h"
#include "game/race_runtime.h"
#include "game/track_scene.h"
#include "platform/raylib/archive.h"

#define TRACK_CHARS 192          /* chars 0..191; 192..255 hold the font */
#define MAX_TRACKS 200
#define MAX_PAIRS 64

/* Pepto PAL palette */
static const int c64rgb[16][3] = {
    {0x00,0x00,0x00},{0xff,0xff,0xff},{0x68,0x37,0x2b},{0x70,0xa4,0xb2},
    {0x6f,0x3d,0x86},{0x58,0x8d,0x43},{0x35,0x28,0x79},{0xb8,0xc7,0x6f},
    {0x6f,0x4f,0x25},{0x43,0x39,0x00},{0x9a,0x67,0x59},{0x44,0x44,0x44},
    {0x6c,0x6c,0x6c},{0x9a,0xd2,0x84},{0x6c,0x5e,0xb5},{0x95,0x95,0x95}};

static unsigned char dat[1 << 20], masks[1 << 20], trackbuf[8192], logical[4 * 65536];
static unsigned char arena[1 << 20], pal6[768];
static struct SlicksRaceRuntime race;   /* only for the car sprite decoder */

struct Cell {
    unsigned char want[32];   /* wanted C64 colour per multicolour pixel (4x8) */
    unsigned char deck[32];   /* pixel must be foreground (sprite priority) */
    unsigned char own;        /* cell colour 0-7 */
    unsigned char pat[8];     /* exact pattern before the shared-charset match */
    unsigned char chr;        /* final shared character */
};
struct Track {
    char name[13];
    unsigned char colours[3];             /* $D021, $D022, $D023 */
    struct Cell cells[960];
    unsigned char map[80 * 48];
    unsigned char pair_m[MAX_PAIRS], pair_s[MAX_PAIRS];
    unsigned npairs;
    struct SlicksTrackNavigation nav;
    unsigned char scene[320 * 190], material[320 * 190], surface[320 * 190];
    long exact, cells_total;
};
static struct Track tracks[MAX_TRACKS];
static int ntracks;

static long cdist(unsigned a, unsigned b)
{
    long dr = c64rgb[a][0] - c64rgb[b][0], dg = c64rgb[a][1] - c64rgb[b][1], db = c64rgb[a][2] - c64rgb[b][2];
    return 3 * dr * dr + 4 * dg * dg + 2 * db * db;
}
static unsigned nearest_rgb(long r, long g, long b, unsigned limit)
{
    unsigned c, best = 0; long bd = -1;
    for (c = 0; c < limit; ++c) {
        long dr = r - c64rgb[c][0], dg = g - c64rgb[c][1], db = b - c64rgb[c][2];
        long d = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
        if (bd < 0 || d < bd) { bd = d; best = c; }
    }
    return best;
}
static unsigned nearest_hue(long r, long g, long b)
{
    unsigned c, best = 0; long bd = -1;
    long y0 = (299 * r + 587 * g + 114 * b) / 1000, u0 = b - y0, v0 = r - y0;
    for (c = 0; c < 16; ++c) {
        long R = c64rgb[c][0], G = c64rgb[c][1], B = c64rgb[c][2];
        long y1 = (299 * R + 587 * G + 114 * B) / 1000, u1 = B - y1, v1 = R - y1;
        long d = (y0 - y1) * (y0 - y1) + 3 * ((u0 - u1) * (u0 - u1) + (v0 - v1) * (v0 - v1));
        if (bd < 0 || d < bd) { bd = d; best = c; }
    }
    return best;
}
static long load_file(const char *dir, const char *sub, const char *name, unsigned char *buf, unsigned long cap)
{
    char path[2048]; FILE *f; long n;
    if (sub) sprintf(path, "%s/%s/%s", dir, sub, name); else sprintf(path, "%s/%s", dir, name);
    f = fopen(path, "rb"); if (!f) return -1;
    n = (long)fread(buf, 1, cap, f); fclose(f); return n;
}

/* ---- surface semantics (from linux/src/game/race_runtime.c) ---- */
static int is_wall(unsigned v) { return v == 2 || (v >= 22 && v <= 26); }
/* Handling class used by the C64 physics: 0 road, 1..6 grip groups,
 * 7/8 jumps, 9 finish, 10 oil, 11 bump. */
static unsigned surface_class(unsigned v)
{
    switch (v) {
    case 3: return 1; case 4: return 2; case 5: return 3; case 6: return 4;
    case 7: case 8: return 5; case 11: case 12: return 6;
    case 13: return 7; case 14: return 8; case 17: return 9; case 18: return 10;
    case 27: return 11; default: return 0;
    }
}
/* Layer-0 (upper, material map) info byte:
 *   bit7 wall, bit6 drop to ground layer (material 0), bit5 finish line,
 *   bits0-3 class. Layer-1 (ground, surface map) info byte:
 *   bit7 wall, bit6 climb to upper layer (19), bit5 hidden under a deck,
 *   bits0-3 class. */
static unsigned char info0(unsigned m)
{
    return (unsigned char)((is_wall(m) ? 0x80 : 0) | (m == 0 ? 0x40 : 0) | (m == 17 ? 0x20 : 0) | surface_class(m));
}
static unsigned char info1(unsigned m, unsigned s)
{
    return (unsigned char)((is_wall(s) ? 0x80 : 0) | (s == 19 ? 0x40 : 0) | (m >= 2 ? 0x20 : 0) | surface_class(s));
}

/* ---- per-track conversion ---- */
static int priority_pair(unsigned m, unsigned s)
{
    return is_wall(m) || is_wall(s) || m == 17 || s == 17 || s == 19;   /* walls, finish lines (either layer), ramps */
}
static int pair_index(struct Track *t, unsigned m, unsigned s)
{
    unsigned i;
    for (i = 0; i < t->npairs; ++i) if (t->pair_m[i] == m && t->pair_s[i] == s) return (int)i;
    if (t->npairs >= MAX_PAIRS) return -1;
    t->pair_m[t->npairs] = (unsigned char)m; t->pair_s[t->npairs] = (unsigned char)s;
    return (int)t->npairs++;
}

static int build(struct Track *t, const char *data_dir, const char *name, long dat_size, long masks_size)
{
    long ts = load_file(data_dir, "TRACKS", name, trackbuf, sizeof trackbuf);
    unsigned x, y, k;
    static unsigned char key[320 * 190];
    unsigned char keycol[256];
    unsigned long freq[16];
    if (ts <= 0) return -1;
    memset(t, 0, sizeof *t);
    strncpy(t->name, name, 12);
    memset(logical, 0, sizeof logical);
    if (slicks_build_track_visuals(logical, t->material, t->surface, dat, (unsigned long)dat_size, trackbuf,
                                   (unsigned long)ts, arena, sizeof arena, &t->nav, 1, 1) <= 0) return -2;
    if (slicks_build_track_masks(t->material, t->surface, masks, (unsigned long)masks_size, trackbuf,
                                 (unsigned long)ts, arena, sizeof arena, 1, trackbuf[6 + 0x165 + 4], &t->nav) < 0) return -3;
    for (y = 0; y < 190; ++y) for (x = 0; x < 320; ++x)
        t->scene[y * 320 + x] = logical[((unsigned long)(x & 3) << 16) + y * 100 + (x >> 2)];

    /* Collision map: 4x4 cells, priority pairs win, else majority. */
    for (y = 0; y < 48; ++y) for (x = 0; x < 80; ++x) {
        unsigned cm[16], cs[16], cn[16], n = 0, a, b, best = 0, bestp = 0; int pi;
        for (b = 0; b < 4; ++b) for (a = 0; a < 4; ++a) {
            unsigned yy = y * 4 + b, xx = x * 4 + a, m, s, i;
            if (yy >= 190) yy = 189;
            m = t->material[yy * 320 + xx]; s = t->surface[yy * 320 + xx] & 31;
            for (i = 0; i < n && !(cm[i] == m && cs[i] == s); ++i) ;
            if (i == n) { cm[n] = m; cs[n] = s; cn[n] = 0; ++n; }
            ++cn[i];
        }
        for (a = 0; a < n; ++a) {
            unsigned score = cn[a] + (priority_pair(cm[a], cs[a]) ? 100 : 0);
            if (score > best) { best = score; bestp = a; }
        }
        pi = pair_index(t, cm[bestp], cs[bestp]);
        if (pi < 0) { fprintf(stderr, "%s: more than %d surface pairs\n", name, MAX_PAIRS); return -4; }
        t->map[y * 80 + x] = (unsigned char)pi;
    }

    /* Display: the original pixel colours, matched to the C64 palette by hue
     * (chroma weighted 3x over brightness), so dithered textures such as
     * grass become one flat colour instead of a speckle. */
    for (k = 0; k < 256; ++k) {
        const unsigned char *c = pal6 + 3 * k;
        keycol[k] = (unsigned char)nearest_hue(c[0] * 255 / 63, c[1] * 255 / 63, c[2] * 255 / 63);
    }
    for (k = 0; k < 320 * 190; ++k) key[k] = keycol[t->scene[k]];

    /* Wanted colour per multicolour pixel (2x1 original pixels): of the two,
     * keep the one that is rarer in its 8x8 cell, so thin lines survive. */
    memset(freq, 0, sizeof freq);
    for (y = 0; y < 24; ++y) for (x = 0; x < 40; ++x) {
        struct Cell *c = &t->cells[y * 40 + x];
        unsigned a, b, cellfreq[16] = {0};
        for (b = 0; b < 8 && y * 8 + b < 190; ++b) for (a = 0; a < 8; ++a) ++cellfreq[key[(y * 8 + b) * 320 + x * 8 + a]];
        for (b = 0; b < 8; ++b) for (a = 0; a < 4; ++a) {
            unsigned yy = y * 8 + b, xx = x * 8 + a * 2, k1, k2, at;
            if (yy >= 190) { c->want[b * 4 + a] = 0xff; continue; }
            at = yy * 320 + xx;
            k1 = key[at]; k2 = key[at + 1];
            c->want[b * 4 + a] = (unsigned char)(cellfreq[k2] < cellfreq[k1] ? k2 : k1);
            /* Bridge decks (material >= 2 on the upper map) hide ground cars. */
            c->deck[b * 4 + a] = (unsigned char)(t->material[at] >= 2 || t->material[at + 1] >= 2);
            ++freq[c->want[b * 4 + a]];
        }
    }
    /* Shared colours: background = most used; the other two shared slots
     * favour colours 8-15, which a cell's own colour (0-7) cannot show. A
     * bridge-deck colour must be a foreground code (10 or 11): it takes
     * $D023 when it cannot be a cell's own colour. */
    {
        unsigned used[16] = {0}, j, c, deckcol = 16; unsigned long deckfreq[16] = {0}, score[16];
        for (k = 0; k < 960; ++k) for (j = 0; j < 32; ++j)
            if (t->cells[k].want[j] != 0xff && t->cells[k].deck[j]) ++deckfreq[t->cells[k].want[j]];
        for (c = 0; c < 16; ++c) if (deckfreq[c] && c >= 8 && (deckcol == 16 || deckfreq[c] > deckfreq[deckcol])) deckcol = c;
        for (c = 0; c < 16; ++c) score[c] = freq[c] * (c >= 8 ? 4 : 1);
        for (j = 0; j < 2; ++j) {
            unsigned b = 16;
            for (c = 0; c < 16; ++c)
                if (!used[c] && c != deckcol && (b == 16 || (j ? score[c] > score[b] : freq[c] > freq[b]))) b = c;
            used[b] = 1; t->colours[j] = (unsigned char)b;
        }
        if (deckcol == 16) {
            unsigned b = 16;
            for (c = 0; c < 16; ++c) if (!used[c] && (b == 16 || score[c] > score[b])) b = c;
            deckcol = b;
        }
        t->colours[2] = (unsigned char)deckcol;
    }
    return 0;
}

/* Cost of drawing cell c with pattern pat (2-bit codes) and own colour. */
static long pattern_cost(const struct Track *t, const struct Cell *c, const unsigned char *pat, unsigned own)
{
    long e = 0; unsigned j;
    unsigned col[4]; col[0] = t->colours[0]; col[1] = t->colours[1]; col[2] = t->colours[2]; col[3] = own;
    for (j = 0; j < 32; ++j) {
        unsigned code = (pat[j >> 2] >> (6 - 2 * (j & 3))) & 3;
        if (c->want[j] == 0xff) continue;
        e += cdist(col[code], c->want[j]);
        if (c->deck[j] && code < 2) e += 200000;  /* deck must stay foreground */
    }
    return e;
}
/* Exact best pattern for a cell: choose own colour (0-7), then codes. */
static void exact_pattern(const struct Track *t, struct Cell *c)
{
    unsigned own, bo = 1; long best = -1;
    for (own = 0; own < 8; ++own) {
        unsigned char pat[8]; unsigned j; long e;
        memset(pat, 0, 8);
        for (j = 0; j < 32; ++j) {
            unsigned code, bc = 0; long bd = -1;
            unsigned col[4]; col[0] = t->colours[0]; col[1] = t->colours[1]; col[2] = t->colours[2]; col[3] = own;
            if (c->want[j] == 0xff) continue;
            for (code = c->deck[j] ? 2 : 0; code < 4; ++code) {
                long d = cdist(col[code], c->want[j]);
                if (bd < 0 || d < bd) { bd = d; bc = code; }
            }
            pat[j >> 2] |= (unsigned char)(bc << (6 - 2 * (j & 3)));
        }
        e = pattern_cost(t, c, pat, own);
        if (best < 0 || e < best) { best = e; bo = own; memcpy(c->pat, pat, 8); }
    }
    c->own = (unsigned char)bo;
}

/* ---- shared charset ---- */
struct Pat { unsigned char p[8]; unsigned long n; };
static struct Pat pats[300000];
static unsigned npats;
static unsigned char charset[TRACK_CHARS][8];
static int bycount(const void *a, const void *b)
{
    unsigned long x = ((const struct Pat *)a)->n, y = ((const struct Pat *)b)->n;
    return x < y ? 1 : x > y ? -1 : memcmp(((const struct Pat *)a)->p, ((const struct Pat *)b)->p, 8);
}
static void count_pattern(const unsigned char *p)
{
    /* linear probe hash */
    static unsigned table[1 << 20]; static int init;
    unsigned long h = 2166136261UL; unsigned i;
    if (!init) { memset(table, 0xff, sizeof table); init = 1; }
    for (i = 0; i < 8; ++i) { h ^= p[i]; h *= 16777619UL; }
    h &= (1 << 20) - 1;
    while (table[h] != 0xffffffffU && memcmp(pats[table[h]].p, p, 8)) h = (h + 1) & ((1 << 20) - 1);
    if (table[h] == 0xffffffffU) { table[h] = npats; memcpy(pats[npats].p, p, 8); pats[npats].n = 0; ++npats; }
    ++pats[table[h]].n;
}

static unsigned pat_dist(const unsigned char *a, const unsigned char *b)
{
    unsigned d = 0, i;
    for (i = 0; i < 8; ++i) {
        unsigned x = (unsigned)(a[i] ^ b[i]);
        d += ((x | (x >> 1)) & 0x55) ? (unsigned)__builtin_popcount((x | (x >> 1)) & 0x55) : 0;
    }
    return d;
}
static void select_charset(void)
{
    enum { POOL = 6000, CAND = 2500 };
    static unsigned char cur[POOL];   /* current best distance per pooled pattern */
    unsigned pool = npats < POOL ? npats : POOL, cand = npats < CAND ? npats : CAND, i, k, chosen = 0;
    static unsigned char used[CAND];
    unsigned long covered = 0, all = 0;
    for (i = 0; i < pool; ++i) { cur[i] = 32; all += pats[i].n; }
    memset(used, 0, sizeof used);
    while (chosen < TRACK_CHARS && chosen < cand) {
        unsigned long best_gain = 0; unsigned best = 0;
        for (k = 0; k < cand; ++k) {
            unsigned long gain = 0;
            if (used[k]) continue;
            for (i = 0; i < pool; ++i) {
                unsigned d = pat_dist(pats[k].p, pats[i].p);
                if (d < cur[i]) gain += (unsigned long)(cur[i] - d) * pats[i].n;
            }
            if (gain > best_gain) { best_gain = gain; best = k; }
        }
        if (!best_gain) break;
        used[best] = 1; memcpy(charset[chosen++], pats[best].p, 8);
        for (i = 0; i < pool; ++i) { unsigned d = pat_dist(pats[best].p, pats[i].p); if (d < cur[i]) cur[i] = (unsigned char)d; }
    }
    for (i = 0; i < pool; ++i) if (!cur[i]) covered += pats[i].n;
    printf("charset: %u chars, pool covers %lu of %lu cells exactly\n", chosen, covered, all);
}

/* ---- output helpers ---- */
static unsigned rle(const unsigned char *in, unsigned n, unsigned char *out)
{
    /* control byte: 0x00-0x7f = copy next n+1 bytes; 0x80-0xff = repeat next
     * byte (c-0x80)+2 times. */
    unsigned i = 0, o = 0;
    while (i < n) {
        unsigned run = 1;
        while (i + run < n && run < 129 && in[i + run] == in[i]) ++run;
        if (run >= 2) { out[o++] = (unsigned char)(0x80 + run - 2); out[o++] = in[i]; i += run; }
        else {
            unsigned start = i, len = 0;
            while (i < n && len < 128 && !(i + 1 < n && in[i + 1] == in[i])) { ++i; ++len; }
            if (!len) { ++i; len = 1; }
            out[o++] = (unsigned char)(len - 1);
            memcpy(out + o, in + start, len); o += len;
        }
    }
    return o;
}
static void put16(unsigned char *b, unsigned *o, unsigned v) { b[(*o)++] = (unsigned char)v; b[(*o)++] = (unsigned char)(v >> 8); }

static void preview(const struct Track *t, const char *dir)
{
    static unsigned char rgba[640 * 190 * 4]; Image im; char path[2048]; unsigned x, y;
    for (y = 0; y < 190; ++y) for (x = 0; x < 320; ++x) {
        const unsigned char *c = pal6 + 3 * t->scene[y * 320 + x]; unsigned char *p = rgba + 4 * (y * 640 + x);
        const struct Cell *cell = &t->cells[(y >> 3) * 40 + (x >> 3)];
        unsigned code = (charset[cell->chr][y & 7] >> (6 - 2 * ((x & 7) >> 1))) & 3;
        unsigned col = code == 3 ? cell->own : t->colours[code];
        unsigned char *q = rgba + 4 * (y * 640 + 320 + x);
        p[0] = (unsigned char)(c[0] * 255 / 63); p[1] = (unsigned char)(c[1] * 255 / 63); p[2] = (unsigned char)(c[2] * 255 / 63); p[3] = 255;
        q[0] = (unsigned char)c64rgb[col][0]; q[1] = (unsigned char)c64rgb[col][1]; q[2] = (unsigned char)c64rgb[col][2]; q[3] = 255;
    }
    im.data = rgba; im.width = 640; im.height = 190; im.mipmaps = 1; im.format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    im = ImageCopy(im); ImageResizeNN(&im, 1280, 380);
    sprintf(path, "%s/%s.png", dir, t->name); ExportImage(im, path); UnloadImage(im);
}

/* C64 track file (".trk", written as a USR file on disk). Little-endian.
 *   0  'S','6',version(1)
 *   3  colours $D021,$D022,$D023
 *   6  npairs, then npairs x (info0, info1)
 *   .. start x(2), start y(2), heading (0-255, 0 = east, clockwise), layer
 *   .. ncheck, ncheck x (x1(2) y1 x2(2) y2)
 *   .. nzones, nzones x (x1(2) y1 x2(2) y2 tx(2) ty)
 *   .. nalt,   nalt x (x(2) y)
 *   .. RLE stream (see rle()) of: map[3840], screen[960], colour[960]
 */
static unsigned write_track(const struct Track *t, const char *dir)
{
    static unsigned char out[16384], raw[3840 + 960 + 960];
    unsigned o = 0, i; char path[2048]; FILE *f;
    const struct SlicksTrackNavigation *n = &t->nav;
    out[o++] = 'S'; out[o++] = '6'; out[o++] = 1;
    for (i = 0; i < 3; ++i) out[o++] = t->colours[i];
    out[o++] = (unsigned char)t->npairs;
    for (i = 0; i < t->npairs; ++i) { out[o++] = info0(t->pair_m[i]); out[o++] = info1(t->pair_m[i], t->pair_s[i]); }
    put16(out, &o, n->start_x); put16(out, &o, n->start_y);
    out[o++] = (unsigned char)((n->start_heading * 256U + 80) / 160U);
    out[o++] = n->start_style;
    out[o++] = (unsigned char)n->checkpoint_count;
    for (i = 0; i < n->checkpoint_count; ++i) {
        put16(out, &o, n->checkpoints[i].x[0]); out[o++] = n->checkpoints[i].y[0];
        put16(out, &o, n->checkpoints[i].x[1]); out[o++] = n->checkpoints[i].y[1];
    }
    out[o++] = (unsigned char)n->zone_count;
    for (i = 0; i < n->zone_count; ++i) {
        put16(out, &o, n->zones[i].x[0]); out[o++] = (unsigned char)n->zones[i].y[0];
        put16(out, &o, n->zones[i].x[1]); out[o++] = (unsigned char)n->zones[i].y[1];
        put16(out, &o, n->zones[i].x[2]); out[o++] = (unsigned char)n->zones[i].y[2];
    }
    out[o++] = (unsigned char)(n->alternate_count > 0 ? n->alternate_count - 1 : 0);
    for (i = 1; i < n->alternate_count; ++i) { put16(out, &o, (unsigned)n->alternate[i].x); out[o++] = (unsigned char)n->alternate[i].y; }
    memcpy(raw, t->map, 3840);
    for (i = 0; i < 960; ++i) { raw[3840 + i] = t->cells[i].chr; raw[3840 + 960 + i] = (unsigned char)(8 | t->cells[i].own); }
    o += rle(raw, sizeof raw, out + o);
    sprintf(path, "%s/%s", dir, t->name);
    { char *dot = strrchr(path, '.'); if (dot) strcpy(dot, ".trk"); }
    f = fopen(path, "wb"); if (!f) return 0;
    fwrite(out, 1, o, f); fclose(f);
    return o;
}

/* Car sprites: vehicle 0, rotated to 32 headings (0 = east, clockwise),
 * centred in 24x21 hi-res sprites. PRG with load address $C400. */
static int write_sprites(struct SlicksResourceArchive *a, const char *dir)
{
    static unsigned char buf[65536], out[2 + 33 * 64], pix[SLICKS_CAR_PIXEL_MAX];   /* 32 car headings + bullet */
    const struct SlicksCarSprite *s; long n; unsigned h, x, y; char path[2048]; FILE *f;
    memset(&race, 0, sizeof race);
    n = slicks_resource_archive_load(a, "auto00.000", buf, sizeof buf);
    if (n <= 0 || slicks_race_add_car_sprite(&race, 0, 0, buf, (unsigned long)n)) return -1;
    s = &race.sprites[0][0];
    memcpy(pix, s->pixels, (unsigned)s->width * s->height);
    {
        /* The original 8x6 car is the same front and back, which makes its
         * direction hard to read at C64 size. Shorten the front wheels:
         * in the front half (east = right in the base image), every
         * wheel row keeps only the first pixel of each run. Full rows
         * (the body) stay. */
        unsigned w = s->width, hgt = s->height, front = w / 2, full;
        if (w >= hgt)
            for (y = 0; y < hgt; ++y) {
                for (full = 1, x = 0; x < w; ++x) if (!pix[y * w + x]) full = 0;
                if (full) continue;
                for (x = w - 1; x > front; --x)
                    if (pix[y * w + x] && pix[y * w + x - 1]) pix[y * w + x] = 0;
            }
    }
    printf("car sprite %ux%u (direction 0, front wheels shortened):\n", s->width, s->height);
    for (y = 0; y < s->height; ++y) { for (x = 0; x < s->width; ++x) putchar(pix[y * s->width + x] ? '#' : '.'); putchar('\n'); }
    out[0] = 0x00; out[1] = 0xc4;
    for (h = 0; h < 32; ++h) {
        /* The base image faces east when wider than tall. */
        double ang = h * 3.14159265358979 * 2 / 32, ca = cos(ang), sa = sin(ang);
        int east = s->width >= s->height;
        unsigned char *spr = out + 2 + h * 64;
        memset(spr, 0, 64);
        for (y = 0; y < 21; ++y) for (x = 0; x < 24; ++x) {
            /* 4 samples per sprite pixel, set when at least 2 hit the car.
             * The car's centre is the sprite point (12, 10), a pixel corner,
             * so quarter turns map pixel centres exactly. */
            unsigned hits = 0, k;
            for (k = 0; k < 4; ++k) {
                double dx = x + 0.25 + 0.5 * (k & 1) - 12.0, dy = y + 0.25 + 0.5 * (k >> 1) - 10.0, u, v;
                int sx, sy;
                /* rotate back by the heading (clockwise screen angles) */
                u = dx * ca + dy * sa; v = -dx * sa + dy * ca;
                if (!east) { double tmp = u; u = v; v = -tmp; }
                sx = (int)floor(u + s->width / 2.0); sy = (int)floor(v + s->height / 2.0);
                if (sx >= 0 && sy >= 0 && sx < s->width && sy < s->height && pix[sy * s->width + sx]) ++hits;
            }
            if (hits >= 2) spr[y * 3 + (x >> 3)] |= (unsigned char)(0x80 >> (x & 7));
        }
    }
    for (h = 0; h < 32; h += 4) {        /* every 45 degrees, for review */
        const unsigned char *spr = out + 2 + h * 64;
        printf("heading %u:\n", h);
        for (y = 4; y < 17; ++y) {
            for (x = 4; x < 20; ++x) putchar(spr[y * 3 + (x >> 3)] & (0x80 >> (x & 7)) ? '#' : '.');
            putchar('\n');
        }
    }
    {
        /* Sprite 32 ($CC00): a bullet, a 2x2 dot at the same centre (11, 10)
         * as the cars, so the game positions it like a car. */
        unsigned char *spr = out + 2 + 32 * 64;
        memset(spr, 0, 64);
        spr[9 * 3 + 1] = spr[10 * 3 + 1] = 0x18;
    }
    sprintf(path, "%s/sprites.prg", dir);
    f = fopen(path, "wb"); if (!f) return -1;
    fwrite(out, 1, sizeof out, f); fclose(f);
    return 0;
}

int main(int argc, char **argv)
{
    struct SlicksResourceArchive archive; char path[2048];
    long dat_size, masks_size; int i, first = 3; const char *pdir = 0;
    FILE *report;
    if (argc < 4) { fprintf(stderr, "usage: %s <linux data dir> <out dir> [-p previews] TRACK.SS...\n", argv[0]); return 2; }
    if (!strcmp(argv[3], "-p") && argc > 5) { pdir = argv[4]; first = 5; }
    SetTraceLogLevel(LOG_WARNING);
    sprintf(path, "%s/SLICKS.000", argv[1]);
    if (slicks_resource_archive_open(&archive, path)) { fprintf(stderr, "cannot open %s\n", path); return 1; }
    if (slicks_resource_archive_load(&archive, "peli.@p", pal6, 768) != 768) return 1;
    masks_size = slicks_resource_archive_load(&archive, "masks", masks, sizeof masks);
    dat_size = load_file(argv[1], 0, "SLICKS.DAT", dat, sizeof dat);
    if (masks_size <= 0 || dat_size <= 0) { fprintf(stderr, "missing SLICKS.DAT or masks\n"); return 1; }

    /* Pass 1: build tracks, exact patterns, pattern statistics. */
    for (i = first; i < argc && ntracks < MAX_TRACKS; ++i) {
        struct Track *t = &tracks[ntracks]; unsigned k; int r = build(t, argv[1], argv[i], dat_size, masks_size);
        if (r) { fprintf(stderr, "%s: failed (%d)\n", argv[i], r); continue; }
        for (k = 0; k < 960; ++k) { exact_pattern(t, &t->cells[k]); count_pattern(t->cells[k].pat); }
        ++ntracks;
    }
    /* Shared charset: greedy selection. Each round adds the candidate that
     * most lowers the frequency-weighted number of mismatched multicolour
     * pixels over the most common patterns. */
    qsort(pats, npats, sizeof *pats, bycount);
    select_charset();
    /* Pass 2: every cell takes its best shared character and own colour. */
    for (i = 0; i < ntracks; ++i) {
        struct Track *t = &tracks[i]; unsigned k;
        for (k = 0; k < 960; ++k) {
            struct Cell *c = &t->cells[k]; unsigned j, own, bc = 0, bown = c->own; long best = -1;
            for (j = 0; j < TRACK_CHARS && j < npats; ++j)
                for (own = 0; own < 8; ++own) {
                    long e = pattern_cost(t, c, charset[j], own);
                    if (best < 0 || e < best) { best = e; bc = j; bown = own; }
                }
            c->chr = (unsigned char)bc; c->own = (unsigned char)bown;
            t->exact += !memcmp(charset[bc], c->pat, 8); ++t->cells_total;
        }
    }
    /* Output. */
    sprintf(path, "%s/report.txt", argv[2]);
    report = fopen(path, "w");
    {
        unsigned long total = 0; long exact = 0, cells = 0;
        for (i = 0; i < ntracks; ++i) {
            unsigned size = write_track(&tracks[i], argv[2]);
            total += size; exact += tracks[i].exact; cells += tracks[i].cells_total;
            if (report) fprintf(report, "%-12s %5u bytes %3u blocks pairs %2u exact %5.1f%% colours %u %u %u\n",
                tracks[i].name, size, (size + 253) / 254, tracks[i].npairs,
                100.0 * tracks[i].exact / tracks[i].cells_total,
                tracks[i].colours[0], tracks[i].colours[1], tracks[i].colours[2]);
            if (pdir) preview(&tracks[i], pdir);
        }
        printf("%d tracks, %lu bytes, patterns %u, exact cells %.1f%%\n", ntracks, total, npats, 100.0 * exact / cells);
        if (report) fprintf(report, "TOTAL %d tracks %lu bytes unique patterns %u exact %.1f%%\n", ntracks, total, npats, 100.0 * exact / cells);
    }
    if (report) fclose(report);
    {   /* charset PRG at $E000: 192 track chars (font chars are copied from ROM at boot) */
        FILE *f; unsigned char hdr[2] = {0x00, 0xe0};
        sprintf(path, "%s/chars.prg", argv[2]); f = fopen(path, "wb");
        if (f) { fwrite(hdr, 1, 2, f); fwrite(charset, 1, sizeof charset, f); fclose(f); }
    }
    if (write_sprites(&archive, argv[2])) { fprintf(stderr, "car sprite failed\n"); return 1; }
    return 0;
}
