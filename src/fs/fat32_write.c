#include "fs/fat32.h"
#include "fs/fat32_internal.h"
#include "lib/bytes.h"
#include "lib/lib.h"

#define ATTR_ARCHIVE   0x20
#define END_MARK       0x0FFFFFFF /* what a chain's last FAT entry is set to */
#define DATE_1980      0x0021     /* 1 January 1980: year 0, month 1, day 1 */
#define DIR_MAX_ENTRY  65536      /* a directory holds at most this many slots */
#define SHORT_NAME_LEN 11
#define MAX_DEPTH      4096          /* directories above another, at most, when checking a move */
#define DOTDOT         "..         " /* the short name of ".." */

static fat32_clock_t clock; /* dates entries; NULL: 1 January 1980 */

/* A slot in a directory: one 32-byte entry. */
typedef struct {
    uint32_t cluster;
    uint32_t offset;
} slot_t;

/**
 * Whether a character may appear in a short name (FAT specification,
 * section 6.1): capital letters, digits, and some punctuation.
 *
 * @param c  the character, already in upper case
 * @return   true if it is allowed
 */
static bool short_name_char(char c) {
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
        return true;
    }
    for (const char *p = "!#$%&'()-@^_`{}~"; *p; p++) {
        if (*p == c) {
            return true;
        }
    }
    return false;
}

/**
 * Turns a name into an entry's 11-byte short name: up to 8 characters, then
 * optionally a dot and up to 3 more, upper case, padded with spaces.
 *
 * @param name  the name, such as "notes.txt"
 * @param out   receives the short name, such as "NOTES   TXT"
 * @return      false if the name does not fit the 8.3 form
 */
static bool make_short_name(const char *name, uint8_t out[SHORT_NAME_LEN]) {
    memset(out, ' ', SHORT_NAME_LEN);
    if (name[0] == '\0' || name[0] == '.') {
        return false;
    }

    /* The base name fills positions 0-7, the extension 8-10. */
    size_t pos = 0, end = 8;
    for (const char *p = name; *p; p++) {
        char c = fat_to_upper(*p);
        if (c == '.' && end == 8 && p[1] != '\0') {
            pos = 8;
            end = SHORT_NAME_LEN;
            continue;
        }
        if (!short_name_char(c) || pos == end) {
            return false;
        }
        out[pos++] = (uint8_t)c;
    }
    return true;
}

/**
 * Sets the clock that dates the entries made and changed from now on.
 *
 * @param source  the clock, or NULL for 1 January 1980
 */
void fat32_set_clock(fat32_clock_t source) {
    clock = source;
}

/**
 * The date and time now, as FAT packs them (fat32_clock_t).
 *
 * @return  the date in the top 16 bits, the time in the low 16
 */
static uint32_t now(void) {
    return clock ? clock() : (uint32_t)DATE_1980 << 16;
}

/**
 * Fills in a short directory entry, dated now (creation, last access and
 * last write).
 *
 * @param e           receives the 32-byte entry
 * @param name        the 11-byte short name
 * @param attributes  its attributes
 * @param first       its first cluster, 0 for none
 * @param size        its size in bytes
 */
static void build_entry(uint8_t *e, const uint8_t *name, uint8_t attributes, uint32_t first,
                        uint32_t size) {
    memset(e, 0, ENTRY_SIZE);
    memcpy(e, name, SHORT_NAME_LEN);
    e[11] = attributes;

    /* Creation time (14) and date (16), last access date (18), last write
     * time (22) and date (24). */
    uint32_t stamp = now();
    put16(e + 14, (uint16_t)stamp);
    put16(e + 16, (uint16_t)(stamp >> 16));
    put16(e + 18, (uint16_t)(stamp >> 16));
    put16(e + 22, (uint16_t)stamp);
    put16(e + 24, (uint16_t)(stamp >> 16));

    /* The first cluster is split: high half at 20, low half at 26. */
    put16(e + 20, (uint16_t)(first >> 16));
    put16(e + 26, (uint16_t)first);
    put32(e + 28, size);
}

