/*
 * Host-side tests for src/drivers/sound: MIDI and WAV files, sound ones and
 * damaged ones (tools/test-sound.ps1). Every file is put right before a page
 * that cannot be read, so reading past its end stops the tests.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "drivers/sound/midifile.h"
#include "drivers/sound/wave.h"

#define ROOM 65536 /* bytes before the page that cannot be read */

static int      checks, failures;
static uint8_t *fence; /* that page */

/**
 * Records one check; prints it if it failed.
 *
 * @param ok    whether it passed
 * @param line  where it is
 */
static void check(bool ok, int line) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL test_sound.c:%d\n", line);
    }
}

#define CHECK(ok) check(ok, __LINE__)

/**
 * Puts a file right before the fence.
 *
 * @param data  its contents
 * @param size  how many bytes
 * @return      where it is now
 */
static const uint8_t *place(const void *data, size_t size) {
    return memcpy(fence - size, data, size);
}

/**
 * How many notes sound that have not been let go.
 *
 * @param s  the synthesizer
 * @return   how many
 */
static int notes(const synth_t *s) {
    int n = 0;
    for (int i = 0; i < SYNTH_VOICES; i++) {
        n += s->voices[i].loud.stage == STAGE_ATTACK || s->voices[i].loud.stage == STAGE_DECAY;
    }
    return n;
}

/* Two tracks, 96 ticks to the quarter: the first sets the tempo, 1 second
 * a quarter, half of that from the second quarter on; the second plays a
 * note on each of three quarters, the last with running status. */
static const uint8_t tune[] = {
    'M',  'T',  'h',  'd',  0,    0,    0,    6,    0,    1,    0,    2,    0,    96,   'M',
    'T',  'r',  'k',  0,    0,    0,    18,   0,    0xFF, 0x51, 3,    0x0F, 0x42, 0x40, 96,
    0xFF, 0x51, 3,    0x07, 0xA1, 0x20, 0,    0xFF, 0x2F, 0,    'M',  'T',  'r',  'k',  0,
    0,    0,    25,   0,    0xC0, 40,   0,    0x90, 60,   100,  96,   0x80, 60,   0,    0,
    0x90, 62,   100,  96,   62,   0,    0,    64,   100,  96,   64,   0,    0xFF,
};

/**
 * A tune: its notes, when they are, and how it ends.
 */
static void test_tune(void) {
    static midifile_t m;
    static synth_t    s;
    synth_reset(&s);
    CHECK(midifile_open(&m, place(tune, sizeof tune), sizeof tune));
    CHECK(m.count == 2);

    /* The first note lasts 1 second, the others half of one. */
    int  blocks = 0, changes = 0, last = -1;
    int  when[8] = { 0 };
    bool more    = true;
    while (more && blocks < 10000) {
        more     = midifile_run(&m, &s);
        int note = -1;
        for (int i = 0; i < SYNTH_VOICES; i++) {
            if (s.voices[i].loud.stage == STAGE_ATTACK) {
                note = s.voices[i].note > note ? s.voices[i].note : note;
            }
        }
        if (note != last && changes < 8) {
            when[changes++] = blocks;
            last            = note;
        }
        blocks++;
    }
    CHECK(s.channels[0].program == 40);
    CHECK(changes == 4 && last == -1);
    CHECK(when[0] == 0 && when[1] == 1500 && when[2] == 2250 && when[3] == 3000);
    CHECK(blocks == 3001);
    CHECK(notes(&s) == 0);
}

/* 16 bits, one channel, 24 kHz: four frames. */
static const uint8_t recording[] = {
    'R', 'I',  'F',  'F', 44,   0,    0, 0, 'W', 'A', 'V', 'E', 'f',  'm', 't', ' ',  16, 0,
    0,   0,    1,    0,   1,    0,    0xC0, 0x5D, 0, 0, 0x80, 0xBB, 0, 0, 2, 0,    16, 0,
    'd', 'a',  't',  'a', 8,    0,    0, 0, 0xE8, 3, 0xD0, 7, 0x18, 0xFC, 0, 0,
};

/**
 * Recorded sound: played at the right rate, on both sides.
 */
static void test_recording(void) {
    wave_t  w;
    int32_t out[SYNTH_BLOCK * 2] = { 0 };
    CHECK(wave_open(&w, place(recording, sizeof recording), sizeof recording));
    CHECK(w.frames == 4);
    CHECK(!wave_render(&w, out));

    /* Twice as many frames, half of them in between: 1000, 2000, -1000. */
    static const int32_t wanted[] = { 1000, 1500, 2000, 500, -1000, -500, 0, 0, 0 };
    for (int i = 0; i < 9; i++) {
        CHECK(out[i * 2] == wanted[i] && out[i * 2 + 1] == wanted[i]);
    }

    /* 32 bits a sample is not for us. */
    uint8_t other[sizeof recording];
    memcpy(other, recording, sizeof other);
    other[34] = 32;
    CHECK(!wave_open(&w, place(other, sizeof other), sizeof other));
    CHECK(!wave_open(&w, place(tune, sizeof tune), sizeof tune));
}

/**
 * Damaged files: some bytes changed, the end cut off. They may play
 * anything, but must not be read past their end.
 */
static void test_damaged(void) {
    static midifile_t m;
    static synth_t    s;
    synth_reset(&s);
    srand(64);
    for (int round = 0; round < 200000; round++) {
        bool    wav  = round % 2 == 1;
        size_t  size = wav ? sizeof recording : sizeof tune;
        uint8_t file[sizeof tune > sizeof recording ? sizeof tune : sizeof recording];
        memcpy(file, wav ? recording : tune, size);
        for (int i = rand() % 5; i >= 0; i--) {
            file[(size_t)rand() % size] = (uint8_t)(rand() % 3 ? rand() : 0xFF);
        }
        size -= rand() % 4 ? 0 : (size_t)rand() % size;

        wave_t         w;
        int32_t        out[SYNTH_BLOCK * 2] = { 0 };
        const uint8_t *at                   = place(file, size);
        if (wave_open(&w, at, size)) {
            for (int i = 0; i < 4 && wave_render(&w, out); i++) {
            }
        }
        if (midifile_open(&m, at, size)) {
            for (int i = 0; i < 100 && midifile_run(&m, &s); i++) {
                synth_render(&s, out);
            }
        }
    }
    CHECK(true);
}

/**
 * Runs the tests.
 *
 * @return  0 if all passed
 */
int main(void) {
    DWORD    old;
    uint8_t *memory = VirtualAlloc(NULL, ROOM + 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    fence           = memory + ROOM;
    VirtualProtect(fence, 4096, PAGE_NOACCESS, &old);

    test_tune();
    test_recording();
    test_damaged();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
