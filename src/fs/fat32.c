#include "fs/fat32.h"
#include "lib/lib.h"

#define CLUSTER_MAX        65536      /* largest cluster size accepted */
#define FAT32_MIN_CLUSTERS 65525      /* fewer clusters: FAT12 or FAT16 */
#define FAT32_MAX_CLUSTERS 0x0FFFFFF5
#define ENTRY_MASK         0x0FFFFFFF /* FAT entries use 28 bits */
#define END_OF_CHAIN       0x0FFFFFF8 /* and above */
#define FREE_UNKNOWN       UINT64_MAX

#define ENTRY_SIZE      32
#define ATTR_VOLUME     0x08
#define ATTR_LONG_NAME  0x0F /* a long-name piece, not a real entry */
#define ENTRY_END       0x00 /* first name byte: no entries follow */
#define ENTRY_DELETED   0xE5
#define LONG_LAST       0x40 /* in a long-name piece's sequence number */
#define LONG_MAX_PIECES 20   /* 20 * 13 = 260 characters */

#define FSINFO_LEAD   0x41615252
#define FSINFO_STRUCT 0x61417272

/* Shared buffers (see fat32.h: not reentrant). fat_owner/fat_lba say which
 * FAT sector fat_sector holds, cluster_owner/cluster_number which cluster
 * the cluster buffer holds; an owner of NULL means none. */
static uint8_t        cluster[CLUSTER_MAX];
static uint8_t        fat_sector[DRIVE_SECTOR_MAX];
static const fat32_t *fat_owner;
static uint64_t       fat_lba;
static const fat32_t *cluster_owner;
static uint32_t       cluster_number;

/* What the boot sector says about the filesystem's layout. */
typedef struct {
    uint32_t bytes_per_sector;
    uint32_t per_cluster; /* sectors per cluster */
    uint32_t reserved;    /* sectors before the first FAT */
    uint64_t metadata;    /* sectors before cluster 2: reserved + FATs */
    uint64_t clusters;
} layout_t;

/* Collects a long name from its pieces, which come before the short entry,
 * last piece first. */
typedef struct {
    uint16_t chars[LONG_MAX_PIECES * 13 + 1];
    int      expected; /* sequence number of the next piece */
    uint8_t  checksum;
    bool     valid;
} long_name_t;

/* What one 32-byte directory entry turned out to be. */
typedef enum {
    RAW_END,   /* the end of the directory */
    RAW_SKIP,  /* nothing to deliver: deleted, a long-name piece, "." ... */
    RAW_ENTRY, /* a file, directory or label */
} raw_kind_t;

/* What fat32_find looks for, and where it puts the result. */
typedef struct {
    const char    *name;
    fat32_entry_t *entry;
    bool           found;
} search_t;

/**
 * Reads a little-endian 16-bit value.
 *
 * @param p  the first byte
 * @return   the value
 */
static uint16_t get16(const uint8_t *p) {
    return (uint16_t)(p[0] | p[1] << 8);
}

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
 * Upper-case version of an ASCII letter.
 *
 * @param c  any character
 * @return   c in upper case, or c itself if it is not a lower-case letter
 */
static char to_upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Whether a cluster number lies within the filesystem.
 *
 * @param fs  the filesystem
 * @param c   the cluster number
 * @return    true if cluster c exists
 */
static bool valid_cluster(const fat32_t *fs, uint32_t c) {
    return c >= 2 && c - 2 < fs->cluster_count;
}

/**
 * Looks up the cluster after c in its chain.
 *
 * @param fs    the filesystem
 * @param c     a valid cluster number
 * @param next  receives the FAT entry: the next cluster, or END_OF_CHAIN
 *              or above at the end of the chain
 * @return      false if the FAT could not be read
 */