/**
 * Takes a free cluster and marks it as the end of a chain. The search
 * starts where the last one left off.
 *
 * @param fs   the filesystem
 * @param out  receives the cluster number
 * @return     FAT32_OK, FAT32_FULL if none is free, or FAT32_ERROR
 */
static fat32_result_t alloc_cluster(fat32_t *fs, uint32_t *out) {
    if (fs->free_clusters == 0) {
        return FAT32_FULL;
    }

    for (uint32_t i = 0; i < fs->cluster_count; i++) {
        uint32_t c = 2 + (fs->next_free - 2 + i) % fs->cluster_count;
        uint32_t entry;
        if (!fat_get(fs, c, &entry)) {
            return FAT32_ERROR;
        }
        if (entry != 0) {
            continue;
        }

        /* Found one: it ends a chain of its own for now. */
        if (!fat_set(fs, c, END_MARK)) {
            return FAT32_ERROR;
        }
        if (fs->free_clusters != FREE_UNKNOWN) {
            fs->free_clusters--;
        }
        fs->next_free = fat_valid_cluster(fs, c + 1) ? c + 1 : 2;
        *out          = c;
        return FAT32_OK;
    }
    return FAT32_FULL;
}

/**
 * Frees a chain of clusters, from its first cluster to its end.
 *
 * @param fs     the filesystem
 * @param first  the chain's first cluster
 * @return       FAT32_OK, or FAT32_ERROR on a FAT error or a damaged chain
 */
static fat32_result_t free_chain(fat32_t *fs, uint32_t first) {
    uint32_t c = first;
    for (uint32_t steps = 0; steps < fs->cluster_count; steps++) {
        uint32_t next;
        if (!fat_valid_cluster(fs, c) || !fat_get(fs, c, &next) || !fat_set(fs, c, 0)) {
            return FAT32_ERROR;
        }
        if (fs->free_clusters != FREE_UNKNOWN) {
            fs->free_clusters++;
        }
        if (c < fs->next_free) {
            fs->next_free = c;
        }
        if (next >= END_OF_CHAIN) {
            return FAT32_OK;
        }
        c = next;
    }
    return FAT32_ERROR; /* the chain loops */
}

/**
 * Fills the cluster buffer with zeros for a cluster and writes it.
 *
 * @param fs  the filesystem
 * @param c   the cluster
 * @return    false if the write failed
 */
static bool zero_cluster(const fat32_t *fs, uint32_t c) {
    memset(fat_buffer, 0, fs->cluster_bytes);
    fat_claim_cluster(fs, c);
    return fat_write_back(fs, c, 0, fs->cluster_bytes);
}

/**
 * Adds a cleared cluster to the end of a directory. It is cleared before
 * it is linked in, so the directory never holds stray data.
 *
 * @param fs    the filesystem
 * @param last  the directory's last cluster
 * @param out   receives the new cluster
 * @return      FAT32_OK, FAT32_FULL or FAT32_ERROR
 */
static fat32_result_t grow_directory(fat32_t *fs, uint32_t last, uint32_t *out) {
    fat32_result_t result = alloc_cluster(fs, out);
    if (result != FAT32_OK) {
        return result;
    }
    if (!zero_cluster(fs, *out) || !fat_set(fs, last, *out)) {
        return FAT32_ERROR;
    }
    return FAT32_OK;
}

/**
 * Moves to the next slot of a directory, following its chain. FAT16's top
 * directory area has a fixed size: at its end it is full.
 *
 * @param fs      the filesystem
 * @param slot    the slot; updated
 * @param extend  at the end of the directory, add a cluster (else stop)
 * @return        FAT32_OK, FAT32_NOT_FOUND at the end (without extend),
 *                FAT32_FULL or FAT32_ERROR
 */
