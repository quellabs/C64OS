/*
 * The program in memory (program.h).
 */
#include "basic/program.h"
#include "basic/parser.h"
#include "basic/preprocessor/preprocessor.h"
#include "lib/wildcard.h"

/* Where #INCLUDE finds FreeBASIC's headers when the name is not found as
 * it is: device 8's BASIC folder (include_header). */
#define INCLUDE_DRIVE  8
#define INCLUDE_FOLDER "/BASIC/"

/**
 * Sets up an empty program.
 *
 * @param pr      the program
 * @param io      the machine, for reading files
 * @param area    where the texts are kept
 * @param room    its size in bytes
 * @param errors  where errors are raised to
 */
void program_init(program_t *pr, basic_io_t *io, char *area, uint64_t room, basic_error_t *errors) {
    pr->io     = io;
    pr->errors = errors;
    pr->area   = area;
    pr->room   = room;
    program_clear(pr);
}

/**
 * Forgets the program (NEW, and a LOAD that failed).
 *
 * @param pr  the program
 */
void program_clear(program_t *pr) {
    pr->used       = 0;
    pr->loaded     = false;
    pr->native     = false;
    pr->device     = 0;
    pr->file_count = 0;
}

/**
 * Notes a file of the program by name.
 *
 * @param pr      the program
 * @param name    its name, NUL-terminated or as long as length
 * @param length  its length, at most KERNAL_NAME_MAX
 * @return        its place in files, or -1 if there are too many
 */
static int add_file(program_t *pr, const char *name, uint32_t length) {
    if (pr->file_count == PROGRAM_FILES_MAX) {
        return -1;
    }
    program_file_t *f = &pr->files[pr->file_count];
    for (uint32_t i = 0; i < length; i++) {
        f->name[i] = name[i];
    }
    f->name[length] = '\0';
    f->text         = NULL;
    f->length       = 0;
    return (int)pr->file_count++;
}

/**
 * Reads the rest of an open file into the text area.
 *
 * @param pr      the program
 * @param handle  the file
 * @param size    its size
 * @param text    where it goes
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t read_all(program_t *pr, int64_t handle, uint64_t size, char *text) {
    uint64_t done = 0;
    while (done < size) {
        int64_t got = pr->io->read(pr->io, handle, text + done, size - done);
        if (got < 0) {
            return got;
        }
        if (got == 0) {
            return KERNAL_ERR_DISK; /* shorter than it said */
        }
        done += (uint64_t)got;
    }
    return 0;
}

/**
 * The size of a file of the program's text.
 *
 * @param pr    the program
 * @param name  its name
 * @param size  gets its size
 * @return      0, or a KERNAL_ERR_* code
 */
static int64_t text_size(program_t *pr, const char *name, uint64_t *size) {
    kernal_file_info_t info;
    int64_t            r = pr->io->stat(pr->io, name, &info);
    if (r == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
        r = KERNAL_ERR_IS_DIRECTORY;
    }
    *size = info.size;
    return r;
}

/**
 * Reads a file of the program's text, whose size is known.
 *
 * @param pr     the program
 * @param index  which of its files
 * @param path   where it is: its name, or where #INCLUDE found it
 * @param text   where it goes
 * @param size   its size
 * @return       0, or a KERNAL_ERR_* code
 */
static int64_t read_text(program_t *pr, uint32_t index, const char *path, char *text,
                         uint64_t size) {
    program_file_t *f      = &pr->files[index];
    int64_t         handle = pr->io->open(pr->io, path, KERNAL_MODE_READ);
    int64_t         r      = handle < 0 ? handle : read_all(pr, handle, size, text);
    if (handle >= 0) {
        pr->io->close(pr->io, handle);
    }
    f->text   = text;
    f->length = (uint32_t)size;
    return r;
}

/**
 * Whether a name ends in ".PRG", either case: a native program.
 *
 * @param name  the name
 * @return      true if it does
 */
static bool is_native(const char *name) {
    uint32_t length = 0;
    while (name[length]) {
        length++;
    }
    if (length < 4) {
        return false;
    }
    const char *end = name + length - 4;
    return end[0] == '.' && wildcard_upper(end[1]) == 'P' && wildcard_upper(end[2]) == 'R'
           && wildcard_upper(end[3]) == 'G';
}

/**
 * Reads a BASIC program's own file to the start of the text area.
 *
 * @param pr  the program, its file noted
 */
