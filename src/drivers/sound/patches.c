#include "drivers/sound/synth.h"

/* The instruments, one for each family of General MIDI: programs 0-7, 8-15
 * and on. */
static const synth_patch_t families[SYNTH_CHANNELS] = {
    /* Piano, then chromatic percussion (bells, vibraphone). */
    { 2, 2, 14, 2, { 2, 900, 0, 120 }, { 1, 400, 40, 120 }, .level = 255 },
    { 2, 7, 10, 0, { 1, 900, 0, 400 }, { 1, 400, 0, 400 }, .level = 220 },
    /* Organ, guitar, bass. */
    { 2, 4, 9, 3, { 5, 1, 255, 30 }, { 5, 1, 255, 30 }, .level = 170 },
    { 2, 6, 14, 0, { 2, 600, 0, 80 }, { 1, 150, 20, 80 }, .level = 240 },
    { 2, 2, 18, 2, { 2, 700, 40, 60 }, { 1, 250, 60, 60 }, .level = 255 },
    /* Strings, ensemble, brass, reed, pipe. */
    { 2, 2, 10, 2, { 90, 1, 255, 180 }, { 120, 1, 255, 180 }, .level = 180 },
    { 2, 2, 8, 1, { 130, 1, 255, 280 }, { 160, 1, 255, 280 }, .level = 180 },
    { 2, 2, 20, 2, { 30, 250, 220, 80 }, { 60, 300, 200, 80 }, .level = 180 },
    { 2, 4, 14, 0, { 25, 1, 255, 60 }, { 35, 1, 255, 60 }, .level = 180 },
    { 2, 2, 3, 0, { 40, 1, 255, 80 }, { 40, 1, 255, 80 }, .level = 220 },
    /* Synth lead, pad and effects. */
    { 2, 2, 24, 6, { 4, 1, 255, 60 }, { 4, 1, 255, 60 }, .level = 160 },
    { 2, 2, 10, 1, { 300, 1, 255, 600 }, { 500, 1000, 150, 600 }, .level = 180 },
    { 2, 3, 16, 0, { 100, 1500, 120, 500 }, { 100, 900, 120, 500 }, .level = 180 },
    /* Ethnic (sitar, banjo), percussive, sound effects. */
    { 2, 6, 14, 2, { 2, 400, 0, 100 }, { 1, 250, 40, 100 }, .level = 230 },
    { 2, 5, 16, 0, { 1, 250, 0, 200 }, { 1, 80, 0, 200 }, .level = 255 },
    { 2, 2, 0, 0, { 100, 1000, 100, 300 }, { 1, 1, 0, 1 }, .level = 140, .noise = 255 },
};

/* The keys of the drum kit. */
#define FIRST_DRUM 35
#define LAST_DRUM  59

/* A drum: its pitch, how long it sounds, how much of it is noise. */
#define DRUM(p, ms, n, ...)                                                                    \
    {                                                                                          \
        .carrier = 2, .loud = { 1, ms, 0, ms }, \
             .level = 255, .hz = p, .noise = n, __VA_ARGS__ \
}

static const synth_patch_t drums[LAST_DRUM - FIRST_DRUM + 1] = {
    DRUM(52, 130, 8, .drop = true),    /* acoustic bass drum */
    DRUM(58, 110, 8, .drop = true),    /* bass drum 1 */
    DRUM(900, 20, 90),                 /* side stick */
    DRUM(190, 90, 180, .drop = true),  /* acoustic snare */
    DRUM(1000, 70, 255),               /* hand clap */
    DRUM(220, 80, 190, .drop = true),  /* electric snare */
    DRUM(80, 200, 15, .drop = true),   /* low floor tom */
    DRUM(5000, 25, 255, .bright = 1),  /* closed hi-hat */
    DRUM(100, 190, 15, .drop = true),  /* high floor tom */
    DRUM(5000, 35, 255, .bright = 1),  /* pedal hi-hat */
    DRUM(120, 180, 15, .drop = true),  /* low tom */
    DRUM(5000, 220, 255, .bright = 1), /* open hi-hat */
    DRUM(145, 170, 15, .drop = true),  /* low-mid tom */
    DRUM(170, 160, 15, .drop = true),  /* hi-mid tom */
    DRUM(3000, 600, 250, .bright = 1), /* crash cymbal 1 */
    DRUM(200, 150, 15, .drop = true),  /* high tom */
    DRUM(3200, 350, 225, .bright = 1), /* ride cymbal 1 */
    DRUM(2500, 500, 250, .bright = 1), /* Chinese cymbal */
    DRUM(2600, 350, 150, .bright = 1), /* ride bell */
    DRUM(4000, 90, 255, .bright = 1),  /* tambourine */
    DRUM(3500, 350, 250, .bright = 1), /* splash cymbal */
    DRUM(560, 90, 30),                 /* cowbell */
    DRUM(2800, 650, 250, .bright = 1), /* crash cymbal 2 */
    DRUM(300, 120, 160),               /* vibraslap */
    DRUM(3400, 350, 230, .bright = 1), /* ride cymbal 2 */
};

/* Every other drum: a block of wood. */
static const synth_patch_t other = DRUM(420, 60, 30);

/**
 * The sound of an instrument.
 *
 * @param program  General MIDI's number for it, 0 to 127
 * @return         the sound
 */
const synth_patch_t *synth_instrument(uint8_t program) {
    return &families[program / 8 % SYNTH_CHANNELS];
}

/**
 * The sound of a drum.
 *
 * @param note  its key
 * @return      the sound
 */
const synth_patch_t *synth_drum(uint8_t note) {
    return note >= FIRST_DRUM && note <= LAST_DRUM ? &drums[note - FIRST_DRUM] : &other;
}