static fat32_result_t next_slot(fat32_t *fs, slot_t *slot, bool extend) {
    slot->offset += ENTRY_SIZE;
    if (slot->offset < fat_cluster_size(fs, slot->cluster)) {
        return FAT32_OK;
    }
    if (fat_is_root_area(fs, slot->cluster)) {
        return extend ? FAT32_FULL : FAT32_NOT_FOUND;
    }

    /* Past this cluster: on to the next one, if there is one or may be. */
    uint32_t next;
    if (!fat_get(fs, slot->cluster, &next)) {
        return FAT32_ERROR;
    }
    if (next >= END_OF_CHAIN) {
        if (!extend) {
            return FAT32_NOT_FOUND;
        }
        fat32_result_t result = grow_directory(fs, slot->cluster, &next);
        if (result != FAT32_OK) {
            return result;
        }
    }
    if (!fat_valid_cluster(fs, next)) {
        return FAT32_ERROR;
    }
    slot->cluster = next;
    slot->offset  = 0;
    return FAT32_OK;
}

/**
 * Loads the cluster that holds a slot and points at the slot in the
 * cluster buffer.
 *
 * @param fs    the filesystem
 * @param slot  the slot
 * @return      the 32-byte entry, or NULL if the read failed
 */
static uint8_t *load_slot(const fat32_t *fs, const slot_t *slot) {
    if (!fat_valid_directory(fs, slot->cluster) || !fat_load_cluster(fs, slot->cluster)) {
        return NULL;
    }
    return fat_buffer + slot->offset;
}

/**
 * Writes a slot that was changed in the cluster buffer (see load_slot).
 *
 * @param fs    the filesystem
 * @param slot  the slot
 * @return      false if the write failed
 */
static bool store_slot(const fat32_t *fs, const slot_t *slot) {
    return fat_write_back(fs, slot->cluster, slot->offset, ENTRY_SIZE);
}

/**
 * Finds a slot for a new entry in a directory: a deleted one, the end, or
 * a new cluster added to the directory.
 *
 * @param fs         the filesystem
 * @param directory  the directory's first cluster
 * @param slot       receives the slot
 * @return           FAT32_OK, FAT32_FULL or FAT32_ERROR
 */
static fat32_result_t find_free_slot(fat32_t *fs, uint32_t directory, slot_t *slot) {
    slot->cluster = directory;
    slot->offset  = 0;

    for (uint32_t n = 0; n < DIR_MAX_ENTRY; n++) {
        const uint8_t *e = load_slot(fs, slot);
        if (!e) {
            return FAT32_ERROR;
        }
        if (e[0] == ENTRY_END || e[0] == ENTRY_DELETED) {
            return FAT32_OK;
        }

        fat32_result_t result = next_slot(fs, slot, true);
        if (result != FAT32_OK) {
            return result;
        }
    }
    return FAT32_FULL;
}

/**
 * Whether a directory has an entry with this short name, whatever long
 * name it shows.
 *
 * @param fs          the filesystem
 * @param directory   the directory's first cluster
 * @param short_name  the 11-byte short name
 * @return            FAT32_EXISTS, FAT32_OK if it is free, or FAT32_ERROR
 */
static fat32_result_t short_name_taken(fat32_t *fs, uint32_t directory, const uint8_t *short_name) {
    slot_t slot = { directory, 0 };

    for (uint32_t n = 0; n < DIR_MAX_ENTRY; n++) {
        const uint8_t *e = load_slot(fs, &slot);
        if (!e) {
            return FAT32_ERROR;
        }
        if (e[0] == ENTRY_END) {
            return FAT32_OK;
        }
        if (e[0] != ENTRY_DELETED && (e[11] & ATTR_LONG_NAME) != ATTR_LONG_NAME
            && memcmp(e, short_name, SHORT_NAME_LEN) == 0) {
            return FAT32_EXISTS;
        }

        fat32_result_t result = next_slot(fs, &slot, false);
        if (result != FAT32_OK) {
            return result == FAT32_NOT_FOUND ? FAT32_OK : result;
        }
    }
    return FAT32_OK;
}

