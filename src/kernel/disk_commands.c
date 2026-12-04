#include "kernel/disk_commands.h"
#include "kernel/console.h"
#include "kernel/heap.h"
#include "kernel/programs.h"
#include "drivers/keyboard.h"
#include "fs/volumes.h"
#include "lib/lib.h"

#define NAME_WIDTH      32      /* DIR: column for the name */
#define SIZE_WIDTH      13      /* DIR: column for the size, right-aligned */
#define FIRST_CAPACITY  64      /* DIR: entries allocated at first */
#define TAB_WIDTH       8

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
 * Prints an error the C64 way: "?FILE NOT FOUND ERROR".
 *
 * @param name  the error's name
 */
static void put_error(const char *name) {
    console_puts("?");
    console_puts(name);
    console_puts(" ERROR\n");
}

/**
 * Whether the user pressed STOP (ESC) since the last check. Other keys
 * pressed meanwhile are dropped.
 *
 * @return  true if STOP was pressed
 */
static bool stop_pressed(void) {
    int key;
    while ((key = keyboard_trygetkey()) != KEY_NONE) {
        if (key == KEY_CLEAR) {
            return true;
        }
    }
    return false;
}

/**
 * Takes a command's argument: the rest of the line without surrounding
 * spaces, and without quotes if it is in quotes ("MY FILE.TXT").
 *
 * @param args  the rest of the line
 * @param out   receives the argument, NUL-terminated; empty if there is none
 * @param size  size of out
 * @return      false if the argument does not fit or a quote is not closed
 */
static bool get_argument(const char *args, char *out, size_t size) {
    while (*args == ' ') {
        args++;
    }
    size_t len = strlen(args);
    while (len > 0 && args[len - 1] == ' ') {
        len--;
    }
    if (len > 0 && args[0] == '"') {
        if (len < 2 || args[len - 1] != '"') {
            return false;
        }
        args++;
        len -= 2;
    }
    if (len >= size) {
        return false;
    }
    memcpy(out, args, len);
    out[len] = '\0';
    return true;
}

/**
 * The selected drive, or an error message if there is none.
 *
 * @return  the volume, or NULL (after printing ?DRIVE NOT READY ERROR)
 */
static volume_t *selected_drive(void) {
    volume_t *v = volumes_selected();
    if (!v) {
        put_error("DRIVE NOT READY");
    }
    return v;
}

/**
 * Prints a volume's letter and label: B "DATA".
 *
 * @param v    the volume
 * @param pad  pad the label to its full length, as DIR's header does
 */
static void put_volume(const volume_t *v, bool pad) {
    console_putc(v->letter);
    console_puts(" \"");
    size_t n = 0;
    for (; v->fs.label[n]; n++) {
        console_putc(to_upper(v->fs.label[n]));
    }
    for (; pad && n < FAT32_LABEL_MAX; n++) {
        console_putc(' ');
    }
    console_putc('"');
}

/**
 * DRIVE: without an argument, shows the selected drive; with a letter
 * (DRIVE B), selects that drive.
 *
 * @param args  the rest of the line
 */
void cmd_drive(const char *args) {
    char word[4];
    if (!get_argument(args, word, sizeof word)) {
        put_error("SYNTAX");
        return;
    }
    if (word[0] == '\0') {
        const volume_t *v = selected_drive();
        if (v) {
            console_puts(" CURRENT DRIVE: ");
            put_volume(v, false);
            console_puts("\n");
        }
        return;
    }
    char letter = to_upper(word[0]);
    if (word[1] != '\0' || letter < 'A' || letter > 'Z') {
        put_error("SYNTAX");
        return;
    }
    volume_t *v = volumes_find(letter);
    if (!v) {
        put_error("DRIVE NOT READY");
        return;
    }
    volumes_select(v);
}

/**
 * Matches a name against a pattern with wildcards, ignoring case: '*'
 * stands for any run of characters, '?' for exactly one.
 *
 * @param pattern  the pattern
 * @param name     the name
 * @return         true if the name matches
 */
static bool matches(const char *pattern, const char *name) {
    const char *star = NULL, *retry = NULL;
    while (*name) {
        if (*pattern == '*') {
            star  = ++pattern;          /* remember where to resume */
            retry = name;
        } else if (*pattern == '?' || to_upper(*pattern) == to_upper(*name)) {
            pattern++;
            name++;
        } else if (star) {
            pattern = star;             /* let the '*' take one more character */
            name    = ++retry;
        } else {
            return false;
        }
    }
    while (*pattern == '*') {
        pattern++;
    }
    return *pattern == '\0';
}

