#include "drivers/drives.h"

#define MAX_DRIVES 16

static const drive_t *drives[MAX_DRIVES];
static size_t         drive_total;

/**
 * Adds a drive to the list. The driver keeps the drive_t alive for good.
 *
 * @param drive  the drive, filled in by its driver
 * @return       false if the list is full
 */
bool drives_add(const drive_t *drive) {
    if (drive_total == MAX_DRIVES) {
        return false;
    }
    drives[drive_total++] = drive;
    return true;
}

/**
 * Number of drives found.
 *
 * @return  the number of drives
 */
size_t drives_count(void) {
    return drive_total;
}

/**
 * A drive by number.
 *
 * @param index  drive number, from 0
 * @return       the drive, or NULL if there is no such drive
 */
const drive_t *drives_get(size_t index) {
    return index < drive_total ? drives[index] : NULL;
}

/**
 * Reads sectors from a drive, checking the range first.
 *
 * @param drive   the drive
 * @param lba     first sector number
 * @param count   number of sectors
 * @param buffer  receives count * sector_size bytes
 * @return        false if the range is outside the drive or the drive
 *                reported an error
 */
bool drive_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer) {
    if (count == 0 || lba >= drive->sector_count || count > drive->sector_count - lba) {
        return false;
    }
    return drive->read(drive, lba, count, buffer);
}
