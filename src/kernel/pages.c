#include "kernel/pages.h"
#include "kernel/panic.h"
#include "lib/lib.h"
#include <stdbool.h>

static uint64_t *bitmap;        /* bit n set: page n is in use (or is not RAM) */
static uint64_t  page_count;    /* pages the bitmap covers */
static uint64_t  free_count;
static uint64_t  search_start;  /* there is no free page below this one */

static bool is_usable(uint32_t type) {
    return type == BOOT_MEM_CONVENTIONAL
        || type == BOOT_MEM_BOOT_SERVICES_CODE
        || type == BOOT_MEM_BOOT_SERVICES_DATA;
}

static bool is_used(uint64_t page) {
    return (bitmap[page / 64] >> (page % 64)) & 1;
}

/* Marks pages [first, first + n) as used or free, keeping free_count right. */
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

static const boot_memory_descriptor_t *descriptor(const boot_info_t *bi, uint64_t i) {
    return (const boot_memory_descriptor_t *)(uintptr_t)
        (bi->memory_map + i * bi->memory_map_desc_size);
}

void pages_init(const boot_info_t *bi) {
    uint64_t count = bi->memory_map_size / bi->memory_map_desc_size;

    /* The bitmap covers everything up to the end of the highest usable region. */
    page_count = 0;
    for (uint64_t i = 0; i < count; i++) {
        const boot_memory_descriptor_t *d = descriptor(bi, i);
        uint64_t end = d->physical_start / PAGE_SIZE + d->page_count;
        if (is_usable(d->type) && end > page_count) {
            page_count = end;
        }
    }

    /* Put the bitmap itself at the start of the first free region big enough. */
    uint64_t bitmap_pages = (page_count + 8 * PAGE_SIZE - 1) / (8 * PAGE_SIZE);
    uint64_t bitmap_page = 0;
    for (uint64_t i = 0; i < count && bitmap_page == 0; i++) {
        const boot_memory_descriptor_t *d = descriptor(bi, i);
        uint64_t first = d->physical_start / PAGE_SIZE;
        uint64_t end   = first + d->page_count;
        if (first == 0) {
            first = 1;                  /* page 0 stays reserved */
        }
        if (d->type == BOOT_MEM_CONVENTIONAL && end > first && end - first >= bitmap_pages) {
            bitmap_page = first;
        }
    }
    if (bitmap_page == 0) {
        panic("?OUT OF MEMORY ERROR: NO ROOM FOR THE PAGE BITMAP");
    }
    bitmap = (uint64_t *)(uintptr_t)(bitmap_page * PAGE_SIZE);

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

uint64_t page_alloc(uint64_t count) {
    if (count == 0 || count > free_count) {
        return 0;
    }
    uint64_t run = 0;
    uint64_t first_free = page_count;   /* lowest free page seen in this scan */
    for (uint64_t p = search_start; p < page_count; p++) {
        if (p % 64 == 0 && bitmap[p / 64] == ~0ULL) {
            p += 63;                    /* skip 64 used pages at once */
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
        if (++run == count) {
            uint64_t first = p + 1 - count;
            mark(first, count, true);
            search_start = first == first_free ? p + 1 : first_free;
            return first * PAGE_SIZE;
        }
    }
    return 0;
}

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

uint64_t pages_free(void) {
    return free_count;
}
