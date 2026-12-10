#include "drivers/sound/sound.h"
#include "arch/x86_64/cpu.h"
#include "lib/lib.h"

/* How far ahead of the hardware sound is written: 64 ms. It may fall behind
 * that long, when interrupts are off, without a gap. */
#define AHEAD 3072

/* Samples louder than this are brought down, the more the louder they are,
 * so that many sounds together do not distort badly. */
#define LOUD 20000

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
 * How many files the running task plays.
 *
 * @return  how many
 */
static int64_t files_playing(void) {
    int64_t count = 0;
    for (uint32_t i = 0; i < SOUND_FILES; i++) {
        count += state->files[i].kind == SOUND_WAVE || state->files[i].kind == SOUND_MIDI;
    }
    return count;
}

/**
 * How much music is waiting on a track, or how many files play.
 *
 * @param track  the track, from 0; KERNAL_TRACKS: the files
 * @return       how many MIDI messages or files, 0 once all has ended; or
 *               KERNAL_ERR_BAD_ARGUMENT if there is no such track
 */
int64_t sound_playing(uint32_t track) {
    if (track == KERNAL_TRACKS) {
        return files_playing();
    }
    return track < KERNAL_TRACKS ? state->tracks.track[track].count : KERNAL_ERR_BAD_ARGUMENT;
}

/**
 * Ends the files the running task plays. Call with interrupts off.
 *
 * @param midi_only  only a MIDI file
 */
static void end_files(bool midi_only) {
    for (uint32_t i = 0; i < SOUND_FILES; i++) {
        sound_file_t *f = &state->files[i];
        if (f->kind == SOUND_MIDI || (f->kind == SOUND_WAVE && !midi_only)) {
            f->kind = SOUND_ENDED;
        }
    }
}

/**
 * Starts playing a file that is ready, in place of one that has ended. A
 * tune comes in place of the one that plays, with all channels as they
 * are at first.
 *
 * @param file  the file
 * @return      SOUND_FILE_KEPT, or 0 if it is not played: there is no
 *              sound hardware, or too many files play
 */
static int64_t start_file(const sound_file_t *file) {
    uint64_t flags = cpu_irq_save();
    int64_t  kept  = 0;
    for (uint32_t i = 0; hardware && !kept && i < SOUND_FILES; i++) {
        if (state->files[i].kind != SOUND_FREE) {
            continue;
        }

        if (file->kind == SOUND_MIDI) {
            end_files(true);
            synth_reset(&state->synth);
        }
        state->files[i] = *file;
        kept            = SOUND_FILE_KEPT;
    }
    cpu_irq_restore(flags);
    return kept;
}

/**
 * Plays a file, MIDI or WAV. Returns at once.
 *
 * @param data  its contents
 * @param size  how many bytes
 * @return      SOUND_FILE_KEPT: the contents must stay there until
 *              sound_file_ended gives them back; 0: it is not played; or
 *              KERNAL_ERR_NOT_SOUND if it is nothing we can play
 */
int64_t sound_file(const uint8_t *data, uint64_t size) {
    static sound_file_t file; /* big, for a stack */
    file.data = data;
    file.size = size;
    if (midifile_open(&file.midi, data, size)) {
        file.kind = SOUND_MIDI;
    } else if (wave_open(&file.wave, data, size)) {
        file.kind = SOUND_WAVE;
    } else {
        return KERNAL_ERR_NOT_SOUND;
    }
    return start_file(&file);
}

/**
 * Finds a file that has ended, of any task: its memory is no longer used.
 *
 * @param data  receives its contents
 * @param size  receives how many bytes
 * @return      false if there is none
 */
bool sound_file_ended(const uint8_t **data, uint64_t *size) {
    for (sound_state_t *s = states; s; s = s->next) {
        for (uint32_t i = 0; i < SOUND_FILES; i++) {
            sound_file_t *f = &s->files[i];
            if (f->kind == SOUND_ENDED) {
                *data   = f->data;
                *size   = f->size;
                f->kind = SOUND_FREE;
                return true;
            }
        }
    }
    return false;
}

/**
 * Ends all the running task plays, and gives its channels their first
 * instruments back.
 */
void sound_silence(void) {
    uint64_t flags = cpu_irq_save();
    state->frames  = 0;
    tracks_clear(&state->tracks);
    end_files(false);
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
 * Plays the next block of a task's files.
 *
 * @param s    its state
 * @param out  SYNTH_BLOCK frames, left and right, added to
 */
static void play_files(sound_state_t *s, int32_t *out) {
    for (uint32_t i = 0; i < SOUND_FILES; i++) {
        sound_file_t *f = &s->files[i];
        if (f->kind == SOUND_WAVE && !wave_render(&f->wave, out)) {
            f->kind = SOUND_ENDED;
        }

        /* A tune that ends lets all its keys go. */
        if (f->kind == SOUND_MIDI && !midifile_run(&f->midi, &s->synth)) {
            f->kind = SOUND_ENDED;
            synth_let_go(&s->synth);
        }
    }
}

/**
 * Brings a loud sample down to what the hardware can play.
 *
 * @param v  the sample
 * @return   it, between -32767 and 32767
 */
static int16_t limit(int32_t v) {
    int32_t size = v < 0 ? -v : v;
    if (size > LOUD) {
        int32_t room = 32767 - LOUD, over = size - LOUD;

        size = LOUD + (int32_t)((int64_t)over * room / (over + room));
    }
    return (int16_t)(v < 0 ? -size : size);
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
        play_files(s, sum);
        synth_render(&s->synth, sum);
        for (uint32_t i = 0; i < SYNTH_BLOCK; i++) {
            int32_t v = next_sample(s);
            sum[i * 2] += v;
            sum[i * 2 + 1] += v;
        }
    }

    for (uint32_t i = 0; i < SYNTH_BLOCK * 2; i++) {
        uint32_t at = (frame + i / 2) % hardware->frames;

        hardware->buffer[at * 2 + i % 2] = limit(sum[i]);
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
