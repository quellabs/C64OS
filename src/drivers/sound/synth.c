#include "drivers/sound/synth.h"
#include "lib/lib.h"
#include "shared/kxt.h"

#define SINE_BITS 10
#define SINES     (1u << SINE_BITS) /* samples of one wave */

#define FULL  65535u /* an envelope at its loudest */
#define QUIET 64u    /* and where it is as good as over */

/* A note's loudest sample, of 32767, at full velocity and volume. */
#define PEAK 9000

/* MIDI's messages (the upper half of the status) and controllers. */
enum {
    NOTE_OFF   = 0x80,
    NOTE_ON    = 0x90,
    CONTROL    = 0xB0,
    PROGRAM    = 0xC0,
    PITCH_BEND = 0xE0,
};

enum {
    CONTROL_VOLUME     = 7,
    CONTROL_PAN        = 10,
    CONTROL_EXPRESSION = 11,
    CONTROL_PEDAL      = 64,
    CONTROL_SOUND_OFF  = 120,
    CONTROL_RESET      = 121,
    CONTROL_NOTES_OFF  = 123,
};

/* The pitch of notes 120 to 131, in waves of 2^32 a frame, at 48 kHz:
 * 440 Hz * 2^((n - 69) / 12). An octave lower is half of it. */
static const uint32_t steps[12] = { 749115498,  793660223,  840853716,  890853480,
                                    943826385,  999949222,  1059409297, 1122405052,
                                    1189146729, 1259857073, 1334772074, 1414141751 };

static int16_t sines[SINES];

/**
 * Fills the table of sines: each half wave by Bhaskara's approximation,
 * 16u / (5 - 4u) with u = x(1 - x), which is within 0.2% of it.
 */
static void fill_sines(void) {
    for (int32_t i = 0; i < (int32_t)SINES / 2; i++) {
        int64_t half         = SINES / 2;
        int64_t u            = i * (half - i);
        int64_t v            = 32767 * 16 * u / (5 * half * half - 4 * u);
        sines[i]             = (int16_t)v;
        sines[i + SINES / 2] = (int16_t)-v;
    }
}

/**
 * A sine wave.
 *
 * @param phase  where in the wave: 2^32 is all of it
 * @return       its height there, -32767 to 32767
 */
int32_t synth_sine(uint32_t phase) {
    return sines[phase >> (32 - SINE_BITS)];
}

/**
 * Sets a channel's controllers as they are at first.
 *
 * @param c  the channel
 */
static void reset_channel(synth_channel_t *c) {
    c->volume     = 100;
    c->expression = 127;
    c->pan        = 64;
    c->pedal      = false;
    c->bend       = 0;
}

/**
 * Sets the synthesizer up as it is at first: every channel a piano. What
 * sounds stops, quickly rather than at once, which would click.
 *
 * @param s  the synthesizer
 */
void synth_reset(synth_t *s) {
    if (sines[1] == 0) {
        fill_sines();
    }

    for (uint32_t i = 0; i < SYNTH_CHANNELS; i++) {
        reset_channel(&s->channels[i]);
        s->channels[i].program = 0;
    }
    for (uint32_t i = 0; i < SYNTH_VOICES; i++) {
        if (s->voices[i].loud.stage != STAGE_OFF) {
            s->voices[i].loud.stage = STAGE_CUT;
        }
    }
}

/* ---- Notes -------------------------------------------------------------- */

/**
 * How little a voice would be missed: another note may take its place.
 *
 * @param v  the voice
 * @return   the higher the less; a free one the most
 */
static uint32_t spare(const synth_voice_t *v) {
    if (v->loud.stage == STAGE_OFF) {
        return UINT32_MAX;
    }
    uint32_t age = v->age < 0x3FFFFFFF ? v->age : 0x3FFFFFFF;
    return v->loud.stage >= STAGE_RELEASE ? age + 0x40000000 : age;
}

/**
 * A voice for a new note: a free one, or else the one least missed.
 *
 * @param s  the synthesizer
 * @return   the voice
 */
