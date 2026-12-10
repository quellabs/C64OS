/*
 * Volumes: the FAT32 filesystems found on the drives, each with a device
 * number (8, 9, ... in the order found: drive 0's partitions first, as on
 * the C64 the first disk drive is device 8), and the selected device that
 * paths are on.
 *
 * Each volume has its own current directory, and every task its own selected
 * device and current directories (places_t in its task_t). Paths use '/'
 * between names: "GAMES/SNAKE.BAS" starts in the current directory,
 * "/GAMES" at the top; ".." is the directory above, "." the directory itself.
 */
#ifndef SIXTYFOUR_FS_VOLUMES_H
#define SIXTYFOUR_FS_VOLUMES_H

#include <stddef.h>
#include "fs/fat32.h"

#define VOLUME_PATH_MAX 255

#define VOLUME_FIRST_DEVICE 8  /* the first volume's device number, as the C64's first drive */
#define VOLUME_LAST_DEVICE  30 /* the last, as on the C64's serial bus */

typedef struct {
    uint8_t device; /* its device number, VOLUME_FIRST_DEVICE and up */
    size_t  drive;  /* number of the drive it is on (drives_get) */
    fat32_t fs;
} volume_t;

#define VOLUMES_MAX (VOLUME_LAST_DEVICE - VOLUME_FIRST_DEVICE + 1) /* one per device number */

/* Where a task is on the volumes: the selected device (NULL if there are
 * none), and each volume's current directory, "/" or "/GAMES/ELITE". */
typedef struct places {
    volume_t      *selected;
    char           path[VOLUMES_MAX][VOLUME_PATH_MAX + 1];
    struct places *next; /* another task's */
} places_t;

void volumes_use(places_t *p);
void volumes_fresh(places_t *p);
void volumes_add(places_t *p);

char *volumes_path(const volume_t *volume);

typedef enum {
    PATH_OK,
    PATH_NOT_FOUND,
    PATH_NOT_DIRECTORY, /* a name before the last one is a file */
    PATH_TOO_LONG,
    PATH_DISK_ERROR,
} path_result_t;

void volumes_init(void);

size_t volumes_count(void);

volume_t *volumes_get(size_t index);

volume_t *volumes_find(int64_t device);

volume_t *volumes_selected(void);

void volumes_select(volume_t *volume);

path_result_t volumes_resolve(const volume_t *volume, const char *path, fat32_entry_t *entry,
                              char *full_path);

path_result_t volumes_resolve_parent(const volume_t *volume, const char *path, fat32_entry_t *entry,
                                     const char **name);

bool volumes_in_current_path(const volume_t *volume, const char *full_path);

path_result_t volumes_change_directory(const volume_t *volume, const char *path);

#endif
