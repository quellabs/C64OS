/*
 * Drives and directories (docs/basic.md, "Drives and files" and "At
 * READY."): DIR, CD and CHDIR, DRIVE, TYPE and SHOW, and the functions
 * DIR(), CURDIR and FILEEXISTS. They look and read as the kernel's own
 * commands at its READY. did, through the KERNAL's file calls.
 */
#include "basic/interpreter/runtime.h"
#include "lib/grouped.h"
#include "lib/wildcard.h"

#define NAME_WIDTH  32  /* DIR: the column the size starts in */
#define SIZE_WIDTH  13  /* DIR: the size, right-aligned */
#define TAB_WIDTH   8   /* TYPE: tab stops */
#define TYPE_CHUNK  512 /* TYPE: bytes read at a time */
#define ENTRY_FIRST 64  /* DIR: entries room is made for at first */

/* One entry DIR lists. */
typedef struct {
    uint64_t size;
    bool     directory;
    char     name[KERNAL_NAME_MAX + 1];
} entry_t;

/* DIR's entries, in the heap, and pointers to them in the order shown. */
typedef struct {
    entry_t  *items;
    entry_t **order;
    uint32_t  count, capacity;
} listing_t;

/**
 * Raises the BASIC error for a KERNAL error code.
 *
 * @param in    the interpreter
 * @param code  the KERNAL_ERR_* code
 * @param line  the program line
 */
void kernal_error(interp_t *in, int64_t code, uint32_t line) {
    interp_raise(in, basic_kernal_error(code), line);
}

/**
 * Works out a path or file name, as the KERNAL takes it: NUL-terminated.
 *
 * @param in    the interpreter
 * @param node  the string's expression
 * @param path  receives it (KERNAL_NAME_MAX + 1 bytes)
 */
void eval_path(interp_t *in, const ast_node_t *node, char *path) {
    basic_string_t *s      = eval_string(in, node);
    uint32_t        length = string_length(s);
    const char     *text   = string_text(s);

    /* Too long, or with a NUL in it, it names no file. */
    bool fits = length <= KERNAL_NAME_MAX;
    for (uint32_t i = 0; fits && i < length; i++) {
        fits    = text[i] != '\0';
        path[i] = text[i];
    }
    string_release(in->heap, s);
    if (!fits) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    path[length] = '\0';
}

/**
 * Prints a NUL-terminated text in capitals.
 *
 * @param in    the interpreter
 * @param text  the text
 */
static void put_upper(interp_t *in, const char *text) {
    for (; *text; text++) {
        char c = wildcard_upper(*text);
        in->io->write(in->io, &c, 1);
    }
}

/**
 * Prints text as it is.
 *
 * @param in    the interpreter
 * @param text  the text, NUL-terminated
 */
static void put(interp_t *in, const char *text) {
    uint32_t length = 0;
    while (text[length]) {
        length++;
    }
    in->io->write(in->io, text, length);
}

/**
 * Prints a whole number with a comma between every three digits, right-
 * aligned in a width: "    1,234,567".
 *
 * @param in     the interpreter
 * @param value  the number
 * @param width  the least number of characters (0: no padding)
 */
static void put_grouped(interp_t *in, uint64_t value, int width) {
    char buf[GROUPED_MAX];
    put(in, format_grouped(value, width, buf));
}

/**
 * Prints the selected drive's letter and label: A "SIXTYFOUR", the label
 * padded to its full length when asked.
 *
 * @param in    the interpreter
 * @param pad   pad the label, as DIR's header does
 * @param line  the program line, for errors
 */
static void put_drive(interp_t *in, bool pad, uint32_t line) {
    int64_t             letter = in->io->drive_get(in->io);
    kernal_drive_info_t info;
    int64_t             r = letter < 0 ? letter : in->io->drive_info(in->io, (int)letter, &info);
    if (r < 0) {
        kernal_error(in, r, line);
    }

    char head[3] = { (char)letter, ' ', '"' };
    in->io->write(in->io, head, 3);
    put_upper(in, info.label);
    uint32_t n = 0;
    while (info.label[n]) {
        n++;
    }
    for (; pad && n < KERNAL_LABEL_MAX; n++) {
        put(in, " ");
    }
    put(in, "\"");
}

