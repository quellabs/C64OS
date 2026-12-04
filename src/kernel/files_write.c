#include "kernel/files.h"
#include "kernel/files_internal.h"
#include "fs/volumes.h"
#include "lib/lib.h"

/**
 * Turns a FAT32 result into a KERNAL error code.
 *
 * @param result  what the fat32 function said
 * @return        0 for FAT32_OK, else a KERNAL_ERR_* code
 */
static int64_t fat_error(fat32_result_t result) {
    switch (result) {
    case FAT32_OK:
        return 0;
    case FAT32_NOT_FOUND:
        return KERNAL_ERR_NOT_FOUND;
    case FAT32_EXISTS:
        return KERNAL_ERR_EXISTS;
    case FAT32_FULL:
        return KERNAL_ERR_DISK_FULL;
    case FAT32_BAD_NAME:
        return KERNAL_ERR_BAD_NAME;
    case FAT32_NOT_EMPTY:
        return KERNAL_ERR_NOT_EMPTY;
    case FAT32_BAD_TARGET:
        return KERNAL_ERR_BAD_ARGUMENT; /* a directory into itself */
    case FAT32_ERROR:
    default:
        return KERNAL_ERR_DISK;
    }
}

/**
 * Ends a change to a drive: brings its free-space hints up to date and
 * empties its write cache, also after a failed change (part of it may
 * have been made).
 *
 * @param volume  the drive
 * @param result  how the change went
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t finish(const volume_t *volume, fat32_result_t result) {
    fat32_result_t synced = fat32_sync(&volume->fs);
    if (result != FAT32_OK) {
        return fat_error(result);
    }
    return synced == FAT32_OK ? 0 : KERNAL_ERR_DISK;
}

/**
 * Creates an empty file or directory on the selected drive.
 *
 * @param path          where, as for the other file calls
 * @param is_directory  true for a directory
 * @param entry         receives the new entry
 * @param volume        receives the selected drive
 * @return              0, or a KERNAL_ERR_* code
 */
static int64_t create(const char *path, bool is_directory, fat32_entry_t *entry,
                      volume_t **volume) {
    static fat32_entry_t directory;
    const char          *name;

    *volume = volumes_selected();
    if (!*volume) {
        return KERNAL_ERR_NO_DRIVE;
    }
    int64_t error = files_path_error(volumes_resolve_parent(*volume, path, &directory, &name));
    if (error) {
        return error;
    }
    if (!name) {
        return KERNAL_ERR_EXISTS; /* the top directory */
    }
    return fat_error(
        fat32_create(&(*volume)->fs, directory.first_cluster, name, is_directory, entry));
}

/**
 * Checks that a file may be opened in a mode: it is not a directory, not
 * read-only when it is to be written, and not open in a way that clashes
 * (a file open for writing is open only once).
 *
 * @param volume  the drive
 * @param entry   the file
 * @param mode    KERNAL_MODE_*
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t check_open(const volume_t *volume, const fat32_entry_t *entry, int64_t mode) {
    bool writing = mode != KERNAL_MODE_READ;
    if (entry->attributes & FAT32_ATTR_DIRECTORY) {
        return KERNAL_ERR_IS_DIRECTORY;
    }
    if (writing && (entry->attributes & FAT32_ATTR_READ_ONLY)) {
        return KERNAL_ERR_READ_ONLY;
    }
    if (files_file_open(volume, entry, writing)) {
        return KERNAL_ERR_IN_USE;
    }
    return 0;
}

/**
 * KERNAL_OPEN_MODE: opens a file. For writing, a missing file is created
 * (its directory must exist); KERNAL_MODE_WRITE empties an existing one.
 *
 * @param path  the file's path
 * @param mode  KERNAL_MODE_READ, _WRITE, _APPEND or _UPDATE
 * @return      the handle, or a KERNAL_ERR_* code
 */
int64_t files_open_mode(const char *path, int64_t mode) {
    static fat32_entry_t entry;
    volume_t            *volume;
    if (mode < KERNAL_MODE_READ || mode > KERNAL_MODE_UPDATE) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }

    /* Find the file, or make it. */
    int64_t error = files_find(path, &entry, &volume);
    if (error == KERNAL_ERR_NOT_FOUND && mode != KERNAL_MODE_READ) {
        error = create(path, false, &entry, &volume);
    }
    if (error || (error = check_open(volume, &entry, mode))) {
        return error;
    }

    /* Empty it, for KERNAL_MODE_WRITE, before it gets a handle. */
    fat32_file_t file;
    fat32_file_start(&entry, &file);
    if (mode == KERNAL_MODE_WRITE && file.size > 0
        && (error = finish(volume, fat32_truncate(&volume->fs, &file, 0)))) {
        return error;
    }

    int64_t handle = files_take_handle(HANDLE_FILE, volume);
    if (handle > 0) {
        handle_t *h = files_get_handle(handle, HANDLE_FILE);
        h->file     = file;
        h->position = 0;
        h->mode     = mode;
    }
    return handle;
}

