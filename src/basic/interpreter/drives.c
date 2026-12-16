/*
 * Drives and directories (docs/basic.md, "Drives and files" and "At
 * READY."): SixtyFour.Dir, CHDIR, SixtyFour.Device, and the functions
 * DIR(), CURDIR and FILEEXISTS, through the KERNAL's file calls; for the wedge
 * (session.c) the listing and a text file shown (@$ and @T). SHOW is in
 * show.c.
 */
#include "basic/interpreter/runtime.h"
#include "lib/grouped.h"
#include "lib/wildcard.h"

#define NAME_WIDTH  32 /* DIR: the column the size starts in */
#define SIZE_WIDTH  13 /* DIR: the size, right-aligned */
#define ENTRY_FIRST 64 /* DIR: entries room is made for at first */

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
 * The name at an address a file.bi function is given in place of a string
 * (FILELEN(p): fbc's parameter is a ZSTRING PTR): the ZSTRING there, read
 * as through a pointer; at 0 none, "", as fbc takes a NULL.
 *
 * @param in    the interpreter
 * @param node  the address's expression
 * @return      the name, which the caller releases
 */
static basic_string_t *name_at(interp_t *in, const ast_node_t *node) {
    uint64_t address = (uint64_t)eval_integer(in, node);
    if (address == 0) {
        return string_new(in->heap, "", 0, node->line);
    }
    pointer_check(in, address, 1, node->line);
    return zstring_read(in, (const uint8_t *)(uintptr_t)address, node->line).string;
}

/**
 * Works out a path or file name, as the KERNAL takes it: NUL-terminated.
 *
 * @param in    the interpreter
 * @param node  the string's expression
 * @param path  receives it (KERNAL_NAME_MAX + 1 bytes)
 */
void eval_path(interp_t *in, const ast_node_t *node, char *path) {
    basic_string_t *s      = node->type == TYPE_STRING ? eval_string(in, node) : name_at(in, node);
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
 * Prints the selected drive's device number and label: 8 "SIXTYFOUR", the
 * label padded to its full length when asked.
 *
 * @param in    the interpreter
 * @param pad   pad the label, as DIR's header does
 * @param line  the program line, for errors
 */
static void put_drive(interp_t *in, bool pad, uint32_t line) {
    int64_t             device = in->io->drive_get(in->io);
    kernal_drive_info_t info;
    int64_t             r = device < 0 ? device : in->io->drive_info(in->io, (int)device, &info);
    if (r < 0) {
        kernal_error(in, r, line);
    }

    put_grouped(in, (uint64_t)device, 0);
    put(in, " \"");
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
    int64_t             device = in->io->drive_get(in->io);
    if (device >= 0 && in->io->drive_info(in->io, (int)device, &info) == 0) {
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
    interp_list(in, given, node->line);
}

/**
 * Lists a directory as DIR does, for DIR and the wedge's @$: the current
 * one for "", the entries that match "*.TXT", or "GAMES/" another.
 *
 * @param in     the interpreter
 * @param given  the path or pattern; its last '/' is overwritten
 * @param line   the program line, for errors (0 at READY.)
 */
void interp_list(interp_t *in, char *given, uint32_t line) {
    const char *pattern;
    const char *directory = split_pattern(given, &pattern);

    /* Collect and sort, then print; the heap is given back after a BREAK
     * too (interp_recover). */
    listing_t list = { NULL, NULL, 0, 0 };
    collect(in, directory, pattern, &list, line);
    sort_listing(in, &list, line);
    put_header(in, directory, line);
    for (uint32_t i = 0; i < list.count; i++) {
        put_entry(in, list.order[i]);
        interp_check_break(in, line);
    }
    put_footer(in, &list);
    heap_free(in->heap, list.order);
    heap_free(in->heap, list.items);
}

/**
 * Prints a piece of a text file: each line as it is, a CR left out, and
 * other control characters as dots, so a binary file cannot upset the
 * screen. STOP (CTRL+ESC) is checked after each line.
 *
 * @param in      the interpreter
 * @param text    the bytes
 * @param length  how many
 * @param line    the program line, for BREAK
 */
static void put_text(interp_t *in, const uint8_t *text, int64_t length, uint32_t line) {
    for (int64_t i = 0; i < length; i++) {
        char c = (char)text[i];
        if (c == '\r') {
            continue;
        }
        if ((text[i] < 32 && c != '\n' && c != '\t') || text[i] == 127) {
            c = '.';
        }
        in->io->write(in->io, &c, 1);
        if (c == '\n') {
            interp_check_break(in, line);
        }
    }
}

/**
 * Shows a text file on the screen, for the wedge's @T. The cursor ends on
 * a new line, also when the file's last line has no end.
 *
 * @param in    the interpreter
 * @param path  the file
 * @param line  the program line, for errors (0 at READY.)
 */
void interp_type(interp_t *in, const char *path, uint32_t line) {
    static uint8_t buffer[FILE_BUFFER];
    int64_t        handle = in->io->open(in->io, path, KERNAL_MODE_READ);
    if (handle < 0) {
        kernal_error(in, handle, line);
    }

    /* The handle is closed after a BREAK too (interp_recover). */
    in->work_handle = handle;
    int64_t got;
    uint8_t last = '\n';
    while ((got = in->io->read(in->io, handle, buffer, sizeof buffer)) > 0) {
        put_text(in, buffer, got, line);
        last = buffer[got - 1];
    }
    in->io->close(in->io, handle);
    in->work_handle = 0;
    if (got < 0) {
        kernal_error(in, got, line);
    }
    if (last != '\n') {
        put(in, "\n");
    }
}

/**
 * CHDIR: changes the directory.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void change_directory(interp_t *in, const ast_node_t *node) {
    char path[KERNAL_NAME_MAX + 1];
    eval_path(in, argument(node, 0), path);
    int64_t r = in->io->chdir(in->io, path);
    if (r < 0) {
        kernal_error(in, r == KERNAL_ERR_NOT_FOUND ? KERNAL_ERR_NOT_DIRECTORY : r, node->line);
    }
}

/**
 * SixtyFour.Device 9: selects a drive by its device number; alone it
 * prints the one selected.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void select_device(interp_t *in, const ast_node_t *node) {
    if (!argument(node, 0)) {
        put(in, " CURRENT DEVICE: ");
        put_drive(in, false, node->line);
        put(in, "\n");
        return;
    }

    /* A device number; the KERNAL says whether there is such a drive. */
    int64_t device = eval_integer(in, argument(node, 0));
    if (device < 0 || device > 255) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    int64_t r = in->io->drive_set(in->io, (int)device);
    if (r < 0) {
        kernal_error(in, r, node->line);
    }
}

/**
 * Runs SixtyFour.Dir, CHDIR or SixtyFour.Device.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_drive_command(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_DIR:
        dir(in, node);
        break;
    case TOK_DEVICE:
        select_device(in, node);
        break;
    default: /* CHDIR */
        change_directory(in, node);
        break;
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

/* The archive bit, which DIR gives every file that is no directory, as
 * fbc does on Linux (FAT's own bit is not kept up), and fbNormal: what
 * DIR finds without a mask, read-only files and archives. */
#define DIR_ARCHIVE 0x20
#define DIR_NORMAL  (KERNAL_ATTR_READ_ONLY | DIR_ARCHIVE)

/**
 * An entry's attributes as DIR gives them: FAT's, and the archive bit on
 * every file.
 *
 * @param info  the entry
 * @return      the attributes
 */
static uint32_t dir_attributes(const kernal_file_info_t *info) {
    uint32_t attributes = info->attributes;
    return (attributes & KERNAL_ATTR_DIRECTORY) ? attributes : attributes | DIR_ARCHIVE;
}

/**
 * Whether a directory, as DIR's argument names it, is below the top: it
 * then holds "." and "..", as every FAT directory but the top does.
 * Worked out by names from the current directory, as the KERNAL walks
 * them ("GAMES/.." is the top again).
 *
 * @param in         the interpreter
 * @param directory  the directory ("" for the current one)
 * @return           true if it is below the top
 */
static bool below_top(interp_t *in, const char *directory) {
    char    path[2 * KERNAL_NAME_MAX + 2];
    int64_t length = 0;
    if (directory[0] != '/') {
        length = in->io->getcwd(in->io, path, KERNAL_NAME_MAX + 1);
        length = length < 0 ? 0 : length;
    }
    path[length] = '/';
    uint32_t i   = (uint32_t)length + 1;
    for (uint32_t j = 0; directory[j]; j++) {
        path[i++] = directory[j];
    }
    path[i] = '\0';

    /* Count the names down from the top, ".." going one up. */
    int32_t depth = 0;
    for (const char *p = path; *p;) {
        while (*p == '/') {
            p++;
        }
        const char *name = p;
        while (*p && *p != '/') {
            p++;
        }
        uint64_t n = (uint64_t)(p - name);
        if (n == 2 && name[0] == '.' && name[1] == '.') {
            depth -= depth > 0;
        } else if (n > 0 && !(n == 1 && name[0] == '.')) {
            depth++;
        }
    }
    return depth > 0;
}

/**
 * Starts DIR()'s search: DIR("*.BAS") or DIR("GAMES/S*.BAS"). A directory
 * that does not exist finds nothing, as in FreeBASIC. An entry is found
 * if it has no attribute outside the mask, as fbc decides; without
 * fbDirectory in it the archive bit may be there. DIR("") starts none:
 * it goes on with the one there is, as fbc's run-time library does.
 *
 * @param in    the interpreter
 * @param node  the pattern's expression
 * @param mask  the attributes the entries may have (fbNormal and the like)
 */
static void start_search(interp_t *in, const ast_node_t *node, uint32_t mask) {
    char given[KERNAL_NAME_MAX + 1];
    eval_path(in, node, given);
    if (!given[0]) {
        return;
    }
    end_search(in);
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
    in->dir_mask   = (mask & KERNAL_ATTR_DIRECTORY) ? mask : mask | DIR_ARCHIVE;
    in->dir_dots   = (mask & KERNAL_ATTR_DIRECTORY) && below_top(in, directory) ? 2 : 0;
    uint32_t i     = 0;
    for (; pattern[i]; i++) {
        in->dir_pattern[i] = pattern[i];
    }
    in->dir_pattern[i] = '\0';
}

/**
 * The next entry of DIR()'s search whose name matches and whose
 * attributes the mask allows.
 *
 * @param in          the interpreter
 * @param line        the program line, for a drive's error
 * @param attributes  receives the entry's attributes; 0 at the end
 * @return            its name, or NULL at the end
 */
static basic_string_t *find_next(interp_t *in, uint32_t line, uint32_t *attributes) {
    kernal_file_info_t info;
    *attributes = 0;

    /* A directory below the top starts with "." and "..", which the
     * KERNAL leaves out of its listing. */
    while (in->dir_handle > 0 && in->dir_dots > 0) {
        const char *dots = in->dir_dots-- == 2 ? "." : "..";
        if (wildcard_match(in->dir_pattern, dots)) {
            *attributes = KERNAL_ATTR_DIRECTORY;
            return string_new(in->heap, dots, in->dir_dots == 1 ? 1 : 2, line);
        }
    }

    while (in->dir_handle > 0) {
        int64_t r = in->io->readdir(in->io, in->dir_handle, &info);
        if (r <= 0) {
            end_search(in);
            if (r < 0) {
                kernal_error(in, r, line);
            }
            break;
        }
        uint32_t found = dir_attributes(&info);
        if (!(found & ~in->dir_mask) && wildcard_match(in->dir_pattern, info.name)) {
            uint64_t length = 0;
            while (info.name[length]) {
                length++;
            }
            *attributes = found;
            return string_new(in->heap, info.name, length, line);
        }
    }
    return NULL;
}

/**
 * Gives DIR's out_attrib its value: a numeric variable, or the INTEGER a
 * pointer points to.
 *
 * @param in          the interpreter
 * @param out         the argument
 * @param attributes  the value
 */
static void fill_attributes(interp_t *in, const ast_node_t *out, uint32_t attributes) {
    if (out->flags & AST_OUT) {
        assign(in, out, cell_whole(TOK_INTEGER, attributes));
        return;
    }
    /* Through a LONG or LONGINT pointer, or an address for a LONG; none
     * for 0, as fbc's run-time library skips NULL. */
    cell_t   pointer = eval(in, out);
    uint64_t address = (uint64_t)numeric_value(pointer, TOK_UINTEGER).whole;
    uint64_t size    = out->target ? out->target->size : sizeof(int32_t);
    if (address == 0) {
        return;
    }
    pointer_check(in, address, size, out->line);
    if (size == sizeof(int64_t)) {
        *(int64_t *)(uintptr_t)address = attributes;
    } else {
        *(int32_t *)(uintptr_t)address = (int32_t)attributes;
    }
}

/**
 * DIR(pattern [, mask [, out_attrib]]), DIR(out_attrib) and DIR(): the
 * next entry of the search that matches, "" at the end; out_attrib gets
 * its attributes (0 at the end). The mask is fbNormal if left out: files,
 * not directories, hidden or system ones.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the entry's name
 */
static basic_string_t *next_match(interp_t *in, const ast_node_t *node) {
    const ast_node_t *pattern = node->a;
    const ast_node_t *out     = NULL;
    if (pattern && pattern->type != TYPE_STRING) {
        out     = pattern; /* DIR(out_attrib) */
        pattern = NULL;
    }
    if (pattern) {
        uint32_t mask = DIR_NORMAL;
        if (pattern->next) {
            const ast_node_t *given = pattern->next;
            if (given->kind != AST_OMITTED) {
                mask = (uint32_t)numeric_value(eval(in, given), TOK_LONG).whole;
            }
            out = given->next;
        }
        start_search(in, pattern, mask);
    }

    uint32_t        attributes;
    basic_string_t *name = find_next(in, node->line, &attributes);
    if (out) {
        fill_attributes(in, out, attributes);
    }
    return name;
}

/**
 * The drive functions that give a string: CURDIR (the current directory)
 * and DIR().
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
 * SixtyFour.Device(): the selected drive's device number.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the device number
 */
double device_number(interp_t *in, const ast_node_t *node) {
    int64_t device = in->io->drive_get(in->io);
    if (device < 0) {
        kernal_error(in, device, node->line);
    }
    return (double)device;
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
