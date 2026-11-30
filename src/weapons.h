/* Weapons: machine gun and mine (C64PORTPLAN.md §9). */
#ifndef SLIDE64_WEAPONS_H
#define SLIDE64_WEAPONS_H

#include "car.h"

#define START_BULLETS 60
#define START_MINES   4

extern unsigned char car_bullets[CAR_COUNT], car_mines[CAR_COUNT];

/* New race: load-outs (zero with weapons off), no bullets or mines. */
void weapons_start(unsigned char enabled, unsigned char cars);
/* Car i's trigger this step: fire = gun, down + fire = mine. dt = frames
 * since the car's last call (2 for every car at the 25 Hz race step). */
void weapons_trigger(unsigned char i, unsigned char joy, unsigned char dt);
/* Once per race step (two frames): move bullets, hit cars and walls, arm
 * and fire mines. hits = the VIC sprite collision bits ($D01E). */
void weapons_update(unsigned char hits);
/* Bullet sprites (4-7) for this frame; returns their enable bits. */
unsigned char weapons_sprites(void);
/* Race over: put back the screen cells under mines. */
void weapons_clear(void);

#endif