/**
 * Splits DIR's argument at its last '/': the directory before it (""
 * for the current one, "/" for the top), the pattern after it ("*" if
 * empty).
 *
 * @param given    the argument; the last '/' is overwritten
 * @param pattern   receives the pattern
 * @return          the directory
 */
static const char *split_pattern(char *given, const char **pattern) {
    char *slash = NULL;
    for (char *p = given; *p; p++) {
        if (*p == '/') {
            slash = p;
        }
    }
    if (!slash) {
        *pattern = given[0] ? given : "*";
        return "";
    }
    *pattern = slash[1] ? slash + 1 : "*";
    *slash   = '\0';
    return slash == given ? "/" : given;
}

/**
 * Whether DIR shows an entry: not hidden or a system file, and matching
 * the pattern.
 *
 * @param info     the entry
 * @param pattern  the pattern
 * @return         true if it does
 */
static bool listed(const kernal_file_info_t *info, const char *pattern) {
    bool hidden = info->attributes & (KERNAL_ATTR_HIDDEN | KERNAL_ATTR_SYSTEM);
    return !hidden && wildcard_match(pattern, info->name);
}

/**
 * Adds an entry to DIR's listing, moving to room twice the size when full.
 *
 * @param in    the interpreter
 * @param list  the listing
 * @param info  the entry
 * @param line  the program line, for OUT OF MEMORY
 */
static void add_entry(interp_t *in, listing_t *list, const kernal_file_info_t *info,
                      uint32_t line) {
    if (list->count == list->capacity) {
        uint32_t capacity = list->capacity ? 2 * list->capacity : ENTRY_FIRST;
        entry_t *items    = heap_alloc(in->heap, capacity * sizeof *items, line);
        for (uint32_t i = 0; i < list->count; i++) {
            items[i] = list->items[i];
        }
        heap_free(in->heap, list->items);
        list->items    = items;
        list->capacity = capacity;
    }

    entry_t *e   = &list->items[list->count++];
    e->size      = info->size;
    e->directory = info->attributes & KERNAL_ATTR_DIRECTORY;
    uint32_t i   = 0;
    for (; info->name[i]; i++) {
        e->name[i] = info->name[i];
    }
    e->name[i] = '\0';
}

/**
 * Reads the entries of a directory that DIR shows into a listing.
 *
 * @param in         the interpreter
 * @param directory  the directory
 * @param pattern    the pattern they must match
 * @param list       receives them
 * @param line       the program line, for errors
 */
static void collect(interp_t *in, const char *directory, const char *pattern, listing_t *list,
                    uint32_t line) {
    kernal_file_info_t info;
    int64_t            handle = in->io->opendir(in->io, directory);
    if (handle < 0) {
        kernal_error(in, handle, line);
    }

    /* The handle is closed after an error too (interp_recover). */
    in->work_handle = handle;
    int64_t r;
    while ((r = in->io->readdir(in->io, handle, &info)) > 0) {
        if (listed(&info, pattern)) {
            add_entry(in, list, &info, line);
        }
    }
    in->io->close(in->io, handle);
    in->work_handle = 0;
    if (r < 0) {
        kernal_error(in, r, line);
    }
}

/**
 * Whether one entry comes after another in DIR's order: directories
 * first, then by name, case ignored.
 *
 * @param a  one entry
 * @param b  the other
 * @return   true if a comes after b
 */
static bool comes_after(const entry_t *a, const entry_t *b) {
    if (a->directory != b->directory) {
        return b->directory;
    }
    uint32_t i = 0;
    while (a->name[i] && wildcard_upper(a->name[i]) == wildcard_upper(b->name[i])) {
        i++;
    }
    return wildcard_upper(a->name[i]) > wildcard_upper(b->name[i]);
}

/**
 * Puts DIR's entries in the order shown, as pointers (an insertion sort).
 *
 * @param in    the interpreter
 * @param list  the listing: gets its order
 * @param line  the program line, for OUT OF MEMORY
 */
