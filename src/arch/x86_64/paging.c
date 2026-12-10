#include "arch/x86_64/paging.h"
#include "arch/x86_64/cpu.h"
#include "lib/lib.h"

#define PTE_PRESENT    0x001ULL
#define PTE_LARGE      0x080ULL /* 1 GiB or 2 MiB page */
#define PTE_ADDR_MASK  0x000FFFFFFFFFF000ULL
#define LOWER_HALF_END 0x0000800000000000ULL
#define ENTRIES        512
#define MSR_PAT        0x277
#define PAT_ENTRY1     0xFF00ULL /* the memory type pages with only PWT set get */
#define PAT_WC         0x0100ULL /* entry 1 = 01h: write-combining (SDM vol. 3, 13.12.2) */
#define MSR_EFER       0xC0000080
#define EFER_NXE       0x800      /* the no-execute bit in page tables is used */
#define CPUID_NX       0x00100000 /* CPUID 80000001h, EDX bit 20: NX is there */
#define CR0_WP         0x10000    /* write protect: ring 0 too obeys read-only pages */

static uint64_t          *pml4;
static uint64_t           pml4_phys;
static page_table_alloc_t alloc_table;
static page_table_free_t  free_table;
static uint64_t           flag_mask = PAGE_WRITABLE | PAGE_USER | PAGE_NOCACHE; /* map_page keeps */

/**
 * Makes page protection hold for the kernel too: read-only pages are
 * read-only in ring 0 (CR0.WP), and, where the processor has it, pages
 * can be marked not executable (EFER.NXE; without it bit 63 of an entry
 * is reserved, so PAGE_NOEXEC is dropped). KERNAL extensions rely on both
 * (kernel/kxt_load.c).
 */
static void enable_protection(void) {
    uint64_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 | CR0_WP) : "memory");

    /* The extended leaves must reach 80000001h before it can be asked. */
    uint32_t a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000000), "c"(0));
    if (a < 0x80000001) {
        return;
    }
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0x80000001), "c"(0));
    if (d & CPUID_NX) {
        cpu_write_msr(MSR_EFER, cpu_read_msr(MSR_EFER) | EFER_NXE);
        flag_mask |= PAGE_NOEXEC;
    }
}

/**
 * Index into one level of the page tables for a virtual address.
 *
 * @param va     virtual address
 * @param level  4 = PML4, 3 = PDPT, 2 = PD, 1 = PT
 * @return       entry index, 0-511
 */
static unsigned index_of(uint64_t va, int level) {
    return (unsigned)(va >> (12 + 9 * (level - 1))) % ENTRIES;
}

/**
 * Kernel pointer to the page table a table entry points to.
 *
 * @param entry  a present page-table entry
 * @return       the table, through the physical memory window
 */
static uint64_t *table_at(uint64_t entry) {
    return phys_to_virt(entry & PTE_ADDR_MASK);
}

/**
 * Loads CR3, switching page tables and flushing all non-global translations.
 *
 * @param value  physical address of the PML4
 */
static void load_cr3(uint64_t value) {
    __asm__ volatile("mov %0, %%cr3" : : "r"(value) : "memory");
}

/**
 * Takes over the loader's page tables and removes the identity map, leaving
 * the lower half of the address space empty. Call only once nothing uses
 * identity-mapped addresses any more.
 *
 * @param pml4_address  physical address of the loader's PML4
 * @param alloc         supplies physical pages for new page tables
 * @param release       takes them back
 */
void paging_init(uint64_t pml4_address, page_table_alloc_t alloc, page_table_free_t release) {
    pml4_phys   = pml4_address;
    pml4        = phys_to_virt(pml4_address);
    alloc_table = alloc;
    free_table  = release;

    /* PAT entry 1 (PWT set, PCD clear) becomes write-combining instead of
     * write-through, for PAGE_WC. Nothing has used PWT alone so far; every
     * x86-64 processor has the PAT. Writes to a write-combining page are
     * gathered and sent in bursts: drawing on a framebuffer gets many
     * times faster than through uncached memory, the firmware's usual
     * type for it. */
    uint64_t pat = cpu_read_msr(MSR_PAT);
    cpu_write_msr(MSR_PAT, (pat & ~PAT_ENTRY1) | PAT_WC);

    /* The identity map's tables stay in use: the window shares them. */
    for (unsigned i = 0; i < ENTRIES / 2; i++) {
        pml4[i] = 0;
    }
    load_cr3(pml4_phys); /* flushes the old translations, and those of the old PAT */
    enable_protection();
}