/**
 * Checks that a name is a valid short name and free in a directory, both
 * as a short name and as any entry's long name.
 *
 * @param fs          the filesystem
 * @param directory   the directory's first cluster
 * @param name        the name
 * @param short_name  receives the 11-byte short name
 * @return            FAT32_OK, FAT32_BAD_NAME, FAT32_EXISTS or FAT32_ERROR
 */
static fat32_result_t check_new_name(fat32_t *fs, uint32_t directory, const char *name,
                                     uint8_t *short_name) {
    static fat32_entry_t found;
    if (!make_short_name(name, short_name)) {
        return FAT32_BAD_NAME;
    }

    fat32_result_t result = fat32_find(fs, directory, name, &found);
    if (result == FAT32_OK) {
        return FAT32_EXISTS;
    }
    if (result != FAT32_NOT_FOUND) {
        return result;
    }
    return short_name_taken(fs, directory, short_name);
}

/**
 * Puts a short entry in a free slot of a directory, and describes it.
 *
 * @param fs         the filesystem
 * @param directory  the directory's first cluster
 * @param raw        the 32-byte entry
 * @param entry      receives the entry's description
 * @return           FAT32_OK, FAT32_FULL or FAT32_ERROR
 */
static fat32_result_t add_entry(fat32_t *fs, uint32_t directory, const uint8_t *raw,
                                fat32_entry_t *entry) {
    slot_t         slot;
    fat32_result_t result = find_free_slot(fs, directory, &slot);
    if (result != FAT32_OK) {
        return result;
    }

    uint8_t *e = load_slot(fs, &slot);
    if (!e) {
        return FAT32_ERROR;
    }
    memcpy(e, raw, ENTRY_SIZE);
    if (!store_slot(fs, &slot)) {
        return FAT32_ERROR;
    }

    /* The description fat32_find would give. */
    fat_short_name_text(raw, entry->name);
    entry->attributes    = raw[11];
    entry->first_cluster = fat_entry_cluster(fs, raw);
    entry->size          = get32(raw + 28);
    entry->entry_cluster = entry->first_slot_cluster = slot.cluster;
    entry->entry_offset = entry->first_slot_offset = slot.offset;
    return FAT32_OK;
}

/**
 * Sets up a new directory's first cluster with its "." and ".." entries.
 *
 * @param fs      the filesystem
 * @param parent  the first cluster of the directory it goes in
 * @param out     receives the new directory's first cluster
 * @return        FAT32_OK, FAT32_FULL or FAT32_ERROR
 */
static fat32_result_t new_directory(fat32_t *fs, uint32_t parent, uint32_t *out) {
    uint8_t dot[SHORT_NAME_LEN], dotdot[SHORT_NAME_LEN];
    memset(dot, ' ', SHORT_NAME_LEN);
    memset(dotdot, ' ', SHORT_NAME_LEN);
    dot[0] = dotdot[0] = dotdot[1] = '.';

    fat32_result_t result = alloc_cluster(fs, out);
    if (result != FAT32_OK) {
        return result;
    }

    /* ".." of a directory in the top directory says cluster 0. */
    memset(fat_buffer, 0, fs->cluster_bytes);
    build_entry(fat_buffer, dot, FAT32_ATTR_DIRECTORY, *out, 0);
    build_entry(fat_buffer + ENTRY_SIZE, dotdot, FAT32_ATTR_DIRECTORY,
                parent == fs->root_cluster ? 0 : parent, 0);
    fat_claim_cluster(fs, *out);
    return fat_write_back(fs, *out, 0, fs->cluster_bytes) ? FAT32_OK : FAT32_ERROR;
}

