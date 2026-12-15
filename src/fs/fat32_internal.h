/*
 * What fat32.c (mounting and reading) shares with fat32_write.c (writing):
 * on-disk constants, the shared cluster and FAT sector buffers, and the
 * functions that go through them. Not for use outside src/fs/fat32*.c.
 */
#ifndef SIXTYFOUR_FS_FAT32_INTERNAL_H
#define SIXTYFOUR_FS_FAT32_INTERNAL_H

#include "fs/fat32.h"

#define CLUSTER_MAX  65536      /* largest cluster size accepted */
#define ENTRY_MASK   0x0FFFFFFF /* FAT entries use 28 bits */
#define END_OF_CHAIN 0x0FFFFFF8 /* and above */
#define FREE_UNKNOWN UINT64_MAX

#define ENTRY_SIZE     32
#define ATTR_VOLUME    0x08
#define ATTR_LONG_NAME 0x0F /* a long-name piece, not a real entry */
#define ENTRY_END      0x00 /* first name byte: no entries follow */
#define ENTRY_DELETED  0xE5
#define LONG_LAST      0x40 /* in a long-name piece's sequence number */

/* The cluster buffer: holds one cluster at a time (see fat_load_cluster). */
extern uint8_t *const fat_buffer;

/**
 * Upper-case version of an ASCII letter.
 *
 * @param c  any character
 * @return   c in upper case, or c itself if it is not a lower-case letter
 */
static inline char fat_to_upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

bool fat_valid_cluster(const fat32_t *fs, uint32_t c);

bool fat_is_root_area(const fat32_t *fs, uint32_t c);

bool fat_valid_directory(const fat32_t *fs, uint32_t c);

uint32_t fat_cluster_size(const fat32_t *fs, uint32_t c);

uint32_t fat_entry_cluster(const fat32_t *fs, const uint8_t *e);

bool fat_get(const fat32_t *fs, uint32_t c, uint32_t *next);

bool fat_set(const fat32_t *fs, uint32_t c, uint32_t value);

bool fat_load_cluster(const fat32_t *fs, uint32_t c);

void fat_claim_cluster(const fat32_t *fs, uint32_t c);

bool fat_write_back(const fat32_t *fs, uint32_t c, uint32_t offset, uint32_t length);

bool fat_seek(const fat32_t *fs, fat32_file_t *file, uint64_t at);

void fat_short_name_text(const uint8_t *e, char *out);

#endif