static bool fat_entry(const fat32_t *fs, uint32_t c, uint32_t *next) {
    uint64_t offset = (uint64_t)c * 4;
    uint64_t lba    = fs->fat_start + offset / fs->sector_size;

    /* Consecutive clusters mostly have their entries in the same sector. */
    if (fat_owner != fs || fat_lba != lba) {
        fat_owner = NULL;
        if (!drive_read(fs->drive, lba, 1, fat_sector)) {
            return false;
        }
        fat_owner = fs;
        fat_lba   = lba;
    }

    *next = get32(fat_sector + offset % fs->sector_size) & ENTRY_MASK;
    return true;
}

/**
 * Reads one cluster into the shared cluster buffer, unless it is there
 * already.
 *
 * @param fs  the filesystem
 * @param c   a valid cluster number
 * @return    false if the read failed
 */
static bool read_cluster(const fat32_t *fs, uint32_t c) {
    if (cluster_owner == fs && cluster_number == c) {
        return true;
    }

    cluster_owner = NULL;
    uint64_t lba  = fs->data_start + (uint64_t)(c - 2) * fs->cluster_sectors;
    if (!drive_read(fs->drive, lba, fs->cluster_sectors, cluster)) {
        return false;
    }
    cluster_owner  = fs;
    cluster_number = c;
    return true;
}

/**
 * Copies a space-padded 8.3 name field, trimming the padding.
 *
 * @param out  receives the text; not terminated
 * @param in   the field
 * @param len  the field's length
 * @return     number of characters copied
 */
static size_t copy_padded(char *out, const uint8_t *in, size_t len) {
    while (len > 0 && in[len - 1] == ' ') {
        len--;
    }
    for (size_t i = 0; i < len; i++) {
        out[i] = in[i] < 0x80 ? (char)in[i] : '?';
    }
    return len;
}

/**
 * Builds the name "BASE.EXT" from an entry's 8.3 short name.
 *
 * @param e    the directory entry
 * @param out  receives the name, NUL-terminated (at least 13 bytes)
 */
static void short_name(const uint8_t *e, char *out) {
    /* The base name; 0x05 stands for a first byte of 0xE5, not ASCII. */
    size_t n = copy_padded(out, e, 8);
    if (n > 0 && e[0] == 0x05) {
        out[0] = '?';
    }

    /* The extension, if there is one. */
    char   ext[3];
    size_t m = copy_padded(ext, e + 8, 3);
    if (m > 0) {
        out[n++] = '.';
        memcpy(out + n, ext, m);
        n += m;
    }
    out[n] = '\0';
}

/**
 * The checksum of a short name that its long-name pieces carry.
 *
 * @param e  the directory entry
 * @return   the checksum
 */
static uint8_t short_name_checksum(const uint8_t *e) {
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++) {
        sum = (uint8_t)(((sum & 1) << 7) + (sum >> 1) + e[i]);
    }
    return sum;
}

/**
 * Adds a long-name piece. Pieces must come in order, last piece first, with
 * the same checksum; anything else makes the long name invalid.
 *
 * @param ln  the long name being collected
 * @param e   the piece (a directory entry with ATTR_LONG_NAME)
 */