/**
 * The address space in use.
 *
 * @return  the physical address of its top page table
 */
uint64_t paging_space(void) {
    return pml4_phys;
}

/**
 * Makes an address space with an empty lower half. Its upper half is the
 * kernel's, shared rather than copied: only the top table's entries are its
 * own, and the kernel adds none after start-up.
 *
 * @return  the space, or 0 if there is no memory for it
 */
uint64_t paging_space_new(void) {
    uint64_t page = alloc_table();
    if (!page) {
        return 0;
    }

    uint64_t *top = phys_to_virt(page);
    for (unsigned i = 0; i < ENTRIES; i++) {
        top[i] = i < ENTRIES / 2 ? 0 : pml4[i];
    }
    return page;
}

/**
 * Switches to another address space. The kernel itself sees no difference:
 * its half is the same in all of them.
 *
 * @param space  the space
 */
void paging_space_use(uint64_t space) {
    pml4_phys = space;
    pml4      = phys_to_virt(space);
    load_cr3(space);
}

/**
 * Gives back the page tables that a table's entries point to, and the ones
 * below them. The pages they map are left alone.
 *
 * @param table  the table
 * @param level  its level: 4 for the top one, down to 2
 * @param count  how many of its entries, from the first
 */
static void free_tables(const uint64_t *table, int level, unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        if (!(table[i] & PTE_PRESENT) || (table[i] & PTE_LARGE)) {
            continue;
        }
        if (level > 2) {
            free_tables(table_at(table[i]), level - 1, ENTRIES);
        }
        free_table(table[i] & PTE_ADDR_MASK);
    }
}

/**
 * Gives back an address space: the page tables of its lower half, but not
 * the pages mapped there, which the caller unmaps and frees first.
 *
 * @param space  the space; not the one in use
 */
void paging_space_free(uint64_t space) {
    free_tables(phys_to_virt(space), 4, ENTRIES / 2);
    free_table(space);
}

/**
 * The page table that an entry points to, optionally creating it. New tables
 * allow user access and writes: the last level decides the permissions.
 *
 * @param table   the table holding the entry
 * @param index   the entry's index in table
 * @param create  allocate and link a zeroed table if the entry is empty
 * @return        the next table, or NULL if the entry is empty (and create is
 *                not set or allocation failed) or maps a large page
 */
static uint64_t *next_table(uint64_t *table, unsigned index, bool create) {
    if (!(table[index] & PTE_PRESENT)) {
        if (!create) {
            return NULL;
        }
        uint64_t page = alloc_table();
        if (!page) {
            return NULL;
        }

        /* Permissions are decided by the last level; the upper ones allow all. */
        memset(phys_to_virt(page), 0, 4096);
        table[index] = page | PTE_PRESENT | PAGE_WRITABLE | PAGE_USER;
    } else if (table[index] & PTE_LARGE) {
        return NULL;
    }
    return table_at(table[index]);
}

/**
 * Maps one 4 KiB page anywhere in the address space.
 *
 * @param virt   page-aligned virtual address
 * @param phys   page-aligned physical address
 * @param flags  PAGE_WRITABLE, PAGE_USER, PAGE_NOCACHE and/or PAGE_NOEXEC
 * @return       false if virt is already mapped or a page table could not be
 *               allocated
 */
static bool map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
    /* Walk down to the last level, creating tables on the way. */
    uint64_t *table = pml4;
    for (int level = 4; level > 1 && table; level--) {
        table = next_table(table, index_of(virt, level), true);
    }
    if (!table || (table[index_of(virt, 1)] & PTE_PRESENT)) {
        return false;
    }

    /* Map it, and drop any stale translation the CPU still holds. */
    table[index_of(virt, 1)] = phys | PTE_PRESENT | (flags & flag_mask);
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return true;
}

/**
 * Maps one 4 KiB page in the lower half of the address space.
 *
 * @param virt   page-aligned virtual address, below the upper half
 * @param phys   page-aligned physical address
 * @param flags  PAGE_WRITABLE and/or PAGE_USER
 * @return       false if virt is outside the lower half or already mapped, an
 *               address is unaligned, or a page table could not be allocated
 */
