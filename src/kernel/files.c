#include "kernel/files.h"
#include "kernel/files_internal.h"
#include "drivers/rtc.h"
#include "fs/fat32.h"
#include "fs/volumes.h"
#include "lib/lib.h"
#include <stdbool.h>

/* The FAT attribute bits programs get to see; they have the same values as
 * the KERNAL_ATTR_* bits. */
#define ATTRIBUTE_MASK \
    (KERNAL_ATTR_READ_ONLY | KERNAL_ATTR_HIDDEN | KERNAL_ATTR_SYSTEM | KERNAL_ATTR_DIRECTORY)

static files_t *files; /* the running task's handles (files_use) */
static files_t *all;   /* every task's, linked (files_add) */

/**
 * Adds a new task's handles to the ones looked through for who has a file
 * open.
 *
 * @param f  the handles, all free; they stay in the list for good
 */
void files_add(files_t *f) {
    f->next = all;
    all     = f;
}

/**
 * Makes a set of handles the one every function here works on: the running
 * task's.
 *
 * @param f  the state; kept in use until the next call
 */
void files_use(files_t *f) {
    files = f;
}

/**
 * Turns the result of following a path into a KERNAL error code.
 *
 * @param result  what volumes_resolve said
 * @return        0 for PATH_OK, else a KERNAL_ERR_* code
 */
int64_t files_path_error(path_result_t result) {
    switch (result) {
    case PATH_OK:
        return 0;
    case PATH_NOT_FOUND:
        return KERNAL_ERR_NOT_FOUND;
    case PATH_NOT_DIRECTORY:
        return KERNAL_ERR_NOT_DIRECTORY;
    case PATH_TOO_LONG:
        return KERNAL_ERR_TOO_LONG;
    case PATH_DISK_ERROR:
    default:
        return KERNAL_ERR_DISK;
    }
}

/**
 * Follows a path on the selected drive.
 *
 * @param path    the path
 * @param entry   receives what it leads to
 * @param volume  receives the selected drive
 * @return        0, or a KERNAL_ERR_* code
 */
int64_t files_find(const char *path, fat32_entry_t *entry, volume_t **volume) {
    static char full_path[VOLUME_PATH_MAX + 1]; /* not needed, but resolve fills it in */

    *volume = volumes_selected();
    if (!*volume) {
        return KERNAL_ERR_NO_DRIVE;
    }
    return files_path_error(volumes_resolve(*volume, path, entry, full_path));
}

/**
 * Takes a free handle.
 *
 * @param kind    what it will be used for
 * @param volume  the drive it belongs to
 * @return        the handle's number (from 1), or KERNAL_ERR_TOO_MANY_FILES
 */
int64_t files_take_handle(handle_kind_t kind, volume_t *volume) {
    for (int64_t i = 0; i < KERNAL_FILES_MAX; i++) {
        if (files->open[i].kind == HANDLE_FREE) {
            files->open[i].kind   = kind;
            files->open[i].volume = volume;
            return i + 1;
        }
    }
    return KERNAL_ERR_TOO_MANY_FILES;
}

/**
 * An open handle by number.
 *
 * @param handle  the number the program passed
 * @param kind    the kind it must be
 * @return        the handle, or NULL if it is not open as that kind
 */
handle_t *files_get_handle(int64_t handle, handle_kind_t kind) {
    if (handle < 1 || handle > KERNAL_FILES_MAX || files->open[handle - 1].kind != kind) {
        return NULL;
    }
    return &files->open[handle - 1];
}

/**
 * Whether a handle in a list is open on a file: the same drive and the same
 * directory entry.
 *
 * @param list    the handles
 * @param volume  the file's drive
 * @param entry   the file's entry
 * @param any     true: any handle counts; false: only one open for writing
 * @return        true if one is
 */
static bool open_in(const handle_t *list, const volume_t *volume, const fat32_entry_t *entry,
                    bool any) {
    for (size_t i = 0; i < KERNAL_FILES_MAX; i++) {
        const handle_t *h = &list[i];
        if (h->kind == HANDLE_FILE && h->volume == volume
            && h->file.entry_cluster == entry->entry_cluster
            && h->file.entry_offset == entry->entry_offset
            && (any || h->mode != KERNAL_MODE_READ)) {
            return true;
        }
    }
    return false;
}