static void load_text(program_t *pr) {
    uint64_t size;
    int64_t  r = text_size(pr, pr->files[0].name, &size);
    if (r == 0 && (size > pr->room || size > UINT32_MAX)) {
        basic_raise(pr->errors, BASIC_ERR_OUT_OF_MEMORY, 0);
    }
    r = r < 0 ? r : read_text(pr, 0, pr->files[0].name, pr->area, size);
    if (r < 0) {
        basic_raise(pr->errors, basic_kernal_error(r), 0);
    }
    pr->used = size;
}

/**
 * LOAD: puts a program in memory in place of the one there. A BASIC
 * program's text is read as it is, unchecked; a native program must only
 * exist. If it fails, no program is left.
 *
 * @param pr    the program
 * @param name  the file's whole name, NUL-terminated
 */
void program_load(program_t *pr, const char *name) {
    program_clear(pr);
    uint32_t length = 0;
    while (name[length]) {
        length++;
    }
    add_file(pr, name, length);

    if (!is_native(name)) {
        load_text(pr);
    } else {
        uint64_t size;
        int64_t  r = text_size(pr, name, &size);
        if (r < 0) {
            program_clear(pr);
            basic_raise(pr->errors, basic_kernal_error(r), 0);
        }
        pr->native = true;
    }
    pr->loaded = true;
}

/**
 * The place of a file of the program, by name, either case.
 *
 * @param pr      the program
 * @param name    the name
 * @param length  its length
 * @return        its place in files, or -1 if it is not one of them
 */
static int find_file(const program_t *pr, const char *name, uint32_t length) {
    for (uint32_t i = 0; i < pr->file_count; i++) {
        const char *other = pr->files[i].name;
        uint32_t    n     = 0;
        while (n < length && other[n] && wildcard_upper(other[n]) == wildcard_upper(name[n])) {
            n++;
        }
        if (n == length && other[n] == '\0') {
            return (int)i;
        }
    }
    return -1;
}

/**
 * Whether a name is FreeBASIC's file.bi, in either case, in whatever
 * directory.
 *
 * @param name    the name
 * @param length  its length
 * @return        true if it is
 */
static bool is_file_bi(const char *name, uint32_t length) {
    const char *file_bi = "FILE.BI";
    for (uint32_t i = length; i > 0; i--) {
        if (name[i - 1] == '/') {
            name += i;
            length -= i;
            break;
        }
    }
    for (uint32_t i = 0; i < length; i++) {
        if (file_bi[i] == '\0' || wildcard_upper(name[i]) != file_bi[i]) {
            return false;
        }
    }
    return length == 7;
}

/**
 * Reads the text of a file an #INCLUDE names from one place, at the top of
 * the preprocessor's free room.
 *
 * @param pp     the preprocessor
 * @param pr     the program
 * @param index  the file's place, its name noted
 * @param path   where to read it from
 * @param line   the #INCLUDE's line
 * @return       0, or a KERNAL_ERR_* code (KERNAL_ERR_NOT_FOUND if it is not there)
 */
static int64_t include_from(preprocessor_t *pp, program_t *pr, uint32_t index, const char *path,
                            uint32_t line) {
    uint64_t size;
    int64_t  r = text_size(pr, path, &size);
    if (r == 0 && size > UINT32_MAX) {
        pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, line);
    }
    return r < 0 ? r : read_text(pr, index, path, pp_reserve(pp, size, line), size);
}

/**
 * Reads a file an #INCLUDE names from a device, which is selected for the
 * while and the one selected before after.
 *
 * @param pp      the preprocessor
 * @param pr      the program
 * @param index   the file's place, its name noted
 * @param path    the path to read
 * @param line    the #INCLUDE's line
 * @param device  the device; 0 for the one selected
 * @return        0, or a KERNAL_ERR_* code
 */
static int64_t include_on(preprocessor_t *pp, program_t *pr, uint32_t index, const char *path,
                          uint32_t line, int device) {
    int64_t selected = pr->io->drive_get(pr->io);
    bool    moved    = device > 0 && selected != device;
    if (moved && pr->io->drive_set(pr->io, device) < 0) {
        return KERNAL_ERR_NOT_FOUND;
    }

    int64_t r = include_from(pp, pr, index, path, line);
    if (moved && selected >= 0) {
        pr->io->drive_set(pr->io, (int)selected);
    }
    return r;
}

