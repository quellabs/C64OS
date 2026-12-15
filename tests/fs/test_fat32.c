/*
 * Host-side tests of the FAT32 (and FAT16) code: changes a disk image made by
 * tools/make-disk.py (see tools/test-fs.ps1 for its files) through the
 * fat32 functions, checking each step by reading back, then saves the image
 * and a list of the files it should hold, for tools/check-fat.py to check
 * on its own.
 *
 *     fs-tests.exe IN.IMG OUT.IMG EXPECTED.TXT [SECTOR-SIZE]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fs/fat32.h"
#include "memdisk.h"

#define CHECK(cond)  check((cond), #cond, __LINE__)
#define EXPECT_MAX   128
#define PATH_MAX_LEN 128

/* A file the image should hold at the end, with its size and FNV-1a hash. */
typedef struct {
    char     path[PATH_MAX_LEN];
    uint32_t size;
    uint32_t hash;
} expect_t;

static int      checks, failures;
static drive_t  drive;
static fat32_t  fs;
static expect_t expected[EXPECT_MAX];
static int      expected_count;

/**
 * Records one check, printing it if it failed.
 *
 * @param ok    whether it passed
 * @param what  the condition, as written
 * @param line  the line it is on
 */
static void check(bool ok, const char *what, int line) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAILED test_fat32.c:%d: %s\n", line, what);
    }
}

/**
 * FNV-1a, 32 bits: the hash check-fat.py lists files with.
 *
 * @param data  the bytes
 * @param n     how many
 * @return      the hash
 */
static uint32_t fnv1a(const uint8_t *data, size_t n) {
    uint32_t h = 0x811C9DC5;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ data[i]) * 0x01000193;
    }
    return h;
}

/**
 * Notes that the image should hold a file with this content at the end,
 * replacing what was noted for that path before.
 *
 * @param path  the path, as check-fat.py prints it ("/DIR/NAME.TXT")
 * @param data  the content
 * @param n     its length
 */
static void expect_file(const char *path, const void *data, size_t n) {
    int i = 0;
    while (i < expected_count && strcmp(expected[i].path, path) != 0) {
        i++;
    }
    if (i == expected_count) {
        expected_count++;
    }
    snprintf(expected[i].path, PATH_MAX_LEN, "%s", path);
    expected[i].size = (uint32_t)n;
    expected[i].hash = fnv1a(data, n);
}

/**
 * Notes that every file under an old path is now under a new one, as
 * after a rename or a move ("/DIR1/A.TXT" under "/DIR1" becomes
 * "/SUB/DIR1/A.TXT" under "/SUB/DIR1"), or gone (new_prefix NULL).
 *
 * @param old_prefix  the old path of the file or directory
 * @param new_prefix  its new path, or NULL if it was deleted
 */
static void expect_moved(const char *old_prefix, const char *new_prefix) {
    size_t n = strlen(old_prefix);
    for (int i = 0; i < expected_count; i++) {
        const char *rest = expected[i].path + n;
        if (strncmp(expected[i].path, old_prefix, n) != 0 || (*rest != '\0' && *rest != '/')) {
            continue;
        }
        if (!new_prefix) {
            expected[i--] = expected[--expected_count];
            continue;
        }
        char moved[PATH_MAX_LEN];
        snprintf(moved, sizeof moved, "%s%s", new_prefix, rest);
        snprintf(expected[i].path, PATH_MAX_LEN, "%s", moved);
    }
}

/**
 * Writes the list of expected files, in check-fat.py's form.
 *
 * @param path  the file to write
 * @return      false if it could not be written
 */
static bool save_expected(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return false;
    }
    for (int i = 0; i < expected_count; i++) {
        fprintf(f, "%s %u %08x\n", expected[i].path, expected[i].size, expected[i].hash);
    }
    return fclose(f) == 0;
}

/**
 * Follows a path from the top directory.
 *
 * @param path   "/NAME" or "/DIR/NAME"
 * @param entry  receives the entry
 * @return       what fat32_find said about the last name that was looked up
 */
static fat32_result_t lookup(const char *path, fat32_entry_t *entry) {
    uint32_t       directory = fs.root_cluster;
    fat32_result_t result    = FAT32_NOT_FOUND;

    while (*path == '/') {
        char   name[FAT32_NAME_MAX + 1];
        size_t n = strcspn(path + 1, "/");
        memcpy(name, path + 1, n);
        name[n] = '\0';
        path += 1 + n;
        if ((result = fat32_find(&fs, directory, name, entry)) != FAT32_OK) {
            return result;
        }
        directory = entry->first_cluster ? entry->first_cluster : fs.root_cluster;
    }
    return result;
}

