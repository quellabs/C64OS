/*
 * Partition tables: finds the partitions on a drive that may hold a FAT
 * filesystem. Understands GPT (current PCs), the old MBR table, and drives
 * without a table that hold one filesystem from sector 0 (some USB sticks).
 * Whether a partition really holds FAT32 or FAT16 is for fat32_mount to
 * decide.
 */
#ifndef SIXTYFOUR_FS_PARTITIONS_H
#define SIXTYFOUR_FS_PARTITIONS_H

#include "drivers/drives.h"

typedef enum {
    TABLE_NONE,
    TABLE_MBR,
    TABLE_GPT,
    TABLE_ERROR, /* the drive could not be read */
} partition_table_t;

/* Called for each candidate partition: its first sector and its length. */
typedef void (*partition_visit_t)(uint64_t start, uint64_t sectors, void *context);

partition_table_t partitions_scan(const drive_t *drive, partition_visit_t visit, void *context);

const char *partitions_table_name(partition_table_t table);

#endif
