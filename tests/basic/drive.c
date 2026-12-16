/*
 * The test machine's pretend drive (drive.h).
 */
#include "drive.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ENTRIES  96    /* files and directories the drive can hold */
#define TEXT_MAX 65536 /* the largest file; writing past it is a full disk */
#define HANDLES  8
#define HEADERS  48 /* FreeBASIC headers taken from the disk's BASIC folder */

/* What the drive holds after drive_reset (see machine.h). */
typedef struct {
    const char *path;
    const char *text; /* NULL for a directory */
    uint32_t    attributes;
} initial_t;

static const initial_t initial[] = {
    { "README.TXT", "HELLO\nWORLD\n", 0 },
    { "SCORES.TXT", "ANN, 12\r\n\"BOB, JR\", 7\r\nCY,3", 0 },
    { "GUESS.BAS", "#INCLUDE \"UTILS.BAS\"\nDIM n AS DOUBLE = 3\ngreet n\nPRINT \"DONE\"\n", 0 },
    { "UTILS.BAS",
      "#INCLUDE ONCE \"UTILS.BAS\"\nSUB greet (times AS DOUBLE)\n    PRINT \"HI\"; times\n"
      "END SUB\n",
      0 },
    { "BAD.BAS", "PRINT \"START\"\nPRINT 1 +\n", 0 },
    { "ERRINC.BAS", "PRINT \"NOT RUN\"\n#INCLUDE \"BADINC.BAS\"\n", 0 },
    { "BADINC.BAS", "' A FILE WITH AN ERROR\n\nPRINT nope\n", 0 },
    { "LOOP.BAS", "PRINT 1\nDO\nLOOP\n", 0 },
    { "LEAK.BAS",
      "TYPE t\n  s AS STRING\nEND TYPE\nDIM p AS t PTR = NEW t\np->s = STRING(100, \"x\")\n"
      "DIM q AS ANY PTR = ALLOCATE(1000)\nPRINT \"LEAKED\"\n",
      0 },
    { "NAMES.BAS",
      "#INCLUDE \"NAMESUB.BAS\"\nPRINT \"[\"; *ERFN; \"] [\"; *ERMN; \"]\"\nshow()\nPRINT *__FB_ARGV__[0]\n"
      "PRINT COMMAND(0); \"[\"; COMMAND; \"]\"\n", 0 },
    { "NAMESUB.BAS",
      "SUB show()\n  ON ERROR GOTO h\n  ERROR 3\n  EXIT SUB\nh:\n"
      "  PRINT *ERFN; \" \"; *ERMN; ERL\nEND SUB\n",
      0 },
    { "OPENS.BAS", "OPEN \"README.TXT\" FOR INPUT AS #1\nSCREEN 13\nPALETTE 1, 9, 9, 9\n", 0 },
    { "WAIT.BAS", "SLEEP\n", 0 },
    { "FILEBI.BAS",
      "#include \"file.bi\"\nPRINT FileExists(\"README.TXT\"); fbFileModeBinary; fbFileEncodUTF32\n",
      0 },
    { "HELLO.PRG", "MZ", 0 },
    { "CRASH.PRG", "MZ", 0 },
    { "SPIN.PRG", "MZ", 0 },
    { "GAMES", NULL, KERNAL_ATTR_DIRECTORY },
    { "GAMES/MAZE.BAS", "DIM a(3) AS DOUBLE\nPRINT \"MAZE\"\na(5) = 1\n", 0 },
    { ".HIDDEN", "", KERNAL_ATTR_HIDDEN },
};

/* A file or directory, by its path from the top. */
typedef struct {
    bool     used;
    char     path[KERNAL_NAME_MAX + 1];
    char     text[TEXT_MAX + 1]; /* NUL-terminated */
    uint32_t size;
    uint32_t attributes;
} entry_t;

/* An open file (file >= 0) or directory (file < 0, listing prefix). */
typedef struct {
    bool     used;
    int      file;
    int      mode;
    uint64_t position;
    char     prefix[KERNAL_NAME_MAX + 1];
} handle_t;

