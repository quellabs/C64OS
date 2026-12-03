#include "boot/paging.h"
#include "lib/lib.h"

#define PAGE_SIZE       0x1000ULL
#define LARGE_PAGE_SIZE 0x200000ULL         /* 2 MiB */
#define GIB             0x40000000ULL
#define PML4_SPAN       0x8000000000ULL     /* 512 GiB per PML4 entry */

#define PTE_PRESENT     0x001ULL
#define PTE_WRITABLE    0x002ULL
#define PTE_LARGE       0x080ULL            /* in a PD entry: maps 2 MiB */
#define PTE_ADDR_MASK   0x000FFFFFFFFFF000ULL

/* Page-table pages come from one block allocated up front. */
static uint64_t *pool;
static uint64_t  pool_pages, pool_used;

static uint64_t *alloc_table(void) {
    if (pool_used >= pool_pages) {
        return NULL;
    }
    return pool + 512 * pool_used++;    /* the pool was zeroed on allocation */
}

/* Returns the table that entry `index` of `table` points to, creating it. */
static uint64_t *next_table(uint64_t *table, unsigned index) {
    if (!(table[index] & PTE_PRESENT)) {
        const uint64_t *t = alloc_table();
        if (!t) {
            return NULL;
        }
        table[index] = (uint64_t)(uintptr_t)t | PTE_PRESENT | PTE_WRITABLE;
    }
    return (uint64_t *)(uintptr_t)(table[index] & PTE_ADDR_MASK);
}

static unsigned index_of(uint64_t va, int level) {   /* level 4 = PML4 ... 1 = PT */
    return (unsigned)(va >> (12 + 9 * (level - 1))) & 511;
}

static int map_2m(uint64_t *pml4, uint64_t va, uint64_t pa) {
    uint64_t *pdpt = next_table(pml4, index_of(va, 4));
    uint64_t *pd   = pdpt ? next_table(pdpt, index_of(va, 3)) : NULL;
    if (!pd) {
        return -1;
    }
    pd[index_of(va, 2)] = pa | PTE_PRESENT | PTE_WRITABLE | PTE_LARGE;
    return 0;
}

static int map_4k(uint64_t *pml4, uint64_t va, uint64_t pa) {
    uint64_t *pdpt = next_table(pml4, index_of(va, 4));
    uint64_t *pd   = pdpt ? next_table(pdpt, index_of(va, 3)) : NULL;
    uint64_t *pt   = pd ? next_table(pd, index_of(va, 2)) : NULL;
    if (!pt) {
        return -1;
    }
    pt[index_of(va, 1)] = pa | PTE_PRESENT | PTE_WRITABLE;
    return 0;
}

uint64_t paging_build(EFI_BOOT_SERVICES *bs, uint64_t identity_limit, uint64_t window_base,
                      uint64_t kernel_virt, uint64_t kernel_phys, uint64_t kernel_size) {
    identity_limit = (identity_limit + GIB - 1) & ~(GIB - 1);

    /* Upper bound on the tables needed: one PD per GiB and one PDPT per
     * 512 GiB for the identity map; for the kernel one PT per 2 MiB plus a
     * PDPT, PD and a spare PT for an unaligned start; and the PML4. */
    uint64_t kernel_pts = kernel_size / LARGE_PAGE_SIZE + 2;
    pool_pages = 1
               + identity_limit / GIB
               + identity_limit / PML4_SPAN + 1
               + 2 + kernel_pts;
    pool_used = 0;

    uint64_t addr;
    if (EFI_ERROR(bs->AllocatePages(AllocateAnyPages, EfiLoaderData, pool_pages, &addr))) {
        return 0;
    }
    pool = (uint64_t *)(uintptr_t)addr;
    memset(pool, 0, pool_pages * PAGE_SIZE);

    uint64_t *pml4 = alloc_table();
    if (!pml4) {
        return 0;
    }
    for (uint64_t pa = 0; pa < identity_limit; pa += LARGE_PAGE_SIZE) {
        if (map_2m(pml4, pa, pa) != 0) {
            return 0;
        }
    }
    /* The same memory again at window_base: point the PML4 entries there at
     * the identity map's tables (window_base is 512 GiB aligned). */
    unsigned window = index_of(window_base, 4);
    for (unsigned i = 0; i * PML4_SPAN < identity_limit; i++) {
        pml4[window + i] = pml4[i];
    }

    for (uint64_t off = 0; off < kernel_size; off += PAGE_SIZE) {
        if (map_4k(pml4, kernel_virt + off, kernel_phys + off) != 0) {
            return 0;
        }
    }

    return (uint64_t)(uintptr_t)pml4;
}

void paging_activate(uint64_t pml4) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(pml4) : "memory");
}
