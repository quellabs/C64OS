/*
 * Drives: the list of block devices (disks) found by the disk drivers, and
 * a common way to read and write them, whatever the controller (NVMe, SATA via AHCI,
 * and USB mass storage). Drives are numbered 0, 1, ... in the order they
 * were found.
 */
#ifndef SIXTYFOUR_DRIVES_H
#define SIXTYFOUR_DRIVES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DRIVE_MODEL_MAX  40
#define DRIVE_SECTOR_MAX 4096 /* largest sector size a driver may report */

typedef struct drive drive_t;

struct drive {
    const char *type;                       /* controller type: "NVME", "SATA", "USB" */
    char        model[DRIVE_MODEL_MAX + 1]; /* as the drive reports it */
    uint32_t    sector_size;                /* bytes per sector (block) */
    uint64_t    sector_count;

    /* Reads count sectors from lba on into buffer (any kernel memory);
     * returns false on a device error. Called only with a valid range. */
    bool (*read)(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer);

    /* Writes count sectors from buffer (any kernel memory) to lba on;
     * returns false on a device error. Called only with a valid range. The
     * data may sit in the drive's cache until flush. */
    bool (*write)(const drive_t *drive, uint64_t lba, uint32_t count, const void *buffer);

    /* Makes the drive store what is in its write cache; returns false on a
     * device error. */
    bool (*flush)(const drive_t *drive);

    void *driver_data; /* for the driver's own use */
};

/* For drivers that move data through a bounce buffer: moves n sectors
 * between the drive and the bounce buffer, from it when writing, into it
 * when reading. */
typedef bool (*drive_chunk_t)(const drive_t *drive, uint64_t lba, uint32_t n, bool write);

bool drive_bounce_transfer(const drive_t *drive, uint64_t lba, uint32_t count, void *in,
                           const void *out, void *bounce, uint32_t bounce_size,
                           drive_chunk_t chunk);

bool drives_add(const drive_t *drive);

size_t drives_count(void);

const drive_t *drives_get(size_t index);

bool drive_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer);

bool drive_write(const drive_t *drive, uint64_t lba, uint32_t count, const void *buffer);

bool drive_flush(const drive_t *drive);

#endif