static entry_t  entries[ENTRIES];
static handle_t handles[HANDLES];
static char     cwd[64];  /* without the leading slash */
static int      selected; /* the device selected: 8, or 9, which shows the same files */
static initial_t headers[HEADERS]; /* the headers drive_add_headers read */
static uint32_t  header_count;

/**
 * Reads a whole host file.
 *
 * @param path  its path
 * @return      its text, NUL-terminated, to keep; NULL if unreadable or too large
 */
static char *read_host_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *text = size >= 0 && size <= TEXT_MAX ? malloc((size_t)size + 1) : NULL;
    if (text) {
        text[fread(text, 1, (size_t)size, f)] = '\0';
    }
    fclose(f);
    return text;
}

/**
 * Puts the .bi files of a host folder on the drive, in a directory of the
 * same name, and its folders with them, one level down (BASIC/TVISION);
 * a file that is not a folder does not open as one and is passed over.
 *
 * @param host   the host folder
 * @param name   the directory on the drive
 * @param depth  how many levels of folders below to take as well
 */
static void add_folder(const char *host, const char *name, int depth) {
    DIR *d = opendir(host);
    if (!d) {
        return;
    }

    /* The directory itself, then each .bi file and folder in it. */
    headers[header_count++] = (initial_t){ strdup(name), NULL, KERNAL_ATTR_DIRECTORY };
    for (struct dirent *e = readdir(d); e && header_count < HEADERS; e = readdir(d)) {
        char   path[600], file[KERNAL_NAME_MAX + 1];
        size_t length = strlen(e->d_name);
        snprintf(path, sizeof path, "%s/%s", host, e->d_name);
        snprintf(file, sizeof file, "%s/%s", name, e->d_name);
        if (length >= 4 && strcasecmp(e->d_name + length - 3, ".bi") == 0) {
            char *text = read_host_file(path);
            if (text) {
                headers[header_count++] = (initial_t){ strdup(file), text, 0 };
            }
        } else if (depth > 0 && e->d_name[0] != '.') {
            add_folder(path, file, depth - 1);
        }
    }
    closedir(d);
}

/**
 * Puts the FreeBASIC headers of the disk's BASIC folder (its .bi files,
 * and those of its folders, such as TVISION) on the drive, in a BASIC
 * directory, as they are on drive A; drive_reset puts them back each time.
 * Without it the drive has no BASIC folder.
 *
 * @param disk  the host folder the disk is made from
 */
void drive_add_headers(const char *disk) {
    char folder[512];
    snprintf(folder, sizeof folder, "%s/BASIC", disk);
    add_folder(folder, "BASIC", 1);
}

/**
 * Puts one file or directory on the drive.
 *
 * @param e     the entry to fill
 * @param from  what it holds
 */
static void put_initial(entry_t *e, const initial_t *from) {
    e->used       = true;
    e->attributes = from->attributes;
    snprintf(e->path, sizeof e->path, "%s", from->path);
    if (from->text) {
        e->size = (uint32_t)strlen(from->text);
        memcpy(e->text, from->text, e->size + 1);
    }
}

/**
 * Puts the drive back as machine.h lists it: those files, none open, the
 * top directory current.
 */
void drive_reset(void) {
    memset(entries, 0, sizeof entries);
    size_t n = sizeof initial / sizeof initial[0];
    for (size_t i = 0; i < n; i++) {
        put_initial(&entries[i], &initial[i]);
    }
    for (uint32_t i = 0; i < header_count; i++) {
        put_initial(&entries[n + i], &headers[i]);
    }
    memset(handles, 0, sizeof handles);
    cwd[0]   = '\0';
    selected = 8;
}

/**
 * Works out a path from the top of the drive: from the current directory
 * unless it starts with '/', without a '/' at either end.
 *
 * @param path  the path
 * @param out   receives it (KERNAL_NAME_MAX + 1 bytes)
 */