/**
 * The first cluster of a directory, by path ("/" for the top).
 *
 * @param path  the directory's path
 * @return      its first cluster, or 0 if it is not there
 */
static uint32_t dir(const char *path) {
    fat32_entry_t e;
    if (strcmp(path, "/") == 0) {
        return fs.root_cluster;
    }
    return lookup(path, &e) == FAT32_OK ? e.first_cluster : 0;
}

/**
 * Checks that a file holds exactly this content.
 *
 * @param path  the file's path
 * @param data  the content it should have
 * @param n     its length
 * @return      true if it does
 */
static bool file_is(const char *path, const void *data, size_t n) {
    fat32_entry_t e;
    fat32_file_t  file;
    uint64_t      got;
    if (lookup(path, &e) != FAT32_OK || e.size != n) {
        return false;
    }

    uint8_t *buf = malloc(n + 1);
    fat32_file_start(&e, &file);
    bool ok = fat32_read_at(&fs, &file, 0, buf, n + 1, &got) == FAT32_OK && got == n
              && memcmp(buf, data, n) == 0;
    free(buf);
    return ok;
}

/**
 * Writes into a file, by path.
 *
 * @param path     the file's path
 * @param offset   where to start
 * @param data     the data
 * @param n        its length
 * @param written  receives how much was written (may be NULL)
 * @return         what fat32_write_at said, or FAT32_NOT_FOUND
 */
static fat32_result_t write_at(const char *path, uint64_t offset, const void *data, uint64_t n,
                               uint64_t *written) {
    fat32_entry_t e;
    fat32_file_t  file;
    uint64_t      done;
    if (lookup(path, &e) != FAT32_OK) {
        return FAT32_NOT_FOUND;
    }
    fat32_file_start(&e, &file);
    fat32_result_t result = fat32_write_at(&fs, &file, offset, data, n, written ? written : &done);
    return result;
}

/**
 * Creates a file with content, and notes it as expected.
 *
 * @param in    the directory's path
 * @param name  the file's name, as stored (upper case)
 * @param text  its content
 */
static void make_file(const char *in, const char *name, const char *text) {
    fat32_entry_t e;
    char          path[PATH_MAX_LEN];
    snprintf(path, sizeof path, "%s/%s", strcmp(in, "/") == 0 ? "" : in, name);

    CHECK(fat32_create(&fs, dir(in), name, false, &e) == FAT32_OK);
    CHECK(write_at(path, 0, text, strlen(text), NULL) == FAT32_OK);
    CHECK(file_is(path, text, strlen(text)));
    expect_file(path, text, strlen(text));
}

/**
 * Fills a buffer with bytes that differ from place to place.
 *
 * @param buf   the buffer
 * @param n     its size
 * @param seed  makes different fills differ
 */
static void pattern(uint8_t *buf, size_t n, unsigned seed) {
    for (size_t i = 0; i < n; i++) {
        buf[i] = (uint8_t)(i * 31 + seed + (i >> 8));
    }
}

/**
 * The files make-disk.py put on the image are there and readable.
 */
static void test_originals(void) {
    static const char *files[][2] = {
        { "/SHORT.TXT", "SHORT FILE\n" },
        { "/Long File Name.txt", "A FILE WITH A LONG NAME\n" },
        { "/notes.txt", "LOWER CASE NAME\n" },
        { "/KEEP/INNER.TXT", "INSIDE KEEP\n" },
    };
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        CHECK(file_is(files[i][0], files[i][1], strlen(files[i][1])));
        expect_file(files[i][0], files[i][1], strlen(files[i][1]));
    }
}

/**
 * Only free, valid 8.3 names can be created; names are stored upper case.
 */
