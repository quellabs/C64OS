#include "kernel/selftest.h"
#include "kernel/heap.h"
#include "kernel/kernel.h"
#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"
#include <stdbool.h>
#include <stdint.h>

/**
 * Panics with a message if a self-test condition does not hold.
 *
 * @param ok    the condition
 * @param what  the panic message
 */
static void check(bool ok, const char *what) {
    if (!ok) {
        panic(what);
    }
}

/**
 * Whether two address ranges overlap.
 *
 * @param a       start of the first range
 * @param a_size  its size
 * @param b       start of the second range
 * @param b_size  its size
 * @return        true if they share at least one byte
 */
static bool overlap(uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size) {
    return a < b + b_size && b < a + a_size;
}

/**
 * Tests the page allocator: single pages and a run are distinct, aligned and
 * hold data; freeing gives everything back; over-allocating fails.
 */
static void test_pages(void) {
    uint64_t before = pages_free();

    uint64_t a   = page_alloc(1);
    uint64_t b   = page_alloc(1);
    uint64_t run = page_alloc(16);
    check(a && b && run, "PAGE SELF-TEST: ALLOCATION FAILED");
    check(a % PAGE_SIZE == 0 && b % PAGE_SIZE == 0 && run % PAGE_SIZE == 0,
          "PAGE SELF-TEST: UNALIGNED PAGE");
    check(!overlap(a, PAGE_SIZE, b, PAGE_SIZE) && !overlap(a, PAGE_SIZE, run, 16 * PAGE_SIZE)
              && !overlap(b, PAGE_SIZE, run, 16 * PAGE_SIZE),
          "PAGE SELF-TEST: PAGES OVERLAP");
    check(pages_free() == before - 18, "PAGE SELF-TEST: WRONG FREE COUNT");

    /* The memory must really be there: write all of it and read it back. */
    memset(phys_to_virt(run), 0xA5, 16 * PAGE_SIZE);
    const uint8_t *p = phys_to_virt(run);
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

/**
 * Allocates heap blocks of mixed sizes, each filled with its own number.
 *
 * @param block  receives the blocks
 * @param size   receives their sizes
 * @param round  0 for all blocks, 1 for the odd ones only (to refill gaps)
 */
static void fill_blocks(uint8_t *block[BLOCKS], size_t size[BLOCKS], int round) {
    for (int i = round; i < BLOCKS; i += round + 1) {
        size[i]  = 1 + (size_t)(i * 37 + round * 11) % 700 * (i % 5 == 0 ? 9 : 1);
        block[i] = kmalloc(size[i]);
        check(block[i] != NULL, "HEAP SELF-TEST: OUT OF MEMORY");
        check((uintptr_t)block[i] % 16 == 0, "HEAP SELF-TEST: UNALIGNED BLOCK");
        memset(block[i], i, size[i]);
    }
}

/**
 * Tests the heap: blocks of mixed sizes, freed in a pattern and refilled,
 * keep their contents apart; a large block works; nothing leaks.
 */
static void test_heap(void) {
    size_t   before = heap_used();
    uint8_t *block[BLOCKS];
    size_t   size[BLOCKS];

    check(kmalloc(0) == NULL, "HEAP SELF-TEST: KMALLOC(0) GAVE A BLOCK");

    /* Fill, free every other block, and fill those gaps again with blocks
     * of other sizes; then every block must still hold its own number. */
    fill_blocks(block, size, 0);
    for (int i = 1; i < BLOCKS; i += 2) {
        kfree(block[i]);
    }
    fill_blocks(block, size, 1);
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

/**
 * Tests the public memory map: nothing at address 0, no identity map left,
 * the BASIC area exactly MEMMAP_BASIC_SIZE of working RAM, the framebuffer
 * in place, nothing at the device registers.
 */
static void test_memmap(void) {
    uint64_t phys;

    /* Null pointers fault, and the loader's identity map is gone. */
    check(!paging_translate(0, &phys) && !paging_translate(PAGE_SIZE - 1, &phys),
          "MEMORY MAP SELF-TEST: ADDRESS 0 IS MAPPED");
    check(!paging_translate(boot_info->kernel_phys_base, &phys)
              || phys != boot_info->kernel_phys_base,
          "MEMORY MAP SELF-TEST: IDENTITY MAP STILL THERE");

    /* The BASIC area: first and last byte work, and are the RAM behind them. */
    volatile uint8_t *first = (volatile uint8_t *)(uintptr_t)MEMMAP_BASIC_BASE;
    volatile uint8_t *last  = first + MEMMAP_BASIC_SIZE - 1;

    *first = 0x64;
    *last  = 0xC6;
    check(paging_translate(MEMMAP_BASIC_BASE, &phys)
              && *(const uint8_t *)phys_to_virt(phys) == 0x64,
          "MEMORY MAP SELF-TEST: BASIC AREA START");
    check(paging_translate(MEMMAP_BASIC_BASE + MEMMAP_BASIC_SIZE - 1, &phys)
              && *(const uint8_t *)phys_to_virt(phys) == 0xC6,
          "MEMORY MAP SELF-TEST: BASIC AREA END");
    check(!paging_translate(MEMMAP_BASIC_BASE + MEMMAP_BASIC_SIZE, &phys),
          "MEMORY MAP SELF-TEST: BASIC AREA TOO BIG");
    *first = 0;
    *last  = 0;

    /* The framebuffer is at its address; device registers are not memory:
     * they are handled in software. */
    check(paging_translate(MEMMAP_FB_BASE, &phys) && phys == boot_info->framebuffer.base,
          "MEMORY MAP SELF-TEST: FRAMEBUFFER");
    check(!paging_translate(MEMMAP_DEVICES_BASE, &phys),
          "MEMORY MAP SELF-TEST: DEVICE AREA IS MAPPED");
}

/**
 * Tests address spaces: a new one has nothing in its lower half, the same
 * address there leads to other memory than in the one in use, the kernel's
 * half is the same, and giving it back loses nothing.
 */
static void test_spaces(void) {
    uint64_t           before = pages_free();
    uint64_t           home   = paging_space();
    uint64_t           other  = paging_space_new();
    uint64_t           page   = page_alloc(1);
    uint64_t           phys;
    volatile uint32_t *word = (volatile uint32_t *)(uintptr_t)MEMMAP_BASIC_BASE;
    check(other && page, "ADDRESS SPACE SELF-TEST: OUT OF MEMORY");

    /* Nothing of this space's lower half is in the other one. */
    *word = 0x64;
    paging_space_use(other);
    check(!paging_translate(MEMMAP_BASIC_BASE, &phys)
              && !paging_translate(MEMMAP_SCREEN_TEXT, &phys),
          "ADDRESS SPACE SELF-TEST: NOT EMPTY");
    check(paging_translate(MEMMAP_FB_BASE, &phys) && phys == boot_info->framebuffer.base,
          "ADDRESS SPACE SELF-TEST: NO FRAMEBUFFER");

    /* The same address, two memories. */
    check(paging_map(MEMMAP_BASIC_BASE, page, PAGE_WRITABLE), "ADDRESS SPACE SELF-TEST: MAPPING");
    *word = 0xC6;
    paging_space_use(home);
    check(*word == 0x64, "ADDRESS SPACE SELF-TEST: MEMORY IS SHARED");
    check(*(const uint32_t *)phys_to_virt(page) == 0xC6, "ADDRESS SPACE SELF-TEST: WRONG MEMORY");

    *word = 0;
    paging_space_free(other);
    page_free(page, 1);
    check(pages_free() == before, "ADDRESS SPACE SELF-TEST: PAGES LOST");
}

/**
 * Runs the memory self-tests at boot. Leaves the allocators as it found them,
 * except for pages the heap keeps for later use; panics on any failure.
 */
void selftest_memory(void) {
    test_pages();
    test_heap();
    test_memmap();
    test_spaces();
}
