#include "kernel/programs.h"
#include "kernel/files.h"
#include "kernel/heap.h"
#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "kernel/syscalls.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/usermode.h"
#include "fs/volumes.h"
#include "lib/lib.h"
#include "lib/pe.h"
#include <stdbool.h>

#define STACK_TOP       (MEMMAP_PROGRAM_BASE + MEMMAP_PROGRAM_SIZE)
#define STACK_BASE      (STACK_TOP - MEMMAP_STACK_SIZE)
#define IMAGE_MAX       (MEMMAP_PROGRAM_SIZE - MEMMAP_STACK_SIZE)

static program_crash_t crash;
static bool            crashed;

/**
 * Writes the KERNAL jump table and maps it read-only for programs: entry n
 * is "mov r10, rcx; mov eax, n; syscall; ret", padded with int3.
 */
static void build_kernal_table(void) {
    uint64_t page = page_alloc(1);
    if (!page) {
        panic("?OUT OF MEMORY ERROR: CANNOT MAP THE KERNAL TABLE");
    }
    uint8_t *table = phys_to_virt(page);
    memset(table, 0xCC, PAGE_SIZE);
    for (uint32_t n = 0; n < KERNAL_CALL_COUNT; n++) {
        uint8_t *e = table + n * KERNAL_STRIDE;
        e[0] = 0x49;                    /* mov r10, rcx (r10: rcx is lost to syscall) */
        e[1] = 0x89;
        e[2] = 0xCA;
        e[3] = 0xB8;                    /* mov eax, n */
        memcpy(e + 4, &n, 4);
        e[8]  = 0x0F;                   /* syscall */
        e[9]  = 0x05;
        e[10] = 0xC3;                   /* ret */
    }
    if (!paging_map(MEMMAP_KERNAL_TABLE, page, PAGE_USER)) {
        panic("?OUT OF MEMORY ERROR: CANNOT MAP THE KERNAL TABLE");
    }
}

/**
 * Prepares for running programs: ring 3, system calls and the KERNAL jump
 * table. Call after memmap_init.
 */
void programs_init(void) {
    usermode_init(syscall_dispatch);
    build_kernal_table();
}

/**
 * Unmaps a range of the program area and frees its pages.
 *
 * @param base  start, page-aligned
 * @param size  length in bytes
 */
static void unmap_range(uint64_t base, uint64_t size) {
    for (uint64_t va = base; va < base + size; va += PAGE_SIZE) {
        uint64_t phys;
        if (paging_unmap(va, &phys)) {
            page_free(phys, 1);
        }
    }
}

/**
 * Backs a range of the program area with zeroed, writable pages.
 *
 * @param base  start, page-aligned
 * @param size  length in bytes, a multiple of PAGE_SIZE
 * @return      false if memory ran out (what was mapped is undone)
 */
static bool map_range(uint64_t base, uint64_t size) {
    for (uint64_t va = base; va < base + size; va += PAGE_SIZE) {
        uint64_t page = page_alloc(1);
        if (!page) {
            unmap_range(base, va - base);
            return false;
        }
        memset(phys_to_virt(page), 0, PAGE_SIZE);
        if (!paging_map(va, page, PAGE_WRITABLE | PAGE_USER)) {
            page_free(page, 1);
            unmap_range(base, va - base);
            return false;
        }
    }
    return true;
}

/* A file being read into memory. */
typedef struct {
    uint8_t *data;
    uint32_t length;
} file_buffer_t;

/**
 * Appends a piece of the file to the buffer (fat32_read callback).
 *
 * @param data     the piece
 * @param length   its length
 * @param context  the buffer (file_buffer_t *)
 * @return         true: keep reading
 */
static bool collect_data(const uint8_t *data, uint32_t length, void *context) {
    file_buffer_t *file = context;
    memcpy(file->data + file->length, data, length);
    file->length += length;
    return true;
}

/**
 * Reads a program file from the selected drive. A name without a dot gets
 * ".PRG" added if it is not found as it is (RUN HELLO finds HELLO.PRG).
 *
 * @param path    the file's path
 * @param file    receives the contents, allocated with kmalloc
 * @param result  receives why the file could not be read
 * @return        true if it was read
 */
