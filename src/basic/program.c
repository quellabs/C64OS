/*
 * The program in memory (program.h).
 */
#include "basic/program.h"
#include "basic/parser.h"
#include "basic/rules/rules.h"
#include "lib/wildcard.h"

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
    pr->file_count = 0;
}

/**
 * Notes a file of the program by name.
 *
 * @param pr      the program
 * @param name    its name, NUL-terminated or as long as length
 * @param length  its length, at most KERNAL_NAME_MAX
 * @param line    the line naming it, for errors
 * @return        its place in files
 */
static uint32_t add_file(program_t *pr, const char *name, uint32_t length, uint32_t line) {
    if (pr->file_count == PROGRAM_FILES_MAX) {
        basic_raise(pr->errors, BASIC_ERR_TOO_MANY_FILES, line);
    }
    program_file_t *f = &pr->files[pr->file_count];
    for (uint32_t i = 0; i < length; i++) {
        f->name[i] = name[i];
    }
    f->name[length] = '\0';
    f->text         = NULL;
    f->length       = 0;
    return pr->file_count++;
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
 * Reads a file of the program's text into the text area.
 *
 * @param pr     the program
 * @param index  which of its files
 * @param line   the line naming it, for errors
 */
static void read_text(program_t *pr, uint32_t index, uint32_t line) {
    program_file_t    *f = &pr->files[index];
    kernal_file_info_t info;
    int64_t            r = pr->io->stat(pr->io, f->name, &info);
    if (r == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
        r = KERNAL_ERR_IS_DIRECTORY;
    }
    if (r < 0) {
        basic_raise(pr->errors, basic_kernal_error(r), line);
    }
    if (info.size > pr->room - pr->used || info.size > UINT32_MAX) {
        basic_raise(pr->errors, BASIC_ERR_OUT_OF_MEMORY, line);
    }

    /* The whole file, after the texts already read. */
    char   *text   = pr->area + pr->used;
    int64_t handle = pr->io->open(pr->io, f->name, KERNAL_MODE_READ);
    r              = handle < 0 ? handle : read_all(pr, handle, info.size, text);
    if (handle >= 0) {
        pr->io->close(pr->io, handle);
    }
    if (r < 0) {
        basic_raise(pr->errors, basic_kernal_error(r), line);
    }
    f->text   = text;
    f->length = (uint32_t)info.size;
    pr->used += info.size;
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
    add_file(pr, name, length, 0);

    if (!is_native(name)) {
        read_text(pr, 0, 0);
    } else {
        kernal_file_info_t info;
        int64_t            r = pr->io->stat(pr->io, name, &info);
        if (r == 0 && (info.attributes & KERNAL_ATTR_DIRECTORY)) {
            r = KERNAL_ERR_IS_DIRECTORY;
        }
        if (r < 0) {
            program_clear(pr);
            basic_raise(pr->errors, basic_kernal_error(r), 0);
        }
        pr->native = true;
    }
    pr->loaded = true;
}

/**
 * Parses one file of the program, its lines numbered for that file.
 *
 * @param pr     the program
 * @param index  which of its files
 * @param arena  where the tree goes
 * @return       its statements
 */
static ast_node_t *parse_file(program_t *pr, uint32_t index, ast_arena_t *arena) {
    static parser_t       p;
    const program_file_t *f = &pr->files[index];
    parser_init(&p, f->text, f->length, false, arena, pr->errors);
    lexer_init_at(&p.lx, f->text, f->length, BASIC_LINE(index, 1), pr->errors);
    lexer_mode(&p.lx, pr->file_bi ? LEXER_FILE_BI : 0);
    ast_node_t *statements = parser_parse(&p);

    /* Once a file includes file.bi, the files read after it know its
     * functions too. */
    pr->file_bi = pr->file_bi || (p.lx.mode & LEXER_FILE_BI);
    return statements;
}

/* FreeBASIC's file.bi, which is no file here: its constants, as it has
 * them; its functions are built in, keywords once it is included
 * (LEXER_FILE_BI). */
static const char file_bi_text[] = "CONST fbFileAttrMode = 1\n"
                                   "CONST fbFileAttrHandle = 2\n"
                                   "CONST fbFileAttrEncoding = 3\n"
                                   "CONST fbFileModeInput = 1\n"
                                   "CONST fbFileModeOutput = 2\n"
                                   "CONST fbFileModeRandom = 4\n"
                                   "CONST fbFileModeAppend = 8\n"
                                   "CONST fbFileModeBinary = 32\n"
                                   "CONST fbFileEncodASCII = 0\n"
                                   "CONST fbFileEncodUTF8 = 1\n"
                                   "CONST fbFileEncodUTF16 = 2\n"
                                   "CONST fbFileEncodUTF32 = 3\n";

/**
 * Whether a file is already part of the program, by name, either case.
 *
 * @param pr      the program
 * @param name    the name
 * @param length  its length
 * @return        true if it is
 */
static bool has_file(const program_t *pr, const char *name, uint32_t length) {
    for (uint32_t i = 0; i < pr->file_count; i++) {
        const char *other = pr->files[i].name;
        uint32_t    n     = 0;
        while (n < length && other[n] && wildcard_upper(other[n]) == wildcard_upper(name[n])) {
            n++;
        }
        if (n == length && other[n] == '\0') {
            return true;
        }
    }
    return false;
}

/**
 * The statements an #INCLUDE stands for: those of the file it names, read
 * and parsed; none if the file is part of the program already.
 *
 * @param pr       the program
 * @param include  the INCLUDE
 * @param arena    where the tree goes
 * @return         the statements, or NULL
 */
static ast_node_t *included(program_t *pr, const ast_node_t *include, ast_arena_t *arena) {
    if (include->length > KERNAL_NAME_MAX) {
        basic_raise(pr->errors, BASIC_ERR_FILE_NOT_FOUND, include->line);
    }
    if (has_file(pr, include->text, include->length)) {
        return NULL;
    }
    uint32_t index = add_file(pr, include->text, include->length, include->line);
    if (rule_is_file_bi(include)) {
        pr->files[index].text   = file_bi_text;
        pr->files[index].length = sizeof file_bi_text - 1;
    } else {
        read_text(pr, index, include->line);
    }
    return parse_file(pr, index, arena);
}

/**
 * RUN's first step: parses the program, each #INCLUDE at the top level of
 * a file replaced by the statements of the file it names (whose own
 * #INCLUDEs are replaced in turn).
 *
 * @param pr     the program: loaded, and BASIC
 * @param arena  where the tree goes
 * @return       the program's statements
 */
ast_node_t *program_parse(program_t *pr, ast_arena_t *arena) {
    pr->file_count   = 1;
    pr->file_bi      = false;
    pr->used         = pr->files[0].length;
    ast_node_t *tree = parse_file(pr, 0, arena);

    /* Splice each file in where it is named, and go on from its first
     * statement, so that its own #INCLUDEs are seen too. */
    ast_node_t **link = &tree;
    while (*link) {
        ast_node_t *node = *link;
        if (node->kind != AST_INCLUDE) {
            link = &node->next;
            continue;
        }
        ast_node_t *statements = included(pr, node, arena);
        ast_node_t *tail       = statements;
        while (tail && tail->next) {
            tail = tail->next;
        }
        if (tail) {
            tail->next = node->next;
            *link      = statements;
        } else {
            *link = node->next;
        }
    }
    return tree;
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
