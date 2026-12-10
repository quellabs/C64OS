#include "drivers/sound.h"
#include "arch/x86_64/cpu.h"
#include "lib/lib.h"

/* How far ahead of the hardware sound is written: 64 ms. It may fall behind
 * that long, when interrupts are off, without a gap. */
#define AHEAD 3072

#define VOLUME 8000 /* a tone's loudest sample, of 32767: room for a few at once */
#define FADE   240  /* frames a tone takes to come up and go, so it does not click: 5 ms */

static sound_t       *hardware; /* NULL: none */
static sound_state_t *states;   /* every task's */
static sound_state_t *state;    /* the running task's (sound_use) */

/**
 * Adds a task's sound to what is heard, for good.
 *
 * @param s  its state
 */
void sound_add(sound_state_t *s) {
    uint64_t flags = cpu_irq_save();
    s->next        = states;
    states         = s;
    cpu_irq_restore(flags);
}

/**
 * Makes a task's sound the one sound_tone works on.
 *
 * @param s  its state; kept in use until the next call
 */
void sound_use(sound_state_t *s) {
    state = s;
}

/**
 * Plays a plain tone, in place of the one the task plays, if any. Returns
 * at once.
 *
 * @param hz  its pitch, SOUND_MIN_HZ to SOUND_MAX_HZ
 * @param ms  how long; 0: no tone, whatever the pitch
 * @return    false for a pitch there is not
 */
bool sound_tone(uint32_t hz, uint32_t ms) {
    if (ms != 0 && (hz < SOUND_MIN_HZ || hz > SOUND_MAX_HZ)) {
        return false;
    }

    uint64_t flags = cpu_irq_save();
    state->phase   = 0;
    state->step    = (uint32_t)(((uint64_t)hz << 32) / KXT_SOUND_HZ);
    state->frames  = (uint64_t)ms * (KXT_SOUND_HZ / 1000);
    state->played  = 0;
    cpu_irq_restore(flags);
    return true;
}

/**
 * Takes sound hardware into use.
 *
 * @param device  the device
 * @param card    the hardware; its extension keeps it alive for good
 * @return        false if there is some already, or its buffer is too small
 */
bool sound_card_add(device_t *device, sound_t *card) {
    if (hardware || card->frames < 2 * AHEAD) {
        return false;
    }
    card->device = device;
    hardware     = card;
    return true;
}

/**
 * Silences the hardware for good, when the system stops: it would go on
 * playing what is in its buffer.
 */
void sound_off(void) {
    if (hardware) {
        memset(hardware->buffer, 0, (size_t)hardware->frames * 2 * sizeof(int16_t));
        hardware = NULL;
    }
}

/**
 * A sine wave, nearly: two parabolas, which sound as soft.
 *
 * @param phase  where in the wave: 2^32 is all of it
 * @return       its height there, -VOLUME to VOLUME
 */
static int32_t wave(uint32_t phase) {
    int32_t x    = (int32_t)(phase >> 16) - 32768; /* -32768 to 32767 */
    int32_t size = x < 0 ? -x : x;
    return -(x * (32768 - size) / 32768) * VOLUME / 8192;
}

/**
 * The next sample of a task's tone.
 *
 * @param s  its state
 * @return   the sample; 0 if it plays nothing
 */
static int32_t next_sample(sound_state_t *s) {
    if (s->played >= s->frames) {
        return 0;
    }

    /* Quieter near either end. */
    uint64_t left  = s->frames - s->played;
    uint64_t edge  = s->played < left ? s->played : left;
    int32_t  level = edge < FADE ? (int32_t)edge : FADE;
    int32_t  v     = wave(s->phase) * level / FADE;

    s->played++;
    s->phase += s->step;
    return v;
}

/**
 * Writes one frame, both its samples, of all tasks' sound together.
 *
 * @param frame  which, in the hardware's buffer
 */
static void mix_frame(uint32_t frame) {
    int32_t sum = 0;
    for (sound_state_t *s = states; s; s = s->next) {
        sum += next_sample(s);
    }

    /* Too loud together: as loud as there is. */
    sum                             = sum > 32767 ? 32767 : sum < -32768 ? -32768 : sum;
    hardware->buffer[frame * 2]     = (int16_t)sum;
    hardware->buffer[frame * 2 + 1] = (int16_t)sum;
}

/**
 * Writes the sound that comes next into the hardware's buffer, up to AHEAD
 * of where it plays. Runs on every timer tick, in the interrupt handler,
 * with interrupts off.
 */
void sound_tick(void) {
    static uint32_t last;  /* where it played at the tick before */
    static uint32_t ready; /* frames written ahead of that */
    if (!hardware) {
        return;
    }

    /* What it played since is no longer ahead. If it was more than there
     * was, there has been a gap: go on from here. */
    uint32_t at     = hardware->position() % hardware->frames;
    uint32_t played = (at + hardware->frames - last) % hardware->frames;
    last            = at;
    ready           = played < ready ? ready - played : 0;

    for (; ready < AHEAD; ready++) {
        mix_frame((at + ready) % hardware->frames);
    }
}
