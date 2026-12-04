/*
 * Small helpers for programs that check the KERNAL's calls (FILES.PRG,
 * MEMORY.PRG): print a number, print OK or FAIL for a check, and count the
 * failures for the exit code.
 */
#ifndef SIXTYFOUR_SDK_CHECK_H
#define SIXTYFOUR_SDK_CHECK_H

#include <stdint.h>

void put_number(int64_t value);
void check(const char *what, int64_t got, int64_t expected);
int  check_failures(void);

#endif