static synth_voice_t *take_voice(synth_t *s) {
    synth_voice_t *best = &s->voices[0];
    for (uint32_t i = 1; i < SYNTH_VOICES; i++) {
        if (spare(&s->voices[i]) > spare(best)) {
            best = &s->voices[i];
        }
    }
    return best;
}

/**
 * Starts a note.
 *
 * @param s         the synthesizer
 * @param channel   its channel
 * @param note      which: 60 is middle C; on the drums' channel, which drum
 * @param velocity  how hard the key is struck, 1 to 127
 */
static void note_on(synth_t *s, uint8_t channel, uint8_t note, uint8_t velocity) {
    bool                 drum = channel == SYNTH_DRUMS;
    const synth_patch_t *patch =
        drum ? synth_drum(note) : synth_instrument(s->channels[channel].program);

    /* A hi-hat closing ends its open sound (keys 42, 44 and 46). */
    for (uint32_t i = 0; drum && (note == 42 || note == 44) && i < SYNTH_VOICES; i++) {
        synth_voice_t *v = &s->voices[i];
        if (v->loud.stage != STAGE_OFF && v->channel == channel && v->note == 46) {
            v->loud.stage = STAGE_CUT;
        }
    }

    synth_voice_t *v = take_voice(s);
    *v               = (synth_voice_t){
                      .patch    = patch,
                      .loud     = { STAGE_ATTACK, 0 },
                      .colour   = { STAGE_ATTACK, 0 },
                      .channel  = channel,
                      .note     = note,
                      .velocity = velocity,
                      .extra    = patch->drop ? 2 * 65536 : 0
    };
    v->step = patch->hz ? (uint32_t)(((uint64_t)patch->hz << 32) / KXT_SOUND_HZ)
                        : steps[note % 12] >> (10 - note / 12);
}

/**
 * Lets a voice's note die away.
 *
 * @param v  the voice
 */
static void release(synth_voice_t *v) {
    v->held = false;
    if (v->loud.stage < STAGE_RELEASE) {
        v->loud.stage = v->colour.stage = STAGE_RELEASE;
    }
}

/**
 * Ends a note: its key is let go. A drum is struck, so it does nothing.
 *
 * @param s        the synthesizer
 * @param channel  its channel
 * @param note     which
 */
static void note_off(synth_t *s, uint8_t channel, uint8_t note) {
    for (uint32_t i = 0; channel != SYNTH_DRUMS && i < SYNTH_VOICES; i++) {
        synth_voice_t *v       = &s->voices[i];
        bool           playing = v->loud.stage == STAGE_ATTACK || v->loud.stage == STAGE_DECAY;
        if (!playing || v->channel != channel || v->note != note) {
            continue;
        }
        if (s->channels[channel].pedal) {
            v->held = true;
        } else {
            release(v);
        }
    }
}

/**
 * Ends all of a channel's notes, or those the pedal holds.
 *
 * @param s        the synthesizer
 * @param channel  the channel
 * @param held     only those the pedal holds
 * @param cut      at once, rather than as if the keys were let go
 */
static void end_notes(synth_t *s, uint8_t channel, bool held, bool cut) {
    for (uint32_t i = 0; i < SYNTH_VOICES; i++) {
        synth_voice_t *v = &s->voices[i];
        if (v->loud.stage == STAGE_OFF || v->channel != channel || (held && !v->held)) {
            continue;
        }
        release(v);
        if (cut) {
            v->loud.stage = STAGE_CUT;
        }
    }
}

/**
 * Lets go of every key and pedal, on all channels.
 *
 * @param s  the synthesizer
 */
void synth_let_go(synth_t *s) {
    for (uint8_t i = 0; i < SYNTH_CHANNELS; i++) {
        s->channels[i].pedal = false;
        end_notes(s, i, false, false);
    }
}

/**
 * Sets one of a channel's controllers.
 *
 * @param s        the synthesizer
 * @param channel  the channel
 * @param which    CONTROL_*; any other does nothing
 * @param value    0 to 127
 */
