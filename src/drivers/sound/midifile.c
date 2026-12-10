#include "drivers/sound/midifile.h"
#include "lib/lib.h"
#include "shared/kxt.h"

#define HEADER_SIZE 8 /* of a chunk: its name and its length */
#define MTHD_SIZE   6 /* what is in the first chunk */

/* Messages that are not for the synthesizer. */
#define SYSEX      0xF0
#define SYSEX_MORE 0xF7
#define META       0xFF
#define META_END   0x2F
#define META_TEMPO 0x51

#define TEMPO 500000 /* microseconds a quarter note takes, until the file says */

/* Messages played in one block at most: a damaged file may have any number
 * at the same time, and the mixer must not be held up. The rest is late. */
#define BLOCK_MESSAGES 256

/**
 * Reads a big-endian number, as MIDI files have them.
 *
 * @param p      its first byte
 * @param bytes  how many it has
 * @return       the number
 */
static uint32_t big_endian(const uint8_t *p, uint32_t bytes) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < bytes; i++) {
        n = n << 8 | p[i];
    }
    return n;
}

/**
 * Reads a number of variable length: seven bits in each byte, the top one
 * set in all but the last.
 *
 * @param t  the track, at the number
 * @param n  receives it
 * @return   false if the track ends in it, or it is too long
 */
static bool variable(midifile_track_t *t, uint32_t *n) {
    *n = 0;
    for (uint32_t i = 0; i < 4 && t->at < t->end; i++) {
        uint8_t byte = *t->at++;
        *n           = *n << 7 | (byte & 0x7F);
        if (!(byte & 0x80)) {
            return true;
        }
    }
    return false;
}

/**
 * Reads the time of a track's next message, or ends the track if it has
 * none.
 *
 * @param t  the track
 */
static void next_message(midifile_track_t *t) {
    uint32_t wait;
    if (variable(t, &wait) && t->at < t->end) {
        t->due += wait;
    } else {
        t->at = NULL;
    }
}

/**
 * Sets how long a tick takes: from the header's division, or a tempo.
 *
 * @param m      the file
 * @param tempo  microseconds in a quarter note
 */
static void set_tempo(midifile_t *m, uint32_t tempo) {
    if (m->division) {
        m->tick_time = ((uint64_t)tempo * KXT_SOUND_HZ << 16) / (1000000ULL * m->division);
    }
}

/**
 * Reads the first chunk.
 *
 * @param m     the file; receives how long a tick takes
 * @param data  its contents
 * @param size  how many bytes
 * @return      how many tracks to look for; 0 if it is no MIDI file
 */
static uint32_t read_header(midifile_t *m, const uint8_t *data, uint64_t size) {
    if (size < HEADER_SIZE + MTHD_SIZE || memcmp(data, "MThd", 4) != 0
        || big_endian(data + 4, 4) < MTHD_SIZE) {
        return 0;
    }
    uint32_t format   = big_endian(data + 8, 2);
    uint32_t division = big_endian(data + 12, 2);

    /* With the top bit set: frames a second, negative, and ticks in each. */
    if (division & 0x8000) {
        uint32_t ticks = (256 - (division >> 8)) * (division & 0xFF);
        if (ticks == 0) {
            return 0;
        }
        m->tick_time = ((uint64_t)KXT_SOUND_HZ << 16) / ticks;
    } else if (division == 0) {
        return 0;
    } else {
        m->division = division;
        set_tempo(m, TEMPO);
    }

    /* Format 2 has separate tunes on its tracks: the first is played. */
    return format == 2 ? 1 : MIDIFILE_TRACKS;
}

/**
 * Gets a MIDI file ready to play.
 *
 * @param m     receives its state
 * @param data  its contents, which must stay there while it plays
 * @param size  how many bytes
 * @return      false if it is no MIDI file, or has no tracks
 */
