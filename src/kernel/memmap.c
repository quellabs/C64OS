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
 * Takes back the physical page of a page table (callback for paging_init).
 *
 * @param page  physical address of the page
 */
static void free_page_table(uint64_t page) {
    page_free(page, 1);
}

/**
 * Unmaps a range of the lower half and frees its pages. Pages not mapped
 * are skipped.
 *
 * @param base  start, page-aligned
 * @param size  length in bytes
 */
void memmap_remove(uint64_t base, uint64_t size) {
    for (uint64_t va = base; va < base + size; va += PAGE_SIZE) {
        uint64_t phys;
        if (paging_unmap(va, &phys)) {
            page_free(phys, 1);
        }
    }
}

/**
 * Backs a range of the lower half with fresh, zeroed, writable pages.
 *
 * @param base   start, page-aligned
 * @param size   length in bytes, a multiple of PAGE_SIZE
 * @param flags  PAGE_USER for program memory, 0 for the kernel's own
 * @return       false if memory ran out (what was mapped is undone)
 */
bool memmap_add(uint64_t base, uint64_t size, uint64_t flags) {
    for (uint64_t va = base; va < base + size; va += PAGE_SIZE) {
        uint64_t page = page_alloc(1);
        if (!page) {
            memmap_remove(base, va - base);
            return false;
        }

        memset(phys_to_virt(page), 0, PAGE_SIZE);
        if (!paging_map(va, page, PAGE_WRITABLE | flags)) {
            page_free(page, 1);
            memmap_remove(base, va - base);
            return false;
        }
    }
    return true;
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
        if (!paging_map_kernel(MEMMAP_FB_BASE + off, (fb->base & ~(uint64_t)(PAGE_SIZE - 1)) + off,
                               PAGE_WRITABLE | PAGE_WC)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE FRAMEBUFFER");
        }
    }
}

/* The framebuffer comes after the device registers, under the same PML4
 * entry, so mapping either adds none to the top page tables. */
_Static_assert(MEMMAP_FB_BASE >= MMIO_END && MEMMAP_FB_BASE >> 39 == MMIO_BASE >> 39
                   && (MEMMAP_FB_BASE + MEMMAP_FB_MAX - 1) >> 39 == MMIO_BASE >> 39,
               "the framebuffer is not where the device registers end");

/**
 * Takes over the page tables, removes the loader's identity map and maps
 * the framebuffer. The public areas are each task's own (tasks_map).
 * Needs the page allocator;
 * panics if memory runs out.
 *
 * @param bi  the boot info
 */
void memmap_init(const boot_info_t *bi) {
    paging_init(bi->page_tables, alloc_page_table, free_page_table);
    map_framebuffer(&bi->framebuffer);
}