static void resolve(const char *path, char *out) {
    if (path[0] == '/') {
        snprintf(out, KERNAL_NAME_MAX + 1, "%s", path + 1);
    } else if (cwd[0] && path[0]) {
        snprintf(out, KERNAL_NAME_MAX + 1, "%s/%s", cwd, path);
    } else {
        snprintf(out, KERNAL_NAME_MAX + 1, "%s", cwd[0] ? cwd : path);
    }
    size_t length = strlen(out);
    if (length > 0 && out[length - 1] == '/') {
        out[length - 1] = '\0';
    }
}

/**
 * The entry at a path from the top.
 *
 * @param full  the path, as resolve gives it
 * @return      its place in entries, -1 for the top directory, or -2 if
 *              there is none
 */
static int find_full(const char *full) {
    if (full[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < ENTRIES; i++) {
        if (entries[i].used && strcasecmp(entries[i].path, full) == 0) {
            return i;
        }
    }
    return -2;
}

/**
 * The file or directory at a path.
 *
 * @param path  the path
 * @return      as find_full
 */
static int find(const char *path) {
    char full[KERNAL_NAME_MAX + 1];
    resolve(path, full);
    return find_full(full);
}

/**
 * Whether an entry is a directory (the top is one too).
 *
 * @param i  its place, or -1 for the top
 * @return   true if it is
 */
static bool is_directory(int i) {
    return i == -1 || (entries[i].attributes & KERNAL_ATTR_DIRECTORY);
}

/**
 * Whether a file or directory exists.
 *
 * @param path  its path
 * @return      true if it does
 */
bool drive_has(const char *path) {
    return find(path) >= 0;
}

/**
 * What a file holds, for tests to check.
 *
 * @param path  its path
 * @return      its text, or NULL if there is no such file
 */
const char *drive_file(const char *path) {
    int i = find(path);
    return i >= 0 && !is_directory(i) ? entries[i].text : NULL;
}

/**
 * Makes a file read-only, for tests of what that refuses.
 *
 * @param path  its path
 */
void drive_set_read_only(const char *path) {
    int i = find(path);
    if (i >= 0) {
        entries[i].attributes |= KERNAL_ATTR_READ_ONLY;
    }
}

/**
 * Whether a name is short (8.3), as new files and directories need.
 *
 * @param name  the name
 * @return      true if it is
 */
static bool short_name(const char *name) {
    const char *dot  = strchr(name, '.');
    size_t      base = dot ? (size_t)(dot - name) : strlen(name);
    size_t      ext  = dot ? strlen(dot + 1) : 0;
    if (base == 0 || base > 8 || ext > 3 || strchr(name, ' ') || (dot && strchr(dot + 1, '.'))) {
        return false;
    }
    return true;
}

/**
 * Checks a path for something new: its directory must exist and its name
 * be short.
 *
 * @param path  the path
 * @param full  receives it from the top
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t check_new(const char *path, char *full) {
    resolve(path, full);
    char *slash = strrchr(full, '/');
    if (slash) {
        *slash     = '\0';
        int parent = find_full(full);
        *slash     = '/';
        if (parent == -2) {
            return KERNAL_ERR_NOT_FOUND;
        }
        if (!is_directory(parent)) {
            return KERNAL_ERR_NOT_DIRECTORY;
        }
    }
    if (full[0] == '\0') {
        return KERNAL_ERR_EXISTS; /* the top directory */
    }
    return short_name(slash ? slash + 1 : full) ? 0 : KERNAL_ERR_BAD_NAME;
}

/**
 * Makes an empty file or directory.
 *
 * @param path       its path; nothing may be there yet
 * @param directory  true for a directory
 * @return           its place in entries, or a KERNAL_ERR_* code
 */