bool midifile_open(midifile_t *m, const uint8_t *data, uint64_t size) {
    memset(m, 0, sizeof *m);
    uint32_t most = read_header(m, data, size);
    if (most == 0) {
        return false;
    }

    /* The other chunks: tracks, and what others may have added. One cut
     * short plays as far as it goes. */
    uint64_t at = HEADER_SIZE + (uint64_t)big_endian(data + 4, 4);
    while (m->count < most && at < size && size - at >= HEADER_SIZE) {
        uint64_t length = big_endian(data + at + 4, 4);
        uint64_t left   = size - at - HEADER_SIZE;
        uint64_t here   = length < left ? length : left;
        if (memcmp(data + at, "MTrk", 4) == 0) {
            midifile_track_t *t = &m->tracks[m->count++];

            t->at  = data + at + HEADER_SIZE;
            t->end = t->at + here;
            next_message(t);
        }
        at += HEADER_SIZE + length;
    }
    return m->count > 0;
}

/**
 * When a tick is.
 *
 * @param m     the file
 * @param tick  the tick, not before the last change of tempo
 * @return      its time, in 65536ths of a frame
 */
static uint64_t time_of(const midifile_t *m, uint64_t tick) {
    return m->change_time + (tick - m->change_tick) * m->tick_time;
}

/**
 * Handles a message that is about the file rather than the sound: a
 * change of tempo, the end of the track, or one to pass over.
 *
 * @param m       the file
 * @param t       the track, after the message's status
 * @param status  META, SYSEX or SYSEX_MORE
 * @return        false if the track ends here
 */
static bool file_message(midifile_t *m, midifile_track_t *t, uint8_t status) {
    uint8_t type = 0;
    if (status == META) {
        if (t->at == t->end) {
            return false;
        }
        type = *t->at++;
    }

    uint32_t length;
    if (!variable(t, &length) || length > (uint64_t)(t->end - t->at) || type == META_END) {
        return false;
    }
    if (type == META_TEMPO && length == 3) {
        m->change_time = time_of(m, t->due);
        m->change_tick = t->due;
        set_tempo(m, big_endian(t->at, 3));
    }
    t->at += length;
    return true;
}

/**
 * Plays a track's next message.
 *
 * @param m      the file
 * @param t      the track, at the message
 * @param synth  what plays it
 * @return       false if the track ends here
 */
static bool play_message(midifile_t *m, midifile_track_t *t, synth_t *synth) {
    uint8_t status = t->status;
    if (*t->at & 0x80) {
        status = *t->at++;
    }
    if (status == META || status == SYSEX || status == SYSEX_MORE) {
        t->status = 0;
        return file_message(m, t, status);
    }
    if (status < 0x80 || status > 0xEF) {
        return false; /* nothing a file can have: it is damaged */
    }

    /* A change of instrument and channel pressure have one value. */
    uint32_t values = (status & 0xE0) == 0xC0 ? 1 : 2;
    if ((uint64_t)(t->end - t->at) < values) {
        return false;
    }
    synth_message(synth, status, t->at[0], values == 2 ? t->at[1] : 0);
    t->status = status;
    t->at += values;
    return true;
}

/**
 * The track whose next message comes first.
 *
 * @param m  the file
 * @return   the track, or NULL if all have ended
 */
static midifile_track_t *first_track(midifile_t *m) {
    midifile_track_t *first = NULL;
    for (uint32_t i = 0; i < m->count; i++) {
        midifile_track_t *t = &m->tracks[i];
        if (t->at && (!first || t->due < first->due)) {
            first = t;
        }
    }
    return first;
}

/**
 * Plays the messages that are due in the next block of frames.
 *
 * @param m      the file
 * @param synth  what plays them
 * @return       false once all of it is played
 */
bool midifile_run(midifile_t *m, synth_t *synth) {
    m->clock += SYNTH_BLOCK;
    for (uint32_t i = 0; i < BLOCK_MESSAGES; i++) {
        midifile_track_t *t = first_track(m);
        if (!t) {
            return false;
        }
        if (time_of(m, t->due) >= m->clock << 16) {
            break;
        }

        if (play_message(m, t, synth)) {
            next_message(t);
        } else {
            t->at = NULL;
        }
    }
    return true;
}