static void long_name_add(long_name_t *ln, const uint8_t *e) {
    static const uint8_t offsets[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    int                  sequence    = e[0] & 0x1F;

    /* The last piece comes first and starts a new name. */
    if (e[0] & LONG_LAST) {
        ln->valid = sequence >= 1 && sequence <= LONG_MAX_PIECES;
        if (!ln->valid) {
            return;
        }
        ln->expected             = sequence;
        ln->checksum             = e[13];
        ln->chars[sequence * 13] = 0; /* in case the last piece is full */
    } else if (!ln->valid || sequence != ln->expected || e[13] != ln->checksum) {
        ln->valid = false;
    }
    if (!ln->valid) {
        return;
    }

    /* Each piece holds 13 UTF-16 characters, spread over three fields. */
    for (int i = 0; i < 13; i++) {
        ln->chars[(sequence - 1) * 13 + i] = get16(e + offsets[i]);
    }
    ln->expected--;
}

/**
 * Turns a complete long name into ASCII.
 *
 * @param ln   the long name
 * @param out  receives the name, NUL-terminated (FAT32_NAME_MAX + 1 bytes)
 */
static void long_name_text(const long_name_t *ln, char *out) {
    size_t n = 0;
    for (; n < FAT32_NAME_MAX; n++) {
        uint16_t c = ln->chars[n];
        if (c == 0x0000 || c == 0xFFFF) {
            break;
        }
        out[n] = c < 0x80 ? (char)c : '?';
    }
    out[n] = '\0';
}

/**
 * Works out what a 32-byte directory entry is, collecting long-name pieces
 * on the way.
 *
 * @param e            the raw entry
 * @param ln           the long name being collected
 * @param with_volume  deliver the volume label entry too (name = label)
 * @param entry        filled in for RAW_ENTRY
 * @return             RAW_END, RAW_SKIP or RAW_ENTRY
 */
static raw_kind_t decode_entry(const uint8_t *e, long_name_t *ln, bool with_volume,
                               fat32_entry_t *entry) {
    uint8_t attributes = e[11];

    /* Entries that are not files: the end, deleted ones, long-name pieces. */
    if (e[0] == ENTRY_END) {
        return RAW_END;
    }
    if (e[0] == ENTRY_DELETED) {
        ln->valid = false;
        return RAW_SKIP;
    }
    if ((attributes & ATTR_LONG_NAME) == ATTR_LONG_NAME) {
        long_name_add(ln, e);
        return RAW_SKIP;
    }

    /* A short entry: its long name counts only if it was complete and made
     * for this entry (the checksum of its short name). */
    bool use_long = ln->valid && ln->expected == 0 && ln->checksum == short_name_checksum(e);
    ln->valid     = false;
    if (attributes & ATTR_VOLUME) {
        if (!with_volume) {
            return RAW_SKIP;
        }
        entry->name[copy_padded(entry->name, e, FAT32_LABEL_MAX)] = '\0';
    } else if (use_long) {
        long_name_text(ln, entry->name);
    } else {
        short_name(e, entry->name);
    }
    if (strcmp(entry->name, ".") == 0 || strcmp(entry->name, "..") == 0) {
        return RAW_SKIP;
    }

    entry->attributes    = attributes;
    entry->first_cluster = (uint32_t)get16(e + 20) << 16 | get16(e + 26);
    entry->size          = attributes & FAT32_ATTR_DIRECTORY ? 0 : get32(e + 28);
    return RAW_ENTRY;
}

/**
 * Goes through a directory's entries from a cursor on, following its
 * cluster chain. When visit stops the scan, the cursor is left just after
 * the entry it stopped at; at the end of the directory it is marked done.
 *
 * @param fs           the filesystem
 * @param cursor       where to start; updated
 * @param with_volume  also deliver the volume label entry (name = label)
 * @param visit        called for each entry; false stops the listing
 * @param context      passed to visit
 * @return             FAT32_OK, or FAT32_ERROR on a read error or damage
 */
static fat32_result_t scan_from(const fat32_t *fs, fat32_cursor_t *cursor, bool with_volume,
                                fat32_visit_t visit, void *context) {
    static long_name_t   ln;
    static fat32_entry_t entry;
    if (cursor->done) {
        return FAT32_OK;
    }

    /* A cursor always stands after a short entry, so no long name is open. */
    ln.valid        = false;
    uint32_t c      = cursor->cluster;
    uint32_t offset = cursor->offset;
    for (uint32_t steps = 0; steps < fs->cluster_count; steps++) {
        if (!valid_cluster(fs, c) || !read_cluster(fs, c)) {
            return FAT32_ERROR;
        }

        /* The entries in this cluster. */
        for (; offset < fs->cluster_bytes; offset += ENTRY_SIZE) {
            raw_kind_t kind = decode_entry(cluster + offset, &ln, with_volume, &entry);
            if (kind == RAW_END) {
                cursor->done = true;
                return FAT32_OK;
            }
            if (kind == RAW_ENTRY && !visit(&entry, context)) {
                cursor->cluster = c;
                cursor->offset  = offset + ENTRY_SIZE;
                return FAT32_OK;
            }
        }

        /* On to the next cluster, if the chain goes on. */
        uint32_t next;
        if (!fat_entry(fs, c, &next)) {
            return FAT32_ERROR;
        }
        if (next >= END_OF_CHAIN) {
            cursor->done = true;
            return FAT32_OK;
        }
        c      = next;
        offset = 0;
    }
    return FAT32_ERROR; /* the chain loops */
}

/**
 * Goes through all of a directory's entries.
 *
 * @param fs           the filesystem
 * @param directory    the directory's first cluster
 * @param with_volume  also deliver the volume label entry (name = label)
 * @param visit        called for each entry; false stops the listing
 * @param context      passed to visit
 * @return             FAT32_OK, or FAT32_ERROR on a read error or damage
 */
static fat32_result_t scan_directory(const fat32_t *fs, uint32_t directory, bool with_volume,
                                     fat32_visit_t visit, void *context) {
    fat32_cursor_t cursor;
    fat32_dir_start(directory, &cursor);
    return scan_from(fs, &cursor, with_volume, visit, context);
}

/**
 * Reads the layout from a boot sector and checks that it is FAT32 and fits
 * the drive and the partition.
 *
 * @param b        the boot sector
 * @param drive    the drive
 * @param sectors  the partition's length
 * @param l        receives the layout
 * @return         false if it is not a usable FAT32 filesystem
 */
static bool read_layout(const uint8_t *b, const drive_t *drive, uint64_t sectors, layout_t *l) {
    uint32_t fats     = b[16];
    uint32_t total    = get16(b + 19) ? get16(b + 19) : get32(b + 32);
    uint32_t fat_size = get32(b + 36);
    l->bytes_per_sector = get16(b + 11);
    l->per_cluster      = b[13];
    l->reserved         = get16(b + 14);

    /* FAT12 and FAT16 have root directory entries (offset 17) and a 16-bit
     * FAT size (offset 22); FAT32 has neither. */
    if (l->bytes_per_sector != drive->sector_size || l->per_cluster == 0
        || (l->per_cluster & (l->per_cluster - 1)) != 0
        || l->bytes_per_sector * l->per_cluster > CLUSTER_MAX || l->reserved == 0 || fats == 0
        || fats > 2 || get16(b + 17) != 0 || get16(b + 22) != 0 || fat_size == 0
        || total > sectors) {
        return false;
    }

    /* What is a FAT32 filesystem is decided by its number of clusters; the
     * FAT must have an entry for each. */
    l->metadata = l->reserved + (uint64_t)fats * fat_size;
    if (l->metadata >= total) {
        return false;
    }
    l->clusters = (total - l->metadata) / l->per_cluster;
    return l->clusters >= FAT32_MIN_CLUSTERS && l->clusters <= FAT32_MAX_CLUSTERS
        && (uint64_t)fat_size * l->bytes_per_sector / 4 >= l->clusters + 2;
}

/**
 * Takes the free cluster count from the FSInfo sector, a hint that most
 * systems keep up to date. Without it, fat32_free_bytes counts.
 *
 * @param fs      the filesystem, with its layout filled in
 * @param start   the partition's first sector
 * @param fsinfo  the FSInfo sector's number in the partition (boot sector
 *                offset 48)
 * @param l       the layout
 */
static void read_free_hint(fat32_t *fs, uint64_t start, uint32_t fsinfo, const layout_t *l) {
    uint8_t *b = fat_sector;

    fat_owner = NULL;
    if (fsinfo > 0 && fsinfo < l->reserved && drive_read(fs->drive, start + fsinfo, 1, b)
        && get32(b) == FSINFO_LEAD && get32(b + 484) == FSINFO_STRUCT
        && get32(b + 488) <= l->clusters) {
        fs->free_clusters = get32(b + 488);
    }
}

/**
 * Copies the volume label entry's name (scan_directory callback).
 *
 * @param entry    a root directory entry
 * @param context  the filesystem (fat32_t *)
 * @return         false once the label is found
 */
static bool take_label(const fat32_entry_t *entry, void *context) {
    fat32_t *fs = context;
    if (!(entry->attributes & ATTR_VOLUME)) {
        return true;
    }

    memcpy(fs->label, entry->name, sizeof fs->label);
    fs->label[FAT32_LABEL_MAX] = '\0';
    return false;
}

/**
 * Checks a partition for a FAT32 filesystem and gets ready to read it.
 *
 * @param fs       filled in
 * @param drive    the drive
 * @param start    the partition's first sector
 * @param sectors  the partition's length
 * @return         false if the partition does not hold a usable FAT32
 *                 filesystem
 */
bool fat32_mount(fat32_t *fs, const drive_t *drive, uint64_t start, uint64_t sectors) {
    uint8_t *b = fat_sector;
    layout_t l;

    /* fs may have held another filesystem: forget what the buffers hold. */
    fat_owner     = NULL;
    cluster_owner = NULL;
    if (!drive_read(drive, start, 1, b) || b[510] != 0x55 || b[511] != 0xAA
        || !read_layout(b, drive, sectors, &l)) {
        return false;
    }

    fs->drive           = drive;
    fs->sector_size     = l.bytes_per_sector;
    fs->cluster_sectors = l.per_cluster;
    fs->cluster_bytes   = l.bytes_per_sector * l.per_cluster;
    fs->fat_start       = start + l.reserved;
    fs->data_start      = start + l.metadata;
    fs->cluster_count   = (uint32_t)l.clusters;
    fs->root_cluster    = get32(b + 44);
    fs->free_clusters   = FREE_UNKNOWN;
    if (!valid_cluster(fs, fs->root_cluster)) {
        return false;
    }

    /* The label: the boot sector's copy, unless the root directory has one
     * (that is the one that gets updated). "NO NAME" means none. */
    fs->label[copy_padded(fs->label, b + 71, FAT32_LABEL_MAX)] = '\0';
    read_free_hint(fs, start, get16(b + 48), &l);
    if (scan_directory(fs, fs->root_cluster, true, take_label, fs) != FAT32_OK) {
        return false;
    }
    if (strcmp(fs->label, "NO NAME") == 0) {
        fs->label[0] = '\0';
    }
    return true;
}

/**
 * Lists a directory's files and subdirectories, without "." and "..". Hidden
 * and system entries are included; their attributes say what they are.
 *
 * @param fs         the filesystem
 * @param directory  the directory's first cluster (fs->root_cluster for the root)
 * @param visit      called for each entry; returns false to stop
 * @param context    passed to visit
 * @return           FAT32_OK, or FAT32_ERROR
 */
fat32_result_t fat32_list(const fat32_t *fs, uint32_t directory, fat32_visit_t visit,
                          void *context) {
    return scan_directory(fs, directory, false, visit, context);
}

/**
 * Compares an entry's name with the one searched for, ignoring case
 * (fat32_list callback).
 *
 * @param entry    a directory entry
 * @param context  the search (search_t *)
 * @return         false once found
 */
static bool match_name(const fat32_entry_t *entry, void *context) {
    search_t *s = context;

    size_t i = 0;
    while (s->name[i] && to_upper(s->name[i]) == to_upper(entry->name[i])) {
        i++;
    }
    if (s->name[i] != '\0' || entry->name[i] != '\0') {
        return true;
    }

    *s->entry = *entry;
    s->found  = true;
    return false;
}

/**
 * Finds an entry in a directory by name, ignoring case.
 *
 * @param fs         the filesystem
 * @param directory  the directory's first cluster
 * @param name       the name to look for
 * @param entry      receives the entry
 * @return           FAT32_OK, FAT32_NOT_FOUND or FAT32_ERROR
 */
fat32_result_t fat32_find(const fat32_t *fs, uint32_t directory, const char *name,
                          fat32_entry_t *entry) {
    search_t search = { name, entry, false };

    fat32_result_t result = fat32_list(fs, directory, match_name, &search);
    if (result != FAT32_OK) {
        return result;
    }
    return search.found ? FAT32_OK : FAT32_NOT_FOUND;
}

/**
 * Reads a file from the start, handing its data over a cluster at a time.
 *
 * @param fs       the filesystem
 * @param file     the file's directory entry
 * @param data     called with each piece; returns false to stop
 * @param context  passed to data
 * @return         FAT32_OK (also when data stopped early), or FAT32_ERROR
 */
fat32_result_t fat32_read(const fat32_t *fs, const fat32_entry_t *file, fat32_data_t data,
                          void *context) {
    uint32_t remaining = file->size;
    uint32_t c         = file->first_cluster;

    while (remaining > 0) {
        /* Hand over this cluster, or the part of it the file uses. */
        if (!valid_cluster(fs, c) || !read_cluster(fs, c)) {
            return FAT32_ERROR;
        }
        uint32_t n = remaining < fs->cluster_bytes ? remaining : fs->cluster_bytes;
        if (!data(cluster, n, context)) {
            return FAT32_OK;
        }

        /* Then follow the chain. */
        remaining -= n;
        if (remaining > 0 && !fat_entry(fs, c, &c)) {
            return FAT32_ERROR;
        }
    }
    return FAT32_OK;
}

/**
 * Sets a cursor to the start of a directory, for fat32_dir_next.
 *
 * @param directory  the directory's first cluster
 * @param cursor     the cursor
 */
void fat32_dir_start(uint32_t directory, fat32_cursor_t *cursor) {
    cursor->cluster = directory;
    cursor->offset  = 0;
    cursor->done    = false;
}

/**
 * Takes the first entry it is given (scan_from callback).
 *
 * @param entry    a directory entry
 * @param context  where to copy it (fat32_entry_t *)
 * @return         false: one is enough
 */
static bool take_entry(const fat32_entry_t *entry, void *context) {
    *(fat32_entry_t *)context = *entry;
    return false;
}

/**
 * The next entry of a directory, as fat32_list would deliver it.
 *
 * @param fs      the filesystem
 * @param cursor  where the previous call left off (see fat32_dir_start)
 * @param entry   receives the entry
 * @return        FAT32_OK, FAT32_NOT_FOUND after the last entry, or
 *                FAT32_ERROR
 */
fat32_result_t fat32_dir_next(const fat32_t *fs, fat32_cursor_t *cursor, fat32_entry_t *entry) {
    if (cursor->done) {
        return FAT32_NOT_FOUND;
    }

    fat32_result_t result = scan_from(fs, cursor, false, take_entry, entry);
    if (result != FAT32_OK) {
        return result;
    }
    return cursor->done ? FAT32_NOT_FOUND : FAT32_OK;
}

/**
 * Prepares to read a file with fat32_read_at.
 *
 * @param entry  the file's directory entry
 * @param file   receives the reading state
 */
void fat32_file_start(const fat32_entry_t *entry, fat32_file_t *file) {
    file->first_cluster = entry->first_cluster;
    file->size          = entry->size;
    file->cluster       = entry->first_cluster;
    file->cluster_start = 0;
}

/**
 * Makes a file's reading state point at the cluster that holds a byte,
 * following the chain from where it is (or from the start, to go back).
 *
 * @param fs    the filesystem
 * @param file  the reading state; updated
 * @param at    the byte, in bytes from the start of the file
 * @return      false if the FAT could not be read or the chain is damaged
 */
static bool seek_cluster(const fat32_t *fs, fat32_file_t *file, uint64_t at) {
    if (at < file->cluster_start) {
        file->cluster       = file->first_cluster;
        file->cluster_start = 0;
    }

    while (at - file->cluster_start >= fs->cluster_bytes) {
        if (!valid_cluster(fs, file->cluster) || !fat_entry(fs, file->cluster, &file->cluster)) {
            return false;
        }
        file->cluster_start += fs->cluster_bytes;
    }
    return valid_cluster(fs, file->cluster);
}

/**
 * Reads part of a file. Reading on from where the last read ended only
 * follows the cluster chain from there; going back starts from the file's
 * first cluster.
 *
 * @param fs      the filesystem
 * @param file    the reading state (see fat32_file_start); updated
 * @param offset  where to start, in bytes from the start of the file
 * @param out     receives the data
 * @param length  how many bytes to read at most
 * @param got     receives how many bytes were read: fewer than length only
 *                at the end of the file
 * @return        FAT32_OK, or FAT32_ERROR
 */
fat32_result_t fat32_read_at(const fat32_t *fs, fat32_file_t *file, uint64_t offset, uint8_t *out,
                             uint64_t length, uint64_t *got) {
    /* Never past the end of the file. */
    *got = 0;
    if (offset >= file->size) {
        return FAT32_OK;
    }
    if (length > file->size - offset) {
        length = file->size - offset;
    }

    /* Copy cluster by cluster, from wherever in the first one it starts. */
    while (*got < length) {
        uint64_t at = offset + *got;
        if (!seek_cluster(fs, file, at) || !read_cluster(fs, file->cluster)) {
            return FAT32_ERROR;
        }
        uint64_t in = at - file->cluster_start;
        uint64_t n  = fs->cluster_bytes - in;
        if (n > length - *got) {
            n = length - *got;
        }
        memcpy(out + *got, cluster + in, n);
        *got += n;
    }
    return FAT32_OK;
}

/**
 * Counts the free clusters by reading the whole FAT.
 *
 * @param fs    the filesystem
 * @param free  receives the count
 * @return      false if the FAT could not be read
 */
static bool count_free_clusters(const fat32_t *fs, uint64_t *free) {
    uint64_t entries    = (uint64_t)fs->cluster_count + 2;
    uint64_t sectors    = (entries * 4 + fs->sector_size - 1) / fs->sector_size;
    uint32_t per_read   = CLUSTER_MAX / fs->sector_size;
    uint32_t per_sector = fs->sector_size / 4;

    /* Read the FAT into the cluster buffer, a buffer-full at a time; the
     * first two entries are not clusters. */
    *free         = 0;
    cluster_owner = NULL;
    for (uint64_t s = 0; s < sectors; s += per_read) {
        uint32_t n = sectors - s < per_read ? (uint32_t)(sectors - s) : per_read;
        if (!drive_read(fs->drive, fs->fat_start + s, n, cluster)) {
            return false;
        }
        for (uint64_t i = 0; i < (uint64_t)n * per_sector; i++) {
            uint64_t index = s * per_sector + i;
            if (index >= 2 && index < entries && (get32(cluster + 4 * i) & ENTRY_MASK) == 0) {
                (*free)++;
            }
        }
    }
    return true;
}

/**
 * Free space on the filesystem. Uses the count the filesystem keeps if it
 * looks valid, else counts the free clusters in the FAT (once; that reads
 * the whole FAT, which takes a moment on a large drive).
 *
 * @param fs     the filesystem
 * @param bytes  receives the free space in bytes
 * @return       FAT32_OK, or FAT32_ERROR if the FAT could not be read
 */
fat32_result_t fat32_free_bytes(fat32_t *fs, uint64_t *bytes) {
    if (fs->free_clusters == FREE_UNKNOWN) {
        uint64_t free;
        if (!count_free_clusters(fs, &free)) {
            return FAT32_ERROR;
        }
        fs->free_clusters = free;
    }

    *bytes = fs->free_clusters * fs->cluster_bytes;
    return FAT32_OK;
}
