/*
 * Host-side tests for src/lib/lib.c. tools/test-lib.ps1 compiles lib.c with
 * its functions renamed (memcpy becomes lib_memcpy, ...), so that they do not
 * clash with the C library's, which these tests use to check them.
 *
 * Each test copies or fills at every offset and size in a range, and checks
 * the bytes inside and the guard bytes around the target.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define AREA 512 /* bytes in each test area */
#define MAX  200 /* largest size tested */
#define SKEW 16  /* offsets tested, to cover every alignment */

void  *lib_memset(void *dst, int value, size_t n);
void  *lib_memcpy(void *dst, const void *src, size_t n);
void  *lib_memmove(void *dst, const void *src, size_t n);
int    lib_memcmp(const void *a, const void *b, size_t n);
size_t lib_strlen(const char *s);
int    lib_strcmp(const char *a, const char *b);

static int checks, failures;

/**
 * Records one check; prints it if it failed.
 *
 * @param ok    whether it passed
 * @param what  what was checked
 * @param a     a number to show with a failure (an offset)
 * @param b     another (a size)
 */
static void check(bool ok, const char *what, size_t a, size_t b) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL %s (%zu, %zu)\n", what, a, b);
    }
}

/**
 * Fills an area with a pattern that differs from byte to byte.
 *
 * @param p     the area
 * @param n     its size
 * @param seed  where the pattern starts
 */
static void pattern(uint8_t *p, size_t n, unsigned seed) {
    for (size_t i = 0; i < n; i++) {
        p[i] = (uint8_t)(seed + i * 7);
    }
}

/**
 * memcpy and memset at every alignment of source and target and every size
 * up to MAX: the result must match the C library's, the return value must be
 * the target, and nothing around the target may change.
 */
static void test_copy_and_fill(void) {
    static uint8_t src[AREA], dst[AREA], want[AREA];

    for (size_t off = 0; off < SKEW; off++) {
        for (size_t n = 0; n <= MAX; n++) {
            /* Copy from a source at another alignment than the target. */
            pattern(src, AREA, 1);
            pattern(dst, AREA, 99);
            memcpy(want, dst, AREA);
            memcpy(want + off, src + SKEW - off, n);
            void *r = lib_memcpy(dst + off, src + SKEW - off, n);
            check(r == dst + off && memcmp(dst, want, AREA) == 0, "memcpy", off, n);

            /* Fill; only the low byte of the value counts. */
            memset(want + off, 0xA5, n);
            r = lib_memset(dst + off, 0x1A5, n);
            check(r == dst + off && memcmp(dst, want, AREA) == 0, "memset", off, n);
        }
    }
}

/**
 * memmove within one area, with the target before, on and after the source
 * by up to SKEW bytes, at every size up to MAX.
 */
static void test_move(void) {
    static uint8_t area[AREA], want[AREA];

    for (size_t n = 0; n <= MAX; n++) {
        for (int shift = -SKEW; shift <= SKEW; shift++) {
            /* The C library's memmove is the reference. */
            size_t from = AREA / 2 - MAX / 2;
            size_t to   = (size_t)((int)from + shift);
            pattern(area, AREA, 3);
            memcpy(want, area, AREA);
            memmove(want + to, want + from, n);

            void *r = lib_memmove(area + to, area + from, n);
            check(r == area + to && memcmp(area, want, AREA) == 0, "memmove", (size_t)(shift + SKEW),
                  n);
        }
    }
}

/**
 * memcmp, strlen and strcmp: signs and lengths.
 */
static void test_compare(void) {
    check(lib_memcmp("ABC", "ABC", 3) == 0, "memcmp equal", 0, 0);
    check(lib_memcmp("ABC", "ABD", 3) < 0, "memcmp less", 0, 0);
    check(lib_memcmp("\xFF", "\x01", 1) > 0, "memcmp unsigned", 0, 0);
    check(lib_memcmp("A", "B", 0) == 0, "memcmp empty", 0, 0);

    /* Long ones, which it compares eight bytes at a time. */
    char one[21] = "ABCDEFGHIJKLMNOPQRST";
    for (size_t i = 0; i < 20; i++) {
        char other[21];
        memcpy(other, one, sizeof other);
        other[i]++;
        check(lib_memcmp(one, other, 20) < 0, "memcmp long less", i, 20);
        check(lib_memcmp(other, one, 20) > 0, "memcmp long more", i, 20);
        check(lib_memcmp(one, other, i) == 0, "memcmp long equal", i, i);
    }
    check(lib_strlen("") == 0 && lib_strlen("HELLO") == 5, "strlen", 0, 0);
    check(lib_strcmp("AB", "AB") == 0, "strcmp equal", 0, 0);
    check(lib_strcmp("AB", "ABC") < 0 && lib_strcmp("B", "A") > 0, "strcmp order", 0, 0);
    check(lib_strcmp("\xFF", "A") > 0, "strcmp unsigned", 0, 0);
}

/**
 * Runs the tests.
 *
 * @return  0 if all passed, 1 if not
 */
int main(void) {
    test_copy_and_fill();
    test_move();
    test_compare();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
