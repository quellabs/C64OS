/*
 * FAT32 filesystem, read-only for now.
 *
 * Long file names are supported; characters outside ASCII read as '?'.
 * Directory entries are delivered in on-disk order, through a callback or
 * one at a time with a cursor; files are read whole through a callback, or
 * in pieces from any offset. The
 * module works with static buffers, so it is not reentrant: callbacks must
 * not call fat32 functions themselves.
 */
#ifndef C64OS_FS_FAT32_H
#define C64OS_FS_FAT32_H

#include <stdbool.h>
#include <stdint.h>
#include "drivers/drives.h"

#define FAT32_NAME_MAX          255
#define FAT32_LABEL_MAX         11

#define FAT32_ATTR_HIDDEN       0x02
#define FAT32_ATTR_SYSTEM       0x04
#define FAT32_ATTR_DIRECTORY    0x10

typedef enum {
    FAT32_OK,
    FAT32_NOT_FOUND,
    FAT32_ERROR,                /* a read failed, or the filesystem is damaged */
} fat32_result_t;

typedef struct {
    const drive_t *drive;
    uint32_t       sector_size;
    uint32_t       cluster_sectors;
    uint32_t       cluster_bytes;
    uint64_t       fat_start;       /* first sector of the first FAT, on the drive */
    uint64_t       data_start;      /* first sector of cluster 2, on the drive */
    uint32_t       cluster_count;   /* clusters 2 .. cluster_count + 1 exist */
    uint32_t       root_cluster;
    uint64_t       free_clusters;   /* UINT64_MAX until known */
    char           label[FAT32_LABEL_MAX + 1];  /* volume name, trimmed; may be empty */
} fat32_t;

typedef struct {
    char     name[FAT32_NAME_MAX + 1];
    uint8_t  attributes;            /* FAT32_ATTR_* */
    uint32_t first_cluster;
    uint32_t size;                  /* bytes; 0 for a directory */
} fat32_entry_t;

/* A place in a directory, for reading it an entry at a time. */
typedef struct {
    uint32_t cluster;
    uint32_t offset;                /* of the next entry in the cluster */
    bool     done;                  /* the end was reached */
} fat32_cursor_t;

/* A file being read in pieces. */
typedef struct {
    uint32_t first_cluster;
    uint32_t size;
    uint32_t cluster;               /* the cluster read last... */
    uint64_t cluster_start;         /* ...and where it starts in the file */
} fat32_file_t;

/* Return false to stop the listing early. */
typedef bool (*fat32_visit_t)(const fat32_entry_t *entry, void *context);

/* Gets a file's data, a cluster at a time. Return false to stop reading. */
typedef bool (*fat32_data_t)(const uint8_t *data, uint32_t length, void *context);

bool fat32_mount(fat32_t *fs, const drive_t *drive, uint64_t start, uint64_t sectors);

fat32_result_t fat32_list(const fat32_t *fs, uint32_t directory, fat32_visit_t visit, void *context);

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

#endif