static void control(synth_t *s, uint8_t channel, uint8_t which, uint8_t value) {
    synth_channel_t *c = &s->channels[channel];
    switch (which) {
    case CONTROL_VOLUME:
        c->volume = value;
        break;
    case CONTROL_PAN:
        c->pan = value;
        break;
    case CONTROL_EXPRESSION:
        c->expression = value;
        break;
    case CONTROL_PEDAL:
        c->pedal = value >= 64;
        if (!c->pedal) {
            end_notes(s, channel, true, false);
        }
        break;
    case CONTROL_RESET: /* all but volume and pan (MIDI's RP-015) */
        c->expression = 127;
        c->bend       = 0;
        c->pedal      = false;
        end_notes(s, channel, true, false);
        break;
    case CONTROL_SOUND_OFF:
    case CONTROL_NOTES_OFF:
        end_notes(s, channel, false, which == CONTROL_SOUND_OFF);
        break;
    default:
        break;
    }
}

/**
 * Takes a MIDI message. One the synthesizer does not know does nothing.
 *
 * @param s       the synthesizer
 * @param status  the message and its channel
 * @param data1   its first value
 * @param data2   its second, for the messages that have two
 */
void synth_message(synth_t *s, uint8_t status, uint8_t data1, uint8_t data2) {
    uint8_t channel = status & 0x0F;
    data1 &= 0x7F;
    data2 &= 0x7F;

    switch (status & 0xF0) {
    case NOTE_ON:
        if (data2 > 0) {
            note_on(s, channel, data1, data2);
            break;
        }
        note_off(s, channel, data1); /* velocity 0 is note off */
        break;
    case NOTE_OFF:
        note_off(s, channel, data1);
        break;
    case CONTROL:
        control(s, channel, data1, data2);
        break;
    case PROGRAM:
        s->channels[channel].program = data1;
        break;
    case PITCH_BEND:
        s->channels[channel].bend = (data2 << 7 | data1) - 8192;
        break;
    default:
        break;
    }
}

/* ---- Sound -------------------------------------------------------------- */

/**
 * Lets a level sink towards another for one block.
 *
 * @param level  the level
 * @param to     where to, below it
 * @param ms     after how long it is down to 37% of the way
 * @return       the new level
 */
static uint32_t sink(uint32_t level, uint32_t to, uint32_t ms) {
    /* A block is 2/3 of a ms: what is left of it is 1 - (2/3) / ms. */
    uint32_t keep = ms > 1 ? 65536 - 43690 / ms : 21846;
    return level <= to ? level : to + (uint32_t)((uint64_t)(level - to) * keep >> 16);
}

/**
 * Moves an envelope on by one block.
 *
 * @param e  the envelope
 * @param s  its shape
 */
static void move_on(synth_envelope_t *e, const synth_shape_t *s) {
    switch (e->stage) {
    case STAGE_ATTACK:
        e->level += s->attack > 1 ? FULL * 2 / 3 / s->attack : FULL;
        if (e->level >= FULL) {
            e->level = FULL;
            e->stage = STAGE_DECAY;
        }
        break;
    case STAGE_DECAY:
        e->level = sink(e->level, s->sustain * FULL / 255, s->decay);
        break;
    case STAGE_RELEASE:
        e->level = sink(e->level, 0, s->release);
        break;
    case STAGE_CUT:
        e->level = sink(e->level, 0, 4);
        break;
    default:
        break;
    }

    if (e->stage != STAGE_ATTACK && e->level < QUIET) {
        e->level = 0;
    }
}

/**
 * How far a voice's note goes on every frame, with its channel's pitch bend
 * or a drum's drop.
 *
 * @param s  the synthesizer
 * @param v  the voice
 * @return   the step
 */
static uint32_t pitch(const synth_t *s, synth_voice_t *v) {
    if (v->patch->hz) {
        v->extra = sink(v->extra, 0, 12);
        return v->step + (uint32_t)((uint64_t)v->step * v->extra >> 16);
    }

    /* Two semitones are a factor 2^(1/6), 1 + x + x^2/2 with x = 0.1155;
     * a bend of 8192 is all of that. */
    int64_t x = (int64_t)s->channels[v->channel].bend * 7571 / 8192;
    return (uint32_t)(v->step * (65536 + x + x * x / 131072) >> 16);
}