/**
 * Creates an empty file, or a directory with only "." and "..", in a
 * directory.
 *
 * @param fs            the filesystem
 * @param directory     the directory's first cluster
 * @param name          the new entry's name: an 8.3 name, any case
 * @param is_directory  true for a directory
 * @param entry         receives the new entry
 * @return              FAT32_OK, FAT32_BAD_NAME, FAT32_EXISTS, FAT32_FULL
 *                      or FAT32_ERROR
 */
fat32_result_t fat32_create(fat32_t *fs, uint32_t directory, const char *name, bool is_directory,
                            fat32_entry_t *entry) {
    uint8_t        short_name[SHORT_NAME_LEN];
    fat32_result_t result = check_new_name(fs, directory, name, short_name);
    if (result != FAT32_OK) {
        return result;
    }

    /* A directory's cluster is ready before its entry points to it. */
    uint32_t first = 0;
    if (is_directory && (result = new_directory(fs, directory, &first)) != FAT32_OK) {
        return result;
    }

    uint8_t raw[ENTRY_SIZE];
    build_entry(raw, short_name, is_directory ? FAT32_ATTR_DIRECTORY : ATTR_ARCHIVE, first, 0);
    result = add_entry(fs, directory, raw, entry);
    if (result != FAT32_OK && first) {
        free_chain(fs, first);
    }
    return result;
}

/**
 * Writes a file's first cluster and size into its directory entry, and
 * dates the change (last write and last access).
 *
 * @param fs    the filesystem
 * @param file  the file
 * @return      FAT32_OK, or FAT32_ERROR
 */
static fat32_result_t update_entry(const fat32_t *fs, const fat32_file_t *file) {
    slot_t   slot = { file->entry_cluster, file->entry_offset };
    uint8_t *e    = load_slot(fs, &slot);
    if (!e) {
        return FAT32_ERROR;
    }

    put16(e + 20, (uint16_t)(file->first_cluster >> 16));
    put16(e + 26, (uint16_t)file->first_cluster);
    put32(e + 28, file->size);
    uint32_t stamp = now();
    put16(e + 18, (uint16_t)(stamp >> 16));
    put16(e + 22, (uint16_t)stamp);
    put16(e + 24, (uint16_t)(stamp >> 16));
    return store_slot(fs, &slot) ? FAT32_OK : FAT32_ERROR;
}

/**
 * Makes a file's state point at the cluster that holds a byte, adding
 * clusters to the end of the chain as needed (and a first one to an empty
 * file).
 *
 * @param fs    the filesystem
 * @param file  the file; updated
 * @param at    the byte, in bytes from the start of the file
 * @return      FAT32_OK, FAT32_FULL or FAT32_ERROR
 */
static fat32_result_t reach_cluster(fat32_t *fs, fat32_file_t *file, uint64_t at) {
    fat32_result_t result;
    if (file->first_cluster == 0) {
        if ((result = alloc_cluster(fs, &file->first_cluster)) != FAT32_OK) {
            return result;
        }
        file->cluster       = file->first_cluster;
        file->cluster_start = 0;
    }
    if (at < file->cluster_start) {
        file->cluster       = file->first_cluster;
        file->cluster_start = 0;
    }

    /* Follow the chain; where it ends, add a cluster. */
    while (at - file->cluster_start >= fs->cluster_bytes) {
        uint32_t next;
        if (!fat_get(fs, file->cluster, &next)) {
            return FAT32_ERROR;
        }
        if (next >= END_OF_CHAIN) {
            if ((result = alloc_cluster(fs, &next)) != FAT32_OK) {
                return result;
            }
            if (!fat_set(fs, file->cluster, next)) {
                return FAT32_ERROR;
            }
        }
        if (!fat_valid_cluster(fs, next)) {
            return FAT32_ERROR;
        }
        file->cluster = next;
        file->cluster_start += fs->cluster_bytes;
    }
    return FAT32_OK;
}

