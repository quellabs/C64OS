#include "arch/x86_64/paging.h"
#include "lib/lib.h"

#define PTE_PRESENT     0x001ULL
#define PTE_LARGE       0x080ULL                /* 1 GiB or 2 MiB page */
#define PTE_ADDR_MASK   0x000FFFFFFFFFF000ULL
#define LOWER_HALF_END  0x0000800000000000ULL
#define ENTRIES         512

static uint64_t          *pml4;
static uint64_t           pml4_phys;
static page_table_alloc_t alloc_table;

static unsigned index_of(uint64_t va, int level) {   /* level 4 = PML4 ... 1 = PT */
    return (unsigned)(va >> (12 + 9 * (level - 1))) % ENTRIES;
}

static uint64_t *table_at(uint64_t entry) {
    return phys_to_virt(entry & PTE_ADDR_MASK);
}

static void load_cr3(uint64_t value) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(value) : "memory");
}

void paging_init(uint64_t pml4_address, page_table_alloc_t alloc) {
    pml4_phys   = pml4_address;
    pml4        = phys_to_virt(pml4_address);
    alloc_table = alloc;

    /* The identity map's tables stay in use: the window shares them. */
    for (unsigned i = 0; i < ENTRIES / 2; i++) {
        pml4[i] = 0;
    }
    load_cr3(pml4_phys);    /* flushes the old translations */
}

/* The table entry `index` of `table` points to; creates it if create is set. */
static uint64_t *next_table(uint64_t *table, unsigned index, bool create) {
    if (!(table[index] & PTE_PRESENT)) {
        if (!create) {
            return NULL;
        }
        uint64_t page = alloc_table();
        if (!page) {
            return NULL;
        }
        memset(phys_to_virt(page), 0, 4096);
        /* Permissions are decided by the last level; the upper ones allow all. */
        table[index] = page | PTE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    } else if (table[index] & PTE_LARGE) {
        return NULL;
    }
    return table_at(table[index]);
}

bool paging_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    if (virt >= LOWER_HALF_END || virt % 4096 != 0 || phys % 4096 != 0) {
        return false;
    }
    uint64_t *table = pml4;
    for (int level = 4; level > 1 && table; level--) {
        table = next_table(table, index_of(virt, level), true);
    }
    if (!table || (table[index_of(virt, 1)] & PTE_PRESENT)) {
        return false;
    }
    table[index_of(virt, 1)] = phys | PTE_PRESENT | (flags & (PAGE_WRITABLE | PAGE_USER));
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return true;
}

bool paging_translate(uint64_t virt, uint64_t *phys) {
    const uint64_t *table = pml4;
    for (int level = 4; level >= 1; level--) {
        uint64_t entry = table[index_of(virt, level)];
        if (!(entry & PTE_PRESENT)) {
            return false;
        }
        if (level == 1 || (entry & PTE_LARGE)) {
            uint64_t page_size = 1ULL << (12 + 9 * (level - 1));
            *phys = (entry & PTE_ADDR_MASK & ~(page_size - 1)) + virt % page_size;
            return true;
        }
        table = table_at(entry);
    }
    return false;
}
