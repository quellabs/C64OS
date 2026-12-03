#include "fs/partitions.h"
#include "lib/lib.h"

#define MBR_ENTRIES      446     /* offset of the four 16-byte partition entries */
#define MBR_TYPE_GPT     0xEE    /* protective entry: the drive has a GPT */
#define GPT_MAX_ENTRIES  256

/* MBR partition types for FAT32 (plain and "hidden", CHS and LBA). */
static const uint8_t mbr_fat32_types[] = { 0x0B, 0x0C, 0x1B, 0x1C };

/* GPT partition types that hold FAT, as stored on disk (mixed-endian GUIDs). */
static const uint8_t gpt_basic_data[16] = {     /* EBD0A0A2-B9E5-4433-87C0-68B6B72699C7 */
    0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44,
    0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7,
};
static const uint8_t gpt_efi_system[16] = {     /* C12A7328-F81F-11D2-BA4B-00A0C93EC93B */
    0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11,
    0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B,
};

static uint8_t sector[DRIVE_SECTOR_MAX];

/**
 * Reads a little-endian 32-bit value.
 *
 * @param p  the first byte
 * @return   the value
 */
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/**
 * Reads a little-endian 64-bit value.
 *
 * @param p  the first byte
 * @return   the value
 */
static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

/**
 * Whether a sector is the boot sector of a FAT32 filesystem rather than an
 * MBR: a jump instruction first, and the FAT32 type text.
 *
 * @param s  the sector
 * @return   true for a FAT32 boot sector
 */
static bool is_fat32_boot_sector(const uint8_t *s) {
    return (s[0] == 0xEB || s[0] == 0xE9) && memcmp(s + 82, "FAT32   ", 8) == 0;
}

/**
 * Reports a partition if it lies within the drive.
 *
 * @param drive    the drive
 * @param start    first sector
 * @param sectors  length in sectors
 * @param visit    the callback
 * @param context  passed to the callback
 */
static void report(const drive_t *drive, uint64_t start, uint64_t sectors,
                   partition_visit_t visit, void *context) {
    if (visit && start > 0 && sectors > 0 && start < drive->sector_count
        && sectors <= drive->sector_count - start) {
        visit(start, sectors, context);
    }
}

/**
 * Reports the FAT partitions in a GPT. The header is at sector 1. The CRCs
 * are not checked, and neither is the backup copy at the end of the drive.
 *
 * @param drive    the drive
 * @param visit    the callback
 * @param context  passed to the callback
 * @return         TABLE_GPT, TABLE_MBR if there is no valid GPT header, or
 *                 TABLE_ERROR
 */
static partition_table_t scan_gpt(const drive_t *drive, partition_visit_t visit, void *context) {
    if (!drive_read(drive, 1, 1, sector)) {
        return TABLE_ERROR;
    }
    if (memcmp(sector, "EFI PART", 8) != 0) {
        return TABLE_MBR;
    }
    uint64_t table      = get64(sector + 72);
    uint32_t count      = get32(sector + 80);
    uint32_t entry_size = get32(sector + 84);
    uint32_t size       = drive->sector_size;
    if (entry_size < 128 || entry_size > size || size % entry_size != 0) {
        return TABLE_MBR;
    }
    if (count > GPT_MAX_ENTRIES) {
        count = GPT_MAX_ENTRIES;
    }

    uint32_t per_sector = size / entry_size;
    for (uint32_t i = 0; i < count; i++) {
        if (i % per_sector == 0 && !drive_read(drive, table + i / per_sector, 1, sector)) {
            return TABLE_ERROR;
        }
        const uint8_t *e = sector + (i % per_sector) * entry_size;
        if (memcmp(e, gpt_basic_data, 16) == 0 || memcmp(e, gpt_efi_system, 16) == 0) {
            uint64_t first = get64(e + 32), last = get64(e + 40);
            if (last >= first) {
                report(drive, first, last - first + 1, visit, context);
            }
        }
    }
    return TABLE_GPT;
}

/**
 * Finds the partitions on a drive that may hold FAT32 and reports each one.
 *
 * @param drive    the drive
 * @param visit    called for each candidate partition, or NULL to only find
 *                 out the kind of table
 * @param context  passed to visit
 * @return         the kind of partition table found
 */
partition_table_t partitions_scan(const drive_t *drive, partition_visit_t visit, void *context) {
    if (!drive_read(drive, 0, 1, sector)) {
        return TABLE_ERROR;
    }
    if (sector[510] != 0x55 || sector[511] != 0xAA) {
        return TABLE_NONE;
    }
    if (is_fat32_boot_sector(sector)) {
        if (visit) {
            visit(0, drive->sector_count, context);   /* the whole drive */
        }
        return TABLE_NONE;
    }

    for (int i = 0; i < 4; i++) {
        if (sector[MBR_ENTRIES + 16 * i + 4] == MBR_TYPE_GPT) {
            partition_table_t gpt = scan_gpt(drive, visit, context);
            if (gpt != TABLE_MBR) {
                return gpt;
            }
            if (!drive_read(drive, 0, 1, sector)) {     /* scan_gpt overwrote it */
                return TABLE_ERROR;
            }
            break;
        }
    }

    for (int i = 0; i < 4; i++) {
        const uint8_t *e = sector + MBR_ENTRIES + 16 * i;
        for (size_t t = 0; t < sizeof mbr_fat32_types; t++) {
            if (e[4] == mbr_fat32_types[t]) {
                report(drive, get32(e + 8), get32(e + 12), visit, context);
            }
        }
    }
    return TABLE_MBR;
}

/**
 * Name of a kind of partition table, for listings.
 *
 * @param table  the kind
 * @return       "GPT", "MBR", "NONE" or "ERROR"
 */
const char *partitions_table_name(partition_table_t table) {
    switch (table) {
    case TABLE_MBR:
        return "MBR";
    case TABLE_GPT:
        return "GPT";
    case TABLE_ERROR:
        return "ERROR";
    case TABLE_NONE:
    default:
        return "NONE";
    }
}