/* DIR's list of entries, collected before sorting. */
typedef struct {
    const char    *pattern;
    fat32_entry_t *items;
    size_t         count, capacity;
    bool           out_of_memory;
} listing_t;

/**
 * Adds an entry to DIR's list if it is visible and matches the pattern
 * (fat32_list callback).
 *
 * @param entry    a directory entry
 * @param context  the list (listing_t *)
 * @return         false if memory ran out
 */
static bool collect(const fat32_entry_t *entry, void *context) {
    listing_t *list = context;
    if ((entry->attributes & (FAT32_ATTR_HIDDEN | FAT32_ATTR_SYSTEM))
        || !matches(list->pattern, entry->name)) {
        return true;
    }
    if (list->count == list->capacity) {
        size_t capacity = list->capacity ? 2 * list->capacity : FIRST_CAPACITY;
        fat32_entry_t *items = kmalloc(capacity * sizeof *items);
        if (!items) {
            list->out_of_memory = true;
            return false;
        }
        if (list->items) {
            memcpy(items, list->items, list->count * sizeof *items);
            kfree(list->items);
        }
        list->items    = items;
        list->capacity = capacity;
    }
    list->items[list->count++] = *entry;
    return true;
}

/**
 * DIR's order: directories first, then by name, ignoring case.
 *
 * @param a  an entry
 * @param b  another entry
 * @return   true if a comes after b
 */
static bool comes_after(const fat32_entry_t *a, const fat32_entry_t *b) {
    bool a_dir = a->attributes & FAT32_ATTR_DIRECTORY;
    bool b_dir = b->attributes & FAT32_ATTR_DIRECTORY;
    if (a_dir != b_dir) {
        return b_dir;
    }
    size_t i = 0;
    while (a->name[i] && to_upper(a->name[i]) == to_upper(b->name[i])) {
        i++;
    }
    return to_upper(a->name[i]) > to_upper(b->name[i]);
}

/**
 * Sorts DIR's list (Shell sort: in place, quick enough for big directories).
 *
 * @param items  the entries
 * @param count  how many
 */
static void sort_entries(fat32_entry_t *items, size_t count) {
    static fat32_entry_t held;
    size_t gap = 1;
    while (gap < count / 3) {
        gap = 3 * gap + 1;
    }
    for (; gap > 0; gap /= 3) {
        for (size_t i = gap; i < count; i++) {
            held = items[i];
            size_t j = i;
            for (; j >= gap && comes_after(&items[j - gap], &held); j -= gap) {
                items[j] = items[j - gap];
            }
            items[j] = held;
        }
    }
}

/**
 * Prints one row of DIR: the name (with '/' for a directory, cut short with
 * "..." if too long) and the size in bytes, or <DIR>.
 *
 * @param e  the entry
 */
static void put_entry(const fat32_entry_t *e) {
    bool   directory = e->attributes & FAT32_ATTR_DIRECTORY;
    size_t len       = strlen(e->name) + (directory ? 1 : 0);
    size_t shown     = len < NAME_WIDTH ? len : NAME_WIDTH - 4;
    for (size_t i = 0; i < shown; i++) {
        console_putc(e->name[i] ? to_upper(e->name[i]) : '/');
    }
    if (shown < len) {
        console_puts("...");
        shown += 3;
    }
    for (; shown < NAME_WIDTH; shown++) {
        console_putc(' ');
    }
    if (directory) {
        console_puts("              <DIR>");    /* ends where " BYTES" ends */
    } else {
        console_put_grouped(e->size, SIZE_WIDTH);
        console_puts(" BYTES");
    }
    console_puts("\n");
}

/**
 * Prints a string in upper case.
 *
 * @param s  NUL-terminated string
 */
static void put_upper(const char *s) {
    for (; *s; s++) {
        console_putc(to_upper(*s));
    }
}

/**
 * Prints the error for a path that could not be followed.
 *
 * @param result  why it failed (not PATH_OK)
 */
static void put_path_error(path_result_t result) {
    switch (result) {
    case PATH_NOT_DIRECTORY:
        put_error("FILE TYPE MISMATCH");
        break;
    case PATH_TOO_LONG:
        put_error("STRING TOO LONG");
        break;
    case PATH_DISK_ERROR:
        put_error("DISK");
        break;
    case PATH_NOT_FOUND:
    case PATH_OK:
    default:
        put_error("FILE NOT FOUND");
        break;
    }
}