static void test_names(void) {
    static const char *bad[]   = { "",      ".HIDDEN", "TOOLONGNAME.TXT", "A.B.C", "NAME.TOOL",
                                   "A*B",   "A B",     "A.",              "A/B",   "\x80X" };
    static const char *taken[] = { "SHORT.TXT", "short.txt", "NOTES.TXT", "notes.txt", "keep" };
    fat32_entry_t      e;

    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(fat32_create(&fs, fs.root_cluster, bad[i], false, &e) == FAT32_BAD_NAME);
    }
    for (size_t i = 0; i < sizeof taken / sizeof taken[0]; i++) {
        CHECK(fat32_create(&fs, fs.root_cluster, taken[i], false, &e) == FAT32_EXISTS);
    }

    /* A new file is empty, has no cluster, and is found by its name. */
    CHECK(fat32_create(&fs, fs.root_cluster, "new.txt", false, &e) == FAT32_OK);
    CHECK(strcmp(e.name, "NEW.TXT") == 0 && e.size == 0 && e.first_cluster == 0);
    CHECK(!(e.attributes & FAT32_ATTR_DIRECTORY));
    CHECK(lookup("/NEW.TXT", &e) == FAT32_OK && e.size == 0);
    CHECK(fat32_create(&fs, fs.root_cluster, "$~!#%&'(.){}", false, &e) == FAT32_OK);
    expect_file("/NEW.TXT", "", 0);
    expect_file("/$~!#%&'(.){}", "", 0);
}

/**
 * Data written in odd-sized pieces, across clusters, reads back the same;
 * a write may overwrite the middle and must not start past the end.
 */
static void test_write(void) {
    uint32_t      cb   = fs.cluster_bytes;
    size_t        size = 3 * cb + cb / 2;
    uint8_t      *data = malloc(size);
    fat32_entry_t e;
    uint64_t      written;
    pattern(data, size, 1);

    CHECK(fat32_create(&fs, fs.root_cluster, "BIG.BIN", false, &e) == FAT32_OK);
    for (size_t at = 0; at < size; at += 777) {
        size_t n = size - at < 777 ? size - at : 777;
        CHECK(write_at("/BIG.BIN", at, data + at, n, &written) == FAT32_OK && written == n);
    }
    CHECK(file_is("/BIG.BIN", data, size));

    /* Over a cluster boundary in the middle: the size stays. */
    pattern(data + cb - 100, 300, 2);
    CHECK(write_at("/BIG.BIN", cb - 100, data + cb - 100, 300, NULL) == FAT32_OK);
    CHECK(file_is("/BIG.BIN", data, size));

    /* Past the end is refused; at the end appends. */
    CHECK(write_at("/BIG.BIN", size + 1, "X", 1, NULL) == FAT32_ERROR);
    CHECK(write_at("/BIG.BIN", size, "", 0, NULL) == FAT32_OK);
    CHECK(file_is("/BIG.BIN", data, size));
    expect_file("/BIG.BIN", data, size);
    free(data);
}

/**
 * A file that ends exactly on a cluster boundary grows into a new cluster.
 */
static void test_exact_clusters(void) {
    uint32_t      cb   = fs.cluster_bytes;
    uint8_t      *data = malloc(2 * cb + 1);
    fat32_entry_t e;
    pattern(data, 2 * cb + 1, 3);

    CHECK(fat32_create(&fs, fs.root_cluster, "EXACT.BIN", false, &e) == FAT32_OK);
    CHECK(write_at("/EXACT.BIN", 0, data, 2 * cb, NULL) == FAT32_OK);
    CHECK(file_is("/EXACT.BIN", data, 2 * cb));
    CHECK(write_at("/EXACT.BIN", 2 * cb, data + 2 * cb, 1, NULL) == FAT32_OK);
    CHECK(file_is("/EXACT.BIN", data, 2 * cb + 1));
    expect_file("/EXACT.BIN", data, 2 * cb + 1);
    free(data);
}

/**
 * Truncate: to the middle of a cluster, to a cluster boundary, to nothing;
 * a size at or past the end changes nothing.
 */
static void test_truncate(void) {
    uint32_t      cb   = fs.cluster_bytes;
    uint8_t      *data = malloc(3 * cb);
    fat32_entry_t e;
    fat32_file_t  file;
    pattern(data, 3 * cb, 4);

    CHECK(fat32_create(&fs, fs.root_cluster, "CUT.BIN", false, &e) == FAT32_OK);
    CHECK(write_at("/CUT.BIN", 0, data, 3 * cb, NULL) == FAT32_OK);
    uint32_t sizes[] = { 5 * cb, 3 * cb, cb + 10, cb, 1, 0 };
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        CHECK(lookup("/CUT.BIN", &e) == FAT32_OK);
        fat32_file_start(&e, &file);
        CHECK(fat32_truncate(&fs, &file, sizes[i]) == FAT32_OK);
        uint32_t left = sizes[i] < 3 * cb ? sizes[i] : 3 * cb;
        CHECK(file_is("/CUT.BIN", data, left));
    }
    CHECK(lookup("/CUT.BIN", &e) == FAT32_OK && e.first_cluster == 0);

    /* An emptied file takes data again. */
    CHECK(write_at("/CUT.BIN", 0, "AGAIN", 5, NULL) == FAT32_OK);
    CHECK(file_is("/CUT.BIN", "AGAIN", 5));
    expect_file("/CUT.BIN", "AGAIN", 5);
    free(data);
}

