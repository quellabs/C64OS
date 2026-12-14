/*
 * SIXTYFOUR OS's drives for the file dialog (filedlg.c), through the
 * KERNAL (sdk/sixtyfour.h): the drives are the device numbers SHOW DRIVES
 * lists, a directory is read with k_opendir and k_readdir. Choosing a
 * drive makes it the program's current one, as the @ commands do; no
 * drive's current directory changes. The host tests use a file system of
 * their own instead of this one.
 */
#include "tvision/tvision.h"
#include "sdk/sixtyfour.h"

/**
 * The KERNAL's error codes in words (KERNAL_ERR_*, from -1 on).
 *
 * @param code  a KERNAL_ERR_* code
 * @return      the words
 */
const char *tv_sixtyfour_error_text(int code) {
    static const char *const texts[] = {
        "Bad argument",  "File not found",    "Not a directory", "Is a directory",
        "Path too long", "Disk error",        "Too many files",  "No such drive",
        "Bad handle",    "Out of memory",     "Not a program",   "Busy",
        "File exists",   "Disk full",         "Bad file name",   "Directory not empty",
        "File in use",   "File is read-only",
    };
    if (code < 0 && -code <= (int)(sizeof texts / sizeof texts[0])) {
        return texts[-code - 1];
    }
    return "Error";
}

/**
 * The drives' device numbers, from the disks the KERNAL lists (each disk
 * names the numbers on it, as "8 9").
 *
 * @param devices  receives them
 * @param max      room in devices
 * @return         how many
 */
static int drives(int *devices, int max) {
    kernal_device_info_t info;
    int64_t              disks = k_device(KERNAL_DEVICE_DISK, 0, &info);
    int                  count = 0;

    for (int64_t i = 0; i < disks; i++) {
        k_device(KERNAL_DEVICE_DISK, (uint64_t)i, &info);
        int number = -1;
        for (const char *c = info.devices;; c++) {
            if (*c >= '0' && *c <= '9') {
                number = (number < 0 ? 0 : number * 10) + (*c - '0');
                continue;
            }
            if (number >= 0 && count < max) {
                devices[count++] = number;
            }
            number = -1;
            if (!*c) {
                break;
            }
        }
    }
    return count;
}

/**
 * A drive's current directory.
 *
 * @param drive  its device number
 * @param path   receives the directory
 * @param size   room in path
 * @return       0, or a KERNAL_ERR_* code
 */
static int current_dir(int drive, char *path, size_t size) {
    int64_t result = k_drive_set(drive);
    result         = result < 0 ? result : k_getcwd(path, size);
    return result < 0 ? (int)result : 0;
}

/**
 * Lists a directory.
 *
 * @param drive  its drive
 * @param dir    the directory, from the root
 * @param add    called for each entry
 * @param ctx    passed to add
 * @return       0, or a KERNAL_ERR_* code
 */
static int read_dir(int drive, const char *dir, tv_dir_add_fn_t *add, void *ctx) {
    int64_t handle = k_drive_set(drive);
    handle         = handle < 0 ? handle : k_opendir(dir);
    if (handle < 0) {
        return (int)handle;
    }
    kernal_file_info_t info;
    while (k_readdir(handle, &info) > 0) {
        add(ctx, info.name, info.size, (info.attributes & KERNAL_ATTR_DIRECTORY) != 0);
    }
    k_close(handle);
    return 0;
}

/**
 * What a path is.
 *
 * @param drive  its drive
 * @param path   the path, from the root
 * @return       1 for a directory, 0 for a file, a KERNAL_ERR_* code for
 *               nothing
 */
static int kind(int drive, const char *path) {
    kernal_file_info_t info;
    int64_t            result = k_drive_set(drive);
    result                    = result < 0 ? result : k_stat(path, &info);
    if (result < 0) {
        return (int)result;
    }
    return (info.attributes & KERNAL_ATTR_DIRECTORY) ? 1 : 0;
}

/**
 * SIXTYFOUR OS's drives, for tv_file_dialog.
 *
 * @return  the file system
 */
const tv_file_system_t *tv_sixtyfour_files(void) {
    static const tv_file_system_t files = {
        .drives      = drives,
        .current_dir = current_dir,
        .read_dir    = read_dir,
        .kind        = kind,
        .error_text  = tv_sixtyfour_error_text,
    };
    return &files;
}
