/*
 * MEMORY.PRG: shows the memory and program calls at work, and checks them.
 * Grows and shrinks the heap, and tries calls that must fail. It leaves
 * 8 MiB of heap behind on purpose, for the kernel to free: the free RAM it
 * prints must be the same on every run from the second on (the first run's
 * page tables stay).
 * Each check prints OK or FAIL; the exit code is the number of failures.
 */
#include "sdk/sixtyfour.h"
#include "sdk/check.h"
#include "lib/lib.h"

#define KERNEL_IMAGE 0xFFFFFFFF80000000ULL /* kernel memory: out of reach */
#define MIB          (1024 * 1024)

/**
 * Whether every byte in a block of memory is zero.
 *
 * @param p     the block
 * @param size  its size in bytes
 * @return      1 if all are zero, else 0
 */
static int all_zero(const uint8_t *p, uint64_t size) {
    for (uint64_t i = 0; i < size; i++) {
        if (p[i]) {
            return 0;
        }
    }
    return 1;
}

/**
 * Checks where the heap starts, and that it starts empty.
 *
 * @param info  receives the heap's description
 */
static void check_heap_start(kernal_mem_info_t *info) {
    check("MEM INFO", k_mem_info(info), 0);
    k_puts("FREE RAM: ");
    put_number((int64_t)(info->free_bytes / 1024));
    k_puts(" KB\n");

    check("HEAP STARTS EMPTY", (int64_t)(info->heap_end - info->heap_start), 0);
    check("HEAP PAGE-ALIGNED", (int64_t)(info->heap_start & 0xFFF), 0);
    check("HEAP AFTER THE IMAGE", info->heap_start > 0x04000000, 1);
    check("HEAP LIMIT BELOW THE STACK", (int64_t)info->heap_limit, 0x0FF00000 - 4096);
}

/**
 * Grows the heap in two steps, uses the memory, and checks what the kernel
 * says about it.
 *
 * @param start  where the heap starts
 */
static void check_growing(uint64_t start) {
    kernal_mem_info_t before, after;

    /* A first block, not a whole number of pages: zeroed, and usable. */
    uint8_t *block = k_mem_grow(10000);
    check("GROW 10000 BYTES", (int64_t)(uintptr_t)block, (int64_t)start);
    check("NEW MEMORY IS ZERO", all_zero(block, 10000), 1);
    memset(block, 0x5A, 10000);
    check("GROW 0: THE END", (int64_t)(uintptr_t)k_mem_grow(0), (int64_t)start + 10000);

    /* A megabyte more takes about a megabyte of RAM. */
    k_mem_info(&before);
    uint8_t *more = k_mem_grow(MIB);
    k_mem_info(&after);
    check("GROW 1 MB", (int64_t)(uintptr_t)more, (int64_t)start + 10000);
    more[MIB - 1] = 1;
    check("HEAP END MOVED", (int64_t)after.heap_end, (int64_t)start + 10000 + MIB);
    check("1 MB OF RAM TAKEN", before.free_bytes - after.free_bytes >= MIB, 1);
}

/**
 * Shrinks the heap back to empty, grows it again, and tries sizes that must
 * fail.
 *
 * @param start  where the heap starts
 */
static void check_shrinking(uint64_t start) {
    kernal_mem_info_t info;

    /* Back to empty; memory added again is zeroed again. */
    check("SHRINK TO EMPTY", (int64_t)(uintptr_t)k_mem_grow(-(10000 + MIB)),
          (int64_t)start + 10000 + MIB);
    k_mem_info(&info);
    check("HEAP IS EMPTY", (int64_t)(info.heap_end - info.heap_start), 0);
    const uint8_t *again = k_mem_grow(4096);
    check("ZERO AGAIN", all_zero(again, 4096), 1);

    /* Below the start and past the limit are refused. */
    check("SHRINK BELOW THE START", (int64_t)(uintptr_t)k_mem_grow(-8192), 0);
    check("GROW PAST THE LIMIT", (int64_t)(uintptr_t)k_mem_grow(200LL * MIB), 0);
    check("MEM INFO IN KERNEL MEMORY", k_mem_info((kernal_mem_info_t *)(uintptr_t)KERNEL_IMAGE),
          KERNAL_ERR_BAD_ARGUMENT);
}

/**
 * Checks k_run: a program cannot start another, since it occupies the one
 * program area.
 */
static void check_run(void) {
    kernal_run_info_t info;

    check("RUN FROM A PROGRAM", k_run("HELLO", &info), KERNAL_ERR_BUSY);
    check("RUN, INFO IN KERNEL MEMORY",
          k_run("HELLO", (kernal_run_info_t *)(uintptr_t)KERNEL_IMAGE), KERNAL_ERR_BAD_ARGUMENT);
    check("RUN, PATH IN KERNEL MEMORY", k_run((const char *)(uintptr_t)KERNEL_IMAGE, &info),
          KERNAL_ERR_BAD_ARGUMENT);
}

/**
 * Runs the checks and leaves 8 MiB of heap for the kernel to free.
 *
 * @return  the number of failed checks
 */
int main(void) {
    kernal_mem_info_t info;

    check_heap_start(&info);
    check_growing(info.heap_start);
    check_shrinking(info.heap_start);
    check_run();
    k_mem_grow(8 * MIB);

    k_color(K_LIGHT_BLUE, K_BLUE);
    k_puts(check_failures() ? "SOME CHECKS FAILED\n" : "ALL CHECKS PASSED\n");
    return check_failures();
}
