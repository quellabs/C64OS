/*
 * Music waiting to be played: MIDI messages, each with the time after the
 * one before it. A task has KERNAL_TRACKS tracks, which play side by side.
 */
#ifndef SIXTYFOUR_TRACKS_H
#define SIXTYFOUR_TRACKS_H

#include <stdint.h>
#include "drivers/sound/synth.h"
#include "shared/kernal.h"

#define TRACK_ROOM 512 /* messages that can wait on a track */

typedef struct {
    kernal_midi_t events[TRACK_ROOM]; /* a ring */
    uint32_t      first, count;
    uint64_t      at;      /* when the last one played was due */
    uint64_t      started; /* when the first one was, of those since the track was empty */
} track_t;

typedef struct {
    track_t  track[KERNAL_TRACKS];
    uint64_t clock; /* frames played */
} tracks_t;

uint32_t tracks_add(tracks_t *t, uint32_t track, const kernal_midi_t *events, uint64_t count);
void     tracks_run(tracks_t *t, synth_t *synth);
void     tracks_clear(tracks_t *t);

#endif
