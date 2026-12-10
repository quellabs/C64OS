/*
 * The synthesizer: what plays the notes of General MIDI. It takes MIDI
 * messages (note on, note off, another instrument) and makes the sound.
 *
 * It is FM synthesis, as in the sound cards of the 1990s: a note is a sine
 * wave (the carrier) whose phase is pushed to and fro by another (the
 * modulator), which gives it overtones. How fast each goes, how far the
 * push is, and how both swell and die away makes the instrument (patches.c).
 * There is one sound for each of General MIDI's 16 families of eight
 * instruments, and a drum kit on channel 10.
 */
#ifndef SIXTYFOUR_SYNTH_H
#define SIXTYFOUR_SYNTH_H

#include <stdbool.h>
#include <stdint.h>

#define SYNTH_CHANNELS 16
#define SYNTH_DRUMS    9  /* the drums' channel: 10, counted from 0 */
#define SYNTH_VOICES   32 /* notes sounding at once */
#define SYNTH_BLOCK    32 /* frames made at a time */

/* How loud something gets in time: it swells for attack ms, then sinks to
 * the sustain level, and once the key is let go to nothing. Sinking, it is
 * down to 37% of the way after the time given, in ms. */
typedef struct {
    uint16_t attack, decay;
    uint8_t  sustain; /* 255: as loud as after the attack */
    uint16_t release;
} synth_shape_t;

/* An instrument, or one drum. */
typedef struct {
    uint8_t       carrier, modulator; /* their pitch, in halves of the note's */
    uint8_t       depth;              /* the push: 64 is a whole wave */
    uint8_t       feedback;           /* how far the modulator pushes itself */
    synth_shape_t loud;               /* the note's loudness */
    synth_shape_t colour;             /* the push's */
    uint8_t       level;              /* how loud it is at all, of 255 */
    uint8_t       noise;              /* how much of it is noise, of 255 */
    bool          bright;             /* the noise is high */
    bool          drop;               /* the pitch falls at first, as a drum's */
    uint16_t      hz;                 /* a drum's pitch; 0: the note's */
} synth_patch_t;

typedef enum {
    STAGE_OFF,
    STAGE_ATTACK,
    STAGE_DECAY,
    STAGE_RELEASE,
    STAGE_CUT
} synth_stage_t;

/* Where a note is in a shape. */
typedef struct {
    synth_stage_t stage;
    uint32_t      level; /* 0 to 65535 */
} synth_envelope_t;

/* A note sounding. Free when loud.stage is STAGE_OFF. */
typedef struct {
    const synth_patch_t *patch;
    synth_envelope_t     loud, colour;
    uint8_t              channel, note, velocity;
    bool                 held;  /* let go, but the sustain pedal is down */
    uint32_t             age;   /* blocks since it began */
    uint32_t             step;  /* the note's pitch: a wave is 2^32 */
    uint32_t             extra; /* what is left of a drum's drop: 65536 is twice the pitch */
    uint32_t             carrier, modulator; /* where in their waves they are */
    int32_t              last;               /* the modulator's last sample */
    int32_t              noise;              /* the last sample of noise */
    int32_t              left, right;        /* how loud it is now, 65536 times */
} synth_voice_t;

typedef struct {
    uint8_t program, volume, expression, pan;
    bool    pedal;
    int32_t bend; /* -8192 to 8191: two semitones down to up */
} synth_channel_t;

typedef struct {
    synth_channel_t channels[SYNTH_CHANNELS];
    synth_voice_t   voices[SYNTH_VOICES];
} synth_t;

void    synth_reset(synth_t *s);
void    synth_let_go(synth_t *s);
void    synth_message(synth_t *s, uint8_t status, uint8_t data1, uint8_t data2);
void    synth_render(synth_t *s, int32_t *out);
int32_t synth_sine(uint32_t phase);

/* patches.c */
const synth_patch_t *synth_instrument(uint8_t program);
const synth_patch_t *synth_drum(uint8_t note);

#endif