static int64_t create(const char *path, bool directory) {
    char    full[KERNAL_NAME_MAX + 1];
    int64_t error = check_new(path, full);
    if (error) {
        return error;
    }
    for (int i = 0; i < ENTRIES; i++) {
        if (!entries[i].used) {
            entries[i] = (entry_t){ .used = true };
            entries[i].attributes = directory ? KERNAL_ATTR_DIRECTORY : 0;
            snprintf(entries[i].path, sizeof entries[i].path, "%s", full);
            return i;
        }
    }
    return KERNAL_ERR_DISK_FULL;
}

/**
 * Whether a file is open.
 *
 * @param i        its place in entries
 * @param writers  true: only handles open for writing count
 * @return         true if it is
 */
static bool open_on(int i, bool writers) {
    for (int h = 0; h < HANDLES; h++) {
        if (handles[h].used && handles[h].file == i
            && (!writers || handles[h].mode != KERNAL_MODE_READ)) {
            return true;
        }
    }
    return false;
}

/**
 * Takes a free handle.
 *
 * @return  its number (1 and up), or KERNAL_ERR_TOO_MANY_FILES
 */
static int64_t new_handle(void) {
    for (int64_t h = 0; h < HANDLES; h++) {
        if (!handles[h].used) {
            handles[h] = (handle_t){ .used = true };
            return h + 1;
        }
    }
    return KERNAL_ERR_TOO_MANY_FILES;
}

/**
 * An open handle.
 *
 * @param handle  its number
 * @param file    true for a file, false for a directory
 * @return        it, or NULL if it is not open as that
 */
static handle_t *get_handle(int64_t handle, bool file) {
    if (handle < 1 || handle > HANDLES || !handles[handle - 1].used) {
        return NULL;
    }
    handle_t *h = &handles[handle - 1];
    return (h->file >= 0) == file ? h : NULL;
}

/**
 * Finds the file to open, making it if it is missing and to be written.
 *
 * @param path  its path
 * @param mode  KERNAL_MODE_*
 * @return      its place in entries, or a KERNAL_ERR_* code
 */
static int64_t file_to_open(const char *path, int mode) {
    int i = find(path);
    if (i == -2) {
        return mode == KERNAL_MODE_READ ? KERNAL_ERR_NOT_FOUND : create(path, false);
    }
    if (is_directory(i)) {
        return KERNAL_ERR_IS_DIRECTORY;
    }
    bool writing = mode != KERNAL_MODE_READ;
    if (writing && (entries[i].attributes & KERNAL_ATTR_READ_ONLY)) {
        return KERNAL_ERR_READ_ONLY;
    }
    return open_on(i, !writing) ? KERNAL_ERR_IN_USE : i;
}

/**
 * Opens a file, as k_open_mode: to read, or to write (made if missing,
 * emptied for KERNAL_MODE_WRITE).
 *
 * @param io    the machine
 * @param path  its path
 * @param mode  KERNAL_MODE_*
 * @return      a handle, or a KERNAL_ERR_* code
 */
int64_t drive_open(basic_io_t *io, const char *path, int mode) {
    (void)io;
    if (mode < KERNAL_MODE_READ || mode > KERNAL_MODE_UPDATE) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    int64_t i = file_to_open(path, mode);
    if (i < 0) {
        return i;
    }

    int64_t handle = new_handle();
    if (handle > 0) {
        handles[handle - 1].file = (int)i;
        handles[handle - 1].mode = mode;
        if (mode == KERNAL_MODE_WRITE) {
            entries[i].size    = 0;
            entries[i].text[0] = '\0';
        }
    }
    return handle;
}

/**
 * Reads from a file open for reading.
 *
 * @param io      the machine
 * @param handle  the file
 * @param buf     receives the bytes
 * @param size    how many at most
 * @return        bytes read, or KERNAL_ERR_BAD_HANDLE
 */
int64_t drive_read(basic_io_t *io, int64_t handle, void *buf, uint64_t size) {
    (void)io;
    handle_t *h = get_handle(handle, true);
    if (!h || h->mode == KERNAL_MODE_WRITE || h->mode == KERNAL_MODE_APPEND) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    const entry_t *e    = &entries[h->file];
    uint64_t       left = e->size - h->position;
    uint64_t       n    = size < left ? size : left;
    memcpy(buf, e->text + h->position, n);
    h->position += n;
    return (int64_t)n;
}

