#include "fs/volumes.h"
#include "fs/partitions.h"
#include "lib/lib.h"

#define MAX_DEPTH 64 /* directories in a path */

/* The drive whose partitions are being scanned. */
typedef struct {
    const drive_t *drive;
    size_t         index;
} scan_t;

static volume_t  volumes[VOLUMES_MAX];
static size_t    volume_total;
static places_t *places; /* where the running task is (volumes_use) */
static places_t *all;    /* where every task is, linked (volumes_add) */

/**
 * Makes a task's places the ones every function here works on: the running
 * task's.
 *
 * @param p  the state; kept in use until the next call
 */
void volumes_use(places_t *p) {
    places = p;
}

/**
 * Sets where a task is to how it starts: at the top directory of every
 * volume, with device 8 selected if there is one.
 *
 * @param p  the task's places
 */
void volumes_fresh(places_t *p) {
    for (size_t i = 0; i < VOLUMES_MAX; i++) {
        p->path[i][0] = '/';
        p->path[i][1] = '\0';
    }
    p->selected = volume_total > 0 ? &volumes[0] : NULL;
}

/**
 * Adds a new task's places to the ones looked through for who is in a
 * directory.
 *
 * @param p  the task's places; they stay in the list for good
 */
void volumes_add(places_t *p) {
    p->next = all;
    all     = p;
}

/**
 * A volume's current directory.
 *
 * @param volume  the volume
 * @return        its path, "/" or such as "/GAMES/ELITE", in the running
 *                task's places
 */
char *volumes_path(const volume_t *volume) {
    return places->path[volume->device - VOLUME_FIRST_DEVICE];
}

/**
 * Gives a partition the next device number if it holds FAT32 or FAT16
 * (partitions_scan callback).
 *
 * @param start    the partition's first sector
 * @param sectors  its length
 * @param context  the drive being scanned (scan_t *); not const because the
 *                 callback type says void *
 */
// cppcheck-suppress constParameterCallback
static void add_partition(uint64_t start, uint64_t sectors, void *context) {
    const scan_t *scan = context;
    if (volume_total == VOLUMES_MAX) {
        return;
    }

    volume_t *v = &volumes[volume_total];
    if (fat32_mount(&v->fs, scan->drive, start, sectors)) {
        v->device = (uint8_t)(VOLUME_FIRST_DEVICE + volume_total);
        v->drive  = scan->index;
        volume_total++;
    }
}

/**
 * Finds the FAT32 and FAT16 filesystems on all drives and gives them device
 * numbers, in drive order. The running task starts at device 8, if there is
 * one. Call after the disk extensions have started.
 */
void volumes_init(void) {
    for (size_t i = 0; i < drives_count(); i++) {
        scan_t scan = { drives_get(i), i };
        partitions_scan(scan.drive, add_partition, &scan);
    }
    volumes_fresh(places);
}

/**
 * Number of volumes found.
 *
 * @return  the number of volumes
 */
size_t volumes_count(void) {
    return volume_total;
}

/**
 * A volume by number.
 *
 * @param index  volume number, from 0 (device 8)
 * @return       the volume, or NULL if there is no such volume
 */
volume_t *volumes_get(size_t index) {
    return index < volume_total ? &volumes[index] : NULL;
}

/**
 * A volume by device number.
 *
 * @param device  the device number
 * @return        the volume, or NULL if no volume has that number
 */
volume_t *volumes_find(int64_t device) {
    if (device < VOLUME_FIRST_DEVICE || device > VOLUME_LAST_DEVICE) {
        return NULL;
    }
    return volumes_get((size_t)(device - VOLUME_FIRST_DEVICE));
}

/**
 * The selected device.
 *
 * @return  the volume, or NULL if there are no volumes
 */
volume_t *volumes_selected(void) {
    return places->selected;
}

/**
 * Makes a volume the selected device.
 *
 * @param volume  the volume (from volumes_get or volumes_find)
 */
void volumes_select(volume_t *volume) {
    places->selected = volume;
}

/**
 * Builds the full path to split: the volume's current directory, a '/' and
 * the path, or the path alone if it starts with '/'.
 *
 * @param v       the volume
 * @param path    the path
 * @param buffer  receives the result, NUL-terminated (2 * (VOLUME_PATH_MAX
 *                + 1) bytes)
 * @param total   receives its length
 * @return        PATH_OK, or PATH_TOO_LONG
 */