/**
 * Puts data into part of a cluster. A whole cluster is written without
 * reading it first.
 *
 * @param fs      the filesystem
 * @param c       the cluster
 * @param offset  where the data goes in the cluster
 * @param data    the data
 * @param length  its length; offset + length is at most the cluster size
 * @return        false if a read or write failed
 */
static bool put_data(const fat32_t *fs, uint32_t c, uint32_t offset, const uint8_t *data,
                     uint32_t length) {
    if (length < fs->cluster_bytes && !fat_load_cluster(fs, c)) {
        return false;
    }
    memcpy(fat_buffer + offset, data, length);
    fat_claim_cluster(fs, c);
    return fat_write_back(fs, c, offset, length);
}

/**
 * Writes part of a file, from an offset up to its end, making it longer if
 * the data goes past the end. The directory entry is brought up to date,
 * also when only part of the data could be written.
 *
 * @param fs       the filesystem
 * @param file     the file (see fat32_file_start); updated
 * @param offset   where to start, at most the file's size
 * @param data     the data
 * @param length   its length
 * @param written  receives how many bytes were written
 * @return         FAT32_OK, FAT32_FULL (disk full or file too big; written
 *                 says how far it got) or FAT32_ERROR
 */
fat32_result_t fat32_write_at(fat32_t *fs, fat32_file_t *file, uint64_t offset, const uint8_t *data,
                              uint64_t length, uint64_t *written) {
    *written = 0;
    if (offset > file->size) {
        return FAT32_ERROR;
    }
    if (length > FAT32_FILE_MAX - offset) {
        return FAT32_FULL;
    }

    /* Cluster by cluster, from wherever in the first one it starts. */
    fat32_result_t result = FAT32_OK;
    while (*written < length && result == FAT32_OK) {
        uint64_t at = offset + *written;
        if ((result = reach_cluster(fs, file, at)) != FAT32_OK) {
            break;
        }
        uint32_t in = (uint32_t)(at - file->cluster_start);
        uint64_t n =
            length - *written < fs->cluster_bytes - in ? length - *written : fs->cluster_bytes - in;
        if (!put_data(fs, file->cluster, in, data + *written, (uint32_t)n)) {
            result = FAT32_ERROR;
            break;
        }
        *written += n;
    }

    /* The size grows if the data went past the old end. */
    if (offset + *written > file->size) {
        file->size = (uint32_t)(offset + *written);
    }
    fat32_result_t updated = update_entry(fs, file);
    return result != FAT32_OK ? result : updated;
}

/**
 * Cuts a file short. The directory entry is changed first, so that a
 * cut-off write loses clusters rather than leaving the entry pointing at
 * freed ones.
 *
 * @param fs    the filesystem
 * @param file  the file; updated, and back at its start
 * @param size  the new size; a size at or past the end changes nothing
 * @return      FAT32_OK or FAT32_ERROR
 */
fat32_result_t fat32_truncate(fat32_t *fs, fat32_file_t *file, uint32_t size) {
    if (size >= file->size) {
        return FAT32_OK;
    }

    /* The clusters after the one holding the new last byte go (all of them
     * for an empty file). */
    uint32_t rest = file->first_cluster;
    if (size > 0) {
        if (!fat_seek(fs, file, size - 1) || !fat_get(fs, file->cluster, &rest)) {
            return FAT32_ERROR;
        }
    }
    uint32_t keep_last = size > 0 ? file->cluster : 0;

    file->size          = size;
    file->first_cluster = size > 0 ? file->first_cluster : 0;
    file->cluster       = file->first_cluster;
    file->cluster_start = 0;
    if (update_entry(fs, file) != FAT32_OK) {
        return FAT32_ERROR;
    }

    /* Then end the chain at the last cluster kept, and free the rest. */
    if (keep_last && !fat_set(fs, keep_last, END_MARK)) {
        return FAT32_ERROR;
    }
    return rest != 0 && rest < END_OF_CHAIN ? free_chain(fs, rest) : FAT32_OK;
}