/**
 * Moves an open file's position, as k_seek: at most to its end.
 *
 * @param io        the machine
 * @param handle    the file
 * @param position  bytes from its start
 * @return          0, or KERNAL_ERR_BAD_HANDLE or KERNAL_ERR_BAD_ARGUMENT
 */
int64_t drive_seek(basic_io_t *io, int64_t handle, uint64_t position) {
    (void)io;
    handle_t *h = get_handle(handle, true);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    if (position > entries[h->file].size) {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    h->position = position;
    return 0;
}

/**
 * Writes to a file open for writing, from its position on (at the end for
 * KERNAL_MODE_APPEND).
 *
 * @param io      the machine
 * @param handle  the file
 * @param buf     the bytes
 * @param size    how many
 * @return        bytes written (fewer when the file reaches TEXT_MAX), or
 *                a KERNAL_ERR_* code
 */
int64_t drive_write(basic_io_t *io, int64_t handle, const void *buf, uint64_t size) {
    (void)io;
    handle_t *h = get_handle(handle, true);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    if (h->mode == KERNAL_MODE_READ) {
        return KERNAL_ERR_READ_ONLY;
    }

    entry_t *e = &entries[h->file];
    if (h->mode == KERNAL_MODE_APPEND) {
        h->position = e->size;
    }
    uint64_t room = TEXT_MAX - h->position;
    uint64_t n    = size < room ? size : room;
    if (n == 0 && size > 0) {
        return KERNAL_ERR_DISK_FULL;
    }
    memcpy(e->text + h->position, buf, n);
    h->position += n;
    e->size          = h->position > e->size ? (uint32_t)h->position : e->size;
    e->text[e->size] = '\0';
    return (int64_t)n;
}

/**
 * Closes a file or directory.
 *
 * @param io      the machine
 * @param handle  the handle
 * @return        0, or KERNAL_ERR_BAD_HANDLE
 */
int64_t drive_close(basic_io_t *io, int64_t handle) {
    (void)io;
    if (handle < 1 || handle > HANDLES || !handles[handle - 1].used) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    handles[handle - 1].used = false;
    return 0;
}

/**
 * How many files and directories are open, to find any left open.
 *
 * @return  the number
 */
uint32_t drive_open_handles(void) {
    uint32_t n = 0;
    for (uint32_t h = 0; h < HANDLES; h++) {
        n += handles[h].used;
    }
    return n;
}

/**
 * Describes a file of the drive.
 *
 * @param i     its place in entries
 * @param info  receives its size, attributes and name (the last part)
 */
static void describe(int i, kernal_file_info_t *info) {
    const char *slash = strrchr(entries[i].path, '/');
    info->size        = entries[i].size;
    info->attributes  = entries[i].attributes;
    info->modified    = (kernal_clock_t){ .year = 2026, .month = 12, .day = 5, .hour = 13,
                                          .minute = 45, .second = 30 };
    snprintf(info->name, sizeof info->name, "%s", slash ? slash + 1 : entries[i].path);
}

/**
 * Describes a file or directory.
 *
 * @param io    the machine
 * @param path  its path
 * @param info  receives the description
 * @return      0, or KERNAL_ERR_NOT_FOUND
 */
int64_t drive_stat(basic_io_t *io, const char *path, kernal_file_info_t *info) {
    (void)io;
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i == -1) {
        *info = (kernal_file_info_t){ .attributes = KERNAL_ATTR_DIRECTORY };
        return 0;
    }
    describe(i, info);
    return 0;
}

