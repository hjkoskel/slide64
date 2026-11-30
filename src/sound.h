/* SID sound (sound.s), played from the race's raster interrupt. */
#ifndef SLIDE64_SOUND_H
#define SLIDE64_SOUND_H

enum {
    SFX_GUN = 1, SFX_MINE, SFX_COUNT, SFX_GO, SFX_LAP, SFX_CRASH, SFX_BLAST, SFX_FINISH
};

/* Cars whose own events are heard (bit per car: the human players). */
extern unsigned char sound_listeners;

#ifdef HOST_TEST
#define sound_effect(id) ((void)0)
#define sound_car_effect(car, id) ((void)0)
#else
extern unsigned snd_engine[2];          /* SID frequencies of the two engine voices */
extern volatile unsigned char snd_request;
void sound_start(void);
void sound_stop(void);
/* Request an effect (the player keeps the higher-priority one). */
#define sound_effect(id) (snd_request = (id))
/* An effect caused by car `car`: heard only for listening cars. */
#define sound_car_effect(car, id) do { if (sound_listeners & (1 << (car))) snd_request = (id); } while (0)
#endif

#endif
