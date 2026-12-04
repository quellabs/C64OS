/*
 * Drives: the list of block devices (disks) found by the disk drivers, and
 * a common way to read them, whatever the controller (NVMe, SATA via AHCI,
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
    bool  (*read)(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer);
    void *driver_data; /* for the driver's own use */
};

bool drives_add(const drive_t *drive);

size_t drives_count(void);

const drive_t *drives_get(size_t index);

bool drive_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer);

#endif
