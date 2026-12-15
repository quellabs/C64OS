/*
 * FAT32 and FAT16 filesystems. The names say FAT32, the code does both: they
 * differ in the width of a FAT entry (32 bits, of which 28 are used, or 16)
 * and in the top directory, which on FAT16 is a fixed area between the FATs
 * and cluster 2 rather than a chain. That area goes by the cluster number
 * FAT32_ROOT_AREA, which no real cluster has, so a directory is a cluster
 * number on both; it cannot grow, and when it is full, new entries in it
 * fail with FAT32_FULL. FAT12 is not supported.
 *
 * Long file names are supported for reading; characters outside ASCII read
 * as '?'. Files and directories are created and renamed with 8.3 short
 * names only, for now. Directory entries are delivered in on-disk order,
 * through a callback or one at a time with a cursor; files are read whole
 * through a callback, or in pieces from any offset, and written in pieces
 * at any offset up to their end.
 *
 * Every change goes to the drive at once (both copies of the FAT kept in
 * step), in an order that leaves the filesystem usable if it is cut off:
 * at worst some clusters are lost, never in use twice. fat32_sync brings the
 * free-space count on disk up to date and empties the drive's write cache.
 * Entries are dated by the clock fat32_set_clock gives (FAT's packed date
 * and time); without one, 1 January 1980.
 *
 * The module works with static buffers, so it is not reentrant: callbacks
 * must not call fat32 functions themselves.
 */
#ifndef SIXTYFOUR_FS_FAT32_H
#define SIXTYFOUR_FS_FAT32_H

#include <stdbool.h>
#include <stdint.h>
#include "drivers/drives.h"

#define FAT32_NAME_MAX  255
#define FAT32_LABEL_MAX 11
#define FAT32_FILE_MAX  0xFFFFFFFFULL /* largest file size */
#define FAT32_ROOT_AREA 1             /* FAT16's top directory, as a cluster number */

#define FAT32_ATTR_READ_ONLY 0x01
#define FAT32_ATTR_HIDDEN    0x02
#define FAT32_ATTR_SYSTEM    0x04
#define FAT32_ATTR_DIRECTORY 0x10

typedef enum {
    FAT32_OK,
    FAT32_NOT_FOUND,
    FAT32_ERROR,      /* a read or write failed, or the filesystem is damaged */
    FAT32_EXISTS,     /* the name is taken in that directory */
    FAT32_FULL,       /* no free cluster left, the directory is full, or the file
                         would pass FAT32_FILE_MAX */
    FAT32_BAD_NAME,   /* not a valid 8.3 name */
    FAT32_NOT_EMPTY,  /* the directory still holds entries */
    FAT32_BAD_TARGET, /* a directory cannot move into itself */
} fat32_result_t;

typedef struct {
    const drive_t *drive;
    uint32_t       sector_size;
    uint32_t       cluster_sectors;
    uint32_t       cluster_bytes;
    uint64_t       fat_start;     /* first sector of the FAT in use, on the drive */
    uint32_t       fat_size;      /* sectors per FAT */
    uint32_t       fat_copies;    /* FATs that are written: 1 or 2, one after the other */
    uint64_t       data_start;    /* first sector of cluster 2, on the drive */
    uint32_t       cluster_count; /* clusters 2 .. cluster_count + 1 exist */
    uint32_t       fat_bits;      /* the width of a FAT entry: 32, or 16 for FAT16 */
    uint32_t       root_cluster;  /* FAT32_ROOT_AREA on FAT16 */
    uint64_t       root_start;    /* FAT16: first sector of the top directory's area */
    uint32_t       root_bytes;    /* FAT16: its size, 32 bytes per entry; 0 on FAT32 */
    uint64_t       fsinfo_lba;    /* the FSInfo sector, or 0 if there is none */
    uint64_t       free_clusters; /* UINT64_MAX until known */
    uint32_t       next_free;     /* where to look for a free cluster first */
    char           label[FAT32_LABEL_MAX + 1]; /* volume name, trimmed; may be empty */
} fat32_t;

