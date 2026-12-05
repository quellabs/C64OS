/*
 * RND and RANDOMIZE as FreeBASIC has them (random.h). The comments name
 * the functions of rtlib/math_rnd.c that each part follows.
 */
#include "basic/interpreter/random.h"

#define PERIOD    397 /* the Mersenne Twister's middle word */
#define TWO_TO_32 4294967296.0

/**
 * Starts the generators as a program starts: RND not yet used, the last
 * number 0, the C library's rand() at its start.
 *
 * @param r  the generators
 */
void random_init(random_t *r) {
    *r     = (random_t){ 0 };
    r->crt = 1; /* rand() without srand() starts as srand(1) */
}

/**
 * Converts a seed to 32 bits as fbc's C code does ((uint32_t)seed on
 * x86-64: truncated to a 64-bit whole number first; outside that range,
 * or NaN, 0).
 *
 * @param seed  the seed
 * @return      its low 32 bits
 */
static uint32_t seed_bits(double seed) {
    if (!(seed > -9223372036854775808.0 && seed < 9223372036854775808.0)) {
        return 0;
    }
    return (uint32_t)(int64_t)seed;
}

/**
 * The next value of the fast generator from a value (FBRNDFAST32).
 *
 * @param x  the value
 * @return   the next one
 */
static uint32_t fast_next(uint32_t x) {
    return x * 1664525U + 1013904223U;
}

/**
 * The C library's rand(), as Windows' has it: RAND_MAX is 32767.
 *
 * @param r  the generators
 * @return   the next number, 0 to 32767
 */
static uint32_t crt_rand(random_t *r) {
    r->crt = r->crt * 214013U + 2531011U;
    return (r->crt >> 16) & 0x7FFF;
}

/**
 * Seeds the Mersenne Twister (hRndCtxInitMTWIST32): its state filled by
 * the fast generator from the seed, all of it to be stirred first.
 *
 * @param r     the generators
 * @param seed  the seed
 */
static void mtwist_seed(random_t *r, uint32_t seed) {
    r->algorithm = RANDOM_MTWIST;
    r->index     = RANDOM_STATE;
    r->state[0]  = seed;
    for (uint32_t i = 1; i < RANDOM_STATE; i++) {
        r->state[i] = fast_next(r->state[i - 1]);
    }
}

/**
 * Mixes two neighbouring words of the Mersenne Twister's state into one.
 *
 * @param r     the generators
 * @param i     the word to make
 * @param next  the word after it
 * @param far   the word PERIOD on
 */
static void mtwist_mix(random_t *r, uint32_t i, uint32_t next, uint32_t far) {
    uint32_t v  = (r->state[i] & 0x80000000U) | (r->state[next] & 0x7FFFFFFFU);
    r->state[i] = r->state[far] ^ (v >> 1) ^ ((v & 1) ? 0x9908B0DFU : 0);
}

/**
 * The Mersenne Twister's next 32 bits (hRnd_MTWIST32), making a new state
 * of 624 words when all of the last one is used.
 *
 * @param r  the generators
 * @return   the bits
 */
static uint32_t mtwist_next(random_t *r) {
    if (r->index >= RANDOM_STATE) {
        uint32_t i = 0;
        for (; i < RANDOM_STATE - PERIOD; i++) {
            mtwist_mix(r, i, i + 1, i + PERIOD);
        }
        for (; i < RANDOM_STATE - 1; i++) {
            mtwist_mix(r, i, i + 1, i + PERIOD - RANDOM_STATE);
        }
        mtwist_mix(r, RANDOM_STATE - 1, 0, PERIOD - 1);
        r->index = 0;
    }

    /* Tempered, as the Mersenne Twister gives its words. */
    uint32_t v = r->state[r->index++];
    v ^= v >> 11;
    v ^= (v << 7) & 0x9D2C5680U;
    v ^= (v << 15) & 0xEFC60000U;
    v ^= v >> 18;
    return v;
}

/**
 * Seeds QBASIC's generator from RANDOMIZE's seed (fb_Randomize's
 * FB_RND_QB): the high half of the seed's bits, folded, above the low
 * byte of the state there was.
 *
 * @param r     the generators
 * @param seed  the seed
 */