/**
 * How loud a voice should be now.
 *
 * @param c      its channel
 * @param v      the voice
 * @param left   receives how loud on the left: its highest sample
 * @param right  and on the right
 */
static void loudness(const synth_channel_t *c, const synth_voice_t *v, int32_t *left,
                     int32_t *right) {
    /* Velocity, volume and expression each count squared: how loud people
     * hear something does not go up as fast as the wave's height. */
    uint64_t k    = (uint64_t)v->velocity * c->volume * c->expression;
    uint64_t full = 127ULL * 127 * 127;
    uint64_t peak = k * k / full * PEAK / full;
    peak          = peak * v->patch->level / 255 * v->loud.level / FULL;

    /* From the middle to a side, the other side gets quieter. */
    uint64_t l = c->pan <= 64 ? 64 : 128u - c->pan;
    uint64_t r = c->pan >= 64 ? 64 : c->pan;
    *left      = (int32_t)(peak * l / 64);
    *right     = (int32_t)(peak * r / 64);
}

/**
 * The next sample of noise.
 *
 * @param v  the voice
 * @return   the sample, -32767 to 32767
 */
static int32_t next_noise(synth_voice_t *v) {
    static uint32_t bits = 1; /* Marsaglia's xorshift */
    bits ^= bits << 13;
    bits ^= bits >> 17;
    bits ^= bits << 5;

    /* High noise is how much each sample differs from the one before. */
    int32_t now  = (int32_t)(bits & 0xFFFF) - 32768;
    int32_t high = (now - v->noise) / 2;
    v->noise     = now;
    return v->patch->bright ? high : now;
}

/**
 * Adds a voice's next block of sound.
 *
 * @param s    the synthesizer
 * @param v    the voice
 * @param out  SYNTH_BLOCK frames, left and right, added to
 */
static void render_voice(const synth_t *s, synth_voice_t *v, int32_t *out) {
    const synth_patch_t *p = v->patch;
    move_on(&v->loud, &p->loud);
    move_on(&v->colour, &p->colour);

    /* The loudness goes evenly to the new one, so it does not crackle. */
    int32_t left, right;
    loudness(&s->channels[v->channel], v, &left, &right);
    int32_t left_step  = (left * 65536 - v->left) / SYNTH_BLOCK;
    int32_t right_step = (right * 65536 - v->right) / SYNTH_BLOCK;

    uint32_t step = pitch(s, v);
    /* Times the modulator's highest sample, 32767, a push of 131072 (a depth
     * of 64 at its fullest) is 2^32: a whole wave. */
    uint32_t push = p->depth * v->colour.level >> 5;
    for (uint32_t i = 0; i < SYNTH_BLOCK; i++) {
        uint32_t self = (uint32_t)(v->last * p->feedback) << 13;
        v->last       = synth_sine(v->modulator + self);
        int32_t wave  = synth_sine(v->carrier + (uint32_t)v->last * push);
        if (p->noise) {
            wave = (wave * (255 - p->noise) + next_noise(v) * p->noise) / 255;
        }
        v->carrier += step * p->carrier / 2;
        v->modulator += step * p->modulator / 2;

        v->left += left_step;
        v->right += right_step;
        out[i * 2] += wave * (v->left >> 16) / 32768;
        out[i * 2 + 1] += wave * (v->right >> 16) / 32768;
    }

    v->age++;
    if (v->loud.level == 0) {
        v->loud.stage = STAGE_OFF;
    }
}

/**
 * Adds the next block of sound.
 *
 * @param s    the synthesizer
 * @param out  SYNTH_BLOCK frames, left and right, added to
 */
void synth_render(synth_t *s, int32_t *out) {
    for (uint32_t i = 0; i < SYNTH_VOICES; i++) {
        if (s->voices[i].loud.stage != STAGE_OFF) {
            render_voice(s, &s->voices[i], out);
        }
    }
}