/**
 * Says whether a directory holds anything but "." and ".." (fat32_list
 * callback).
 *
 * @param entry    an entry
 * @param context  set to true (bool *)
 * @return         false: one is enough
 */
static bool note_entry(const fat32_entry_t *entry, void *context) {
    (void)entry;
    *(bool *)context = true;
    return false;
}

/**
 * Marks an entry's slots as deleted: its long-name pieces, if any, and its
 * short entry.
 *
 * @param fs     the filesystem
 * @param entry  the entry
 * @return       FAT32_OK or FAT32_ERROR
 */
static fat32_result_t mark_deleted(fat32_t *fs, const fat32_entry_t *entry) {
    slot_t slot = { entry->first_slot_cluster, entry->first_slot_offset };

    /* At most 20 long-name pieces, then the short entry. */
    for (int n = 0; n <= 20; n++) {
        uint8_t *e = load_slot(fs, &slot);
        if (!e) {
            return FAT32_ERROR;
        }
        e[0] = ENTRY_DELETED;
        if (!store_slot(fs, &slot)) {
            return FAT32_ERROR;
        }
        if (slot.cluster == entry->entry_cluster && slot.offset == entry->entry_offset) {
            return FAT32_OK;
        }
        if (next_slot(fs, &slot, false) != FAT32_OK) {
            return FAT32_ERROR;
        }
    }
    return FAT32_ERROR;
}

/**
 * Deletes a file, or an empty directory. Its entry goes first, then its
 * clusters are freed.
 *
 * @param fs     the filesystem
 * @param entry  the entry (as fat32_find gives it; not the top directory)
 * @return       FAT32_OK, FAT32_NOT_EMPTY or FAT32_ERROR
 */
fat32_result_t fat32_delete(fat32_t *fs, const fat32_entry_t *entry) {
    if (entry->entry_cluster == 0) {
        return FAT32_ERROR;
    }

    /* A directory must be empty. */
    if (entry->attributes & FAT32_ATTR_DIRECTORY) {
        bool           holds  = false;
        fat32_result_t result = fat32_list(fs, entry->first_cluster, note_entry, &holds);
        if (result != FAT32_OK) {
            return result;
        }
        if (holds) {
            return FAT32_NOT_EMPTY;
        }
    }

    if (mark_deleted(fs, entry) != FAT32_OK) {
        return FAT32_ERROR;
    }
    return entry->first_cluster ? free_chain(fs, entry->first_cluster) : FAT32_OK;
}

/**
 * Finds the directory above a directory, from its ".." entry.
 *
 * @param fs         the filesystem
 * @param directory  the directory's first cluster (not the top directory)
 * @param parent     receives the first cluster of the one above
 * @return           false if ".." could not be read or is not there
 */
static bool parent_of(const fat32_t *fs, uint32_t directory, uint32_t *parent) {
    slot_t         slot = { directory, ENTRY_SIZE };
    const uint8_t *e    = load_slot(fs, &slot);
    if (!e || memcmp(e, DOTDOT, SHORT_NAME_LEN) != 0) {
        return false;
    }

    *parent = fat_entry_cluster(fs, e);
    if (*parent == 0) {
        *parent = fs->root_cluster;
    }
    return true;
}

/**
 * Checks that a directory may move into another: not into itself, nor
 * into a directory below it.
 *
 * @param fs     the filesystem
 * @param moved  the first cluster of the directory that moves
 * @param to     the first cluster of where it goes
 * @return       FAT32_OK, FAT32_BAD_TARGET or FAT32_ERROR
 */
static fat32_result_t check_move(const fat32_t *fs, uint32_t moved, uint32_t to) {
    for (int depth = 0; depth < MAX_DEPTH; depth++) {
        if (to == moved) {
            return FAT32_BAD_TARGET;
        }
        if (to == fs->root_cluster) {
            return FAT32_OK;
        }
        if (!parent_of(fs, to, &to)) {
            return FAT32_ERROR;
        }
    }
    return FAT32_ERROR; /* the directories loop */
}