static void qb_seed(random_t *r, double seed) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = seed };

    uint32_t s = (uint32_t)(bits.u >> 32);
    s ^= s >> 16;
    r->seed      = ((s & 0xFFFF) << 8) | (r->seed & 0xFF);
    r->algorithm = RANDOM_QB;
}

/**
 * The seed RANDOMIZE takes without one (-1): bits of the timer, which
 * change more than once a second (fb_Randomize).
 *
 * @param timer  TIMER's value
 * @return       the seed
 */
static double timer_seed(double timer) {
    union {
        double   d;
        uint64_t u;
    } bits = { .d = timer };

    return (double)((uint32_t)bits.u ^ (uint32_t)(bits.u >> 32));
}

/**
 * RANDOMIZE seed, algorithm (fb_Randomize): seeds the generator chosen,
 * the Mersenne Twister for 0 and any number not a generator's.
 *
 * @param r          the generators
 * @param seed       the seed; -1 takes one from the timer
 * @param algorithm  RANDOM_AUTO to RANDOM_REAL
 * @param timer      TIMER's value
 */
void random_randomize(random_t *r, double seed, int32_t algorithm, double timer) {
    if (seed == -1.0) {
        seed = timer_seed(timer);
    }
    switch (algorithm) {
    case RANDOM_CRT:
        r->algorithm = RANDOM_CRT;
        r->crt       = seed_bits(seed);
        (void)crt_rand(r); /* fb_Randomize takes one number at once */
        break;
    case RANDOM_FAST:
        r->algorithm = RANDOM_FAST;
        r->seed      = seed_bits(seed);
        break;
    case RANDOM_QB:
        qb_seed(r, seed);
        break;
    case RANDOM_REAL:
        mtwist_seed(r, seed_bits(timer_seed(timer))); /* no random source: the timer */
        break;
    default:
        mtwist_seed(r, seed_bits(seed));
        break;
    }
}

/**
 * QBASIC's generator (hRnd_QB): 24 bits, worked out in single precision;
 * a negative argument seeds it from its bits first.
 *
 * @param r  the generators
 * @param n  RND's argument
 * @return   the number
 */
static double qb_rnd(random_t *r, float n) {
    if (n == 0.0F) {
        return (double)((float)r->seed / (float)0x1000000);
    }
    if (n < 0.0F) {
        union {
            float    f;
            uint32_t u;
        } bits = { .f = n };

        r->seed = bits.u + (bits.u >> 24);
    }
    r->seed = (r->seed * 0xFD43FDU + 0xC39EC3U) & 0xFFFFFF;
    return (double)((float)r->seed / (float)0x1000000);
}

/**
 * RND(n) (fb_Rnd and the generators' own): the next number from 0 up to
 * 1; RND(0) the last again (the fast generator's: its state). The first
 * use starts the generators as RANDOMIZE 0 does.
 *
 * @param r      the generators
 * @param n      the argument, in single precision as FreeBASIC takes it
 * @param timer  TIMER's value, for a first RANDOMIZE that needs it
 * @return       the number
 */
double random_rnd(random_t *r, float n, double timer) {
    if (r->algorithm == RANDOM_AUTO) {
        random_randomize(r, 0.0, RANDOM_AUTO, timer);
    }
    if (n == 0.0F && r->algorithm != RANDOM_FAST && r->algorithm != RANDOM_QB) {
        return r->last;
    }

    /* Each generator's number, kept for RND(0). */
    switch (r->algorithm) {
    case RANDOM_CRT:
        r->last = (double)crt_rand(r) * (1.0 / 32768.0);
        break;
    case RANDOM_FAST:
        if (n != 0.0F) {
            r->seed = fast_next(r->seed);
        }
        r->last = (double)r->seed / TWO_TO_32;
        break;
    case RANDOM_QB:
        r->last = qb_rnd(r, n);
        break;
    default:
        r->last = (double)mtwist_next(r) / TWO_TO_32;
        break;
    }
    return r->last;
}