static void sort_listing(interp_t *in, listing_t *list, uint32_t line) {
    list->order = heap_alloc(in->heap, (list->count + 1) * sizeof *list->order, line);
    for (uint32_t i = 0; i < list->count; i++) {
        entry_t *held = &list->items[i];
        uint32_t j    = i;
        while (j > 0 && comes_after(list->order[j - 1], held)) {
            list->order[j] = list->order[j - 1];
            j--;
        }
        list->order[j] = held;
    }
}

/**
 * Prints one of DIR's rows: the name in capitals (a directory's with '/',
 * "..." if too long) and the size in bytes, or <DIR>.
 *
 * @param in  the interpreter
 * @param e   the entry
 */
static void put_entry(interp_t *in, const entry_t *e) {
    uint32_t length = 0;
    while (e->name[length]) {
        length++;
    }
    length += e->directory ? 1 : 0;
    uint32_t shown = length < NAME_WIDTH ? length : NAME_WIDTH - 4;

    /* The name; the NUL after a directory's name prints as its '/'. */
    for (uint32_t i = 0; i < shown; i++) {
        char c = e->name[i] ? wildcard_upper(e->name[i]) : '/';
        in->io->write(in->io, &c, 1);
    }
    if (shown < length) {
        put(in, "...");
        shown += 3;
    }
    for (; shown < NAME_WIDTH; shown++) {
        put(in, " ");
    }

    if (e->directory) {
        put(in, "              <DIR>\n"); /* ends where " BYTES" ends */
    } else {
        put_grouped(in, e->size, SIZE_WIDTH);
        put(in, " BYTES\n");
    }
}

/**
 * Prints DIR's header: the drive in reverse, as in the C64's LOAD"$", then
 * the directory listed.
 *
 * @param in         the interpreter
 * @param directory  the directory as given ("" for the current one)
 * @param line       the program line, for errors
 */
static void put_header(interp_t *in, const char *directory, uint32_t line) {
    char cwd[KERNAL_NAME_MAX + 1];
    if (!directory[0]) {
        int64_t r = in->io->getcwd(in->io, cwd, sizeof cwd);
        if (r < 0) {
            kernal_error(in, r, line);
        }
        directory = cwd;
    }

    in->io->colors(in->io, in->bg, in->fg);
    put_drive(in, true, line);
    in->io->colors(in->io, in->fg, in->bg);
    put(in, " ");
    put_upper(in, directory);
    put(in, "\n");
}

/**
 * Prints DIR's last line: "5 FILES, 1 DIRECTORY, 64 MB FREE".
 *
 * @param in    the interpreter
 * @param list  the entries listed
 */
static void put_footer(interp_t *in, const listing_t *list) {
    uint64_t files = 0, directories = 0;
    for (uint32_t i = 0; i < list->count; i++) {
        if (list->items[i].directory) {
            directories++;
        } else {
            files++;
        }
    }
    put_grouped(in, files, 0);
    put(in, files == 1 ? " FILE, " : " FILES, ");
    put_grouped(in, directories, 0);
    put(in, directories == 1 ? " DIRECTORY" : " DIRECTORIES");

    /* The free space, if the drive can tell. */
    kernal_drive_info_t info;
    int64_t             letter = in->io->drive_get(in->io);
    if (letter >= 0 && in->io->drive_info(in->io, (int)letter, &info) == 0) {
        put(in, ", ");
        put_grouped(in, info.free_bytes / 1000000, 0);
        put(in, " MB FREE");
    }
    put(in, "\n");
}

/**
 * DIR: lists the current directory, directories first, each sorted by
 * name; DIR "*.TXT" only what matches, DIR "GAMES/" another directory.
 * STOP (CTRL+ESC) stops the listing.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void dir(interp_t *in, const ast_node_t *node) {
    char given[KERNAL_NAME_MAX + 1] = "";
    if (argument(node, 0)) {
        eval_path(in, argument(node, 0), given);
    }
    const char *pattern;
    const char *directory = split_pattern(given, &pattern);

    /* Collect and sort, then print; the heap is given back after a BREAK
     * too (interp_recover). */
    listing_t list = { NULL, NULL, 0, 0 };
    collect(in, directory, pattern, &list, node->line);
    sort_listing(in, &list, node->line);
    put_header(in, directory, node->line);
    for (uint32_t i = 0; i < list.count; i++) {
        put_entry(in, list.order[i]);
        interp_check_break(in, node->line);
    }
    put_footer(in, &list);
    heap_free(in->heap, list.order);
    heap_free(in->heap, list.items);
}

