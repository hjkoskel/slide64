/* C64 hardware registers and the slide64 memory map (see C64PORTPLAN.md §3). */
#ifndef SLIDE64_HW_H
#define SLIDE64_HW_H

#ifdef HOST_TEST
/* PC test build (tests/host_race.c): I/O goes to a fake 64 KB array. */
extern unsigned char fake_io[65536];
#define POKE(a, v) (fake_io[(unsigned short)(a)] = (unsigned char)(v))
#define PEEK(a) (fake_io[(unsigned short)(a)])
#else
#define POKE(a, v) (*(volatile unsigned char *)(a) = (unsigned char)(v))
#define PEEK(a) (*(volatile unsigned char *)(a))
#endif

/* VIC-II */
#define VIC_SPR_X(n)    (0xd000 + 2 * (n))
#define VIC_SPR_Y(n)    (0xd001 + 2 * (n))
#define VIC_SPR_HI_X    0xd010
#define VIC_CTRL1       0xd011
#define VIC_RASTER      0xd012
#define VIC_SPR_ENA     0xd015
#define VIC_CTRL2       0xd016
#define VIC_SPR_EXP_Y   0xd017
#define VIC_ADDR        0xd018
#define VIC_SPR_PRIO    0xd01b
#define VIC_SPR_MCOLOR  0xd01c
#define VIC_SPR_EXP_X   0xd01d
#define VIC_SPR_COLL    0xd01e
#define VIC_BORDER      0xd020
#define VIC_BG0         0xd021
#define VIC_BG1         0xd022
#define VIC_BG2         0xd023
#define VIC_SPR_COLOR(n) (0xd027 + (n))

/* CIA */
#define CIA1_PRA        0xdc00   /* joystick port 2, keyboard columns */
#define CIA1_PRB        0xdc01   /* joystick port 1, keyboard rows */
#define CIA2_PRA        0xdd00   /* VIC bank (bits 0-1, inverted) */

/* Memory map: VIC bank 3 ($C000-$FFFF).
 * All fixed-address pointers are volatile. cc65 2.18's optimizer can
 * otherwise keep such a pointer in ptr1 across a branch that did not load it,
 * and store through a stale ptr1 (seen with TEST_RESULT[1] writing into the
 * cars array). volatile makes it emit direct absolute stores. */
#ifdef HOST_TEST
#define SCREEN          (fake_io + 0xc000)
#define SPRITE_PTRS     (fake_io + 0xc3f8)
#else
#define SCREEN          ((volatile unsigned char *)0xc000)
#define SPRITE_PTRS     ((volatile unsigned char *)0xc3f8)
#endif
#define SPRITE_BASE     16       /* $C400 / 64: car headings 0..31 */
#ifdef HOST_TEST
#define COLOUR_RAM      (fake_io + 0xd800)
#else
#define COLOUR_RAM      ((volatile unsigned char *)0xd800)
#endif
#define CHARSET         ((volatile unsigned char *)0xe000)   /* RAM under the Kernal */
#define FONT_FIRST      192      /* chars 192..255: font copied from ROM */

/* Joystick bits (active low in hardware; read_joy() returns active high). */
#define PAD_UP    1
#define PAD_DOWN  2
#define PAD_LEFT  4
#define PAD_RIGHT 8
#define PAD_FIRE  16

#endif