/**
 * DIR: lists the files and directories in the selected drive's current
 * directory, directories first, each sorted by name. An optional pattern
 * (DIR *.TXT) limits the list; it may start with a path to list another
 * directory (DIR GAMES/S*.BAS, DIR GAMES/). Hidden and system files are left
 * out.
 *
 * @param args  the rest of the line: an optional pattern
 */
void cmd_dir(const char *args) {
    char argument[VOLUME_PATH_MAX + 1];
    if (!get_argument(args, argument, sizeof argument)) {
        put_error("SYNTAX");
        return;
    }
    volume_t *v = selected_drive();
    if (!v) {
        return;
    }

    /* A path before the last '/' picks the directory; the rest is the pattern. */
    static fat32_entry_t directory;
    static char full_path[VOLUME_PATH_MAX + 1];
    const char *pattern   = argument;
    const char *path      = v->path;
    uint32_t    cluster   = v->directory;
    char       *slash     = NULL;
    for (char *p = argument; *p; p++) {
        if (*p == '/') {
            slash = p;
        }
    }
    if (slash) {
        pattern = slash + 1;
        *slash  = '\0';
        path_result_t found = volumes_resolve(v, slash == argument ? "/" : argument,
                                              &directory, full_path);
        if (found == PATH_OK && !(directory.attributes & FAT32_ATTR_DIRECTORY)) {
            found = PATH_NOT_DIRECTORY;
        }
        if (found != PATH_OK) {
            put_path_error(found);
            return;
        }
        path    = full_path;
        cluster = directory.first_cluster;
    }

    listing_t list = { pattern[0] ? pattern : "*", NULL, 0, 0, false };
    fat32_result_t result = fat32_list(&v->fs, cluster, collect, &list);
    if (list.out_of_memory) {
        put_error("OUT OF MEMORY");
    } else if (result != FAT32_OK) {
        put_error("DISK");
    } else {
        sort_entries(list.items, list.count);
        console_reverse(true);              /* the header, as in the C64's LOAD"$" */
        put_volume(v, true);
        console_reverse(false);
        console_puts(" ");
        put_upper(path);
        console_puts("\n");

        size_t files = 0, directories = 0;
        bool stopped = false;
        for (size_t i = 0; i < list.count && !stopped; i++) {
            put_entry(&list.items[i]);
            if (list.items[i].attributes & FAT32_ATTR_DIRECTORY) {
                directories++;
            } else {
                files++;
            }
            stopped = stop_pressed();
        }
        if (!stopped) {
            uint64_t free;
            console_put_uint(files);
            console_puts(files == 1 ? " FILE, " : " FILES, ");
            console_put_uint(directories);
            console_puts(directories == 1 ? " DIRECTORY" : " DIRECTORIES");
            if (fat32_free_bytes(&v->fs, &free) == FAT32_OK) {
                console_puts(", ");
                console_put_grouped(free / 1000000, 0);
                console_puts(" MB FREE");
            }
            console_puts("\n");
        }
    }
    if (list.items) {
        kfree(list.items);
    }
}

/* TYPE's progress through the text. */
typedef struct {
    uint32_t column;
    bool     stopped;
} typing_t;

/**
 * Prints a piece of a text file (fat32_read callback). Line ends may be LF
 * or CR LF; tabs become spaces; each UTF-8 character outside ASCII shows
 * as '?', and other control characters are left out.
 *
 * @param data     the piece
 * @param length   its length in bytes
 * @param context  the progress (typing_t *)
 * @return         false once STOP was pressed
 */
static bool show_text(const uint8_t *data, uint32_t length, void *context) {
    typing_t *t = context;
    for (uint32_t i = 0; i < length; i++) {
        uint8_t c = data[i];
        if (c == '\n') {
            console_putc('\n');
            t->column = 0;
            if (stop_pressed()) {
                t->stopped = true;
                return false;
            }
        } else if (c == '\t') {
            do {
                console_putc(' ');
                t->column++;
            } while (t->column % TAB_WIDTH != 0);
        } else if ((c >= 0x20 && c < 0x7F) || c >= 0xC0) {
            console_putc(c < 0x7F ? (char)c : '?');     /* 0xC0 and up: a UTF-8 lead byte */
            t->column++;
        }
    }
    return true;
}

