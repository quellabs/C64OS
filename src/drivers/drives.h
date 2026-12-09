/*
 * Drives: the list of block devices (disks) the disk extensions added, and a
 * common way to read and write them, whatever the controller (NVMe, SATA
 * via AHCI, and USB mass storage): a request to the drive's extension
 * (CMD_READ, CMD_WRITE, CMD_FLUSH; shared/kxt.h). Drives are numbered 0,
 * 1, ...: NVMe drives first, then SATA, then USB, each kind in the order
 * they were found, so that adding a disk of a later kind does not move
 * the device numbers of the others.
 */
#ifndef SIXTYFOUR_DRIVES_H
#define SIXTYFOUR_DRIVES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shared/kxt.h" /* drive_t, DRIVE_MODEL_MAX, DRIVE_SECTOR_MAX */

bool drive_bounce_transfer(const drive_t *drive, uint64_t lba, uint32_t count, void *in,
                           const void *out, void *bounce, uint32_t bounce_size,
                           drive_chunk_t chunk);

bool drives_add(device_t *device, drive_t *drive);

size_t drives_count(void);

const drive_t *drives_get(size_t index);

bool drive_read(const drive_t *drive, uint64_t lba, uint32_t count, void *buffer);

bool drive_write(const drive_t *drive, uint64_t lba, uint32_t count, const void *buffer);

bool drive_flush(const drive_t *drive);

#endif
