/*
 * Volumes: the FAT32 filesystems found on the drives, each with a drive
 * letter (A, B, ... in the order found: drive 0's partitions first), and the
 * selected drive that DIR and TYPE work on.
 */
#ifndef C64OS_FS_VOLUMES_H
#define C64OS_FS_VOLUMES_H

#include <stddef.h>
#include "fs/fat32.h"

typedef struct {
    char     letter;
    size_t   drive;         /* number of the drive it is on (drives_get) */
    fat32_t  fs;
    uint32_t directory;     /* current directory: its first cluster */
} volume_t;

void volumes_init(void);

size_t volumes_count(void);

volume_t *volumes_get(size_t index);

volume_t *volumes_find(char letter);

volume_t *volumes_selected(void);

void volumes_select(volume_t *volume);

#endif
