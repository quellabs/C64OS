#include "kernel/selftest.h"
#include "kernel/heap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "lib/lib.h"
#include <stdbool.h>
#include <stdint.h>

static void check(bool ok, const char *what) {
    if (!ok) {
        panic(what);
    }
}

static bool overlap(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size) {
    return a < b + b_size && b < a + a_size;
}

static void test_pages(void) {
    uint64_t before = pages_free();

    uint64_t a   = page_alloc(1);
    uint64_t b   = page_alloc(1);
    uint64_t run = page_alloc(16);
    check(a && b && run, "PAGE SELF-TEST: ALLOCATION FAILED");
    check(a % PAGE_SIZE == 0 && b % PAGE_SIZE == 0 && run % PAGE_SIZE == 0,
          "PAGE SELF-TEST: UNALIGNED PAGE");
    check(!overlap(a, PAGE_SIZE, b, PAGE_SIZE)
          && !overlap(a, PAGE_SIZE, run, 16 * PAGE_SIZE)
          && !overlap(b, PAGE_SIZE, run, 16 * PAGE_SIZE),
          "PAGE SELF-TEST: PAGES OVERLAP");
    check(pages_free() == before - 18, "PAGE SELF-TEST: WRONG FREE COUNT");

    /* The memory must really be there: write all of it and read it back. */
    memset((void *)(uintptr_t)run, 0xA5, 16 * PAGE_SIZE);
    const uint8_t *p = (const uint8_t *)(uintptr_t)run;
    for (uint64_t i = 0; i < 16 * PAGE_SIZE; i++) {
        check(p[i] == 0xA5, "PAGE SELF-TEST: MEMORY DOES NOT HOLD DATA");
    }

    page_free(run, 16);
    page_free(b, 1);
    page_free(a, 1);
    check(pages_free() == before, "PAGE SELF-TEST: PAGES LOST");
    check(page_alloc(before + 1) == 0, "PAGE SELF-TEST: ALLOCATED MORE THAN FREE");
}

#define BLOCKS 64

static void test_heap(void) {
    size_t before = heap_used();
    uint8_t *block[BLOCKS];
    size_t   size[BLOCKS];

    check(kmalloc(0) == NULL, "HEAP SELF-TEST: KMALLOC(0) GAVE A BLOCK");

    /* Blocks of mixed sizes, each filled with its own number. */
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < BLOCKS; i++) {
            if (round == 1 && i % 2 == 0) {
                continue;               /* round 2 refills the gaps left below */
            }
            size[i]  = 1 + (size_t)(i * 37 + round * 11) % 700 * (i % 5 == 0 ? 9 : 1);
            block[i] = kmalloc(size[i]);
            check(block[i] != NULL, "HEAP SELF-TEST: OUT OF MEMORY");
            check((uintptr_t)block[i] % 16 == 0, "HEAP SELF-TEST: UNALIGNED BLOCK");
            memset(block[i], i, size[i]);
        }
        if (round == 0) {
            for (int i = 1; i < BLOCKS; i += 2) {
                kfree(block[i]);
            }
        }
    }
    for (int i = 0; i < BLOCKS; i++) {
        for (size_t j = 0; j < size[i]; j++) {
            check(block[i][j] == (uint8_t)i, "HEAP SELF-TEST: BLOCKS OVERLAP");
        }
    }
    for (int i = 0; i < BLOCKS; i++) {
        kfree(block[i]);
    }

    /* A block bigger than one growth step. */
    uint8_t *big = kmalloc(200 * 1024);
    check(big != NULL, "HEAP SELF-TEST: LARGE BLOCK FAILED");
    memset(big, 0x5A, 200 * 1024);
    kfree(big);

    check(heap_used() == before, "HEAP SELF-TEST: MEMORY LEAKED");
}

void selftest_memory(void) {
    test_pages();
    test_heap();
}
