#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"

static uint64_t alloc_page_table(void) {
    return page_alloc(1);
}

/* Backs [base, base + size) with fresh, zeroed pages. */
static void map_ram(uint64_t base, uint64_t size) {
    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        uint64_t page = page_alloc(1);
        if (!page) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE BASIC AREA");
        }
        memset(phys_to_virt(page), 0, PAGE_SIZE);
        if (!paging_map(base + off, page, PAGE_WRITABLE | PAGE_USER)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE BASIC AREA");
        }
    }
}

/* Maps the physical framebuffer at MEMMAP_FB_BASE. */
static void map_framebuffer(const framebuffer_t *fb) {
    uint64_t size = (fb->size + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (size > MEMMAP_FB_MAX) {
        size = MEMMAP_FB_MAX;
    }
    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        if (!paging_map(MEMMAP_FB_BASE + off, (fb->base & ~(uint64_t)(PAGE_SIZE - 1)) + off,
                        PAGE_WRITABLE | PAGE_USER)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE FRAMEBUFFER");
        }
    }
}

void memmap_init(const boot_info_t *bi) {
    paging_init(bi->page_tables, alloc_page_table);
    map_ram(MEMMAP_BASIC_BASE, MEMMAP_BASIC_SIZE);
    map_framebuffer(&bi->framebuffer);
    /* MEMMAP_DEVICES_BASE stays unmapped: device registers are handled in
     * software (BASIC dispatch, system calls), not by memory. */
}
