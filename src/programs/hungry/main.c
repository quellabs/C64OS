/*
 * HUNGRY.PRG: asks for more heap than any PC has, a terabyte, set aside as
 * it starts. RUN must refuse it with ?OUT OF MEMORY ERROR before it runs,
 * so it never prints anything.
 */
#include "sdk/sixtyfour.h"

SIXTYFOUR_MEMORY(0, 1024ULL * 1024 * 1024 * 1024);

/**
 * Says that it ran, which it must not.
 *
 * @return  1
 */
int main(void) {
    k_puts("HUNGRY RAN: IT SHOULD NOT HAVE\n");
    return 1;
}