/**
 * Prints a piece of a text file for TYPE. Line ends may be LF or CR LF;
 * tabs become spaces; each UTF-8 character outside ASCII shows as '?', and
 * other control characters are left out. STOP is looked for at each line's
 * end.
 *
 * @param in      the interpreter
 * @param data    the piece
 * @param length  its length
 * @param column  the column printed to; updated
 * @param line    the program line, for BREAK
 */
static void type_text(interp_t *in, const uint8_t *data, int64_t length, uint32_t *column,
                      uint32_t line) {
    for (int64_t i = 0; i < length; i++) {
        uint8_t c = data[i];
        if (c == '\n') {
            put(in, "\n");
            *column = 0;
            interp_check_break(in, line);
        } else if (c == '\t') {
            do {
                put(in, " ");
                (*column)++;
            } while (*column % TAB_WIDTH != 0);
        } else if ((c >= 0x20 && c < 0x7F) || c >= 0xC0) {
            /* 0xC0 and up starts a UTF-8 character: one '?' for it. */
            char shown = c < 0x7F ? (char)c : '?';
            in->io->write(in->io, &shown, 1);
            (*column)++;
        }
    }
}

/**
 * TYPE "README.TXT": shows a text file, ending with a new line if the
 * text did not.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void type(interp_t *in, const ast_node_t *node) {
    char path[KERNAL_NAME_MAX + 1];
    eval_path(in, required(in, node, 0), path);
    int64_t handle = in->io->open(in->io, path);
    if (handle < 0) {
        kernal_error(in, handle, node->line);
    }

    /* The handle is closed after an error or BREAK too (interp_recover). */
    static uint8_t data[TYPE_CHUNK];
    uint32_t       column = 0;
    int64_t        got;
    in->work_handle = handle;
    while ((got = in->io->read(in->io, handle, data, TYPE_CHUNK)) > 0) {
        type_text(in, data, got, &column, node->line);
    }
    in->io->close(in->io, handle);
    in->work_handle = 0;
    if (column > 0) {
        put(in, "\n");
    }
    if (got < 0) {
        kernal_error(in, got, node->line);
    }
}

/**
 * CD and CHDIR: change the directory; CD alone prints it.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void change_directory(interp_t *in, const ast_node_t *node) {
    char    path[KERNAL_NAME_MAX + 1];
    int64_t r;
    if (argument(node, 0)) {
        eval_path(in, argument(node, 0), path);
        r = in->io->chdir(in->io, path);
        r = r == KERNAL_ERR_NOT_FOUND ? KERNAL_ERR_NOT_DIRECTORY : r; /* PATH NOT FOUND */
    } else {
        r = in->io->getcwd(in->io, path, sizeof path);
    }
    if (r < 0) {
        kernal_error(in, r, node->line);
    }
    if (!argument(node, 0)) {
        put(in, " CURRENT DIRECTORY: ");
        put_upper(in, path);
        put(in, "\n");
    }
}

/**
 * DRIVE "B": selects a drive; DRIVE alone prints the one selected.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void drive(interp_t *in, const ast_node_t *node) {
    if (!argument(node, 0)) {
        put(in, " CURRENT DRIVE: ");
        put_drive(in, false, node->line);
        put(in, "\n");
        return;
    }

    /* One letter, either case. */
    char name[KERNAL_NAME_MAX + 1];
    eval_path(in, argument(node, 0), name);
    char letter = wildcard_upper(name[0]);
    if (letter < 'A' || letter > 'Z' || name[1] != '\0') {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    int64_t r = in->io->drive_set(in->io, letter);
    if (r < 0) {
        kernal_error(in, r, node->line);
    }
}

