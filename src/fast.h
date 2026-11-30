/* Assembly helpers (fast.s). */
#ifndef SLIDE64_FAST_H
#define SLIDE64_FAST_H
#ifdef HOST_TEST
/* PC test build: plain C. */
extern int mula;
extern signed char mulb;
#define smul() (mula * mulb)
extern int fr_v;
extern unsigned char fr_k;
#define mulfrac() ((int)(((long)fr_v * fr_k) >> 8))
#else
extern int mula;            /* |mula| <= 255 */
extern signed char mulb;
int smul(void);             /* mula * mulb */
extern int fr_v;
extern unsigned char fr_k;
int mulfrac(void);          /* (fr_v * fr_k) >> 8, fr_v signed */
extern volatile unsigned char frame_count;   /* PAL frames, counted by the raster IRQ */
void irq_install(void);
void irq_remove(void);
#endif
#endif
