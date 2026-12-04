#include "kernel/disk_commands.h"
#include "kernel/console.h"
#include "kernel/heap.h"
#include "kernel/programs.h"
#include "drivers/keyboard.h"
#include "fs/volumes.h"
#include "lib/lib.h"

#define NAME_WIDTH     32 /* DIR: column for the name */
#define SIZE_WIDTH     13 /* DIR: column for the size, right-aligned */
#define FIRST_CAPACITY 64 /* DIR: entries allocated at first */
#define TAB_WIDTH      8

/* DIR's list of entries, collected before sorting. */
typedef struct {
    const char    *pattern;
    fat32_entry_t *items;
    size_t         count, capacity;
    bool           out_of_memory;
} listing_t;

/* The directory DIR lists, and the pattern it lists. */
typedef struct {
    const char *path;    /* from the top, for the header */
    uint32_t    cluster; /* its first cluster */
    const char *pattern;
} dir_target_t;

/* TYPE's progress through the text. */
typedef struct {
    uint32_t column;
    bool     stopped;
} typing_t;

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
    /* Trim the spaces on both sides. */
    while (*args == ' ') {
        args++;
    }
    size_t len = strlen(args);
    while (len > 0 && args[len - 1] == ' ') {
        len--;
    }

    /* Take off the quotes, which must come in a pair. */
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
 * Takes the file name a command needs (TYPE, RUN), printing the error if
 * there is none or it is malformed.
 *
 * @param args  the rest of the line
 * @param name  receives the name (VOLUME_PATH_MAX + 1 bytes)
 * @return      false after printing an error
 */
static bool get_file_name(const char *args, char *name) {
    if (!get_argument(args, name, VOLUME_PATH_MAX + 1)) {
        put_error("SYNTAX");
        return false;
    }
    if (name[0] == '\0') {
        put_error("MISSING FILE NAME");
        return false;
    }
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

    /* No argument: show the selected drive. */
    if (word[0] == '\0') {
        const volume_t *v = selected_drive();
        if (v) {
            console_puts(" CURRENT DRIVE: ");
            put_volume(v, false);
            console_puts("\n");
        }
        return;
    }

    /* A single letter: select that drive. */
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

    /* On a mismatch after a '*', let the '*' take one more character and
     * try again from there. */
    while (*name) {
        if (*pattern == '*') {
            star  = ++pattern;
            retry = name;
        } else if (*pattern == '?' || to_upper(*pattern) == to_upper(*name)) {
            pattern++;
            name++;
        } else if (star) {
            pattern = star;
            name    = ++retry;
        } else {
            return false;
        }
    }

    /* The name is used up: only '*'s may be left of the pattern. */
    while (*pattern == '*') {
        pattern++;
    }
    return *pattern == '\0';
}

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

    /* Full: move to a list twice the size. */
    if (list->count == list->capacity) {
        size_t         capacity = list->capacity ? 2 * list->capacity : FIRST_CAPACITY;
        fat32_entry_t *items    = kmalloc(capacity * sizeof *items);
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

    /* Gaps 1, 4, 13, 40, ... (Knuth), the largest below a third of count. */
    size_t gap = 1;
    while (gap < count / 3) {
        gap = 3 * gap + 1;
    }

    /* An insertion sort for each gap, down to 1. */
    for (; gap > 0; gap /= 3) {
        for (size_t i = gap; i < count; i++) {
            held     = items[i];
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

    /* The name; the NUL after a directory's name prints as its '/'. */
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
        console_puts("              <DIR>"); /* ends where " BYTES" ends */
    } else {
        console_put_grouped(e->size, SIZE_WIDTH);
        console_puts(" BYTES");
    }
    console_puts("\n");
}

/**
 * Works out what DIR lists from its argument: a path before the last '/'
 * picks the directory, the rest is the pattern (DIR GAMES/S*.BAS).
 *
 * @param v         the selected drive
 * @param argument  the argument; the last '/' is overwritten
 * @param target    receives the directory and the pattern
 * @return          false after printing an error
 */
static bool find_dir_target(const volume_t *v, char *argument, dir_target_t *target) {
    static fat32_entry_t directory;
    static char          full_path[VOLUME_PATH_MAX + 1];

    /* Without a '/', the pattern is for the current directory. */
    char *slash = NULL;
    for (char *p = argument; *p; p++) {
        if (*p == '/') {
            slash = p;
        }
    }
    target->path    = v->path;
    target->cluster = v->directory;
    target->pattern = argument[0] ? argument : "*";
    if (!slash) {
        return true;
    }

    /* With one, follow the path to a directory ("/" alone is the top). */
    *slash = '\0';
    path_result_t found =
        volumes_resolve(v, slash == argument ? "/" : argument, &directory, full_path);
    if (found == PATH_OK && !(directory.attributes & FAT32_ATTR_DIRECTORY)) {
        found = PATH_NOT_DIRECTORY;
    }
    if (found != PATH_OK) {
        put_path_error(found);
        return false;
    }
    target->path    = full_path;
    target->cluster = directory.first_cluster;
    target->pattern = slash[1] ? slash + 1 : "*";
    return true;
}

/**
 * Prints DIR's last line: "5 FILES, 1 DIRECTORY, 64 MB FREE".
 *
 * @param v     the drive
 * @param list  the entries listed
 */
static void put_dir_footer(volume_t *v, const listing_t *list) {
    size_t files = 0, directories = 0;
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i].attributes & FAT32_ATTR_DIRECTORY) {
            directories++;
        } else {
            files++;
        }
    }

    console_put_uint(files);
    console_puts(files == 1 ? " FILE, " : " FILES, ");
    console_put_uint(directories);
    console_puts(directories == 1 ? " DIRECTORY" : " DIRECTORIES");

    uint64_t free;
    if (fat32_free_bytes(&v->fs, &free) == FAT32_OK) {
        console_puts(", ");
        console_put_grouped(free / 1000000, 0);
        console_puts(" MB FREE");
    }
    console_puts("\n");
}

