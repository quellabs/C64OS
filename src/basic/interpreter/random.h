/*
 * RND and RANDOMIZE, as FreeBASIC's run-time library has them
 * (rtlib/math_rnd.c), so that a program gets the same numbers from the
 * same seed: the Mersenne Twister by default, and the C library's (as
 * Windows has it), the fast, QBASIC's and the "real" generators that
 * RANDOMIZE seed, algorithm selects.
 *
 * Until the first RANDOMIZE, RND starts as RANDOMIZE 0 does. The real
 * generator, which reads the operating system's random numbers, here
 * does what FreeBASIC does when it cannot: RANDOMIZE with the timer, on
 * the Mersenne Twister.
 */
#ifndef SIXTYFOUR_BASIC_INTERPRETER_RANDOM_H
#define SIXTYFOUR_BASIC_INTERPRETER_RANDOM_H

#include <stdint.h>

#define RANDOM_STATE 624 /* the Mersenne Twister's state, in 32-bit words */

/* RANDOMIZE's algorithms (FB_RND_ALGORITHMS, fb_math.h). */
enum {
    RANDOM_AUTO,
    RANDOM_CRT,
    RANDOM_FAST,
    RANDOM_MTWIST,
    RANDOM_QB,
    RANDOM_REAL,
};

typedef struct {
    uint32_t algorithm; /* which generator RND uses; RANDOM_AUTO before the first */
    uint32_t seed;      /* the fast and QBASIC generators' state (iseed32) */
    uint32_t crt;       /* the C library's rand() state */
    uint32_t index;     /* the next word of state to give; RANDOM_STATE: make more */
    uint32_t state[RANDOM_STATE];
    double   last; /* the last number RND gave, for RND(0) */
} random_t;

void   random_init(random_t *r);
void   random_randomize(random_t *r, double seed, int32_t algorithm, double timer);
double random_rnd(random_t *r, float n, double timer);

#endif
