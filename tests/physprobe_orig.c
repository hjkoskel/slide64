/* Physics probe of the ORIGINAL race engine (the Linux port's race_runtime.c),
 * derived from linux/tests/race_replay.c: one human car (vehicle 0) on an
 * open field (collision maps cleared), driven through the same script as
 * tests/physcompare.c. Prints one line per 1/50 s. Used by
 * tools/physcompare.py (make physcompare). */
/* Deterministic headless race replay: regression oracle for the race core.
 *
 * Runs all-AI races on a set of tracks with a fixed simulation clock (no
 * raylib, no wall time) and prints FNV-1a hashes of the chunky screen and the
 * car state at fixed step intervals. The output depends only on the game data
 * and the race code, so two builds of the race core can be compared by
 * diffing their output.
 *
 * Usage: race_replay <data dir> <steps> <track.SS>...
 */
#include "game/race_runtime.h"
#include "game/track_scene.h"
#include "game/race_timing.h"
#include "platform/raylib/archive.h"
#include "platform/raylib/storage.h"

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned char g_logical[0x40000];
static unsigned char g_chunky[320 * 200];
static unsigned char g_arena[16UL * 1024UL * 1024UL];
static unsigned char g_dat[65536];
static unsigned char g_track[16384];
static unsigned char g_palette[768];
static unsigned char g_buffer[16000];
static struct SlicksTrackNavigation g_navigation;
static struct SlicksRaceRuntime g_race;
static unsigned long fnv(unsigned long h, const unsigned char *p, unsigned long n)
{
    unsigned long i;
    for (i = 0; i < n; ++i) {
        h ^= p[i];
        h = (h * 16777619UL) & 0xffffffffUL;
    }
    return h;
}

static long read_file(const char *dir, const char *sub, const char *name,
                      unsigned char *buffer, unsigned long capacity)
{
    char path[1024];
    FILE *file;
    long n;
    if (slicks_path_join(path, sizeof path, dir, sub, name))
        return -1;
    file = fopen(path, "rb");
    if (!file)
        return -1;
    n = (long)fread(buffer, 1, capacity, file);
    fclose(file);
    return n;
}

static int load(struct SlicksResourceArchive *archive, const char *name,
                unsigned char *buffer, unsigned long capacity, long *size)
{
    *size = slicks_resource_archive_load(archive, name, buffer, capacity);
    return *size > 0 ? 0 : -1;
}

static int load_assets(struct SlicksRaceRuntime *race,
                       struct SlicksResourceArchive *archive)
{
    long n;
    unsigned car, direction, light;
    if (load(archive, SLICKS_RACE_FONT_NAME, g_buffer, sizeof g_buffer, &n) ||
        slicks_race_add_font(race, g_buffer, (unsigned long)n))
        return -1;
    if (load(archive, "alamenu.@I", g_buffer, sizeof g_buffer, &n) ||
        slicks_race_add_hud_background(race, g_buffer, (unsigned long)n))
        return -1;
    for (car = 0; car < SLICKS_VEHICLE_COUNT; ++car) {
        char prop[11];
        strcpy(prop, "auto00.omi");
        prop[5] = (char)('0' + car);
        if (load(archive, prop, g_buffer, sizeof g_buffer, &n) ||
            slicks_race_add_car_properties(race, car, g_buffer, (unsigned long)n))
            return -1;
        for (direction = 0; direction < SLICKS_CAR_BASE_DIRECTIONS; ++direction) {
            char name[11];
            strcpy(name, "auto00.000");
            name[5] = (char)('0' + car);
            name[9] = (char)('0' + direction);
            if (car == 9 && direction == 0)
                strcpy(name, "car9");
            if (load(archive, name, g_buffer, sizeof g_buffer, &n) ||
                slicks_race_add_car_sprite(race, car, direction, g_buffer,
                                           (unsigned long)n))
                return -1;
        }
    }
    for (light = 0; light < SLICKS_START_LIGHT_COUNT; ++light) {
        char name[10];
        strcpy(name, "lahto1.@I");
        name[5] = (char)('1' + light);
        if (load(archive, name, g_buffer, sizeof g_buffer, &n) ||
            slicks_race_add_start_light(race, light, g_buffer, (unsigned long)n))
            return -1;
    }
    return 0;
}