/**
 * Runs DIR, CD, CHDIR, DRIVE or TYPE.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_drive_command(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_DIR:
        dir(in, node);
        break;
    case TOK_TYPE:
        type(in, node);
        break;
    case TOK_DRIVE:
        drive(in, node);
        break;
    default: /* CD, CHDIR */
        change_directory(in, node);
        break;
    }
}

/**
 * SHOW DRIVES, SHOW PCI or SHOW USB: the kernel lists the hardware.
 *
 * @param in    the interpreter
 * @param node  the SHOW: text the word
 */
void exec_show(interp_t *in, const ast_node_t *node) {
    char first = wildcard_upper(node->text[0]);
    int what = first == 'D' ? KERNAL_SHOW_DRIVES : first == 'P' ? KERNAL_SHOW_PCI : KERNAL_SHOW_USB;
    int64_t r = in->io->show(in->io, what);
    if (r < 0) {
        kernal_error(in, r, node->line);
    }
}

/**
 * Ends DIR()'s search.
 *
 * @param in  the interpreter
 */
static void end_search(interp_t *in) {
    if (in->dir_handle > 0) {
        in->io->close(in->io, in->dir_handle);
    }
    in->dir_handle = 0;
}

/**
 * Starts DIR()'s search: DIR("*.BAS") or DIR("GAMES/S*.BAS"). A directory
 * that does not exist finds nothing, as in FreeBASIC.
 *
 * @param in    the interpreter
 * @param node  the pattern's expression
 */
static void start_search(interp_t *in, const ast_node_t *node) {
    char given[KERNAL_NAME_MAX + 1];
    end_search(in);
    eval_path(in, node, given);
    const char *pattern;
    const char *directory = split_pattern(given, &pattern);

    int64_t handle = in->io->opendir(in->io, directory);
    if (handle == KERNAL_ERR_NOT_FOUND || handle == KERNAL_ERR_NOT_DIRECTORY) {
        return;
    }
    if (handle < 0) {
        kernal_error(in, handle, node->line);
    }
    in->dir_handle = handle;
    uint32_t i     = 0;
    for (; pattern[i]; i++) {
        in->dir_pattern[i] = pattern[i];
    }
    in->dir_pattern[i] = '\0';
}

/**
 * DIR(pattern) and DIR(): the next file of the search that matches, not
 * a directory, hidden or system file; "" at the end.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the file's name
 */
static basic_string_t *next_match(interp_t *in, const ast_node_t *node) {
    kernal_file_info_t info;
    if (node->a) {
        start_search(in, node->a);
    }
    while (in->dir_handle > 0) {
        int64_t r = in->io->readdir(in->io, in->dir_handle, &info);
        if (r <= 0) {
            end_search(in);
            if (r < 0) {
                kernal_error(in, r, node->line);
            }
            break;
        }
        if (!(info.attributes & KERNAL_ATTR_DIRECTORY) && listed(&info, in->dir_pattern)) {
            uint64_t length = 0;
            while (info.name[length]) {
                length++;
            }
            return string_new(in->heap, info.name, length, node->line);
        }
    }
    return NULL;
}

/**
 * The drive functions that give a string: CURDIR and DIR().
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the string
 */
basic_string_t *drive_function(interp_t *in, const ast_node_t *node) {
    if (node->op == TOK_DIR) {
        return next_match(in, node);
    }
    char    path[KERNAL_NAME_MAX + 1];
    int64_t length = in->io->getcwd(in->io, path, sizeof path);
    if (length < 0) {
        kernal_error(in, length, node->line);
    }
    return string_new(in->heap, path, (uint64_t)length, node->line);
}

/**
 * FILEEXISTS(name): whether a file (not a directory) of that name exists.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      -1 if it does, else 0
 */
double file_exists(interp_t *in, const ast_node_t *node) {
    char               path[KERNAL_NAME_MAX + 1];
    kernal_file_info_t info;
    eval_path(in, node->a, path);
    int64_t r = in->io->stat(in->io, path, &info);
    return r == 0 && !(info.attributes & KERNAL_ATTR_DIRECTORY) ? -1 : 0;
}