/**
 * Deletes a file, as k_delete.
 *
 * @param io    the machine
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t drive_kill(basic_io_t *io, const char *path) {
    (void)io;
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (is_directory(i)) {
        return KERNAL_ERR_IS_DIRECTORY;
    }
    if (entries[i].attributes & KERNAL_ATTR_READ_ONLY) {
        return KERNAL_ERR_READ_ONLY;
    }
    if (open_on(i, false)) {
        return KERNAL_ERR_IN_USE;
    }
    entries[i].used = false;
    return 0;
}

/**
 * Whether a directory is the current one or above it.
 *
 * @param full  its path from the top
 * @return      true if it is
 */
static bool current(const char *full) {
    size_t n = strlen(full);
    return strncasecmp(cwd, full, n) == 0 && (cwd[n] == '\0' || cwd[n] == '/');
}

/**
 * Makes a directory, as k_mkdir.
 *
 * @param io    the machine
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t drive_mkdir(basic_io_t *io, const char *path) {
    (void)io;
    if (find(path) != -2) {
        return KERNAL_ERR_EXISTS;
    }
    int64_t i = create(path, true);
    return i < 0 ? i : 0;
}

/**
 * Removes an empty directory, as k_rmdir.
 *
 * @param io    the machine
 * @param path  its path
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t drive_rmdir(basic_io_t *io, const char *path) {
    (void)io;
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i == -1 || current(entries[i].path)) {
        return KERNAL_ERR_IN_USE;
    }
    if (!is_directory(i)) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }

    /* Anything inside keeps it. */
    size_t n = strlen(entries[i].path);
    for (int j = 0; j < ENTRIES; j++) {
        if (entries[j].used && strncasecmp(entries[j].path, entries[i].path, n) == 0
            && entries[j].path[n] == '/') {
            return KERNAL_ERR_NOT_EMPTY;
        }
    }
    entries[i].used = false;
    return 0;
}

/**
 * Checks that something may be renamed: it exists, is not open, and is
 * not the current directory or one above it.
 *
 * @param from  its path
 * @return      its place in entries, or a KERNAL_ERR_* code
 */
static int64_t renamable(const char *from) {
    int i = find(from);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (i == -1 || open_on(i, false) || (is_directory(i) && current(entries[i].path))) {
        return KERNAL_ERR_IN_USE;
    }
    return i;
}

/**
 * Renames a file or directory, and moves it if the new path is in another
 * directory, as k_rename. A directory takes what is inside along.
 *
 * @param io    the machine
 * @param from  its path
 * @param to    its new path
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t drive_rename(basic_io_t *io, const char *from, const char *to) {
    (void)io;
    char    full[KERNAL_NAME_MAX + 1], old[KERNAL_NAME_MAX + 1];
    int64_t i = renamable(from);
    if (i < 0) {
        return i;
    }
    if (find(to) != -2) {
        return KERNAL_ERR_EXISTS;
    }
    int64_t error = check_new(to, full);
    if (error) {
        return error;
    }

    /* Not into itself; then everything under the old path moves along. */
    size_t n = strlen(entries[i].path);
    memcpy(old, entries[i].path, n + 1);
    if (strncasecmp(full, old, n) == 0 && full[n] == '/') {
        return KERNAL_ERR_BAD_ARGUMENT;
    }
    for (int j = 0; j < ENTRIES; j++) {
        entry_t *e = &entries[j];
        if (e->used && strncasecmp(e->path, old, n) == 0 && (e->path[n] == '/' || j == i)) {
            char   moved[KERNAL_NAME_MAX + 1];
            size_t head = strlen(full), tail = strlen(e->path + n);
            if (head + tail > KERNAL_NAME_MAX) {
                return KERNAL_ERR_TOO_LONG;
            }
            memcpy(moved, full, head);
            memcpy(moved + head, e->path + n, tail + 1);
            memcpy(e->path, moved, head + tail + 1);
        }
    }
    return 0;
}

/**
 * Opens a directory.
 *
 * @param io    the machine
 * @param path  its path
 * @return      a handle, or a KERNAL_ERR_* code
 */
