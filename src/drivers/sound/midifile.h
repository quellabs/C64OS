/*
 * MIDI files (.MID, the "Standard MIDI File" format): tunes as MIDI
 * messages with the time between them, on one or more tracks, played by the
 * synthesizer. The file stays in memory while it plays.
 */
#ifndef SIXTYFOUR_MIDIFILE_H
#define SIXTYFOUR_MIDIFILE_H

#include <stdbool.h>
#include <stdint.h>
#include "drivers/sound/synth.h"

#define MIDIFILE_TRACKS 64 /* the most that are played */

typedef struct {
    const uint8_t *at, *end; /* what is still to play; at is NULL once it ended */
    uint64_t       due;      /* when its next message is, in the file's ticks */
    uint8_t        status;   /* the last message's, which the next may leave out */
} midifile_track_t;

typedef struct {
    midifile_track_t tracks[MIDIFILE_TRACKS];
    uint32_t         count;

    /* Times are in 65536ths of a frame. A tick takes as long as the last
     * change of tempo says, counted from there. */
    uint32_t division; /* ticks in a quarter note; 0: the tempo does not count */
    uint64_t tick_time;
    uint64_t change_tick, change_time;
    uint64_t clock; /* frames played */
} midifile_t;

bool midifile_open(midifile_t *m, const uint8_t *data, uint64_t size);
bool midifile_run(midifile_t *m, synth_t *synth);

#endif
