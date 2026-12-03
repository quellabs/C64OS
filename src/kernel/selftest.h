/* Quick checks run at every boot; a failure panics with what went wrong. */
#ifndef C64OS_SELFTEST_H
#define C64OS_SELFTEST_H

/* Exercises the page allocator and the heap, and leaves both as it found
 * them (except for pages the heap keeps for later use). */
void selftest_memory(void);

#endif