/**
 * Points a directory's ".." entry at its new parent.
 *
 * @param fs         the filesystem
 * @param directory  the directory's first cluster
 * @param parent     the first cluster of the directory it is now in
 * @return           FAT32_OK or FAT32_ERROR
 */
static fat32_result_t set_parent(const fat32_t *fs, uint32_t directory, uint32_t parent) {
    slot_t   slot  = { directory, ENTRY_SIZE };
    uint8_t *e     = load_slot(fs, &slot);
    uint32_t value = parent == fs->root_cluster ? 0 : parent;
    if (!e || memcmp(e, DOTDOT, SHORT_NAME_LEN) != 0) {
        return FAT32_ERROR;
    }

    put16(e + 20, (uint16_t)(value >> 16));
    put16(e + 26, (uint16_t)value);
    return store_slot(fs, &slot) ? FAT32_OK : FAT32_ERROR;
}

/**
 * Checks that an entry may be renamed and moved: the new name is valid and
 * free where it goes, and a directory does not go into itself.
 *
 * @param fs          the filesystem
 * @param entry       the entry
 * @param directory   the first cluster of the directory it is to be in
 * @param name        its new name
 * @param short_name  receives the new 11-byte short name
 * @return            FAT32_OK, FAT32_BAD_NAME, FAT32_EXISTS,
 *                    FAT32_BAD_TARGET or FAT32_ERROR
 */
static fat32_result_t check_rename(fat32_t *fs, const fat32_entry_t *entry, uint32_t directory,
                                   const char *name, uint8_t *short_name) {
    if (entry->entry_cluster == 0) {
        return FAT32_ERROR; /* the top directory */
    }
    fat32_result_t result = check_new_name(fs, directory, name, short_name);
    if (result != FAT32_OK || !(entry->attributes & FAT32_ATTR_DIRECTORY)) {
        return result;
    }
    return check_move(fs, entry->first_cluster, directory);
}

/**
 * Renames an entry, and moves it if another directory is given. The new
 * entry is written before the old one goes, so a cut-off rename leaves
 * two names rather than none.
 *
 * @param fs         the filesystem
 * @param entry      the entry (as fat32_find gives it; not the top directory)
 * @param directory  the first cluster of the directory it is to be in
 * @param name       its new name: an 8.3 name, any case
 * @param renamed    receives the entry under its new name
 * @return           FAT32_OK, FAT32_BAD_NAME, FAT32_EXISTS, FAT32_BAD_TARGET,
 *                   FAT32_FULL or FAT32_ERROR
 */
fat32_result_t fat32_rename(fat32_t *fs, const fat32_entry_t *entry, uint32_t directory,
                            const char *name, fat32_entry_t *renamed) {
    uint8_t        short_name[SHORT_NAME_LEN], raw[ENTRY_SIZE];
    bool           is_directory = entry->attributes & FAT32_ATTR_DIRECTORY;
    fat32_result_t result       = check_rename(fs, entry, directory, name, short_name);
    if (result != FAT32_OK) {
        return result;
    }

    /* The old short entry, with the new name: dates, attributes, clusters
     * and size stay. */
    slot_t         old = { entry->entry_cluster, entry->entry_offset };
    const uint8_t *e   = load_slot(fs, &old);
    if (!e) {
        return FAT32_ERROR;
    }
    memcpy(raw, e, ENTRY_SIZE);
    memcpy(raw, short_name, SHORT_NAME_LEN);

    if ((result = add_entry(fs, directory, raw, renamed)) != FAT32_OK) {
        return result;
    }
    if (is_directory && (result = set_parent(fs, entry->first_cluster, directory)) != FAT32_OK) {
        return result;
    }
    return mark_deleted(fs, entry);
}
