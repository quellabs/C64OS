/*
 * Sound files (.WAV): recorded sound, 8, 16 or 24 bits a sample, one or two
 * channels, at any rate. The file stays in memory while it plays.
 */
#ifndef SIXTYFOUR_WAVE_H
#define SIXTYFOUR_WAVE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const uint8_t *samples;
    uint64_t       frames;
    uint32_t       channels, bytes; /* bytes a sample */
    uint64_t       at, step;        /* the frame being played and how far one of ours goes,
                                       in 2^-32 frames */
} wave_t;

bool wave_open(wave_t *w, const uint8_t *data, uint64_t size);
bool wave_render(wave_t *w, int32_t *out);

#endif