/**
 * TYPE: shows a text file from the selected drive: TYPE README.TXT, or with
 * a path, TYPE GAMES/README.TXT.
 *
 * @param args  the rest of the line: the file name
 */
void cmd_type(const char *args) {
    char name[VOLUME_PATH_MAX + 1];
    if (!get_argument(args, name, sizeof name)) {
        put_error("SYNTAX");
        return;
    }
    if (name[0] == '\0') {
        put_error("MISSING FILE NAME");
        return;
    }
    volume_t *v = selected_drive();
    if (!v) {
        return;
    }

    static fat32_entry_t file;
    static char full_path[VOLUME_PATH_MAX + 1];
    path_result_t found = volumes_resolve(v, name, &file, full_path);
    if (found == PATH_OK && (file.attributes & FAT32_ATTR_DIRECTORY)) {
        found = PATH_NOT_DIRECTORY;
    }
    if (found != PATH_OK) {
        put_path_error(found);
        return;
    }
    typing_t typing = { 0, false };
    fat32_result_t result = fat32_read(&v->fs, &file, show_text, &typing);
    if (typing.column > 0) {
        console_puts("\n");
    }
    if (result != FAT32_OK) {
        put_error("DISK");
    }
}

/**
 * CD: without an argument, shows the selected drive's current directory;
 * with a path, changes it (CD GAMES, CD .., CD /).
 *
 * @param args  the rest of the line: an optional path
 */
void cmd_cd(const char *args) {
    char path[VOLUME_PATH_MAX + 1];
    if (!get_argument(args, path, sizeof path)) {
        put_error("SYNTAX");
        return;
    }
    volume_t *v = selected_drive();
    if (!v) {
        return;
    }
    if (path[0] == '\0') {
        console_puts(" CURRENT DIRECTORY: ");
        put_upper(v->path);
        console_puts("\n");
        return;
    }
    path_result_t result = volumes_change_directory(v, path);
    if (result != PATH_OK) {
        put_path_error(result);
    }
}

/**
 * Prints why a program crashed, C64 style, with where it happened:
 * "?ILLEGAL ADDRESS ERROR AT 04001020".
 *
 * @param crash  what happened
 */
static void put_crash(const program_crash_t *crash) {
    switch (crash->vector) {
    case 0:
        console_puts("?DIVISION BY ZERO");
        break;
    case 6:
        console_puts("?ILLEGAL INSTRUCTION");
        break;
    case 13:
        console_puts("?PROTECTION");       /* a privileged instruction, mostly */
        break;
    case 12:
    case 14:
        console_puts("?ILLEGAL ADDRESS");
        break;
    default:
        console_puts("?PROGRAM CRASHED (EXCEPTION ");
        console_put_uint(crash->vector);
        console_puts(")");
        break;
    }
    console_puts(" ERROR AT ");
    console_put_hex(crash->rip, crash->rip >> 32 ? 16 : 8);
    if (crash->vector == 14) {
        console_puts(" (ADDRESS ");
        console_put_hex(crash->address, crash->address >> 32 ? 16 : 8);
        console_puts(")");
    }
    console_puts("\n");
}

/**
 * RUN: loads a program (.PRG) from the selected drive and runs it; RUN HELLO
 * finds HELLO.PRG. A temporary command, until BASIC takes over the prompt.
 *
 * @param args  the rest of the line: the program's name
 */
void cmd_run(const char *args) {
    char name[VOLUME_PATH_MAX + 1];
    if (!get_argument(args, name, sizeof name)) {
        put_error("SYNTAX");
        return;
    }
    if (name[0] == '\0') {
        put_error("MISSING FILE NAME");
        return;
    }
    if (!selected_drive()) {
        return;
    }
    uint64_t code;
    switch (program_run(name, &code)) {
    case PROGRAM_EXITED:
        break;
    case PROGRAM_CRASHED:
        put_crash(programs_crash());
        break;
    case PROGRAM_NOT_FOUND:
        put_error("FILE NOT FOUND");
        break;
    case PROGRAM_NOT_A_PROGRAM:
        put_error("FILE TYPE MISMATCH");
        break;
    case PROGRAM_TOO_BIG:
    case PROGRAM_OUT_OF_MEMORY:
        put_error("OUT OF MEMORY");
        break;
    case PROGRAM_DISK_ERROR:
    default:
        put_error("DISK");
        break;
    }
}