static int replay(const char *data_dir, struct SlicksResourceArchive *archive,
                  const char *track_name, unsigned long steps)
{
    struct SlicksRaceRuntime *race = &g_race;
    long dat_size, track_size, masks_size;
    signed char participation[4];
    unsigned long step;
    int i;

    dat_size = read_file(data_dir, 0, "SLICKS.DAT", g_dat, sizeof g_dat);
    track_size = read_file(data_dir, "TRACKS", track_name, g_track, sizeof g_track);
    if (dat_size <= 0 || track_size <= 0)
        return -1;

    memset(&g_navigation, 0, sizeof g_navigation);
    memset(race, 0, sizeof *race);
    memset(g_logical, 0, sizeof g_logical);
    memset(g_chunky, 0, sizeof g_chunky);
    slicks_race_initialize(race, &g_navigation);
    if (load_assets(race, archive))
        return -2;
    slicks_race_set_timer(race, slicks_speed_timer_argument(100));
    slicks_race_set_mode(race, 0, 0);
    slicks_race_set_service_options(race, 1, 1);
    participation[0] = -1; participation[1] = participation[2] = participation[3] = 0;   /* one human car */
    slicks_race_set_participation(race, participation);
    for (i = 0; i < 4; ++i)
        slicks_race_set_vehicle(race, (unsigned)i, (unsigned short)((i * 3) % SLICKS_VEHICLE_COUNT));
    if (slicks_race_set_track_info(race, "track", g_track, (unsigned long)track_size))
        return -3;
    slicks_race_set_status_palette(race, g_palette);
    if (slicks_build_track_visuals(g_logical, race->material_map, race->surface_map,
                                   g_dat, (unsigned long)dat_size, g_track,
                                   (unsigned long)track_size, g_arena, sizeof g_arena,
                                   &g_navigation, 1, 1) <= 0)
        return -4;
    masks_size = slicks_resource_archive_load(archive, "masks", g_dat, sizeof g_dat);
    if (masks_size <= 0 ||
        slicks_build_track_masks(race->material_map, race->surface_map, g_dat,
                                 (unsigned long)masks_size, g_track,
                                 (unsigned long)track_size, g_arena, sizeof g_arena,
                                 1, g_track[6 + 0x165 + 4], &g_navigation) < 0)
        return -5;
    race->navigation = g_navigation;
    /* No raster clock: the core integrates a fixed nominal 50 Hz update. */
    race->raster_clock = 0;
    if (slicks_race_start(race, g_logical, g_chunky))
        return -6;
    slicks_race_set_laps(race, 3);
    {
        /* Open field: plain road everywhere, no walls. */
        memset(race->material_map, 0, sizeof race->material_map);
        memset(race->surface_map, 0, sizeof race->surface_map);
        /* wait for the start lights */
        for (step = 0; step < 400 && !(race->cars[0].speed_fixed || 0); ++step) {
            race->driver_controls[0] = 0; race->controls = 0;
            slicks_race_step(race, g_logical);
        }
        {
            const struct SlicksRaceCar *c = &race->cars[0];
            printf("const coef %d %d %d %d %d %d %d bias %d pscale %d maxspeed %d steerscale %d steerprop %d damage %d %d %d %d\n",
                c->drive_coefficients[0], c->drive_coefficients[1], c->drive_coefficients[2], c->drive_coefficients[3],
                c->drive_coefficients[4], c->drive_coefficients[5], c->drive_coefficients[6], c->drive_bias,
                c->position_scale, c->maximum_speed, c->steering_scale, c->steering_property,
                c->damage[0], c->damage[1], c->damage[2], c->damage[3]);
        }
        {
            const struct SlicksCarProperties *pr = &race->properties[0];
            int g;
            printf("props p4 %d p6 %d engine_sound %d collision_sound %d surfaces", pr->property_4, pr->property_6, pr->engine_sound, pr->collision_sound);
            for (g = 0; g < 5; ++g) printf(" [%d %d %d]", pr->surface[g][0], pr->surface[g][1], pr->surface[g][2]);
            printf("\n");
        }
        race->cars[0].x = 3000; race->cars[0].y = 4000; race->cars[0].heading = 0;
        race->cars[0].velocity_x = race->cars[0].velocity_y = 0; race->cars[0].speed_fixed = 0;
        {
            /* script: (steps, controls) */
            static const int script[][2] = {
                {80, 1}, {50, 1 | 8}, {30, 1}, {25, 8}, {50, 0}, {50, 1}, {50, 2}, {0, 0}
            };
            int k, n, t = 0;
            long px = race->cars[0].x, py = race->cars[0].y;
            for (k = 0; script[k][0]; ++k) for (n = 0; n < script[k][0]; ++n, ++t) {
                const struct SlicksRaceCar *c = &race->cars[0];
                race->driver_controls[0] = (unsigned char)script[k][1];
                race->controls = (unsigned char)script[k][1];
                slicks_race_step(race, g_logical);
                {
                    double dx = (c->x - px) / 100.0, dy = (c->y - py) / 100.0;
                    double head = c->heading * 360.0 / 19200.0;
                    double vdir = atan2(dy, dx) * 180.0 / 3.14159265;
                    double slip = vdir - head;
                    while (slip > 180) slip -= 360;
                    while (slip < -180) slip += 360;
                    { static unsigned long last; printf("ticks %lu ", (unsigned long)(race->game_clock_ticks - last)); last = race->game_clock_ticks; }
                printf("t %.2f ctl %d x %.1f y %.1f speed %.1f head %.1f vdir %.1f slip %.1f sfix %d\n",
                        t / 50.0, script[k][1], c->x / 100.0, c->y / 100.0, sqrt(dx * dx + dy * dy) * 50.0,
                        head, vdir, (dx * dx + dy * dy) > 0.0001 ? slip : 0.0, (int)c->speed_fixed);
                    px = c->x; py = c->y;
                }
            }
        }
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct SlicksResourceArchive archive;
    char path[1024];
    unsigned long steps;
    int i, failures = 0;
    if (argc < 4) {
        fprintf(stderr, "usage: %s <data dir> <steps> <track.SS>...\n", argv[0]);
        return 2;
    }
    steps = strtoul(argv[2], 0, 10);
    if (slicks_path_join(path, sizeof path, argv[1], 0, "SLICKS.000"))
        return 2;
    if (slicks_resource_archive_open(&archive, path)) {
        fprintf(stderr, "cannot open %s\n", path);
        return 1;
    }
    if (slicks_resource_archive_load(&archive, "peli.@p", g_palette, sizeof g_palette) != 768) {
        fprintf(stderr, "cannot load peli.@p\n");
        return 1;
    }
    for (i = 3; i < argc; ++i) {
        int r = replay(argv[1], &archive, argv[i], steps);
        if (r) {
            printf("%s FAILED %d\n", argv[i], r);
            ++failures;
        }
    }
    slicks_resource_archive_close(&archive);
    return failures ? 1 : 0;
}
