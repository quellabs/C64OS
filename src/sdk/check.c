#include "sdk/check.h"
#include "sdk/sixtyfour.h"

static int failures;

/**
 * Prints a number in decimal, with a minus sign if it is negative.
 *
 * @param value  the number
 */
void put_number(int64_t value) {
    char     digits[21];
    int      n         = 0;
    uint64_t magnitude = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    if (value < 0) {
        k_putchar('-');
    }

    /* The digits come out last first, so they are printed backwards. */
    do {
        digits[n++] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude);
    while (n > 0) {
        k_putchar(digits[--n]);
    }
}

/**
 * Prints the result of a check, OK or FAIL with both values, and counts
 * failures.
 *
 * @param what      what was checked
 * @param got       the value found
 * @param expected  what it should be
 */
void check(const char *what, int64_t got, int64_t expected) {
    if (got == expected) {
        k_color(K_LIGHT_GREEN, K_BLUE);
        k_puts(" OK   ");
    } else {
        k_color(K_LIGHT_RED, K_BLUE);
        k_puts(" FAIL ");
        failures++;
    }
    k_color(K_LIGHT_BLUE, K_BLUE);
    k_puts(what);
    if (got != expected) {
        k_puts(": ");
        put_number(got);
        k_puts(" NOT ");
        put_number(expected);
    }
    k_putchar('\n');
}

/**
 * How many checks failed so far.
 *
 * @return  the number, for the exit code
 */
int check_failures(void) {
    return failures;
}
