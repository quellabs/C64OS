/*
 * A drive in memory for the filesystem tests: a disk image loaded from a
 * file, read and written through the drive_t interface, and saved again.
 */
#ifndef SIXTYFOUR_TEST_MEMDISK_H
#define SIXTYFOUR_TEST_MEMDISK_H

#include <stdbool.h>
#include "drivers/drives.h"

bool memdisk_load(drive_t *drive, const char *path, uint32_t sector_size);

bool memdisk_save(const drive_t *drive, const char *path);

void memdisk_fail_writes(drive_t *drive, bool fail);

#endif