/**
 * Directories: created with "." and "..", nested, refused when the name
 * is taken, and not deleted while they hold something.
 */
static void test_directories(void) {
    fat32_entry_t e;

    CHECK(fat32_create(&fs, fs.root_cluster, "dir1", true, &e) == FAT32_OK);
    CHECK(strcmp(e.name, "DIR1") == 0 && (e.attributes & FAT32_ATTR_DIRECTORY));
    CHECK(e.first_cluster != 0);
    CHECK(fat32_create(&fs, fs.root_cluster, "DIR1", true, &e) == FAT32_EXISTS);
    CHECK(fat32_create(&fs, fs.root_cluster, "DIR1", false, &e) == FAT32_EXISTS);
    make_file("/DIR1", "A.TXT", "IN DIR1\n");

    CHECK(fat32_create(&fs, dir("/DIR1"), "SUB", true, &e) == FAT32_OK);
    make_file("/DIR1/SUB", "DEEP.TXT", "TWO LEVELS DOWN\n");
    CHECK(lookup("/DIR1/SUB/DEEP.TXT", &e) == FAT32_OK);

    CHECK(lookup("/DIR1", &e) == FAT32_OK);
    CHECK(fat32_delete(&fs, &e) == FAT32_NOT_EMPTY);
    CHECK(lookup("/DIR1/SUB", &e) == FAT32_OK);
    CHECK(fat32_delete(&fs, &e) == FAT32_NOT_EMPTY);
}

/**
 * Counts a directory's entries (fat32_list callback).
 *
 * @param entry    an entry
 * @param context  the count (int *)
 * @return         true: go on
 */
static bool count_entry(const fat32_entry_t *entry, void *context) {
    (void)entry;
    (*(int *)context)++;
    return true;
}

/**
 * A directory grows over several clusters, and deleted slots are reused.
 */
static void test_directory_growth(void) {
    fat32_entry_t e;
    char          name[16], path[64], text[32];

    CHECK(fat32_create(&fs, fs.root_cluster, "MANY", true, &e) == FAT32_OK);
    for (int i = 0; i < 40; i++) {
        snprintf(name, sizeof name, "F%02d.TXT", i);
        snprintf(text, sizeof text, "FILE %d\n", i);
        make_file("/MANY", name, text);
    }

    /* Delete every other one, then fill the gaps. */
    for (int i = 0; i < 40; i += 2) {
        snprintf(path, sizeof path, "/MANY/F%02d.TXT", i);
        CHECK(lookup(path, &e) == FAT32_OK && fat32_delete(&fs, &e) == FAT32_OK);
        CHECK(lookup(path, &e) == FAT32_NOT_FOUND);
        expect_moved(path, NULL);
    }
    for (int i = 0; i < 10; i++) {
        snprintf(name, sizeof name, "G%02d.TXT", i);
        snprintf(text, sizeof text, "AGAIN %d\n", i);
        make_file("/MANY", name, text);
    }

    int count = 0;
    CHECK(fat32_list(&fs, dir("/MANY"), count_entry, &count) == FAT32_OK && count == 30);
}

/**
 * Deleting: files with short and long names, an empty directory; never
 * the top directory.
 */
static void test_delete(void) {
    fat32_entry_t e;

    CHECK(lookup("/Long File Name.txt", &e) == FAT32_OK);
    CHECK(fat32_delete(&fs, &e) == FAT32_OK);
    CHECK(lookup("/Long File Name.txt", &e) == FAT32_NOT_FOUND);
    expect_moved("/Long File Name.txt", NULL);

    CHECK(lookup("/SHORT.TXT", &e) == FAT32_OK && fat32_delete(&fs, &e) == FAT32_OK);
    CHECK(lookup("/SHORT.TXT", &e) == FAT32_NOT_FOUND);
    expect_moved("/SHORT.TXT", NULL);

    CHECK(fat32_create(&fs, fs.root_cluster, "EMPTY", true, &e) == FAT32_OK);
    CHECK(fat32_delete(&fs, &e) == FAT32_OK);
    CHECK(lookup("/EMPTY", &e) == FAT32_NOT_FOUND);

    /* The top directory has no entry to delete. */
    fat32_entry_t top = { .attributes = FAT32_ATTR_DIRECTORY, .first_cluster = fs.root_cluster };
    CHECK(fat32_delete(&fs, &top) == FAT32_ERROR);
}

