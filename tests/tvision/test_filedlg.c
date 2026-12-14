/*
 * Tests of the file dialog, on a file system of the tests' own: drive 8
 * with a directory GAMES and two files, drive 9 with one file.
 */
#include "fake.h"
#include <string.h>

/* A file or directory of the fake drives. */
typedef struct {
    int         drive;
    const char *dir;  /* the directory it is in */
    const char *name;
    uint64_t    size;
    bool        directory;
} fake_file_t;

static const fake_file_t files[] = {
    { 8, "/", "README.TXT", 100, false },     { 8, "/", "GAMES", 0, true },
    { 8, "/", "hello.bas", 2000, false },     { 8, "/GAMES", "BRICKS.BAS", 512, false },
    { 9, "/", "DATA.TXT", 7, false },
};
#define FILE_COUNT ((int)(sizeof files / sizeof files[0]))

/**
 * The drives: 8 and 9.
 *
 * @param devices  receives them
 * @param max      room in devices
 * @return         how many
 */
static int fake_drives(int *devices, int max) {
    (void)max;
    devices[0] = 8;
    devices[1] = 9;
    return 2;
}

/**
 * A drive's current directory: the root of 8 and 9.
 *
 * @param drive  the drive
 * @param path   receives the directory
 * @param size   room in path
 * @return       0, or -8 (no such drive)
 */
static int fake_current_dir(int drive, char *path, size_t size) {
    (void)size;
    if (drive != 8 && drive != 9) {
        return -8;
    }
    strcpy(path, "/");
    return 0;
}

/**
 * Lists a directory.
 *
 * @param drive  the drive
 * @param dir    the directory
 * @param add    called for each entry
 * @param ctx    passed to add
 * @return       0, or -2 (not found)
 */
static int fake_read_dir(int drive, const char *dir, tv_dir_add_fn_t *add, void *ctx) {
    if (strcmp(dir, "/") != 0 && strcmp(dir, "/GAMES") != 0) {
        return -2;
    }
    for (int i = 0; i < FILE_COUNT; i++) {
        if (files[i].drive == drive && strcmp(files[i].dir, dir) == 0) {
            add(ctx, files[i].name, files[i].size, files[i].directory);
        }
    }
    return 0;
}

/**
 * What a path is.
 *
 * @param drive  the drive
 * @param path   the path
 * @return       1 for a directory, 0 for a file, -2 for nothing
 */
static int fake_kind(int drive, const char *path) {
    for (int i = 0; i < FILE_COUNT; i++) {
        char full[64];
        snprintf(full, sizeof full, "%s/%s", strcmp(files[i].dir, "/") ? files[i].dir : "",
                 files[i].name);
        if (files[i].drive == drive && strcmp(full, path) == 0) {
            return files[i].directory ? 1 : 0;
        }
    }
    return -2;
}

/**
 * Errors in words.
 *
 * @param code  the error
 * @return      the words
 */
static const char *fake_error_text(int code) {
    return code == -8 ? "No such drive" : "File not found";
}

static const tv_file_system_t fake_fs = {
    fake_drives, fake_current_dir, fake_read_dir, fake_kind, fake_error_text,
};

/**
 * Runs the dialog from drive 8's root.
 *
 * @param drive  receives the drive chosen
 * @param path   receives the file chosen
 * @return       whether one was chosen
 */
static bool choose(int *drive, char *path) {
    *drive  = 8;
    path[0] = 0;
    return tv_file_dialog(&fake_fs, "Open a File", "~O~pen", drive, path);
}

/**
 * A name typed is the file; the list and the pane show the directory.
 */
static void test_typed(void) {
    tv_program_t app;
    char         path[TV_PATH_SIZE];
    int          drive;
    fake_start(&app);
    fake_keys("hello.bas");
    fake_key(KEY_RETURN);
    CHECK(choose(&drive, path) && drive == 8 && strcmp(path, "/hello.bas") == 0);
    CHECK(fake_text(34, 3, "Open a File") && fake_text(19, 6, "hello.bas"));
    CHECK(fake_text(19, 9, "GAMES/") && fake_text(19, 10, "hello.bas"));
    CHECK(fake_text(19, 11, "README.TXT") && fake_text(19, 12, "#8") && fake_text(19, 13, "#9"));
    CHECK(fake_text(16, 19, " #8 /") && fake_text(16, 20, " GAMES/  Directory"));
    tv_program_done(&app);
}

/**
 * The list: RETURN on a directory goes into it, moving puts a file's name
 * in the name line, SPACE opens the focused entry.
 */
static void test_list(void) {
    tv_program_t app;
    char         path[TV_PATH_SIZE];
    int          drive;
    fake_start(&app);
    fake_key(KEY_ALT('F'));
    fake_key(KEY_RETURN);
    fake_key(KEY_DOWN);
    fake_key(KEY_RETURN);
    CHECK(choose(&drive, path) && strcmp(path, "/GAMES/BRICKS.BAS") == 0);
    CHECK(fake_text(19, 9, "../") && fake_text(19, 6, "BRICKS.BAS"));

    fake_reset();
    fake_key(KEY_ALT('F'));
    fake_key(KEY_DOWN);
    fake_key(' ');
    CHECK(choose(&drive, path) && strcmp(path, "/hello.bas") == 0);
    tv_program_done(&app);
}

/**
 * Drives: "#9" goes to drive 9; a drive that is not there is reported.
 */
static void test_drives(void) {
    tv_program_t app;
    char         path[TV_PATH_SIZE];
    int          drive;
    fake_start(&app);
    fake_keys("#7");
    fake_key(KEY_RETURN);
    fake_keys("#9");
    fake_key(KEY_RETURN);
    fake_keys("data.txt");
    fake_key(KEY_RETURN);
    CHECK(choose(&drive, path) && drive == 9 && strcmp(path, "/data.txt") == 0);
    CHECK(fake_text(19, 9, "DATA.TXT") && fake_text(16, 19, " #9 /"));

    fake_reset();
    fake_keys("#7");
    fake_key(KEY_RETURN);
    fake_key(KEY_CLEAR);
    CHECK(!choose(&drive, path));
    CHECK(fake_text(16, 20, " No such drive"));
    tv_program_done(&app);
}

/**
 * Starting from a file: its directory and its name; ESC leaves the path
 * as it was.
 */
static void test_start(void) {
    tv_program_t app;
    char         path[TV_PATH_SIZE] = "/GAMES/BRICKS.BAS";
    int          drive              = 8;
    fake_start(&app);
    fake_key(KEY_CLEAR);
    CHECK(!tv_file_dialog(&fake_fs, "Save File As", "~S~ave", &drive, path));
    CHECK(strcmp(path, "/GAMES/BRICKS.BAS") == 0);
    CHECK(fake_text(19, 6, "BRICKS.BAS") && fake_text(19, 9, "../") && fake_text(53, 6, "Save"));
    tv_program_done(&app);
}

/**
 * Runs the tests of this file.
 */
void test_filedlg(void) {
    test_typed();
    test_list();
    test_drives();
    test_start();
}