int64_t drive_opendir(basic_io_t *io, const char *path) {
    (void)io;
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (!is_directory(i)) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }
    int64_t handle = new_handle();
    if (handle > 0) {
        handles[handle - 1].file = -1;
        resolve(path, handles[handle - 1].prefix);
    }
    return handle;
}

/**
 * Whether an entry is directly in a directory.
 *
 * @param i       its place in entries
 * @param prefix  the directory's path from the top ("" for the top)
 * @return        true if it is
 */
static bool in_directory(int i, const char *prefix) {
    const char *path   = entries[i].path;
    size_t      length = strlen(prefix);
    if (!entries[i].used) {
        return false;
    }
    if (length > 0) {
        if (strncasecmp(path, prefix, length) != 0 || path[length] != '/') {
            return false;
        }
        path += length + 1;
    }
    return strchr(path, '/') == NULL;
}

/**
 * The next entry of a directory.
 *
 * @param io      the machine
 * @param handle  the directory
 * @param info    receives the entry
 * @return        1, 0 after the last, or KERNAL_ERR_BAD_HANDLE
 */
int64_t drive_readdir(basic_io_t *io, int64_t handle, kernal_file_info_t *info) {
    (void)io;
    handle_t *h = get_handle(handle, false);
    if (!h) {
        return KERNAL_ERR_BAD_HANDLE;
    }
    while (h->position < ENTRIES) {
        int i = (int)h->position++;
        if (in_directory(i, h->prefix)) {
            describe(i, info);
            return 1;
        }
    }
    return 0;
}

/**
 * Changes the current directory.
 *
 * @param io    the machine
 * @param path  the new one; ".." goes up
 * @return      0, or a KERNAL_ERR_* code
 */
int64_t drive_chdir(basic_io_t *io, const char *path) {
    (void)io;
    if (strcmp(path, "..") == 0) {
        char *slash = strrchr(cwd, '/');
        *(slash ? slash : cwd) = '\0';
        return 0;
    }
    int i = find(path);
    if (i == -2) {
        return KERNAL_ERR_NOT_FOUND;
    }
    if (!is_directory(i)) {
        return KERNAL_ERR_NOT_DIRECTORY;
    }
    char full[KERNAL_NAME_MAX + 1];
    resolve(path, full);
    size_t length = strlen(full) < sizeof cwd ? strlen(full) : sizeof cwd - 1;
    memcpy(cwd, full, length);
    cwd[length] = '\0';
    return 0;
}

/**
 * The current directory.
 *
 * @param io    the machine
 * @param buf   receives its path
 * @param size  size of buf
 * @return      the path's length
 */
int64_t drive_getcwd(basic_io_t *io, char *buf, uint64_t size) {
    (void)io;
    return snprintf(buf, size, "/%s", cwd);
}

/**
 * The selected drive.
 *
 * @param io  the machine
 * @return    its device number, 8 or 9
 */
int64_t drive_get(basic_io_t *io) {
    (void)io;
    return selected;
}

/**
 * Selects a drive: devices 8 and 9 exist, with the same files.
 *
 * @param io      the machine
 * @param device  its device number
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
int64_t drive_select(basic_io_t *io, int device) {
    (void)io;
    if (device != 8 && device != 9) {
        return KERNAL_ERR_NO_DRIVE;
    }
    selected = device;
    return 0;
}

/**
 * Describes a drive: 8 "SIXTYFOUR" or 9 "SECOND", 64 MB free.
 *
 * @param io      the machine
 * @param device  its device number
 * @param info    receives the description
 * @return        0, or KERNAL_ERR_NO_DRIVE
 */
int64_t drive_info(basic_io_t *io, int device, kernal_drive_info_t *info) {
    (void)io;
    if (device != 8 && device != 9) {
        return KERNAL_ERR_NO_DRIVE;
    }
    *info = (kernal_drive_info_t){ 67108864, 64000000, (uint8_t)device, "" };
    strcpy(info->label, device == 8 ? "SIXTYFOUR" : "SECOND");
    return 0;
}