/**
 * Renaming in place: a long-named file gets a short name; a taken or bad
 * name is refused.
 */
static void test_rename(void) {
    fat32_entry_t e, renamed;

    CHECK(lookup("/notes.txt", &e) == FAT32_OK);
    CHECK(fat32_rename(&fs, &e, fs.root_cluster, "memo.txt", &renamed) == FAT32_OK);
    CHECK(strcmp(renamed.name, "MEMO.TXT") == 0);
    CHECK(lookup("/notes.txt", &e) == FAT32_NOT_FOUND);
    CHECK(file_is("/MEMO.TXT", "LOWER CASE NAME\n", 16));
    expect_moved("/notes.txt", "/MEMO.TXT");

    CHECK(lookup("/NEW.TXT", &e) == FAT32_OK);
    CHECK(fat32_rename(&fs, &e, fs.root_cluster, "MEMO.TXT", &renamed) == FAT32_EXISTS);
    CHECK(fat32_rename(&fs, &e, fs.root_cluster, "BAD NAME", &renamed) == FAT32_BAD_NAME);
    CHECK(lookup("/NEW.TXT", &e) == FAT32_OK);
}

/**
 * Moving: a file into another directory, a directory to the top (its ".."
 * changes), and never a directory into itself or below itself.
 */
static void test_move(void) {
    fat32_entry_t e, moved;

    CHECK(lookup("/KEEP/INNER.TXT", &e) == FAT32_OK);
    CHECK(fat32_rename(&fs, &e, dir("/DIR1"), "INNER.TXT", &moved) == FAT32_OK);
    CHECK(file_is("/DIR1/INNER.TXT", "INSIDE KEEP\n", 12));
    CHECK(lookup("/KEEP/INNER.TXT", &e) == FAT32_NOT_FOUND);
    expect_moved("/KEEP/INNER.TXT", "/DIR1/INNER.TXT");

    CHECK(lookup("/DIR1/SUB", &e) == FAT32_OK);
    CHECK(fat32_rename(&fs, &e, fs.root_cluster, "SUB2", &moved) == FAT32_OK);
    CHECK(file_is("/SUB2/DEEP.TXT", "TWO LEVELS DOWN\n", 16));
    expect_moved("/DIR1/SUB", "/SUB2");

    /* DIR1 may go into SUB2, but not into itself or a directory below it. */
    CHECK(fat32_create(&fs, dir("/DIR1"), "INSIDE", true, &e) == FAT32_OK);
    CHECK(lookup("/DIR1", &e) == FAT32_OK);
    CHECK(fat32_rename(&fs, &e, dir("/DIR1"), "X", &moved) == FAT32_BAD_TARGET);
    CHECK(fat32_rename(&fs, &e, dir("/DIR1/INSIDE"), "X", &moved) == FAT32_BAD_TARGET);
    CHECK(fat32_rename(&fs, &e, dir("/SUB2"), "DIR1", &moved) == FAT32_OK);
    CHECK(file_is("/SUB2/DIR1/A.TXT", "IN DIR1\n", 8));
    expect_moved("/DIR1", "/SUB2/DIR1");
}

/**
 * Filling the disk: the write stops with FAT32_FULL, what fitted is kept,
 * and deleting the file gives the space back.
 */
static void test_full(void) {
    static uint8_t chunk[65536];
    fat32_entry_t  e;
    uint64_t       before, after, written, total = 0;
    fat32_result_t result;
    pattern(chunk, sizeof chunk, 5);

    /* The free space is counted after the entry is made: it may take a
     * cluster for the directory. */
    CHECK(fat32_create(&fs, fs.root_cluster, "FILLER.BIN", false, &e) == FAT32_OK);
    CHECK(fat32_free_bytes(&fs, &before) == FAT32_OK);
    do {
        result = write_at("/FILLER.BIN", total, chunk, sizeof chunk, &written);
        total += written;
    } while (result == FAT32_OK);
    CHECK(result == FAT32_FULL && total == before);
    CHECK(lookup("/FILLER.BIN", &e) == FAT32_OK && e.size == total);
    CHECK(fat32_free_bytes(&fs, &after) == FAT32_OK && after == 0);
    CHECK(fat32_create(&fs, fs.root_cluster, "MORE", true, &e) == FAT32_FULL);

    CHECK(lookup("/FILLER.BIN", &e) == FAT32_OK && fat32_delete(&fs, &e) == FAT32_OK);
    CHECK(fat32_free_bytes(&fs, &after) == FAT32_OK && after == before);
}

