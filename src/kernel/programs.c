#include "kernel/programs.h"
#include "kernel/console.h"
#include "kernel/files.h"
#include "kernel/graphics.h"
#include "kernel/heap.h"
#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"
#include "kernel/syscalls.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/paging.h"
#include "arch/x86_64/usermode.h"
#include "drivers/keyboard.h"
#include "fs/volumes.h"
#include "lib/lib.h"
#include "lib/image.h"
#include <stdbool.h>

#define STACK_TOP  (MEMMAP_PROGRAM_BASE + MEMMAP_PROGRAM_SIZE)
#define STACK_BASE (STACK_TOP - MEMMAP_STACK_SIZE)
#define IMAGE_MAX  (MEMMAP_PROGRAM_SIZE - MEMMAP_STACK_SIZE)
#define HEAP_LIMIT (STACK_BASE - PAGE_SIZE) /* an unmapped guard page below the stack */

/* BASIC's "ROM": its image from the start of its area, its stack at the
 * top, an unmapped guard page below the stack. */
#define ROM_STACK_TOP  (MEMMAP_ROM_BASE + MEMMAP_ROM_SIZE)
#define ROM_STACK_BASE (ROM_STACK_TOP - MEMMAP_STACK_SIZE)
#define ROM_IMAGE_MAX  (MEMMAP_ROM_SIZE - MEMMAP_STACK_SIZE - PAGE_SIZE)

/* A file being read into memory. */
typedef struct {
    uint8_t *data;
    uint32_t length;
} file_buffer_t;

/* The running program. */
typedef struct {
    bool     running;
    bool     cursor;     /* whether the caller's cursor showed (console_show_cursor) */
    uint64_t heap_start; /* just after the image, page-aligned */
    uint64_t heap_end;   /* pages are mapped up to this, rounded up */
} program_t;

static program_t       program;
static program_crash_t crash;
static bool            crashed;
static bool            stopped; /* by STOP */

/**
 * Rounds an address up to the start of the next page, if it is not at one.
 *
 * @param address  the address
 * @return         the address, page-aligned
 */