bool paging_map(uint64_t virt, uint64_t phys, uint64_t flags) {
    if (virt >= LOWER_HALF_END || virt % 4096 != 0 || phys % 4096 != 0) {
        return false;
    }
    return map_page(virt, phys, flags);
}

/**
 * Maps one 4 KiB page in the upper half, for the kernel only: extension
 * files (kernel/kxt_load.c) and the framebuffer.
 *
 * @param virt   page-aligned virtual address, in the upper half
 * @param phys   page-aligned physical address
 * @param flags  PAGE_WRITABLE, PAGE_WC and/or PAGE_NOEXEC
 * @return       false if virt is not in the upper half or already mapped,
 *               an address is unaligned, or a page table could not be
 *               allocated
 */
bool paging_map_kernel(uint64_t virt, uint64_t phys, uint64_t flags) {
    if (virt < PHYS_WINDOW_BASE || virt % 4096 != 0 || phys % 4096 != 0) {
        return false;
    }
    return map_page(virt, phys, flags & (PAGE_WRITABLE | PAGE_WC | PAGE_NOEXEC));
}

/**
 * Removes the mapping of one 4 KiB page anywhere in the address space. Page
 * tables that become empty are kept.
 *
 * @param virt  page-aligned virtual address
 * @param phys  receives the physical page it mapped
 * @return      false if nothing was mapped there
 */
static bool unmap_page(uint64_t virt, uint64_t *phys) {
    uint64_t *table = pml4;
    for (int level = 4; level > 1 && table; level--) {
        table = next_table(table, index_of(virt, level), false);
    }
    if (!table || !(table[index_of(virt, 1)] & PTE_PRESENT)) {
        return false;
    }

    *phys                    = table[index_of(virt, 1)] & PTE_ADDR_MASK;
    table[index_of(virt, 1)] = 0;
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return true;
}

/**
 * Removes the mapping of one 4 KiB page in the lower half.
 *
 * @param virt  page-aligned virtual address
 * @param phys  receives the physical page it mapped, for freeing
 * @return      false if nothing was mapped there
 */
bool paging_unmap(uint64_t virt, uint64_t *phys) {
    return virt < LOWER_HALF_END && virt % 4096 == 0 && unmap_page(virt, phys);
}

/**
 * Removes the mapping of one 4 KiB page in the upper half, which
 * paging_map_kernel made.
 *
 * @param virt  page-aligned virtual address
 * @param phys  receives the physical page it mapped
 * @return      false if nothing was mapped there
 */
bool paging_unmap_kernel(uint64_t virt, uint64_t *phys) {
    return virt >= PHYS_WINDOW_BASE && virt % 4096 == 0 && unmap_page(virt, phys);
}

/**
 * Walks the page tables down towards a page, stopping at the first level
 * whose entry for it is missing.
 *
 * @param page   a virtual address in the lower half
 * @param level  receives where the walk stopped: 1 if it reached the page
 *               table, else the level of the missing entry
 * @return       the table at that level, or NULL if a large page maps it
 */
static uint64_t *walk_towards(uint64_t page, int *level) {
    uint64_t *table = pml4;
    for (*level = 4; *level > 1; (*level)--) {
        uint64_t entry = table[index_of(page, *level)];
        if (!(entry & PTE_PRESENT)) {
            return table;
        }
        if (entry & PTE_LARGE) {
            return NULL;
        }
        table = table_at(entry);
    }
    return table;
}

/**
 * Makes the mapped pages of a range reachable from ring 3 or not, by
 * setting or clearing PAGE_USER on each; pages not mapped are skipped.
 *
 * @param virt  page-aligned start of the range, in the lower half
 * @param size  length in bytes, a multiple of 4 KiB
 * @param user  true to let ring 3 reach the pages, false for the kernel only
 * @return      false if a large page maps part of the range: the pages
 *              before it have been changed, it and the rest have not
 */
