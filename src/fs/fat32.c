#include "fs/fat32.h"
#include "fs/fat32_internal.h"
#include "lib/bytes.h"
#include "lib/lib.h"

#define FAT32_MIN_CLUSTERS 65525 /* fewer clusters: FAT12 or FAT16 */
#define FAT32_MAX_CLUSTERS 0x0FFFFFF5
#define FAT16_MIN_CLUSTERS 4085 /* fewer clusters: FAT12 */
#define BOOT_SIGNATURE     0x29 /* the extended boot record's fields follow */
#define LONG_MAX_PIECES    20   /* 20 * 13 = 260 characters */
#define MIRRORING_OFF      0x80 /* boot sector extended flags: only one FAT is used... */
#define ACTIVE_FAT         0x0F /* ...this one */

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

uint8_t *const fat_buffer = cluster;

/* What the boot sector says about the filesystem's layout. */
typedef struct {
    uint32_t bytes_per_sector;
    uint32_t per_cluster; /* sectors per cluster */
    uint32_t reserved;    /* sectors before the first FAT */
    uint64_t root_area;   /* sectors before FAT16's top directory: reserved + FATs */
    uint64_t metadata;    /* sectors before cluster 2: that, and the top directory's */
    uint64_t clusters;
    uint32_t fats;         /* number of FATs */
    uint32_t fat_size;     /* sectors per FAT */
    uint32_t fat_bits;     /* 32, or 16 for FAT16 */
    uint32_t root_entries; /* FAT16: entries the top directory has room for */
} layout_t;

/* Collects a long name from its pieces, which come before the short entry,
 * last piece first. */