typedef struct {
    char     name[FAT32_NAME_MAX + 1];
    uint8_t  attributes; /* FAT32_ATTR_* */
    uint32_t first_cluster;
    uint32_t size;       /* bytes; 0 for a directory */
    uint16_t write_date; /* the last change: FAT's packed date, years from 1980 */
    uint16_t write_time; /* and time of day, to 2 seconds */

    /* Where the entry is: its short entry (cluster 0 for the top directory,
     * which has none), and its first slot, which is its first long-name
     * piece or else the short entry itself. */
    uint32_t entry_cluster, entry_offset;
    uint32_t first_slot_cluster, first_slot_offset;
} fat32_entry_t;

/* A place in a directory, for reading it an entry at a time. */
typedef struct {
    uint32_t cluster;
    uint32_t offset; /* of the next entry in the cluster */
    bool     done;   /* the end was reached */
} fat32_cursor_t;

/* A file being read or written in pieces. */
typedef struct {
    uint32_t first_cluster; /* 0 while the file is empty */
    uint32_t size;
    uint32_t cluster;       /* the cluster used last... */
    uint64_t cluster_start; /* ...and where it starts in the file */
    uint32_t entry_cluster; /* where its directory entry is */
    uint32_t entry_offset;
} fat32_file_t;

/* The date and time now, as FAT packs them: the date in the top 16 bits
 * (year - 1980 << 9 | month << 5 | day), the time below (hour << 11 |
 * minute << 5 | second / 2). */
typedef uint32_t (*fat32_clock_t)(void);

/* Return false to stop the listing early. */
typedef bool (*fat32_visit_t)(const fat32_entry_t *entry, void *context);

/* Gets a file's data, a cluster at a time. Return false to stop reading. */
typedef bool (*fat32_data_t)(const uint8_t *data, uint32_t length, void *context);

bool fat32_mount(fat32_t *fs, const drive_t *drive, uint64_t start, uint64_t sectors);
void fat32_set_clock(fat32_clock_t clock);

fat32_result_t fat32_list(const fat32_t *fs, uint32_t directory, fat32_visit_t visit,
                          void *context);

fat32_result_t fat32_find(const fat32_t *fs, uint32_t directory, const char *name,
                          fat32_entry_t *entry);

fat32_result_t fat32_read(const fat32_t *fs, const fat32_entry_t *file, fat32_data_t data,
                          void *context);

void fat32_dir_start(uint32_t directory, fat32_cursor_t *cursor);

fat32_result_t fat32_dir_next(const fat32_t *fs, fat32_cursor_t *cursor, fat32_entry_t *entry);

void fat32_file_start(const fat32_entry_t *entry, fat32_file_t *file);

fat32_result_t fat32_read_at(const fat32_t *fs, fat32_file_t *file, uint64_t offset, uint8_t *out,
                             uint64_t length, uint64_t *got);

fat32_result_t fat32_free_bytes(fat32_t *fs, uint64_t *bytes);

fat32_result_t fat32_create(fat32_t *fs, uint32_t directory, const char *name, bool is_directory,
                            fat32_entry_t *entry);

fat32_result_t fat32_write_at(fat32_t *fs, fat32_file_t *file, uint64_t offset, const uint8_t *data,
                              uint64_t length, uint64_t *written);

fat32_result_t fat32_truncate(fat32_t *fs, fat32_file_t *file, uint32_t size);

fat32_result_t fat32_delete(fat32_t *fs, const fat32_entry_t *entry);

fat32_result_t fat32_rename(fat32_t *fs, const fat32_entry_t *entry, uint32_t directory,
                            const char *name, fat32_entry_t *renamed);

fat32_result_t fat32_sync(const fat32_t *fs);

#endif
