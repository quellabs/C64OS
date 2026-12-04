#include "kernel/pages.h"
#include "kernel/panic.h"
#include "arch/x86_64/paging.h"
#include "lib/lib.h"
#include <stdbool.h>

static uint64_t *bitmap;        /* bit n set: page n is in use (or is not RAM) */
static uint64_t  page_count;    /* pages the bitmap covers */
static uint64_t  free_count;
static uint64_t  search_start;  /* there is no free page below this one */

/**
 * Whether the OS may use memory of a memory-map type: free memory, and the
 * firmware's boot-services memory, which is free once the loader has left
 * the firmware.
 *
 * @param type  a BOOT_MEM_* type
 * @return      true if the page allocator may hand it out
 */
static bool is_usable(uint32_t type) {
    return type == BOOT_MEM_CONVENTIONAL
        || type == BOOT_MEM_BOOT_SERVICES_CODE
        || type == BOOT_MEM_BOOT_SERVICES_DATA;
}

/**
 * Whether a page is in use, according to the bitmap.
 *
 * @param page  page number (physical address / PAGE_SIZE)
 * @return      true if the page is in use or is not usable RAM
 */
static bool is_used(uint64_t page) {
    return (bitmap[page / 64] >> (page % 64)) & 1;
}

/**
 * Marks a run of pages as used or free, keeping the free count right. Pages
 * beyond the end of the bitmap are ignored.
 *
 * @param first  first page number
 * @param n      number of pages
 * @param used   true to mark them used, false to mark them free
 */
static void mark(uint64_t first, uint64_t n, bool used) {
    for (uint64_t p = first; p < first + n && p < page_count; p++) {
        if (is_used(p) != used) {
            bitmap[p / 64] ^= 1ULL << (p % 64);
            if (used) {
                free_count--;
            } else {
                free_count++;
            }
        }
    }
}

/**
 * A descriptor of the boot memory map.
 *
 * @param bi  the boot info
 * @param i   descriptor index
 * @return    the descriptor, through the physical memory window
 */
static const boot_memory_descriptor_t *descriptor(const boot_info_t *bi, uint64_t i) {
    return phys_to_virt(bi->memory_map + i * bi->memory_map_desc_size);
}

/**
 * The number of pages the bitmap must cover: everything up to the end of
 * the highest usable region.
 *
 * @param bi     the boot info
 * @param count  number of memory map descriptors
 * @return       the page count
 */
static uint64_t highest_usable_page(const boot_info_t *bi, uint64_t count) {
    uint64_t pages = 0;
    for (uint64_t i = 0; i < count; i++) {
        const boot_memory_descriptor_t *d   = descriptor(bi, i);
        uint64_t                        end = d->physical_start / PAGE_SIZE + d->page_count;
        if (is_usable(d->type) && end > pages) {
            pages = end;
        }
    }
    return pages;
}

/**
 * Finds a place for the bitmap: the start of the first free region big
 * enough for it. Page 0 stays reserved, so a region at 0 starts at page 1.
 *
 * @param bi            the boot info
 * @param count         number of memory map descriptors
 * @param bitmap_pages  the bitmap's size in pages
 * @return              its first page; panics if there is no room
 */
static uint64_t place_bitmap(const boot_info_t *bi, uint64_t count, uint64_t bitmap_pages) {
    for (uint64_t i = 0; i < count; i++) {
        const boot_memory_descriptor_t *d     = descriptor(bi, i);
        uint64_t                        first = d->physical_start / PAGE_SIZE;
        uint64_t                        end   = first + d->page_count;
        if (first == 0) {
            first = 1;
        }
        if (d->type == BOOT_MEM_CONVENTIONAL && end > first && end - first >= bitmap_pages) {
            return first;
        }
    }
    panic("?OUT OF MEMORY ERROR: NO ROOM FOR THE PAGE BITMAP");
}

/**
 * Builds the bitmap from the boot memory map. The bitmap goes at the start
 * of the first free region large enough for it. Call once, after the kernel's
 * own GDT and IDT are loaded (the firmware's live in boot-services memory).
 *
 * @param bi  the boot info
 */
void pages_init(const boot_info_t *bi) {
    uint64_t count = bi->memory_map_size / bi->memory_map_desc_size;

    /* One bit per page, rounded up to whole pages. */
    page_count            = highest_usable_page(bi, count);
    uint64_t bitmap_pages = (page_count + 8 * PAGE_SIZE - 1) / (8 * PAGE_SIZE);
    uint64_t bitmap_page  = place_bitmap(bi, count, bitmap_pages);
    bitmap                = phys_to_virt(bitmap_page * PAGE_SIZE);

    /* Everything starts out used; then free the usable regions, and take
     * back page 0 and the bitmap's own pages. */
    memset(bitmap, 0xFF, bitmap_pages * PAGE_SIZE);
    free_count = 0;
    for (uint64_t i = 0; i < count; i++) {
        const boot_memory_descriptor_t *d = descriptor(bi, i);
        if (is_usable(d->type)) {
            mark(d->physical_start / PAGE_SIZE, d->page_count, false);
        }
    }
    mark(0, 1, true);
    mark(bitmap_page, bitmap_pages, true);
    search_start = 1;
}

/**
 * Allocates physically contiguous pages, first fit. The contents are not
 * cleared.
 *
 * @param count  number of pages
 * @return       physical address of the first page, or 0 if no run of count
 *               free pages exists (or count is 0)
 */
uint64_t page_alloc(uint64_t count) {
    if (count == 0 || count > free_count) {
        return 0;
    }

    /* Look for count free pages in a row, skipping whole bitmap words of
     * used pages at once. */
    uint64_t run        = 0;
    uint64_t first_free = page_count; /* lowest free page seen in this scan */
    for (uint64_t p = search_start; p < page_count; p++) {
        if (p % 64 == 0 && bitmap[p / 64] == ~0ULL) {
            p += 63;
            run = 0;
            continue;
        }
        if (is_used(p)) {
            run = 0;
            continue;
        }
        if (first_free == page_count) {
            first_free = p;
        }
        /* Found: take them. The next search can start at the first free
         * page, unless these were it. */
        if (++run == count) {
            uint64_t first = p + 1 - count;
            mark(first, count, true);
            search_start = first == first_free ? p + 1 : first_free;
            return first * PAGE_SIZE;
        }
    }
    return 0;
}

/**
 * Returns pages to the allocator. Panics if the address is bad or any page
 * is not in use.
 *
 * @param addr   physical address of the first page, page-aligned
 * @param count  number of pages
 */
void page_free(uint64_t addr, uint64_t count) {
    uint64_t first = addr / PAGE_SIZE;
    if (addr % PAGE_SIZE != 0 || first + count > page_count || first + count < first) {
        panic("PAGE_FREE: BAD ADDRESS");
    }

    for (uint64_t p = first; p < first + count; p++) {
        if (!is_used(p)) {
            panic("PAGE_FREE: PAGE IS NOT IN USE");
        }
    }

    mark(first, count, false);
    if (first < search_start) {
        search_start = first;
    }
}

/**
 * Number of free pages.
 *
 * @return  free pages, PAGE_SIZE bytes each
 */
uint64_t pages_free(void) {
    return free_count;
}