static path_result_t join_path(const volume_t *v, const char *path, char *buffer, size_t *total) {
    size_t given = strlen(path);
    if (given > VOLUME_PATH_MAX) {
        return PATH_TOO_LONG;
    }

    *total = 0;
    if (path[0] != '/') {
        const char *current = volumes_path(v);
        *total              = strlen(current);
        memcpy(buffer, current, *total);
        buffer[(*total)++] = '/';
    }
    memcpy(buffer + *total, path, given + 1);
    *total += given;
    return PATH_OK;
}

/**
 * Splits a path, taken from the volume's current directory unless it starts
 * with '/', into the names of the directories from the top down, with "."
 * and ".." worked out. ".." at the top stays at the top.
 *
 * @param v      the volume
 * @param path   the path
 * @param names  receives pointers to the names (into a static buffer that
 *               the next call overwrites)
 * @param depth  receives the number of names
 * @return       PATH_OK, or PATH_TOO_LONG
 */
static path_result_t split_path(const volume_t *v, const char *path, const char *names[MAX_DEPTH],
                                size_t *depth) {
    static char buffer[2 * (VOLUME_PATH_MAX + 1)];
    size_t      total;
    if (join_path(v, path, buffer, &total) != PATH_OK) {
        return PATH_TOO_LONG;
    }

    /* Cut the path into names at the slashes. */
    for (size_t i = 0; i < total; i++) {
        if (buffer[i] == '/') {
            buffer[i] = '\0';
        }
    }

    /* Keep the names that lead somewhere: "" (from "//") and "." stay where
     * they are, ".." takes the last name off again. */
    *depth = 0;
    for (size_t i = 0; i < total; i += strlen(buffer + i) + 1) {
        const char *name = buffer + i;
        if (name[0] == '\0' || strcmp(name, ".") == 0) {
            continue;
        }
        if (strcmp(name, "..") == 0) {
            if (*depth > 0) {
                (*depth)--;
            }
            continue;
        }
        if (*depth == MAX_DEPTH) {
            return PATH_TOO_LONG;
        }
        names[(*depth)++] = name;
    }
    return PATH_OK;
}

/**
 * Looks up one name in a directory, on the way down a path.
 *
 * @param volume  the volume
 * @param name    the name
 * @param entry   holds the directory to look in; receives what was found
 * @return        PATH_OK or the reason it failed
 */
static path_result_t step_into(const volume_t *volume, const char *name, fat32_entry_t *entry) {
    if (!(entry->attributes & FAT32_ATTR_DIRECTORY)) {
        return PATH_NOT_DIRECTORY;
    }

    switch (fat32_find(&volume->fs, entry->first_cluster, name, entry)) {
    case FAT32_NOT_FOUND:
        return PATH_NOT_FOUND;
    case FAT32_ERROR:
        return PATH_DISK_ERROR;
    case FAT32_OK:
    default:
        break;
    }

    /* ".." in a directory just below the top says cluster 0 for the top. */
    if ((entry->attributes & FAT32_ATTR_DIRECTORY) && entry->first_cluster == 0) {
        entry->first_cluster = volume->fs.root_cluster;
    }
    return PATH_OK;
}

/**
 * Adds a name to a path being built: "/" + "Games" gives "/Games", and
 * "/Games" + "Elite" gives "/Games/Elite".
 *
 * @param full_path  the path so far (VOLUME_PATH_MAX + 1 bytes)
 * @param len        its length; updated
 * @param name       the name to add
 * @return           PATH_OK, or PATH_TOO_LONG
 */
static path_result_t append_name(char *full_path, size_t *len, const char *name) {
    size_t n = strlen(name);
    if (*len + (*len > 1) + n > VOLUME_PATH_MAX) {
        return PATH_TOO_LONG;
    }

    if (*len > 1) {
        full_path[(*len)++] = '/';
    }
    memcpy(full_path + *len, name, n);
    *len += n;
    return PATH_OK;
}

/**
 * Goes down a list of names from the top directory.
 *
 * @param volume     the volume
 * @param names      the names, from the top down
 * @param depth      how many
 * @param entry      receives where they lead (see volumes_resolve)
 * @param full_path  receives the path as stored on the disk
 * @return           PATH_OK or the reason it failed
 */