/**
 * Whether any task has a file open, also as a program waiting for the one
 * it runs (see files_suspend).
 *
 * @param volume  the file's drive
 * @param entry   the file's entry
 * @param any     true: any handle counts; false: only one open for writing
 * @return        true if it is
 */
bool files_file_open(const volume_t *volume, const fat32_entry_t *entry, bool any) {
    for (const files_t *f = all; f; f = f->next) {
        if (open_in(f->open, volume, entry, any)
            || (f->suspended && open_in(f->saved, volume, entry, any))) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a handle in a list is open on a directory.
 *
 * @param list       the handles
 * @param volume     the directory's drive
 * @param directory  its first cluster
 * @return           true if one is
 */
static bool directory_open_in(const handle_t *list, const volume_t *volume, uint32_t directory) {
    for (size_t i = 0; i < KERNAL_FILES_MAX; i++) {
        const handle_t *h = &list[i];
        if (h->kind == HANDLE_DIRECTORY && h->volume == volume && h->directory == directory) {
            return true;
        }
    }
    return false;
}

/**
 * Whether any task has a directory open for reading its entries, also as a
 * program waiting for the one it runs.
 *
 * @param volume     the directory's drive
 * @param directory  its first cluster
 * @return           true if it is
 */
bool files_directory_open(const volume_t *volume, uint32_t directory) {
    for (const files_t *f = all; f; f = f->next) {
        if (directory_open_in(f->open, volume, directory)
            || (f->suspended && directory_open_in(f->saved, volume, directory))) {
            return true;
        }
    }
    return false;
}

/**
 * The clock's date and time as FAT packs them (fat32_clock_t), for the
 * entries files make and change. FAT's dates run from 1980 to 2107.
 *
 * @return  the date in the top 16 bits, the time in the low 16
 */
static uint32_t fat_now(void) {
    kernal_clock_t c;
    rtc_read(&c);
    uint32_t year = c.year < 1980 ? 0 : c.year > 2107 ? 127 : c.year - 1980u;
    uint32_t date = year << 9 | (uint32_t)c.month << 5 | c.day;
    uint32_t time = (uint32_t)c.hour << 11 | (uint32_t)c.minute << 5 | c.second / 2u;
    return date << 16 | time;
}

/**
 * Has the files the KERNAL writes dated by the real-time clock.
 */
void files_init(void) {
    fat32_set_clock(fat_now);
}

/**
 * Describes a directory entry the way programs see it: its last change
 * unpacked from FAT's date and time.
 *
 * @param entry  the entry
 * @param info   filled in
 */
static void describe(const fat32_entry_t *entry, kernal_file_info_t *info) {
    info->size              = entry->size;
    info->attributes        = entry->attributes & ATTRIBUTE_MASK;
    info->modified.year     = (uint16_t)(1980 + (entry->write_date >> 9));
    info->modified.month    = (uint8_t)(entry->write_date >> 5 & 0x0F);
    info->modified.day      = (uint8_t)(entry->write_date & 0x1F);
    info->modified.hour     = (uint8_t)(entry->write_time >> 11);
    info->modified.minute   = (uint8_t)(entry->write_time >> 5 & 0x3F);
    info->modified.second   = (uint8_t)((entry->write_time & 0x1F) * 2);
    info->modified.reserved = 0;
    memcpy(info->name, entry->name, strlen(entry->name) + 1);
}

/**
 * KERNAL_OPEN: opens a file for reading.
 *
 * @param path  the file's path
 * @return      the handle, or a KERNAL_ERR_* code (KERNAL_ERR_IS_DIRECTORY
 *              for a directory)
 */
int64_t files_open(const char *path) {
    return files_open_mode(path, KERNAL_MODE_READ);
}

/**
 * KERNAL_READ: reads from an open file, from its position on, and moves
 * the position past what was read.
 *
 * @param handle  the file's handle, open for reading
 * @param buf     receives the data (checked by the caller)
 * @param size    how many bytes to read at most
 * @return        the number of bytes read (0 at the end of the file), or a
 *                KERNAL_ERR_* code
 */
int64_t files_read(int64_t handle, uint8_t *buf, uint64_t size) {
    handle_t *h = files_get_handle(handle, HANDLE_FILE);
    if (!h || h->mode == KERNAL_MODE_WRITE || h->mode == KERNAL_MODE_APPEND) {
        return KERNAL_ERR_BAD_HANDLE;
    }

    /* At or past the end there is nothing to read: not an error. */
    if (h->position >= h->file.size) {
        return 0;
    }

    /* Read from the position on, and move it past what was read. */
    uint64_t got;
    if (fat32_read_at(&h->volume->fs, &h->file, h->position, buf, size, &got) != FAT32_OK) {
        return KERNAL_ERR_DISK;
    }
    h->position += got;
    return (int64_t)got;
}

/**
 * KERNAL_SEEK: moves an open file's position.
 *
 * @param handle    the file's handle
 * @param position  bytes from the start of the file, at most its size
 * @return          0, or a KERNAL_ERR_* code (KERNAL_ERR_BAD_ARGUMENT for a
 *                  position past the end)
 */
int64_t files_seek(int64_t handle, uint64_t position) {
    handle_t *h = files_get_handle(handle, HANDLE_FILE);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    if (position > h->file.size) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }

    h->position = position;
    return 0;
}

/**
 * Frees a handle. For a file that was open for writing, the drive is
 * brought up to date: free-space hints, and its write cache emptied.
 *
 * @param h  the handle
 * @return   0, or KERNAL_ERR_DISK if that failed
 */
static int64_t release(handle_t *h) {
    bool wrote = h->kind == HANDLE_FILE && h->mode != KERNAL_MODE_READ;
    h->kind    = HANDLE_FREE;
    if (wrote && fat32_sync(&h->volume->fs) != FAT32_OK) {
        return KERNAL_ERR_DISK;
    }
    return 0;
}

/**
 * KERNAL_CLOSE: closes a file or directory handle.
 *
 * @param handle  the handle
 * @return        0, KERNAL_ERR_BAD_HANDLE if it was not open, or
 *                KERNAL_ERR_DISK if what was written could not be saved
 */
int64_t files_close(int64_t handle) {
    if (handle < 1 || handle > KERNAL_FILES_MAX || files->open[handle - 1].kind == HANDLE_FREE) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    return release(&files->open[handle - 1]);
}

/**
 * Closes every handle; called when a program ends.
 */
void files_close_all(void) {
    for (size_t i = 0; i < KERNAL_FILES_MAX; i++) {
        release(&files->open[i]);
    }
}

/**
 * Puts the open handles aside, for a program that is about to start: it
 * gets all handles free, and the caller's stay open for when it ends.
 */
void files_suspend(void) {
    memcpy(files->saved, files->open, sizeof files->open);
    for (size_t i = 0; i < KERNAL_FILES_MAX; i++) {
        files->open[i].kind = HANDLE_FREE;
    }
    files->suspended = true;
}

/**
 * Brings back the handles files_suspend put aside, replacing the current
 * ones (close those first).
 */
void files_resume(void) {
    memcpy(files->open, files->saved, sizeof files->open);
    files->suspended = false;
}

/**
 * KERNAL_STAT: describes a file or directory. The top directory ("/") has
 * an empty name.
 *
 * @param path  its path
 * @param info  filled in
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t files_stat(const char *path, kernal_file_info_t *info) {
    static fat32_entry_t entry;
    volume_t            *volume;

    int64_t error = files_find(path, &entry, &volume);
    if (!error) {
        describe(&entry, info);
    }
    return error;
}

/**
 * KERNAL_OPENDIR: opens a directory to read its entries with
 * files_readdir.
 *
 * @param path  the directory's path ("" or "." for the current one)
 * @return      the handle, or a KERNAL_ERR_* code (KERNAL_ERR_NOT_DIRECTORY
 *              for a file)
 */
int64_t files_opendir(const char *path) {
    static fat32_entry_t entry;
    volume_t            *volume;

    int64_t error = files_find(path, &entry, &volume);
    if (error) {
        return error;
    }
    if (!(entry.attributes & FAT32_ATTR_DIRECTORY)) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }

    /* The handle starts at the directory's first entry. */
    int64_t handle = files_take_handle(HANDLE_DIRECTORY, volume);
    if (handle > 0) {
        fat32_dir_start(entry.first_cluster, &files->open[handle - 1].cursor);
        files->open[handle - 1].directory = entry.first_cluster;
    }
    return handle;
}

