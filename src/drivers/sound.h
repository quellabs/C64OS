/*
 * Sound: what the tasks play, mixed and given to the sound hardware, which
 * an extension drives (shared/kxt.h, sound_t). Every task is heard, whether
 * its screen is on the monitor or not. Without sound hardware all of this
 * works, unheard.
 *
 * For now a task plays one thing: a plain tone.
 */
#ifndef SIXTYFOUR_SOUND_H
#define SIXTYFOUR_SOUND_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/kxt.h"

/* The tones there are: what people hear, roughly, in Hz. */
#define SOUND_MIN_HZ 20
#define SOUND_MAX_HZ 20000

/* What a task plays. All zero: nothing. */
typedef struct sound_state {
    struct sound_state *next;   /* the next task's */
    uint32_t            phase;  /* where in the wave it is: 2^32 is all of it */
    uint32_t            step;   /* how far it goes on every frame */
    uint64_t            frames; /* how long the tone is, in frames */
    uint64_t            played; /* how much of it was */
} sound_state_t;

void sound_add(sound_state_t *s);
void sound_use(sound_state_t *s);
bool sound_tone(uint32_t hz, uint32_t ms);

bool sound_card_add(device_t *device, sound_t *card);
void sound_tick(void);
void sound_off(void);

#endif
