#include "fs/volumes.h"
#include "fs/partitions.h"

#define MAX_VOLUMES 26                      /* one per letter */

static volume_t  volumes[MAX_VOLUMES];
static size_t    volume_total;
static volume_t *selected;

/* The drive whose partitions are being scanned. */
typedef struct {
    const drive_t *drive;
    size_t         index;
} scan_t;

/**
 * Gives a partition the next letter if it holds FAT32 (partitions_scan
 * callback).
 *
 * @param start    the partition's first sector
 * @param sectors  its length
 * @param context  the drive being scanned (scan_t *); not const because the
 *                 callback type says void *
 */
// cppcheck-suppress constParameterCallback
static void add_partition(uint64_t start, uint64_t sectors, void *context) {
    const scan_t *scan = context;
    if (volume_total == MAX_VOLUMES) {
        return;
    }
    volume_t *v = &volumes[volume_total];
    if (fat32_mount(&v->fs, scan->drive, start, sectors)) {
        v->letter    = (char)('A' + volume_total);
        v->drive     = scan->index;
        v->directory = v->fs.root_cluster;
        volume_total++;
    }
}

/**
 * Finds the FAT32 filesystems on all drives and gives them letters. Drive A,
 * if there is one, becomes the selected drive. Call after the disk drivers.
 */
void volumes_init(void) {
    for (size_t i = 0; i < drives_count(); i++) {
        scan_t scan = { drives_get(i), i };
        partitions_scan(scan.drive, add_partition, &scan);
    }
    selected = volume_total > 0 ? &volumes[0] : NULL;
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
 * @param index  volume number, from 0 (drive A)
 * @return       the volume, or NULL if there is no such volume
 */
volume_t *volumes_get(size_t index) {
    return index < volume_total ? &volumes[index] : NULL;
}

/**
 * A volume by drive letter.
 *
 * @param letter  the letter, upper or lower case
 * @return        the volume, or NULL if no volume has that letter
 */
volume_t *volumes_find(char letter) {
    if (letter >= 'a' && letter <= 'z') {
        letter = (char)(letter - 'a' + 'A');
    }
    if (letter < 'A' || letter > 'Z') {
        return NULL;
    }
    return volumes_get((size_t)(letter - 'A'));
}

/**
 * The selected drive.
 *
 * @return  the volume, or NULL if there are no volumes
 */
volume_t *volumes_selected(void) {
    return selected;
}

/**
 * Makes a volume the selected drive.
 *
 * @param volume  the volume (from volumes_get or volumes_find)
 */
void volumes_select(volume_t *volume) {
    selected = volume;
}
