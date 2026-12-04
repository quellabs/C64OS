/*
 * HELLO.PRG: the first SIXTYFOUR OS program. Prints a greeting in colour, asks for
 * a name, and shows how long the user took to answer.
 */
#include "sdk/sixtyfour.h"

/**
 * Prints a number in decimal.
 *
 * @param value  the number
 */
static void put_number(uint64_t value) {
    char digits[21];
    int  n = 0;
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n > 0) {
        k_putchar(digits[--n]);
    }
}

/**
 * Greets the user.
 *
 * @return  0
 */
int main(void) {
    k_color(K_YELLOW, K_BLUE);
    k_puts("HELLO FROM A PROGRAM IN RING 3!\n");
    k_color(K_LIGHT_BLUE, K_BLUE);

    uint64_t start = k_ticks();
    char     name[40];
    k_puts("WHAT IS YOUR NAME? ");
    k_readline(name, sizeof name, 0);
    uint64_t seconds = (k_ticks() - start) / 60;

    k_puts("HELLO, ");
    k_puts(name[0] ? name : "STRANGER");
    k_puts("! THAT TOOK YOU ");
    put_number(seconds);
    k_puts(seconds == 1 ? " SECOND.\n" : " SECONDS.\n");
    return 0;
}