static path_result_t walk_down(const volume_t *volume, const char *const *names, size_t depth,
                               fat32_entry_t *entry, char *full_path) {
    /* Start at the top directory... */
    entry->name[0]       = '\0';
    entry->attributes    = FAT32_ATTR_DIRECTORY;
    entry->first_cluster = volume->fs.root_cluster;
    entry->size          = 0;
    entry->entry_cluster = 0; /* it has no entry of its own */
    full_path[0]         = '/';
    size_t len           = 1;

    /* ...and go down one name at a time, spelling each as the disk does. */
    path_result_t result = PATH_OK;
    for (size_t i = 0; i < depth && result == PATH_OK; i++) {
        result = step_into(volume, names[i], entry);
        if (result == PATH_OK) {
            result = append_name(full_path, &len, entry->name);
        }
    }
    full_path[len] = '\0';
    return result;
}

/**
 * Finds the file or directory a path leads to on a volume.
 *
 * @param volume     the volume
 * @param path       the path; relative to the current directory unless it
 *                   starts with '/'
 * @param entry      receives the entry; for the top directory, a directory
 *                   entry with an empty name. A directory's first_cluster is
 *                   always a valid cluster (also for the top directory)
 * @param full_path  receives the path from the top as stored on the disk,
 *                   such as "/Games/Elite" (VOLUME_PATH_MAX + 1 bytes)
 * @return           PATH_OK or the reason it failed
 */
path_result_t volumes_resolve(const volume_t *volume, const char *path, fat32_entry_t *entry,
                              char *full_path) {
    const char   *names[MAX_DEPTH];
    size_t        depth;
    path_result_t result = split_path(volume, path, names, &depth);
    if (result != PATH_OK) {
        return result;
    }
    return walk_down(volume, names, depth, entry, full_path);
}

/**
 * Finds the directory a path's last name is in, for making something new
 * there: "GAMES/NEW.BAS" gives GAMES and "NEW.BAS".
 *
 * @param volume  the volume
 * @param path    the path, as for volumes_resolve
 * @param entry   receives the directory's entry (see volumes_resolve)
 * @param name    receives the last name (valid until the next call into
 *                this module), or NULL if the path is the top directory
 * @return        PATH_OK, PATH_NOT_DIRECTORY if the directory is a file,
 *                or why the path could not be followed
 */
path_result_t volumes_resolve_parent(const volume_t *volume, const char *path, fat32_entry_t *entry,
                                     const char **name) {
    static char   full_path[VOLUME_PATH_MAX + 1];
    const char   *names[MAX_DEPTH];
    size_t        depth;
    path_result_t result = split_path(volume, path, names, &depth);
    if (result != PATH_OK) {
        return result;
    }

    *name  = depth > 0 ? names[depth - 1] : NULL;
    result = walk_down(volume, names, depth > 0 ? depth - 1 : 0, entry, full_path);
    if (result == PATH_OK && !(entry->attributes & FAT32_ATTR_DIRECTORY)) {
        return PATH_NOT_DIRECTORY;
    }
    return result;
}

/**
 * Whether a directory is a current directory or one above it.
 *
 * @param current    the current directory's path
 * @param full_path  the directory's, spelled the same way
 * @return           true if the current directory is it or lies inside it
 */
static bool is_inside(const char *current, const char *full_path) {
    size_t n = strlen(full_path);
    if (strlen(current) < n || memcmp(current, full_path, n) != 0) {
        return false;
    }
    return current[n] == '\0' || current[n] == '/' || n == 1;
}

/**
 * Whether a directory is any task's current directory on a volume or one
 * above it, which must then not be removed or renamed.
 *
 * @param volume     the volume
 * @param full_path  the directory's path from the top, as volumes_resolve
 *                   spells it
 * @return           true if the current directory is it or lies inside it
 */
bool volumes_in_current_path(const volume_t *volume, const char *full_path) {
    for (const places_t *p = all; p; p = p->next) {
        if (is_inside(p->path[volume->device - VOLUME_FIRST_DEVICE], full_path)) {
            return true;
        }
    }
    return false;
}

/**
 * Changes a volume's current directory.
 *
 * @param volume  the volume
 * @param path    the new directory, as for volumes_resolve
 * @return        PATH_OK, PATH_NOT_DIRECTORY if the path leads to a file, or
 *                why the path could not be followed
 */
path_result_t volumes_change_directory(const volume_t *volume, const char *path) {
    static fat32_entry_t entry;
    static char          full_path[VOLUME_PATH_MAX + 1];

    path_result_t result = volumes_resolve(volume, path, &entry, full_path);
    if (result != PATH_OK) {
        return result;
    }
    if (!(entry.attributes & FAT32_ATTR_DIRECTORY)) {
        return PATH_NOT_DIRECTORY;
    }

    memcpy(volumes_path(volume), full_path, strlen(full_path) + 1);
    return PATH_OK;
}