/**
 * Reads a file an #INCLUDE names from device 8's BASIC folder, where
 * FreeBASIC's headers are (file.bi, fbgfx.bi, ...), as fbc reads them
 * from its inc folder. The selected drive is selected again after.
 *
 * @param pp     the preprocessor
 * @param pr     the program
 * @param index  the file's place, its name noted
 * @param line   the #INCLUDE's line
 * @return       0, or a KERNAL_ERR_* code
 */
static int64_t include_header(preprocessor_t *pp, program_t *pr, uint32_t index, uint32_t line) {
    static char path[KERNAL_NAME_MAX + 1];
    const char *name = pr->files[index].name;
    uint32_t    n    = 0;
    for (const char *folder = INCLUDE_FOLDER; *folder; folder++) {
        path[n++] = *folder;
    }
    for (uint32_t i = 0; name[i] && n < KERNAL_NAME_MAX; i++) {
        path[n++] = name[i];
    }
    path[n] = '\0';

    /* On device 8, whichever drive the program is on. */
    return include_on(pp, pr, index, path, line, INCLUDE_DRIVE);
}

/**
 * Reads the text of a file an #INCLUDE names: where the name says, else,
 * for a name that does not start at the top ('/'), from the BASIC folder
 * on device 8 (include_header).
 *
 * @param pp     the preprocessor
 * @param pr     the program
 * @param index  the file's place, its name noted
 * @param line   the #INCLUDE's line
 */
static void include_text(preprocessor_t *pp, program_t *pr, uint32_t index, uint32_t line) {
    const char *name = pr->files[index].name;
    int64_t     r    = include_on(pp, pr, index, name, line, pr->device);
    if (r == KERNAL_ERR_NOT_FOUND && name[0] != '/') {
        r = include_header(pp, pr, index, line);
    }
    if (r < 0) {
        pp_raise(pp, basic_kernal_error(r), line);
    }
}

/**
 * Finds a file an #INCLUDE names, for the preprocessor: its text is read
 * once, however often it is named.
 *
 * @param pp      the preprocessor; its owner is the program
 * @param name    the file's name
 * @param length  its length
 * @param line    the #INCLUDE's line
 * @param source  gets the file
 */
static void include_file(preprocessor_t *pp, const char *name, uint32_t length, uint32_t line,
                         pp_source_t *source) {
    program_t *pr = pp->owner;
    if (length > KERNAL_NAME_MAX) {
        pp_raise(pp, BASIC_ERR_FILE_NOT_FOUND, line);
    }
    int index = find_file(pr, name, length);
    if (index < 0) {
        index = add_file(pr, name, length);
        if (index < 0) {
            pp_raise(pp, BASIC_ERR_TOO_MANY_FILES, line);
        }
        include_text(pp, pr, (uint32_t)index, line);
    }
    const program_file_t *f = &pr->files[index];
    *source =
        (pp_source_t){ f->text, f->length, (uint32_t)index, f->name, is_file_bi(name, length) };
}

/**
 * RUN's first step: preprocesses the program, the files it #INCLUDEs read
 * in their places, and parses the text that gives.
 *
 * @param pr     the program: loaded, and BASIC
 * @param arena  where the tree goes
 * @return       the program's statements
 */
ast_node_t *program_parse(program_t *pr, ast_arena_t *arena) {
    static preprocessor_t pp;
    static parser_t       p;
    pr->file_count = 1;
    pr->used       = pr->files[0].length;

    /* The text, after the program's own. */
    pp_init(&pp, pr->errors, pr->io, pr->area + pr->used, pr->room - pr->used);
    pp.include              = include_file;
    pp.owner                = pr;
    const program_file_t *f = &pr->files[0];
    pp_program(&pp, &(pp_source_t){ f->text, f->length, 0, f->name, false });

    parser_init(&p, pp.out, (uint32_t)pp.used, false, arena, pr->errors);
    return parser_parse_program(&p);
}

/**
 * The name of the file a line of the program is in.
 *
 * @param pr    the program
 * @param line  the line (BASIC_LINE)
 * @return      the file's name as given; "" if unknown
 */
const char *program_file_name(const program_t *pr, uint32_t line) {
    uint32_t index = BASIC_LINE_FILE(line);
    return index < pr->file_count ? pr->files[index].name : "";
}
