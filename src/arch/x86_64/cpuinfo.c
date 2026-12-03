#include "arch/x86_64/cpuinfo.h"
#include "lib/lib.h"
#include <stdint.h>

static void cpuid(uint32_t leaf, uint32_t regs[4]) {
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf), "c"(0));
    regs[0] = a;
    regs[1] = b;
    regs[2] = c;
    regs[3] = d;
}

/* Removes leading, trailing and repeated spaces, in place. */
static void squeeze_spaces(char *s) {
    char *out = s;
    for (const char *in = s; *in; in++) {
        if (*in == ' ' && (out == s || out[-1] == ' ')) {
            continue;
        }
        *out++ = *in;
    }
    if (out > s && out[-1] == ' ') {
        out--;
    }
    *out = '\0';
}

void cpu_name(char out[CPU_NAME_MAX + 1]) {
    uint32_t regs[4];

    cpuid(0x80000000, regs);
    if (regs[0] >= 0x80000004) {
        /* The brand string: 16 bytes from each of three leaves. */
        for (uint32_t i = 0; i < 3; i++) {
            cpuid(0x80000002 + i, regs);
            memcpy(out + 16 * i, regs, 16);
        }
        out[CPU_NAME_MAX] = '\0';
        squeeze_spaces(out);
        if (out[0]) {
            return;
        }
    }

    /* No brand string: the vendor, from leaf 0 (in EBX, EDX, ECX order). */
    cpuid(0, regs);
    memcpy(out, &regs[1], 4);
    memcpy(out + 4, &regs[3], 4);
    memcpy(out + 8, &regs[2], 4);
    out[12] = '\0';
}