static uint64_t page_up(uint64_t address) {
    return (address + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
}

/**
 * Writes the KERNAL jump table and maps it read-only for programs: entry n
 * is "mov r10, rcx; mov eax, n; syscall; ret", padded with int3.
 */
static void build_kernal_table(void) {
    uint64_t page = page_alloc(1);
    if (!page) {
        panic("?OUT OF MEMORY ERROR: CANNOT MAP THE KERNAL TABLE");
    }

    /* Unused bytes are int3, so a jump into the middle of an entry traps. */
    uint8_t *table = phys_to_virt(page);
    memset(table, 0xCC, PAGE_SIZE);
    for (uint32_t n = 0; n < KERNAL_CALL_COUNT; n++) {
        uint8_t *e = table + n * KERNAL_STRIDE;
        e[0]       = 0x49; /* mov r10, rcx (r10: rcx is lost to syscall) */
        e[1]       = 0x89;
        e[2]       = 0xCA;
        e[3]       = 0xB8; /* mov eax, n */
        memcpy(e + 4, &n, 4);
        e[8]  = 0x0F; /* syscall */
        e[9]  = 0x05;
        e[10] = 0xC3; /* ret */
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
    keyboard_set_stop_handler(programs_stop_check);
    irq_set_user_hook(programs_stop_check);
}

/**
 * Ends the running program if STOP (CTRL+ESC) was pressed, like the C64's
 * RUN/STOP-RESTORE: the keys typed are dropped and its caller is told.
 * Called when STOP is taken from the key buffer and after every interrupt
 * that came while ring 3 code ran, so a program that never reads the
 * keyboard is stopped too. Without a program (BASIC alone) it does
 * nothing: BASIC gets the key and stops its own program.
 */
void programs_stop_check(void) {
    if (!program.running || !keyboard_stop_pending()) {
        return;
    }
    keyboard_flush();
    stopped = true;
    usermode_return(0);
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
 * Whether the last name in a path has a dot (an extension).
 *
 * @param path  the path
 * @return      true if the part after the last '/' contains a '.'
 */
static bool has_extension(const char *path) {
    bool has_dot = false;
    for (const char *p = path; *p; p++) {
        if (*p == '/') {
            has_dot = false;
        } else if (*p == '.') {
            has_dot = true;
        }
    }
    return has_dot;
}

/**
 * Finds a program file on a drive. A name without an extension gets ".PRG"
 * added if it is not found as it is (RUN HELLO finds HELLO.PRG).
 *
 * @param v      the drive
 * @param path   the file's path
 * @param entry  receives the file's directory entry
 * @return       what volumes_resolve said about the last path tried
 */
static path_result_t find_program(const volume_t *v, const char *path, fat32_entry_t *entry) {
    static char full_path[VOLUME_PATH_MAX + 1];
    static char with_extension[VOLUME_PATH_MAX + 1];

    path_result_t found = volumes_resolve(v, path, entry, full_path);

    size_t len = strlen(path);
    if (found == PATH_NOT_FOUND && !has_extension(path) && len + 4 < sizeof with_extension) {
        memcpy(with_extension, path, len);
        memcpy(with_extension + len, ".PRG", 5);
        found = volumes_resolve(v, with_extension, entry, full_path);
    }
    return found;
}

/**
 * Decides whether a found entry can be loaded as a program.
 *
 * @param found  what find_program said
 * @param entry  the entry, if it was found
 * @return       PROGRAM_EXITED if it can be read (a placeholder for "fine"),
 *               else why not
 */
static program_result_t check_program(path_result_t found, const fat32_entry_t *entry) {
    switch (found) {
    case PATH_OK:
        if (entry->attributes & FAT32_ATTR_DIRECTORY) {
            return PROGRAM_NOT_A_PROGRAM;
        }
        return entry->size > IMAGE_MAX ? PROGRAM_TOO_BIG : PROGRAM_EXITED;
    case PATH_DISK_ERROR:
        return PROGRAM_DISK_ERROR;
    case PATH_NOT_DIRECTORY:
        return PROGRAM_NOT_A_PROGRAM;
    case PATH_NOT_FOUND:
    case PATH_TOO_LONG:
    default:
        return PROGRAM_NOT_FOUND;
    }
}

/**
 * Reads a program file from the selected drive into kernel memory.
 *
 * @param path    the file's path (see find_program)
 * @param file    receives the contents, allocated with kmalloc
 * @param result  receives why the file could not be read
 * @return        true if it was read
 */
static bool read_program(const char *path, file_buffer_t *file, program_result_t *result) {
    static fat32_entry_t entry;

    volume_t *v = volumes_selected();
    if (!v) {
        *result = PROGRAM_NOT_FOUND;
        return false;
    }
    *result = check_program(find_program(v, path, &entry), &entry);
    if (*result != PROGRAM_EXITED) {
        return false;
    }

    /* Read the whole file into one buffer. */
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
 * Checks a program file, maps the program area and its stack, and copies
 * the image in.
 *
 * @param file   the file's contents
 * @param image  receives what the image header says
 * @return       PROGRAM_EXITED if it is ready to run (a placeholder for
 *               "fine"), else why not
 */
static program_result_t load_image(const file_buffer_t *file, image_t *image) {
    /* It must be an image linked for the program area. */
    if (image_inspect(file->data, file->length, image)
        || image->image_base != MEMMAP_PROGRAM_BASE) {
        return PROGRAM_NOT_A_PROGRAM;
    }
    if (image->image_size > IMAGE_MAX) {
        return PROGRAM_TOO_BIG;
    }

    /* Memory for the image and the stack, then the sections. */
    if (!map_range(MEMMAP_PROGRAM_BASE, image->image_size)) {
        return PROGRAM_OUT_OF_MEMORY;
    }
    if (!map_range(STACK_BASE, MEMMAP_STACK_SIZE)) {
        unmap_range(MEMMAP_PROGRAM_BASE, image->image_size);
        return PROGRAM_OUT_OF_MEMORY;
    }
    image_load(file->data, image, (uint8_t *)(uintptr_t)MEMMAP_PROGRAM_BASE);
    return PROGRAM_EXITED;
}

/**
 * Opens all of BASIC to ring 3, or shuts it off: its "ROM" (code, data,
 * stack) and the BASIC area (the program's text and syntax trees, the
 * variables, the heap). Panics if a large page maps either: the kernel maps
 * both with 4 KiB pages, so the protection would silently be missing.
 *
 * @param user  true to open BASIC to ring 3, false to shut it off
 */
static void basic_set_user(bool user) {
    if (!paging_set_user(MEMMAP_BASIC_BASE, MEMMAP_BASIC_SIZE, user)
        || !paging_set_user(MEMMAP_ROM_BASE, MEMMAP_ROM_SIZE, user)) {
        panic("CANNOT PROTECT BASIC: IT IS MAPPED WITH LARGE PAGES");
    }
}

/**
 * Sets up the state of a program about to start: an empty heap after its
 * image and a fresh set of file handles (the caller's are put aside, with
 * its display mode and whether its cursor shows; the program's does). BASIC is shut off from ring 3 while the program runs,
 * so that the program cannot change it: BASIC waits in k_run meanwhile and
 * needs none of it.
 *
 * @param image  the loaded image
 */
static void start_program(const image_t *image) {
    program.running    = true;
    program.cursor     = console_show_cursor(1);
    program.heap_start = page_up(MEMMAP_PROGRAM_BASE + image->image_size);
    program.heap_end   = program.heap_start;

    files_suspend();
    graphics_suspend();
    basic_set_user(false);
    crashed = false;
    stopped = false;
}

/**
 * Cleans up after a program, however it ended: closes its files, gives the
 * caller's back with its display mode and pen, opens BASIC to ring 3 again,
 * and frees the program's image, heap and stack.
 *
 * @param image  the image it was loaded from
 */
static void end_program(const image_t *image) {
    basic_set_user(true);
    files_close_all();
    files_resume();
    graphics_resume();
    console_show_cursor(program.cursor ? 1 : 0);

    unmap_range(MEMMAP_PROGRAM_BASE, image->image_size);
    unmap_range(program.heap_start, page_up(program.heap_end) - program.heap_start);
    unmap_range(STACK_BASE, MEMMAP_STACK_SIZE);
    program.running = false;
}

/**
 * Loads a program from the selected drive into the program area and runs
 * it in ring 3 until it exits, crashes or is stopped; then frees its memory. Only one
 * program runs at a time: a program cannot start another.
 *
 * @param path       the file (see read_program)
 * @param exit_code  receives the program's exit code if it exited
 * @return           how it went
 */
program_result_t program_run(const char *path, uint64_t *exit_code) {
    file_buffer_t    file;
    image_t          image;
    program_result_t result;

    if (program.running) {
        return PROGRAM_BUSY;
    }
    if (!read_program(path, &file, &result)) {
        return result;
    }
    result = load_image(&file, &image);
    kfree(file.data);
    if (result != PROGRAM_EXITED) {
        return result;
    }

    /* The entry point is called like a function: a return address (0, so
     * returning crashes) and 32 bytes of shadow space above it. */
    start_program(&image);
    uint64_t code = usermode_enter(MEMMAP_PROGRAM_BASE + image.entry_rva, STACK_TOP - 40);
    cpu_sti(); /* a crash returns with interrupts off */

    end_program(&image);
    if (crashed) {
        return PROGRAM_CRASHED;
    }
    if (stopped) {
        return PROGRAM_STOPPED;
    }
    *exit_code = code;
    return PROGRAM_EXITED;
}

/**
 * Maps BASIC's "ROM" afresh from its file: the image at MEMMAP_ROM_BASE
 * and its stack.
 *
 * @param file   the file, as the loader read it
 * @param size   its size
 * @param image  receives what the image header says
 * @return       PROGRAM_EXITED if it is ready to run (a placeholder for
 *               "fine"), else why not
 */
static program_result_t load_rom(const uint8_t *file, uint64_t size, image_t *image) {
    if (image_inspect(file, size, image) || image->image_base != MEMMAP_ROM_BASE) {
        return PROGRAM_NOT_A_PROGRAM;
    }
    if (image->image_size > ROM_IMAGE_MAX) {
        return PROGRAM_TOO_BIG;
    }
    if (!map_range(MEMMAP_ROM_BASE, image->image_size)) {
        return PROGRAM_OUT_OF_MEMORY;
    }
    if (!map_range(ROM_STACK_BASE, MEMMAP_STACK_SIZE)) {
        unmap_range(MEMMAP_ROM_BASE, image->image_size);
        return PROGRAM_OUT_OF_MEMORY;
    }
    image_load(file, image, (uint8_t *)(uintptr_t)MEMMAP_ROM_BASE);
    return PROGRAM_EXITED;
}

/**
 * Runs BASIC, the READY. prompt, in ring 3 from a fresh copy of its "ROM"
 * until it ends or crashes. It is not a program: it lives outside the
 * program area, so it can run programs with KERNAL_RUN. Its files are
 * closed and the screen goes back to text when it ends.
 *
 * @param file  BASIC's file, as the loader read it
 * @param size  its size
 * @return      PROGRAM_EXITED, PROGRAM_CRASHED (see programs_crash), or
 *              why it could not start
 */
program_result_t programs_run_basic(const uint8_t *file, uint64_t size) {
    image_t          image;
    program_result_t result = load_rom(file, size, &image);
    if (result != PROGRAM_EXITED) {
        return result;
    }

    /* Called like a program's entry point (see program_run). */
    crashed = false;
    usermode_enter(MEMMAP_ROM_BASE + image.entry_rva, ROM_STACK_TOP - 40);
    cpu_sti();

    files_close_all();
    graphics_mode(SCREEN_MODE_TEXT);
    unmap_range(MEMMAP_ROM_BASE, image.image_size);
    unmap_range(ROM_STACK_BASE, MEMMAP_STACK_SIZE);
    return crashed ? PROGRAM_CRASHED : PROGRAM_EXITED;
}

/**
 * KERNAL_MEM_GROW: moves the end of the running program's heap, mapping
 * fresh zeroed pages as it grows and freeing whole pages as it shrinks.
 *
 * @param bytes  how far to move it: positive to grow, negative to shrink
 * @return       the old end, or KERNAL_ERR_NO_MEMORY (out of RAM, or past
 *               the heap's limit), or KERNAL_ERR_BAD_ARGUMENT (below its start)
 */
int64_t programs_mem_grow(int64_t bytes) {
    uint64_t old_end = program.heap_end;
    if (!program.running) {
        return KERNAL_ERR_NO_MEMORY;
    }

    /* The new end must stay between the heap's start and its limit. */
    uint64_t in_use = old_end - program.heap_start;
    uint64_t room   = HEAP_LIMIT - old_end;
    if (bytes < 0 && (uint64_t)(-(bytes + 1)) >= in_use) { /* -bytes > in_use, safely */
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    if (bytes > 0 && (uint64_t)bytes > room) {
        return KERNAL_ERR_NO_MEMORY;
    }

    /* Map or unmap the pages between the old end and the new one. */
    uint64_t new_end = old_end + (uint64_t)bytes;
    uint64_t mapped  = page_up(old_end);
    uint64_t wanted  = page_up(new_end);
    if (wanted > mapped && !map_range(mapped, wanted - mapped)) {
        return KERNAL_ERR_NO_MEMORY;
    }
    if (wanted < mapped) {
        unmap_range(wanted, mapped - wanted);
    }
    program.heap_end = new_end;
    return (int64_t)old_end;
}

/**
 * KERNAL_MEM_INFO: describes the running program's heap and the free RAM.
 *
 * @param info  filled in
 * @return      0
 */
int64_t programs_mem_info(kernal_mem_info_t *info) {
    info->heap_start = program.heap_start;
    info->heap_end   = program.heap_end;
    info->heap_limit = HEAP_LIMIT;
    info->free_bytes = pages_free() * PAGE_SIZE;
    return 0;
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