/**
 * KERNAL_WRITE: writes to an open file from its position on, and moves the
 * position past what was written. With KERNAL_MODE_APPEND every write goes
 * to the end. The file is saved for good when it is closed.
 *
 * @param handle  the file's handle, open for writing
 * @param buf     the data (checked by the caller)
 * @param size    its length
 * @return        the number of bytes written (fewer than size only when the
 *                drive filled up), or a KERNAL_ERR_* code
 */
int64_t files_write(int64_t handle, const uint8_t *buf, uint64_t size) {
    handle_t *h = files_get_handle(handle, HANDLE_FILE);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    if (h->mode == KERNAL_MODE_READ) {
        return KERNAL_ERR_READ_ONLY;
    }

    if (h->mode == KERNAL_MODE_APPEND) {
        h->position = h->file.size;
    }
    uint64_t       written;
    fat32_result_t result =
        fat32_write_at(&h->volume->fs, &h->file, h->position, buf, size, &written);
    h->position += written;
    if (result == FAT32_OK || (result == FAT32_FULL && written > 0)) {
        return (int64_t)written;
    }
    return fat_error(result);
}

/**
 * KERNAL_DELETE: deletes a file that is not open and not read-only.
 *
 * @param path  the file's path
 * @return      0, or a KERNAL_ERR_* code (KERNAL_ERR_IS_DIRECTORY for a
 *              directory: see files_rmdir)
 */
int64_t files_delete(const char *path) {
    static fat32_entry_t entry;
    volume_t            *volume;

    int64_t error = files_find(path, &entry, &volume);
    if (error) {
        return error;
    }
    if (entry.attributes & FAT32_ATTR_DIRECTORY) {
        return KERNAL_ERR_IS_DIRECTORY;
    }
    if (entry.attributes & FAT32_ATTR_READ_ONLY) {
        return KERNAL_ERR_READ_ONLY;
    }
    if (files_file_open(volume, &entry, true)) {
        return KERNAL_ERR_IN_USE;
    }
    return finish(volume, fat32_delete(&volume->fs, &entry));
}

/**
 * KERNAL_MKDIR: makes an empty directory.
 *
 * @param path  the new directory's path; the directory it goes in must exist
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t files_mkdir(const char *path) {
    static fat32_entry_t entry;
    volume_t            *volume;

    int64_t error = create(path, true, &entry, &volume);
    if (error) {
        return error;
    }
    return finish(volume, FAT32_OK);
}

/**
 * Finds a directory that is about to be removed or renamed, and checks
 * that it is not in use: not the current directory or one above it, and
 * not open for reading its entries.
 *
 * @param path    its path
 * @param entry   receives its entry
 * @param volume  receives the selected drive
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t find_free_directory(const char *path, fat32_entry_t *entry, volume_t **volume) {
    static char full_path[VOLUME_PATH_MAX + 1];

    *volume = volumes_selected();
    if (!*volume) {
        return KERNAL_ERR_NO_DRIVE;
    }
    int64_t error = files_path_error(volumes_resolve(*volume, path, entry, full_path));
    if (error) {
        return error;
    }
    if (!(entry->attributes & FAT32_ATTR_DIRECTORY)) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }
    if (volumes_in_current_path(*volume, full_path)
        || files_directory_open(*volume, entry->first_cluster)) {
        return KERNAL_ERR_IN_USE;
    }
    return 0;
}

/**
 * KERNAL_RMDIR: removes an empty directory.
 *
 * @param path  the directory's path
 * @return      0, or a KERNAL_ERR_* code (KERNAL_ERR_NOT_EMPTY if it holds
 *              anything, KERNAL_ERR_IN_USE if it is a current directory)
 */
int64_t files_rmdir(const char *path) {
    static fat32_entry_t entry;
    volume_t            *volume;

    int64_t error = find_free_directory(path, &entry, &volume);
    if (error) {
        return error;
    }
    return finish(volume, fat32_delete(&volume->fs, &entry));
}

/**
 * Finds what is about to be renamed, and checks that it is not in use: a
 * file must not be open, a directory not current (see
 * find_free_directory).
 *
 * @param path    its path
 * @param entry   receives its entry
 * @param volume  receives the selected drive
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t find_renamable(const char *path, fat32_entry_t *entry, volume_t **volume) {
    int64_t error = files_find(path, entry, volume);
    if (error) {
        return error;
    }
    if (entry->attributes & FAT32_ATTR_DIRECTORY) {
        return find_free_directory(path, entry, volume);
    }
    return files_file_open(*volume, entry, true) ? KERNAL_ERR_IN_USE : 0;
}

/**
 * KERNAL_RENAME: renames a file or directory, and moves it if the new path
 * is in another directory (of the same drive).
 *
 * @param from  its path
 * @param to    its new path; the directory must exist, the name must not
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t files_rename(const char *from, const char *to) {
    static fat32_entry_t entry, directory, renamed;
    volume_t            *volume;
    const char          *name;

    int64_t error = find_renamable(from, &entry, &volume);
    if (error) {
        return error;
    }
    error = files_path_error(volumes_resolve_parent(volume, to, &directory, &name));
    if (error) {
        return error;
    }
    if (!name) {
        return KERNAL_ERR_EXISTS; /* the top directory */
    }
    return finish(volume,
                  fat32_rename(&volume->fs, &entry, directory.first_cluster, name, &renamed));
}
