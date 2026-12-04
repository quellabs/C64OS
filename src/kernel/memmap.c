#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"

/**
 * Supplies a physical page for a new page table (callback for paging_init).
 *
 * @return  physical address of the page, or 0 if memory has run out
 */
static uint64_t alloc_page_table(void) {
    return page_alloc(1);
}

/**
 * Backs a range of the public map with fresh, zeroed, user-accessible RAM.
 * Panics if memory runs out.
 *
 * @param base  start of the range, page-aligned
 * @param size  size of the range in bytes
 */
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

/**
 * Maps the physical framebuffer at MEMMAP_FB_BASE (at most MEMMAP_FB_MAX
 * bytes), write-combining, for the kernel only: programs draw in screen
 * memory, which the kernel scans and draws (a program drawing on the
 * framebuffer itself would fight that). Panics if a page table cannot be
 * allocated.
 *
 * @param fb  the framebuffer
 */
static void map_framebuffer(const framebuffer_t *fb) {
    uint64_t size = (fb->size + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    if (size > MEMMAP_FB_MAX) {
        size = MEMMAP_FB_MAX;
    }

    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        if (!paging_map(MEMMAP_FB_BASE + off, (fb->base & ~(uint64_t)(PAGE_SIZE - 1)) + off,
                        PAGE_WRITABLE | PAGE_WC)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE FRAMEBUFFER");
        }
    }
}

/**
 * Takes over the page tables, removes the loader's identity map and maps the
 * public areas: the BASIC area and the framebuffer. Needs the page allocator;
 * panics if memory runs out.
 *
 * @param bi  the boot info
 */
void memmap_init(const boot_info_t *bi) {
    paging_init(bi->page_tables, alloc_page_table);
    map_ram(MEMMAP_BASIC_BASE, MEMMAP_BASIC_SIZE);
    map_framebuffer(&bi->framebuffer);
    /* MEMMAP_DEVICES_BASE stays unmapped: device registers are handled in
     * software (BASIC dispatch, system calls), not by memory. */
}
