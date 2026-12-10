#include "drivers/sound/sound.h"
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
 * @param s  its state, all zero
 */
void sound_add(sound_state_t *s) {
    synth_reset(&s->synth);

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
 * Adds music to a track, behind what is waiting on it. Returns at once.
 * Without sound hardware it is thrown away.
 *
 * @param track   the track, from 0
 * @param events  the MIDI messages
 * @param count   how many
 * @return        how many were taken: fewer if the track is full; or
 *                KERNAL_ERR_BAD_ARGUMENT if there is no such track
 */
int64_t sound_play(uint32_t track, const kernal_midi_t *events, uint64_t count) {
    if (track >= KERNAL_TRACKS) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    if (!hardware) {
        return (int64_t)count;
    }

    uint64_t flags = cpu_irq_save();
    uint32_t taken = tracks_add(&state->tracks, track, events, count);
    cpu_irq_restore(flags);
    return taken;
}

/**
 * How much music is waiting on a track.
 *
 * @param track  the track, from 0
 * @return       how many MIDI messages, 0 once it has ended; or
 *               KERNAL_ERR_BAD_ARGUMENT if there is no such track
 */
int64_t sound_playing(uint32_t track) {
    return track < KERNAL_TRACKS ? state->tracks.track[track].count : KERNAL_ERR_BAD_ARGUMENT;
}

/**
 * Ends all the running task plays, and gives its channels their first
 * instruments back.
 */
void sound_silence(void) {
    uint64_t flags = cpu_irq_save();
    state->frames  = 0;
    tracks_clear(&state->tracks);
    synth_reset(&state->synth);
    cpu_irq_restore(flags);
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
    int32_t  v     = synth_sine(s->phase) * VOLUME / 32768 * level / FADE;

    s->played++;
    s->phase += s->step;
    return v;
}

/**
 * Writes one block of frames, of all tasks' sound together.
 *
 * @param frame  where it starts, in the hardware's buffer
 */
static void mix_block(uint32_t frame) {
    int32_t sum[SYNTH_BLOCK * 2];
    memset(sum, 0, sizeof sum);
    for (sound_state_t *s = states; s; s = s->next) {
        tracks_run(&s->tracks, &s->synth);
        synth_render(&s->synth, sum);
        for (uint32_t i = 0; i < SYNTH_BLOCK; i++) {
            int32_t v = next_sample(s);
            sum[i * 2] += v;
            sum[i * 2 + 1] += v;
        }
    }

    /* Too loud together: as loud as there is. */
    for (uint32_t i = 0; i < SYNTH_BLOCK * 2; i++) {
        int32_t  v  = sum[i] > 32767 ? 32767 : sum[i] < -32768 ? -32768 : sum[i];
        uint32_t at = (frame + i / 2) % hardware->frames;

        hardware->buffer[at * 2 + i % 2] = (int16_t)v;
    }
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

    for (; ready + SYNTH_BLOCK <= AHEAD; ready += SYNTH_BLOCK) {
        mix_block((at + ready) % hardware->frames);
    }
}
