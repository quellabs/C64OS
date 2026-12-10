#include "drivers/sound/wave.h"
#include "drivers/sound/synth.h"
#include "lib/lib.h"
#include "shared/kxt.h"

/* A WAV file is a RIFF file: "RIFF", its size, "WAVE", then chunks, each a
 * name and a size of four bytes before its contents. */
#define RIFF_SIZE   12
#define HEADER_SIZE 8
#define FORMAT_SIZE 16 /* of the "fmt " chunk, at least */

#define FORMAT_PCM      1
#define FORMAT_EXTENDED 0xFFFE /* the format is at byte 24 instead */

#define RATE_MAX 384000

/**
 * Reads a little-endian number.
 *
 * @param p      its first byte
 * @param bytes  how many it has
 * @return       the number
 */
static uint32_t little_endian(const uint8_t *p, uint32_t bytes) {
    uint32_t n = 0;
    for (uint32_t i = bytes; i-- > 0;) {
        n = n << 8 | p[i];
    }
    return n;
}

/**
 * Reads the "fmt " chunk: what the samples are like.
 *
 * @param w     receives it
 * @param p     the chunk's contents
 * @param size  how many bytes
 * @return      false if it is nothing we can play
 */
static bool read_format(wave_t *w, const uint8_t *p, uint64_t size) {
    if (size < FORMAT_SIZE) {
        return false;
    }
    uint32_t format = little_endian(p, 2);
    if (format == FORMAT_EXTENDED && size >= 26) {
        format = little_endian(p + 24, 2);
    }

    uint32_t rate = little_endian(p + 4, 4), bits = little_endian(p + 14, 2);
    w->channels = little_endian(p + 2, 2);
    w->bytes    = bits / 8;
    w->step     = ((uint64_t)rate << 32) / KXT_SOUND_HZ;
    return format == FORMAT_PCM && (bits == 8 || bits == 16 || bits == 24)
           && (w->channels == 1 || w->channels == 2) && rate > 0 && rate <= RATE_MAX;
}

/**
 * Gets a WAV file ready to play.
 *
 * @param w     receives its state
 * @param data  its contents, which must stay there while it plays
 * @param size  how many bytes
 * @return      false if it is no WAV file, or not of a kind we can play
 */
bool wave_open(wave_t *w, const uint8_t *data, uint64_t size) {
    memset(w, 0, sizeof *w);
    if (size < RIFF_SIZE || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) {
        return false;
    }

    /* The format comes first, then the samples; others may be in between. */
    bool     known = false;
    uint64_t at    = RIFF_SIZE;
    while (at < size && size - at >= HEADER_SIZE) {
        const uint8_t *chunk  = data + at;
        uint64_t       length = little_endian(chunk + 4, 4);
        uint64_t       left   = size - at - HEADER_SIZE;
        uint64_t       here   = length < left ? length : left;
        if (memcmp(chunk, "fmt ", 4) == 0) {
            known = read_format(w, chunk + HEADER_SIZE, here);
        } else if (memcmp(chunk, "data", 4) == 0 && known) {
            w->samples = chunk + HEADER_SIZE;
            w->frames  = here / (w->channels * w->bytes);
            return true;
        }
        at += HEADER_SIZE + length + length % 2; /* chunks start at even bytes */
    }
    return false;
}

/**
 * One sample of the file.
 *
 * @param w        the file
 * @param frame    which frame; past the last it is silent
 * @param channel  which channel; the second of one is the first
 * @return         the sample, -32768 to 32767
 */
static int32_t sample(const wave_t *w, uint64_t frame, uint32_t channel) {
    if (frame >= w->frames) {
        return 0;
    }
    uint32_t       c = channel < w->channels ? channel : 0;
    const uint8_t *p = w->samples + (frame * w->channels + c) * w->bytes;

    /* 8 bits are unsigned; of 24 the top 16 count. */
    if (w->bytes == 1) {
        return (*p - 128) * 256;
    }
    return (int16_t)little_endian(p + w->bytes - 2, 2);
}

/**
 * Adds the next block of sound.
 *
 * @param w    the file
 * @param out  SYNTH_BLOCK frames, left and right, added to
 * @return     false once all of it is played
 */
bool wave_render(wave_t *w, int32_t *out) {
    for (uint32_t i = 0; i < SYNTH_BLOCK; i++) {
        /* Between two frames of the file: some of each. */
        uint64_t frame = w->at >> 32;
        int32_t  part  = (int32_t)(w->at >> 18 & 0x3FFF); /* of 16384 */
        for (uint32_t c = 0; c < 2; c++) {
            int32_t a = sample(w, frame, c), b = sample(w, frame + 1, c);
            out[i * 2 + c] += a + (b - a) * part / 16384;
        }
        w->at += w->step;
    }
    return w->at >> 32 < w->frames;
}