/**
 * KERNAL_READDIR: the next entry of an open directory, in the order on the
 * disk, without "." and "..". Hidden and system entries are included.
 *
 * @param handle  the directory's handle
 * @param info    receives the entry
 * @return        1, 0 after the last entry, or a KERNAL_ERR_* code
 */
int64_t files_readdir(int64_t handle, kernal_file_info_t *info) {
    static fat32_entry_t entry;

    handle_t *h = files_get_handle(handle, HANDLE_DIRECTORY);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }

    switch (fat32_dir_next(&h->volume->fs, &h->cursor, &entry)) {
    case FAT32_OK:
        describe(&entry, info);
        return 1;
    case FAT32_NOT_FOUND:
        return 0;
    case FAT32_ERROR:
    default:
        return KERNAL_ERR_DISK;
    }
}

/**
 * KERNAL_CHDIR: changes the selected drive's current directory.
 *
 * @param path  the new directory
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t files_chdir(const char *path) {
    const volume_t *volume = volumes_selected();
    if (!volume) {
        return KERNAL_ERR_NO_DRIVE;
    }
    return files_path_error(volumes_change_directory(volume, path));
}

/**
 * KERNAL_GETCWD: the selected drive's current directory, such as "/" or
 * "/Games/Elite".
 *
 * @param buf   receives the path, NUL-terminated (checked by the caller)
 * @param size  size of buf
 * @return      the path's length, or a KERNAL_ERR_* code
 *              (KERNAL_ERR_TOO_LONG if buf is too small)
 */