static bool read_program(const char *path, file_buffer_t *file, program_result_t *result) {
    static fat32_entry_t entry;
    static char full_path[VOLUME_PATH_MAX + 1];
    static char with_extension[VOLUME_PATH_MAX + 1];
    volume_t *v = volumes_selected();
    if (!v) {
        *result = PROGRAM_NOT_FOUND;
        return false;
    }
    path_result_t found = volumes_resolve(v, path, &entry, full_path);

    size_t len = strlen(path), name = len;      /* name: where the last name starts */
    while (name > 0 && path[name - 1] != '/') {
        name--;
    }
    bool has_dot = false;
    for (size_t i = name; i < len; i++) {
        has_dot = has_dot || path[i] == '.';
    }
    if (found == PATH_NOT_FOUND && !has_dot && len + 4 < sizeof with_extension) {
        memcpy(with_extension, path, len);
        memcpy(with_extension + len, ".PRG", 5);
        found = volumes_resolve(v, with_extension, &entry, full_path);
    }
    switch (found) {
    case PATH_OK:
        *result = entry.attributes & FAT32_ATTR_DIRECTORY ? PROGRAM_NOT_A_PROGRAM
                : entry.size > IMAGE_MAX                  ? PROGRAM_TOO_BIG
                                                          : PROGRAM_EXITED;
        break;
    case PATH_DISK_ERROR:
        *result = PROGRAM_DISK_ERROR;
        break;
    case PATH_NOT_DIRECTORY:
        *result = PROGRAM_NOT_A_PROGRAM;
        break;
    case PATH_NOT_FOUND:
    case PATH_TOO_LONG:
    default:
        *result = PROGRAM_NOT_FOUND;
        break;
    }
    if (*result != PROGRAM_EXITED) {
        return false;
    }
    file->data   = kmalloc(entry.size ? entry.size : 1);
    file->length = 0;
    if (!file->data) {
        *result = PROGRAM_OUT_OF_MEMORY;
        return false;
    }
    if (fat32_read(&v->fs, &entry, collect_data, file) != FAT32_OK) {
        kfree(file->data);
        *result = PROGRAM_DISK_ERROR;
        return false;
    }
    return true;
}

/**
 * Loads a program from the selected drive into the program area and runs
 * it in ring 3 until it exits or crashes; then frees its memory.
 *
 * @param path       the file (see read_program)
 * @param exit_code  receives the program's exit code if it exited
 * @return           how it went
 */
program_result_t program_run(const char *path, uint64_t *exit_code) {
    file_buffer_t file;
    program_result_t result;
    if (!read_program(path, &file, &result)) {
        return result;
    }

    pe_image_t image;
    if (pe_inspect(file.data, file.length, &image) || image.image_base != MEMMAP_PROGRAM_BASE) {
        kfree(file.data);
        return PROGRAM_NOT_A_PROGRAM;
    }
    if (image.image_size > IMAGE_MAX) {
        kfree(file.data);
        return PROGRAM_TOO_BIG;
    }
    if (!map_range(MEMMAP_PROGRAM_BASE, image.image_size)) {
        kfree(file.data);
        return PROGRAM_OUT_OF_MEMORY;
    }
    if (!map_range(STACK_BASE, MEMMAP_STACK_SIZE)) {
        unmap_range(MEMMAP_PROGRAM_BASE, image.image_size);
        kfree(file.data);
        return PROGRAM_OUT_OF_MEMORY;
    }
    pe_load(file.data, &image, (uint8_t *)(uintptr_t)MEMMAP_PROGRAM_BASE);
    kfree(file.data);

    /* The entry point is called like a function: a return address (0, so
     * returning crashes) and 32 bytes of shadow space above it. */
    crashed = false;
    uint64_t code = usermode_enter(MEMMAP_PROGRAM_BASE + image.entry_rva, STACK_TOP - 40);
    cpu_sti();                          /* a crash returns with interrupts off */
    files_close_all();

    unmap_range(MEMMAP_PROGRAM_BASE, image.image_size);
    unmap_range(STACK_BASE, MEMMAP_STACK_SIZE);
    if (crashed) {
        return PROGRAM_CRASHED;
    }
    *exit_code = code;
    return PROGRAM_EXITED;
}

/**
 * What made the last program crash.
 *
 * @return  the details, valid after program_run returned PROGRAM_CRASHED
 */
const program_crash_t *programs_crash(void) {
    return &crash;
}

/**
 * Ends the running program after a CPU exception in ring 3: records what
 * happened and returns to program_run. Called by the kernel's exception
 * handler.
 *
 * @param frame  the registers when the exception happened
 */
void programs_fault(const interrupt_frame_t *frame) {
    crash.vector  = frame->vector;
    crash.rip     = frame->rip;
    crash.address = cpu_read_cr2();
    crashed       = true;
    usermode_return(0);
}
