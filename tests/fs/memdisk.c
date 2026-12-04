#include "memdisk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The image and what the tests asked of it. */
typedef struct {
    uint8_t *bytes;
    bool     fail_writes; /* writes report a device error */
} memdisk_t;

/**
 * Reads sectors from the image (the drive_t read function).
 *
 * @param drive   the drive
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  receives them
 * @return        true
 */
static bool disk_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer) {
    const memdisk_t *m = drive->driver_data;
    memcpy(buffer, m->bytes + lba * drive->sector_size, (size_t)count * drive->sector_size);
    return true;
}

/**
 * Writes sectors to the image (the drive_t write function).
 *
 * @param drive   the drive
 * @param lba     first sector
 * @param count   number of sectors
 * @param buffer  holds them
 * @return        false if writes are set to fail
 */
static bool disk_write(const drive_t *drive, uint64_t lba, uint32_t count, const void *buffer) {
    const memdisk_t *m = drive->driver_data;
    if (m->fail_writes) {
        return false;
    }
    memcpy(m->bytes + lba * drive->sector_size, buffer, (size_t)count * drive->sector_size);
    return true;
}

/**
 * Nothing to flush in memory (the drive_t flush function).
 *
 * @param drive  the drive
 * @return       true
 */
static bool disk_flush(const drive_t *drive) {
    (void)drive;
    return true;
}

/**
 * Loads a disk image into memory as a drive.
 *
 * @param drive        filled in
 * @param path         the image file
 * @param sector_size  its sector size
 * @return             false if the file could not be read
 */
bool memdisk_load(drive_t *drive, const char *path, uint32_t sector_size) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }

    /* The whole file, in one piece. */
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    memdisk_t *m = calloc(1, sizeof *m);
    m->bytes     = malloc((size_t)size);
    bool ok      = fread(m->bytes, 1, (size_t)size, f) == (size_t)size;
    fclose(f);

    memset(drive, 0, sizeof *drive);
    drive->type         = "TEST";
    drive->sector_size  = sector_size;
    drive->sector_count = (uint64_t)size / sector_size;
    drive->read         = disk_read;
    drive->write        = disk_write;
    drive->flush        = disk_flush;
    drive->driver_data  = m;
    return ok;
}

/**
 * Saves the drive's image to a file.
 *
 * @param drive  a drive from memdisk_load
 * @param path   the file to write
 * @return       false if it could not be written
 */
bool memdisk_save(const drive_t *drive, const char *path) {
    const memdisk_t *m    = drive->driver_data;
    size_t           size = (size_t)(drive->sector_count * drive->sector_size);
    FILE            *f    = fopen(path, "wb");
    if (!f) {
        return false;
    }
    bool ok = fwrite(m->bytes, 1, size, f) == size;
    return fclose(f) == 0 && ok;
}

/**
 * Makes every write fail from now on, or work again.
 *
 * @param drive  a drive from memdisk_load
 * @param fail   true to make writes fail
 */
void memdisk_fail_writes(drive_t *drive, bool fail) {
    ((memdisk_t *)drive->driver_data)->fail_writes = fail;
}