int64_t files_getcwd(char *buf, uint64_t size) {
    const volume_t *volume = volumes_selected();
    if (!volume) {
        return KERNAL_ERR_NO_DRIVE;
    }

    const char *path = volumes_path(volume);
    size_t      len  = strlen(path);
    if (len >= size) {
        return KERNAL_ERR_TOO_LONG;
    }
    memcpy(buf, path, len + 1);
    return (int64_t)len;
}

/**
 * KERNAL_DRIVE_GET: the selected drive.
 *
 * @return  its device number, or KERNAL_ERR_NO_DRIVE if there are no drives
 */
int64_t files_drive_get(void) {
    const volume_t *volume = volumes_selected();
    return volume ? volume->device : KERNAL_ERR_NO_DRIVE;
}

/**
 * KERNAL_DRIVE_SET: selects a drive by its device number.
 *
 * @param device  the drive's device number
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
int64_t files_drive_set(int64_t device) {
    volume_t *volume = volumes_find(device);
    if (!volume) {
        return KERNAL_ERR_NO_DRIVE;
    }

    volumes_select(volume);
    return 0;
}

/**
 * KERNAL_DRIVE_INFO: describes a drive. The first call for a drive may take
 * a moment, if the free space has to be counted.
 *
 * @param device  the drive's device number
 * @param info    filled in
 * @return        0, or a KERNAL_ERR_* code
 */
int64_t files_drive_info(int64_t device, kernal_drive_info_t *info) {
    volume_t *volume = volumes_find(device);
    if (!volume) {
        return KERNAL_ERR_NO_DRIVE;
    }

    uint64_t free;
    if (fat32_free_bytes(&volume->fs, &free) != FAT32_OK) {
        return KERNAL_ERR_DISK;
    }

    info->total_bytes = (uint64_t)volume->fs.cluster_count * volume->fs.cluster_bytes;
    info->free_bytes  = free;
    info->device      = volume->device;
    memcpy(info->label, volume->fs.label, sizeof info->label);
    return 0;
}