typedef struct {
    uint16_t chars[LONG_MAX_PIECES * 13 + 1];
    int      expected; /* sequence number of the next piece */
    uint8_t  checksum;
    bool     valid;
    bool     used; /* the last short entry took its name from it */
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
 * Whether a cluster number lies within the filesystem.
 *
 * @param fs  the filesystem
 * @param c   the cluster number
 * @return    true if cluster c exists
 */
bool fat_valid_cluster(const fat32_t *fs, uint32_t c) {
    return c >= 2 && c - 2 < fs->cluster_count;
}

/**
 * Whether a cluster number stands for FAT16's top directory area.
 *
 * @param fs  the filesystem
 * @param c   the cluster number
 * @return    true on FAT16 for FAT32_ROOT_AREA
 */
bool fat_is_root_area(const fat32_t *fs, uint32_t c) {
    return fs->root_bytes != 0 && c == FAT32_ROOT_AREA;
}

/**
 * Whether a cluster number may hold directory entries: a real cluster, or
 * FAT16's top directory area.
 *
 * @param fs  the filesystem
 * @param c   the cluster number
 * @return    true if it exists
 */
bool fat_valid_directory(const fat32_t *fs, uint32_t c) {
    return fat_valid_cluster(fs, c) || fat_is_root_area(fs, c);
}

/**
 * The size of a cluster: the cluster size, or for FAT16's top directory
 * area, the size of that area.
 *
 * @param fs  the filesystem
 * @param c   a valid cluster number, or the top directory area
 * @return    its size in bytes
 */
uint32_t fat_cluster_size(const fat32_t *fs, uint32_t c) {
    return fat_is_root_area(fs, c) ? fs->root_bytes : fs->cluster_bytes;
}

/**
 * The first cluster a directory entry names: split over two fields on
 * FAT32 (high half at 20, low half at 26); FAT16 has only the low half,
 * and other systems keep other things at 20.
 *
 * @param fs  the filesystem
 * @param e   the 32-byte entry
 * @return    the cluster number
 */
uint32_t fat_entry_cluster(const fat32_t *fs, const uint8_t *e) {
    uint32_t high = fs->fat_bits == 32 ? (uint32_t)get16(e + 20) << 16 : 0;
    return high | get16(e + 26);
}

/**
 * Brings the FAT sector that holds cluster c's entry into the FAT sector
 * buffer.
 *
 * @param fs  the filesystem
 * @param c   a valid cluster number
 * @return    the entry in the buffer, or NULL if the read failed
 */
static uint8_t *load_fat_entry(const fat32_t *fs, uint32_t c) {
    uint64_t offset = (uint64_t)c * (fs->fat_bits / 8);
    uint64_t lba    = fs->fat_start + offset / fs->sector_size;

    /* Consecutive clusters mostly have their entries in the same sector. */
    if (fat_owner != fs || fat_lba != lba) {
        fat_owner = NULL;
        if (!drive_read(fs->drive, lba, 1, fat_sector)) {
            return NULL;
        }
        fat_owner = fs;
        fat_lba   = lba;
    }
    return fat_sector + offset % fs->sector_size;
}

/**
 * Looks up the cluster after c in its chain. A FAT16 entry reads as the
 * FAT32 one that means the same: its markers from 0xFFF0 up (bad cluster,
 * end of chain) as those from 0x0FFFFFF0 up. FAT16's top directory area
 * is a chain of its own, which ends at once.
 *
 * @param fs    the filesystem
 * @param c     a valid cluster number, or the top directory area
 * @param next  receives the FAT entry: the next cluster, or END_OF_CHAIN
 *              or above at the end of the chain
 * @return      false if the FAT could not be read
 */
bool fat_get(const fat32_t *fs, uint32_t c, uint32_t *next) {
    if (fat_is_root_area(fs, c)) {
        *next = END_OF_CHAIN;
        return true;
    }

    const uint8_t *e = load_fat_entry(fs, c);
    if (!e) {
        return false;
    }
    if (fs->fat_bits == 16) {
        uint32_t v = get16(e);
        *next      = v >= 0xFFF0 ? v | 0x0FFF0000 : v;
    } else {
        *next = get32(e) & ENTRY_MASK;
    }
    return true;
}

/**
 * Changes cluster c's FAT entry, in every copy of the FAT. On FAT32 the top
 * four bits are reserved and kept as they are; on FAT16 the value's low 16
 * bits are the entry. If a write fails, the FAT sector buffer is given up,
 * as it no longer matches the disk.
 *
 * @param fs     the filesystem
 * @param c      a valid cluster number
 * @param value  the new entry: 0 (free), the next cluster, or END_OF_CHAIN
 *               or above
 * @return       false if the FAT could not be read or written
 */
bool fat_set(const fat32_t *fs, uint32_t c, uint32_t value) {
    uint8_t *e = load_fat_entry(fs, c);
    if (!e) {
        return false;
    }
    if (fs->fat_bits == 16) {
        put16(e, (uint16_t)value);
    } else {
        put32(e, (get32(e) & ~(uint32_t)ENTRY_MASK) | (value & ENTRY_MASK));
    }

    /* The copies follow one another, fat_size sectors apart. */
    uint64_t sector = fat_lba - fs->fat_start;
    for (uint32_t i = 0; i < fs->fat_copies; i++) {
        if (!drive_write(fs->drive, fs->fat_start + i * (uint64_t)fs->fat_size + sector, 1,
                         fat_sector)) {
            fat_owner = NULL; /* the buffer no longer matches the disk */
            return false;
        }
    }
    return true;
}

/**
 * Where a cluster starts on the drive.
 *
 * @param fs  the filesystem
 * @param c   a valid cluster number, or the top directory area
 * @return    its first sector
 */
static uint64_t cluster_lba(const fat32_t *fs, uint32_t c) {
    if (fat_is_root_area(fs, c)) {
        return fs->root_start;
    }
    return fs->data_start + (uint64_t)(c - 2) * fs->cluster_sectors;
}

/**
 * Reads one cluster into the shared cluster buffer, unless it is there
 * already. FAT16's top directory area is read whole, as one cluster.
 *
 * @param fs  the filesystem
 * @param c   a valid cluster number, or the top directory area
 * @return    false if the read failed
 */
bool fat_load_cluster(const fat32_t *fs, uint32_t c) {
    if (cluster_owner == fs && cluster_number == c) {
        return true;
    }

    uint32_t sectors = (fat_cluster_size(fs, c) + fs->sector_size - 1) / fs->sector_size;
    cluster_owner    = NULL;
    if (!drive_read(fs->drive, cluster_lba(fs, c), sectors, cluster)) {
        return false;
    }
    fat_claim_cluster(fs, c);
    return true;
}

/**
 * Says that the cluster buffer now holds cluster c, for a writer that
 * filled it without reading.
 *
 * @param fs  the filesystem
 * @param c   a valid cluster number
 */
void fat_claim_cluster(const fat32_t *fs, uint32_t c) {
    cluster_owner  = fs;
    cluster_number = c;
}

/**
 * Writes part of the cluster in the cluster buffer to the drive: the
 * sectors that hold bytes offset to offset + length - 1. If that fails,
 * the buffer is given up, as it no longer matches the disk.
 *
 * @param fs      the filesystem
 * @param c       the cluster the buffer holds, or the top directory area
 * @param offset  first byte changed, in the cluster
 * @param length  number of bytes changed; at least 1
 * @return        false if the write failed
 */
bool fat_write_back(const fat32_t *fs, uint32_t c, uint32_t offset, uint32_t length) {
    uint32_t first = offset / fs->sector_size;
    uint32_t last  = (offset + length - 1) / fs->sector_size;
    if (!drive_write(fs->drive, cluster_lba(fs, c) + first, last - first + 1,
                     cluster + first * fs->sector_size)) {
        cluster_owner = NULL; /* the buffer no longer matches the disk */
        return false;
    }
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
void fat_short_name_text(const uint8_t *e, char *out) {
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
 * @param fs           the filesystem
 * @param e            the raw entry
 * @param ln           the long name being collected
 * @param with_volume  deliver the volume label entry too (name = label)
 * @param entry        filled in for RAW_ENTRY
 * @return             RAW_END, RAW_SKIP or RAW_ENTRY
 */
static raw_kind_t decode_entry(const fat32_t *fs, const uint8_t *e, long_name_t *ln,
                               bool with_volume, fat32_entry_t *entry) {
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
    ln->used      = use_long && !(attributes & ATTR_VOLUME);
    if (attributes & ATTR_VOLUME) {
        if (!with_volume) {
            return RAW_SKIP;
        }
        entry->name[copy_padded(entry->name, e, FAT32_LABEL_MAX)] = '\0';
    } else if (use_long) {
        long_name_text(ln, entry->name);
    } else {
        fat_short_name_text(e, entry->name);
    }
    if (strcmp(entry->name, ".") == 0 || strcmp(entry->name, "..") == 0) {
        return RAW_SKIP;
    }

    entry->attributes    = attributes;
    entry->first_cluster = fat_entry_cluster(fs, e);
    entry->size          = attributes & FAT32_ATTR_DIRECTORY ? 0 : get32(e + 28);
    entry->write_time    = get16(e + 22);
    entry->write_date    = get16(e + 24);
    return RAW_ENTRY;
}

/**
 * Records where an entry is, for the entry being decoded: every slot may
 * be the short entry, and the last piece of a long name (which comes
 * first) may be the entry's first slot.
 *
 * @param e       the raw entry
 * @param c       the cluster it is in
 * @param offset  its offset in the cluster
 * @param entry   the entry being collected
 */
static void note_slot(const uint8_t *e, uint32_t c, uint32_t offset, fat32_entry_t *entry) {
    entry->entry_cluster = c;
    entry->entry_offset  = offset;
    if (e[0] != ENTRY_DELETED && (e[11] & ATTR_LONG_NAME) == ATTR_LONG_NAME && (e[0] & LONG_LAST)) {
        entry->first_slot_cluster = c;
        entry->first_slot_offset  = offset;
    }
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
        if (!fat_valid_directory(fs, c) || !fat_load_cluster(fs, c)) {
            return FAT32_ERROR;
        }

        /* The entries in this cluster. */
        for (; offset < fat_cluster_size(fs, c); offset += ENTRY_SIZE) {
            note_slot(cluster + offset, c, offset, &entry);
            raw_kind_t kind = decode_entry(fs, cluster + offset, &ln, with_volume, &entry);
            if (kind == RAW_END) {
                cursor->done = true;
                return FAT32_OK;
            }
            if (kind == RAW_ENTRY && !ln.used) {
                entry.first_slot_cluster = c;
                entry.first_slot_offset  = offset;
            }
            if (kind == RAW_ENTRY && !visit(&entry, context)) {
                cursor->cluster = c;
                cursor->offset  = offset + ENTRY_SIZE;
                return FAT32_OK;
            }
        }

        /* On to the next cluster, if the chain goes on. */
        uint32_t next;
        if (!fat_get(fs, c, &next)) {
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
 * Checks that the number of clusters is that of the FAT type the boot
 * sector's fields made it out to be (the clusters decide, in the FAT
 * specification), and that the FAT has an entry for each.
 *
 * @param l  the layout, clusters worked out
 * @return   true if they agree
 */
static bool clusters_fit_type(const layout_t *l) {
    uint64_t min         = l->fat_bits == 16 ? FAT16_MIN_CLUSTERS : FAT32_MIN_CLUSTERS;
    uint64_t max         = l->fat_bits == 16 ? FAT32_MIN_CLUSTERS - 1 : FAT32_MAX_CLUSTERS;
    uint64_t fat_entries = (uint64_t)l->fat_size * l->bytes_per_sector * 8 / l->fat_bits;
    return l->clusters >= min && l->clusters <= max && fat_entries >= l->clusters + 2;
}

/**
 * Reads the layout from a boot sector and checks that it is FAT32 or FAT16
 * and fits the drive and the partition. FAT16 has top directory entries
 * (offset 17) and a 16-bit FAT size (22); FAT32 has neither, and its FAT
 * size at 36.
 *
 * @param b        the boot sector
 * @param drive    the drive
 * @param sectors  the partition's length
 * @param l        receives the layout
 * @return         false if it is not a usable FAT32 or FAT16 filesystem
 */
static bool read_layout(const uint8_t *b, const drive_t *drive, uint64_t sectors, layout_t *l) {
    uint32_t total      = get16(b + 19) ? get16(b + 19) : get32(b + 32);
    l->bytes_per_sector = get16(b + 11);
    l->per_cluster      = b[13];
    l->reserved         = get16(b + 14);
    l->fats             = b[16];
    l->root_entries     = get16(b + 17);
    l->fat_bits         = get16(b + 22) ? 16 : 32;
    l->fat_size         = get16(b + 22) ? get16(b + 22) : get32(b + 36);
    if (l->bytes_per_sector != drive->sector_size || l->per_cluster == 0
        || (l->per_cluster & (l->per_cluster - 1)) != 0
        || l->bytes_per_sector * l->per_cluster > CLUSTER_MAX || l->reserved == 0 || l->fats == 0
        || l->fats > 2 || l->fat_size == 0 || total > sectors) {
        return false;
    }

    /* FAT16's top directory, between the FATs and cluster 2, must fit the
     * cluster buffer; FAT32 has none there. */
    uint64_t root_sectors =
        ((uint64_t)l->root_entries * ENTRY_SIZE + l->bytes_per_sector - 1) / l->bytes_per_sector;
    if ((l->fat_bits == 16) != (l->root_entries != 0)
        || root_sectors * l->bytes_per_sector > CLUSTER_MAX) {
        return false;
    }
    l->root_area = l->reserved + (uint64_t)l->fats * l->fat_size;
    l->metadata  = l->root_area + root_sectors;
    if (l->metadata >= total) {
        return false;
    }
    l->clusters = (total - l->metadata) / l->per_cluster;
    return clusters_fit_type(l);
}

/**
 * Takes the free cluster count and where the next free cluster may be from
 * the FSInfo sector, hints that most systems keep up to date. Without
 * them, fat32_free_bytes counts and cluster searches start at the start.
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
    if (fsinfo == 0 || fsinfo >= l->reserved || !drive_read(fs->drive, start + fsinfo, 1, b)
        || get32(b) != FSINFO_LEAD || get32(b + 484) != FSINFO_STRUCT) {
        return;
    }

    /* Free count (offset 488) and next free cluster (492); all ones: unknown. */
    fs->fsinfo_lba = start + fsinfo;
    if (get32(b + 488) <= l->clusters) {
        fs->free_clusters = get32(b + 488);
    }
    if (fat_valid_cluster(fs, get32(b + 492))) {
        fs->next_free = get32(b + 492);
    }
}

/**
 * Decides which FATs are used: normally all of them, kept the same, read
 * from the first. With mirroring off (extended flags, boot sector offset
 * 40) only the active one is.
 *
 * @param fs     the filesystem; fat_start and fat_copies are filled in
 * @param start  the partition's first sector
 * @param l      the layout
 * @param flags  the extended flags
 * @return       false if the active FAT does not exist
 */
static bool choose_fats(fat32_t *fs, uint64_t start, const layout_t *l, uint16_t flags) {
    uint32_t active = flags & MIRRORING_OFF ? flags & ACTIVE_FAT : 0;
    if (active >= l->fats) {
        return false;
    }

    fs->fat_start  = start + l->reserved + (uint64_t)active * l->fat_size;
    fs->fat_copies = flags & MIRRORING_OFF ? 1 : l->fats;
    return true;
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
 * Fills in a filesystem from its boot sector's layout. The extended boot
 * record is at offset 36 on FAT16 and at 64 on FAT32, which has its own
 * fields before it: the extended flags (40), the top directory's cluster
 * (44) and the FSInfo sector (48).
 *
 * @param fs     filled in, but for the label
 * @param b      the boot sector
 * @param start  the partition's first sector
 * @param l      the layout
 * @return       false if the top directory or the FAT in use does not exist
 */
static bool set_up(fat32_t *fs, const uint8_t *b, uint64_t start, const layout_t *l) {
    bool fat16          = l->fat_bits == 16;
    fs->sector_size     = l->bytes_per_sector;
    fs->cluster_sectors = l->per_cluster;
    fs->cluster_bytes   = l->bytes_per_sector * l->per_cluster;
    fs->fat_size        = l->fat_size;
    fs->fat_bits        = l->fat_bits;
    fs->data_start      = start + l->metadata;
    fs->cluster_count   = (uint32_t)l->clusters;
    fs->root_cluster    = fat16 ? FAT32_ROOT_AREA : get32(b + 44);
    fs->root_start      = start + l->root_area;
    fs->root_bytes      = l->root_entries * ENTRY_SIZE;
    fs->fsinfo_lba      = 0;
    fs->free_clusters   = FREE_UNKNOWN;
    fs->next_free       = 2;
    if (!fat_valid_directory(fs, fs->root_cluster)
        || !choose_fats(fs, start, l, fat16 ? 0 : get16(b + 40))) {
        return false;
    }

    /* The label in the boot sector, if the extended boot record is there. */
    const uint8_t *ebr = b + (fat16 ? 36 : 64);
    fs->label[0]       = '\0';
    if (ebr[2] == BOOT_SIGNATURE || !fat16) {
        fs->label[copy_padded(fs->label, ebr + 7, FAT32_LABEL_MAX)] = '\0';
    }
    if (!fat16) {
        read_free_hint(fs, start, get16(b + 48), l);
    }
    return true;
}

/**
 * Checks a partition for a FAT32 or FAT16 filesystem and gets ready to read
 * it.
 *
 * @param fs       filled in
 * @param drive    the drive
 * @param start    the partition's first sector
 * @param sectors  the partition's length
 * @return         false if the partition does not hold a usable FAT32 or
 *                 FAT16 filesystem
 */
bool fat32_mount(fat32_t *fs, const drive_t *drive, uint64_t start, uint64_t sectors) {
    uint8_t *b = fat_sector;
    layout_t l;

    /* fs may have held another filesystem: forget what the buffers hold. */
    fat_owner     = NULL;
    cluster_owner = NULL;
    fs->drive     = drive;
    if (!drive_read(drive, start, 1, b) || b[510] != 0x55 || b[511] != 0xAA
        || !read_layout(b, drive, sectors, &l) || !set_up(fs, b, start, &l)) {
        return false;
    }

    /* The label: the boot sector's copy, unless the root directory has one
     * (that is the one that gets updated). "NO NAME" means none. */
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
    while (s->name[i] && fat_to_upper(s->name[i]) == fat_to_upper(entry->name[i])) {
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
        if (!fat_valid_cluster(fs, c) || !fat_load_cluster(fs, c)) {
            return FAT32_ERROR;
        }
        uint32_t n = remaining < fs->cluster_bytes ? remaining : fs->cluster_bytes;
        if (!data(cluster, n, context)) {
            return FAT32_OK;
        }

        /* Then follow the chain. */
        remaining -= n;
        if (remaining > 0 && !fat_get(fs, c, &c)) {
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
    file->entry_cluster = entry->entry_cluster;
    file->entry_offset  = entry->entry_offset;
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
bool fat_seek(const fat32_t *fs, fat32_file_t *file, uint64_t at) {
    if (at < file->cluster_start) {
        file->cluster       = file->first_cluster;
        file->cluster_start = 0;
    }

    while (at - file->cluster_start >= fs->cluster_bytes) {
        if (!fat_valid_cluster(fs, file->cluster) || !fat_get(fs, file->cluster, &file->cluster)) {
            return false;
        }
        file->cluster_start += fs->cluster_bytes;
    }
    return fat_valid_cluster(fs, file->cluster);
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
        if (!fat_seek(fs, file, at) || !fat_load_cluster(fs, file->cluster)) {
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
    uint32_t width      = fs->fat_bits / 8; /* bytes per entry */
    uint64_t entries    = (uint64_t)fs->cluster_count + 2;
    uint64_t sectors    = (entries * width + fs->sector_size - 1) / fs->sector_size;
    uint32_t per_read   = CLUSTER_MAX / fs->sector_size;
    uint32_t per_sector = fs->sector_size / width;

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
            uint32_t value = width == 2 ? get16(cluster + 2 * i) : get32(cluster + 4 * i);
            if (index >= 2 && index < entries && (value & ENTRY_MASK) == 0) {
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

/**
 * Brings the FSInfo sector's hints up to date: the free cluster count (all
 * ones while unknown) and where to look for a free cluster.
 *
 * @param fs  the filesystem
 * @return    false if the sector could not be read or written
 */
static bool write_free_hint(const fat32_t *fs) {
    uint8_t *b = fat_sector;
    if (fs->fsinfo_lba == 0) {
        return true;
    }

    fat_owner = NULL;
    if (!drive_read(fs->drive, fs->fsinfo_lba, 1, b)) {
        return false;
    }
    put32(b + 488, fs->free_clusters == FREE_UNKNOWN ? 0xFFFFFFFF : (uint32_t)fs->free_clusters);
    put32(b + 492, fs->next_free);
    return drive_write(fs->drive, fs->fsinfo_lba, 1, b);
}

/**
 * Finishes a series of changes: updates the free-space hints on disk and
 * makes the drive store what is in its write cache.
 *
 * @param fs  the filesystem
 * @return    FAT32_OK, or FAT32_ERROR if the drive failed
 */
fat32_result_t fat32_sync(const fat32_t *fs) {
    if (!write_free_hint(fs) || !drive_flush(fs->drive)) {
        return FAT32_ERROR;
    }
    return FAT32_OK;
}
