/*
 * BASIC's preprocessor (docs/basic.md, "The preprocessor"): FreeBASIC's
 * #DEFINE, #MACRO, #IF and the other lines that start with "#", worked
 * out before a program is parsed, as fbc's lexer does (pp.bas).
 *
 * It reads a program's file and writes one text for the parser: the
 * lines that are not left out by an #IF, with every macro replaced by
 * what it stands for, and the text of every file #INCLUDE names in its
 * place. A directive's line is left empty, so every line keeps its number;
 * a mark (PP_MARK) gives the number of the line after it where that is
 * not the one before plus one: at the start of a file, after a file it
 * included, after #LINE. The lines of a #MACRO are one line of the text,
 * cut by PP_NEWLINE, which ends a statement as a line end does.
 *
 * A macro's name, parameters and text stay in the file it was defined in,
 * which stays where it was read for as long as the program is
 * preprocessed. What macros stand for is put together at the top of the
 * free room, above the text being written, and read from there.
 *
 * An error is raised as the parser raises one, at the place in the text
 * where the preprocessor got to (basic_error_t's position), so that what
 * is wrong before it is reported first, as in fbc: checked again, the
 * preprocessor stops there.
 */
#ifndef SIXTYFOUR_BASIC_PREPROCESSOR_H
#define SIXTYFOUR_BASIC_PREPROCESSOR_H

#include <stdbool.h>
#include <stdint.h>
#include "basic/errors.h"
#include "basic/interpreter/io.h"

#define PP_NEWLINE     '\x1E' /* a line end inside one line: between a #MACRO's lines */
#define PP_MARK        '\x1F' /* "L", a line number and ";"; "B" for file.bi; "M" (lexer.c) */
#define PP_MACROS_MAX  2048   /* macros defined at one time, and since */
#define PP_FILES_MAX   32     /* files, as the program keeps them */
#define PP_UNIQUES_MAX 256    /* names __FB_UNIQUEID_PUSH__ made, not popped */
#define PP_UNIQUE_TEXT 4096   /* their ids' text */

/* A macro: #DEFINE name[(parameters)] text, or #MACRO's lines. */
typedef struct {
    const char *name;
    uint32_t    length; /* 0: taken away by #UNDEF */
    const char *params; /* the parameters, between the parentheses; NULL: none */
    uint32_t    params_length;
    const char *body;
    uint32_t    body_length;
    bool        lines;       /* a #MACRO's: its text is lines */
    bool        builtin;     /* one of FreeBASIC's: never defined again */
    bool        unsupported; /* one of FreeBASIC's a 64-bit fbc does not let be used */
    bool        active;      /* being replaced: its name in its text is RECURSIVE DEFINE */
    uint32_t    next;        /* the next of its hash, plus one; 0: none */
} pp_macro_t;

/* A file to preprocess. */
typedef struct {
    const char *text;
    uint32_t    length;
    uint32_t    index;   /* its number among the program's files (BASIC_LINE) */
    const char *name;    /* for __FILE__ */
    bool        file_bi; /* FreeBASIC's file.bi, built in */
} pp_source_t;

/* A name __FB_UNIQUEID_PUSH__ made. */
typedef struct {
    const char *id; /* the id it is under */
    uint32_t    length;
    uint32_t    number; /* the name is Lt_ and this number */
} pp_unique_t;

typedef struct preprocessor preprocessor_t;

/* Finds the file an #INCLUDE names, reads it (pp_reserve) and fills in
 * source; raises the error if it cannot. */
typedef void (*pp_include_t)(preprocessor_t *pp, const char *name, uint32_t length, uint32_t line,
                             pp_source_t *source);

struct preprocessor {
    basic_error_t *errors;
    basic_io_t    *io;    /* #PRINT's output and the clock; NULL: none */
    char          *out;   /* the text written */
    uint64_t       used;  /* its length */
    uint64_t       limit; /* the free room ends here: above it, what is put together */
    pp_include_t   include;
    void          *owner; /* for include */

    pp_macro_t macros[PP_MACROS_MAX];
    uint32_t   macro_count;
    uint32_t   buckets[64]; /* the first macro of each hash, plus one */
    uint64_t   undefined;   /* the intrinsic macros #UNDEF took away, a bit each */

    pp_unique_t uniques[PP_UNIQUES_MAX]; /* oldest first */
    uint32_t    unique_count;
    uint32_t    unique_next; /* the next name's number */
    char        unique_text[PP_UNIQUE_TEXT];
    uint32_t    unique_text_used;

    uint8_t            included[PP_FILES_MAX]; /* how often each file was */
    bool               once[PP_FILES_MAX];     /* #PRAGMA ONCE in it */
    bool               file_bi;                /* file.bi was included */
    uint32_t           depth;                  /* files being read, one in another */
    const pp_source_t *source;                 /* the file being read */
    uint32_t           line;                   /* the line being read (BASIC_LINE) */
    uint32_t           expanding;              /* macros being replaced, one in another */
    uint32_t           unmarked;         /* above 0: a macro's name left as it is gets no mark */
    uint64_t           pending_start;    /* a macro's name left as it is, with its mark */
    uint64_t           pending_end;      /* ... ends here in the text written; 0: none */
    bool               pending_open;     /* ... is a call whose "(" is not closed (go_on_open) */
    pp_macro_t        *pending_macro;    /* its macro, or NULL for one of FreeBASIC's */
    int                pending_function; /* which of FreeBASIC's (pp_function) */
    basic_jump_t       stop;             /* where it stops when checked again */
};

extern const char     pp_file_bi_text[];
extern const uint32_t pp_file_bi_length;

void  pp_init(preprocessor_t *pp, basic_error_t *errors, basic_io_t *io, char *out, uint64_t room);
void  pp_program(preprocessor_t *pp, const pp_source_t *source);
char *pp_reserve(preprocessor_t *pp, uint64_t size, uint32_t line);
__attribute__((noreturn)) void pp_raise(preprocessor_t *pp, basic_error_code_t code, uint32_t line);

#endif