bool paging_set_user(uint64_t virt, uint64_t size, bool user) {
    uint64_t end  = virt + size < LOWER_HALF_END ? virt + size : LOWER_HALF_END;
    uint64_t page = virt;
    while (page < end) {
        int       level;
        uint64_t *table = walk_towards(page, &level);
        if (!table) {
            return false;
        }

        /* Change the last level only; the CPU combines it with the others. */
        uint64_t *entry = &table[index_of(page, level)];
        if (level == 1 && (*entry & PTE_PRESENT)) {
            *entry = user ? *entry | PAGE_USER : *entry & ~PAGE_USER;
            __asm__ volatile("invlpg (%0)" : : "r"(page) : "memory");
        }

        /* Go on after what the entry covers: past a missing upper-level
         * entry nothing is mapped, so its whole span is skipped at once. */
        uint64_t span = 4096ULL << (9 * (level - 1));
        page          = (page & ~(span - 1)) + span;
    }
    return true;
}

/**
 * Whether every level of the page tables that maps a page has the given
 * flags set. The CPU combines the levels, so all of them count.
 *
 * @param page  a virtual address
 * @param need  the flags (PTE_PRESENT, PAGE_USER, PAGE_WRITABLE)
 * @return      true if all levels down to the page have them
 */
static bool page_has(uint64_t page, uint64_t need) {
    const uint64_t *table = pml4;
    for (int level = 4; level >= 1; level--) {
        uint64_t entry = table[index_of(page, level)];
        if ((entry & need) != need) {
            return false;
        }
        if (level == 1 || (entry & PTE_LARGE)) {
            return true;
        }
        table = table_at(entry);
    }
    return true;
}

/**
 * Whether a program (ring 3) may access a range of memory: every page in it
 * mapped with PAGE_USER, and with PAGE_WRITABLE if it is to be written.
 *
 * @param virt   start of the range
 * @param size   length in bytes (0 counts as accessible)
 * @param write  the range will be written
 * @return       true if the whole range is accessible
 */
bool paging_user_accessible(uint64_t virt, uint64_t size, bool write) {
    if (size == 0) {
        return true;
    }
    if (virt >= LOWER_HALF_END || size > LOWER_HALF_END - virt) {
        return false;
    }

    uint64_t need = PTE_PRESENT | PAGE_USER | (write ? PAGE_WRITABLE : 0);
    for (uint64_t page = virt & ~0xFFFULL; page < virt + size; page += 4096) {
        if (!page_has(page, need)) {
            return false;
        }
    }
    return true;
}

/**
 * Maps a device's registers into the kernel's MMIO area, uncached and
 * supervisor-only. Mappings are never removed.
 *
 * @param phys  physical address of the registers (need not be page-aligned)
 * @param size  bytes to map
 * @return      kernel pointer to phys, or NULL if the MMIO area is full or a
 *              page table could not be allocated
 */
void *paging_map_mmio(uint64_t phys, uint64_t size) {
    static uint64_t next = MMIO_BASE;

    /* Whole pages, from the one that holds phys. */
    uint64_t offset = phys % 4096;
    uint64_t pages  = (offset + size + 4095) / 4096;
    if (pages > (MMIO_END - next) / 4096) {
        return NULL;
    }

    uint64_t base = next;
    for (uint64_t i = 0; i < pages; i++) {
        if (!map_page(base + i * 4096, phys - offset + i * 4096, PAGE_WRITABLE | PAGE_NOCACHE)) {
            return NULL;
        }
    }
    next += pages * 4096;
    return (void *)(uintptr_t)(base + offset);
}

/**
 * Looks up the physical address a virtual address maps to, following 4 KiB
 * and large pages.
 *
 * @param virt  any virtual address
 * @param phys  receives the physical address if virt is mapped
 * @return      true if virt is mapped
 */
bool paging_translate(uint64_t virt, uint64_t *phys) {
    const uint64_t *table = pml4;
    for (int level = 4; level >= 1; level--) {
        uint64_t entry = table[index_of(virt, level)];
        if (!(entry & PTE_PRESENT)) {
            return false;
        }
        /* A page at this level: 4 KiB at level 1, 2 MiB or 1 GiB above. */
        if (level == 1 || (entry & PTE_LARGE)) {
            uint64_t page_size = 1ULL << (12 + 9 * (level - 1));

            *phys = (entry & PTE_ADDR_MASK & ~(page_size - 1)) + virt % page_size;
            return true;
        }
        table = table_at(entry);
    }
    return false;
}