/**
 * FAT16's top directory has a fixed size: once its slots are taken, a new
 * entry there fails with FAT32_FULL, and deleting one makes room again.
 * FAT32's grows, so there is nothing to test there.
 */
static void test_root_full(void) {
    fat32_entry_t  e;
    fat32_result_t result;
    char           name[16], path[32];
    if (fs.root_bytes == 0) {
        return;
    }

    /* Fill it, with no more entries than it has slots. */
    int made = 0;
    do {
        snprintf(name, sizeof name, "R%03d.TXT", made);
        result = fat32_create(&fs, fs.root_cluster, name, false, &e);
    } while (result == FAT32_OK && ++made <= (int)(fs.root_bytes / 32));
    CHECK(result == FAT32_FULL && made > 0 && made < (int)(fs.root_bytes / 32));

    /* One slot freed is one slot to use. */
    CHECK(lookup("/R000.TXT", &e) == FAT32_OK && fat32_delete(&fs, &e) == FAT32_OK);
    CHECK(fat32_create(&fs, fs.root_cluster, "AGAIN.TXT", false, &e) == FAT32_OK);
    CHECK(fat32_create(&fs, fs.root_cluster, "NOROOM.TXT", false, &e) == FAT32_FULL);

    /* Then empty it again, for the tests after. */
    CHECK(lookup("/AGAIN.TXT", &e) == FAT32_OK && fat32_delete(&fs, &e) == FAT32_OK);
    for (int i = 1; i < made; i++) {
        snprintf(path, sizeof path, "/R%03d.TXT", i);
        CHECK(lookup(path, &e) == FAT32_OK && fat32_delete(&fs, &e) == FAT32_OK);
    }
}

/**
 * When the drive fails, nothing seems to have happened that did not.
 */
static void test_write_errors(void) {
    fat32_entry_t e;

    memdisk_fail_writes(&drive, true);
    CHECK(fat32_create(&fs, fs.root_cluster, "FAIL.TXT", false, &e) == FAT32_ERROR);
    CHECK(write_at("/MEMO.TXT", 0, "XXXX", 4, NULL) == FAT32_ERROR);
    memdisk_fail_writes(&drive, false);

    CHECK(lookup("/FAIL.TXT", &e) == FAT32_NOT_FOUND);
    CHECK(file_is("/MEMO.TXT", "LOWER CASE NAME\n", 16));
}

/**
 * After fat32_sync, mounting again gives the same free space, from the
 * FSInfo sector.
 */
static void test_remount(void) {
    uint64_t before, after;

    CHECK(fat32_free_bytes(&fs, &before) == FAT32_OK);
    CHECK(fat32_sync(&fs) == FAT32_OK);
    CHECK(fat32_mount(&fs, &drive, 0, drive.sector_count));
    CHECK(fat32_free_bytes(&fs, &after) == FAT32_OK && after == before);
    CHECK(file_is("/SUB2/DIR1/A.TXT", "IN DIR1\n", 8));
}

/**
 * Runs the tests on an image and saves the result.
 *
 * @param argc  the number of arguments
 * @param argv  the image to start from, the image to save, the list of
 *              expected files to write, and the sector size (512 if not
 *              given)
 * @return      0 if all checks passed
 */
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    uint32_t sector_size = argc == 5 ? (uint32_t)atoi(argv[4]) : 512;
    if (argc < 4 || argc > 5 || !memdisk_load(&drive, argv[1], sector_size)
        || !fat32_mount(&fs, &drive, 0, drive.sector_count)) {
        printf("usage: fs-tests IN.IMG OUT.IMG EXPECTED.TXT [SECTOR-SIZE]\n"
               "(a FAT32 or FAT16 image without partitions)\n");
        return 1;
    }

    test_originals();
    test_names();
    test_write();
    test_exact_clusters();
    test_truncate();
    test_directories();
    test_directory_growth();
    test_delete();
    test_rename();
    test_move();
    test_full();
    test_root_full();
    test_write_errors();
    test_remount();
    CHECK(fat32_sync(&fs) == FAT32_OK);

    CHECK(memdisk_save(&drive, argv[2]) && save_expected(argv[3]));
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