/**
 * Prints DIR's listing: a header with the drive and directory, one row per
 * entry until STOP is pressed, and the footer.
 *
 * @param v       the drive
 * @param target  what is listed
 * @param list    the entries, sorted
 */
static void put_listing(volume_t *v, const dir_target_t *target, const listing_t *list) {
    /* The header in reverse, as in the C64's LOAD"$". */
    console_reverse(true);
    put_volume(v, true);
    console_reverse(false);
    console_puts(" ");
    put_upper(target->path);
    console_puts("\n");

    for (size_t i = 0; i < list->count; i++) {
        put_entry(&list->items[i]);
        if (stop_pressed()) {
            return;
        }
    }
    put_dir_footer(v, list);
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
    char         argument[VOLUME_PATH_MAX + 1];
    dir_target_t target;
    if (!get_argument(args, argument, sizeof argument)) {
        put_error("SYNTAX");
        return;
    }
    volume_t *v = selected_drive();
    if (!v || !find_dir_target(v, argument, &target)) {
        return;
    }

    /* Collect the matching entries, then sort and print them. */
    listing_t      list   = { target.pattern, NULL, 0, 0, false };
    fat32_result_t result = fat32_list(&v->fs, target.cluster, collect, &list);
    if (list.out_of_memory) {
        put_error("OUT OF MEMORY");
    } else if (result != FAT32_OK) {
        put_error("DISK");
    } else {
        sort_entries(list.items, list.count);
        put_listing(v, &target, &list);
    }
    if (list.items) {
        kfree(list.items);
    }
}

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
            /* STOP is checked at the end of each line. */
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
            /* 0xC0 and up starts a UTF-8 character: one '?' for it. */
            console_putc(c < 0x7F ? (char)c : '?');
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
    static fat32_entry_t file;
    static char          full_path[VOLUME_PATH_MAX + 1];
    char                 name[VOLUME_PATH_MAX + 1];
    if (!get_file_name(args, name)) {
        return;
    }
    volume_t *v = selected_drive();
    if (!v) {
        return;
    }

    /* It must be a file, not a directory. */
    path_result_t found = volumes_resolve(v, name, &file, full_path);
    if (found == PATH_OK && (file.attributes & FAT32_ATTR_DIRECTORY)) {
        found = PATH_NOT_DIRECTORY;
    }
    if (found != PATH_OK) {
        put_path_error(found);
        return;
    }

    /* Print it; end with a new line if the text did not. */
    typing_t       typing = { 0, false };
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
    /* The CPU exception, by its vector number. */
    switch (crash->vector) {
    case 0:
        console_puts("?DIVISION BY ZERO");
        break;
    case 6:
        console_puts("?ILLEGAL INSTRUCTION");
        break;
    case 13:
        console_puts("?PROTECTION"); /* a privileged instruction, mostly */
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

    /* Where, and for a page fault, which address it touched. */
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
 * Prints what went wrong running a program, if anything did.
 *
 * @param result  what program_run said
 */
static void put_program_result(program_result_t result) {
    switch (result) {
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

/**
 * Takes the program's name from the start of RUN's line: the first word, or
 * a name in quotes ("MY GAME"). Prints the error if there is none or it is
 * malformed.
 *
 * @param line  the rest of the line after RUN
 * @param name  receives the name (VOLUME_PATH_MAX + 1 bytes)
 * @return      the arguments after the name, without leading spaces; NULL
 *              after printing an error
 */
static const char *take_program_name(const char *line, char *name) {
    while (*line == ' ') {
        line++;
    }

    /* The name ends at the closing quote, or else at the first space. */
    char        end   = *line == '"' ? '"' : ' ';
    const char *start = end == '"' ? line + 1 : line;
    const char *stop  = start;
    while (*stop && *stop != end) {
        stop++;
    }
    if ((end == '"' && *stop != '"') || (size_t)(stop - start) > VOLUME_PATH_MAX) {
        put_error("SYNTAX");
        return NULL;
    }
    if (stop == start) {
        put_error("MISSING FILE NAME");
        return NULL;
    }
    memcpy(name, start, (size_t)(stop - start));
    name[stop - start] = '\0';

    /* What follows, past the quote and the spaces, is the arguments. */
    const char *rest = end == '"' ? stop + 1 : stop;
    while (*rest == ' ') {
        rest++;
    }
    return rest;
}

/**
 * RUN: loads a program (.PRG) from the selected drive and runs it; RUN HELLO
 * finds HELLO.PRG. The rest of the line goes to the program as its
 * arguments. A temporary command, until BASIC takes over the prompt.
 *
 * @param args  the rest of the line: the program's name, then its arguments
 */
void cmd_run(const char *args) {
    char        name[VOLUME_PATH_MAX + 1];
    const char *program_args = take_program_name(args, name);
    if (!program_args || !selected_drive()) {
        return;
    }
    if (strlen(program_args) > KERNAL_ARGS_MAX) {
        put_error("STRING TOO LONG");
        return;
    }

    uint64_t code;
    put_program_result(program_run(name, program_args, &code));
}
