#include "drivers/sound/tracks.h"

/* Music started on another track at most this long ago, in frames, is
 * started together with: a tenth of a second. */
#define TOGETHER 4800

/**
 * When music on a track that is empty starts: now, or with what another
 * track has only just started, so that the parts of a tune given one after
 * the other do not drift apart.
 *
 * @param t  the tracks
 * @return   the time
 */
static uint64_t start_time(const tracks_t *t) {
    uint64_t start = t->clock;
    for (uint32_t i = 0; i < KERNAL_TRACKS; i++) {
        const track_t *other = &t->track[i];
        if (other->count > 0 && other->started < start && other->started + TOGETHER > t->clock) {
            start = other->started;
        }
    }
    return start;
}

/**
 * Adds messages to a track, behind those waiting there. Call with
 * interrupts off.
 *
 * @param t       the tracks
 * @param track   which, below KERNAL_TRACKS
 * @param events  the messages
 * @param count   how many
 * @return        how many there was room for
 */
uint32_t tracks_add(tracks_t *t, uint32_t track, const kernal_midi_t *events, uint64_t count) {
    track_t *k = &t->track[track];
    if (k->count == 0) {
        k->at = k->started = start_time(t);
    }

    uint32_t added = 0;
    while (added < count && k->count < TRACK_ROOM) {
        k->events[(k->first + k->count++) % TRACK_ROOM] = events[added++];
    }
    return added;
}

/**
 * Plays the messages that are due in the next block of frames.
 *
 * @param t      the tracks
 * @param synth  what plays them
 */
void tracks_run(tracks_t *t, synth_t *synth) {
    uint64_t end = t->clock + SYNTH_BLOCK;
    for (uint32_t i = 0; i < KERNAL_TRACKS; i++) {
        track_t *k = &t->track[i];
        while (k->count > 0 && k->at + k->events[k->first].wait < end) {
            const kernal_midi_t *e = &k->events[k->first];
            synth_message(synth, e->status, e->data1, e->data2);
            k->at += e->wait;
            k->first = (k->first + 1) % TRACK_ROOM;
            k->count--;
        }
    }
    t->clock = end;
}

/**
 * Forgets all that is waiting.
 *
 * @param t  the tracks
 */
void tracks_clear(tracks_t *t) {
    for (uint32_t i = 0; i < KERNAL_TRACKS; i++) {
        t->track[i].count = 0;
    }
}
