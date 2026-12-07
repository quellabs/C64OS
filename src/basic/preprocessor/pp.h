/*
 * The preprocessor's parts, for each other (preprocessor.h): the files
 * and their lines (preprocessor.c), the directives (directive.c), the
 * macros (macro.c), replacing them (expand.c), #IF's expressions
 * (condition.c) and FreeBASIC's own macros (intrinsic.c), those with
 * parameters among them (function.c).
 */
#ifndef SIXTYFOUR_BASIC_PP_H
#define SIXTYFOUR_BASIC_PP_H

#include <stddef.h>
#include "basic/preprocessor/preprocessor.h"

#define PP_LEVELS_MAX   64 /* #IFs, one in another, in a file */
#define PP_INCLUDES_MAX 16 /* files, one in another */
#define PP_EXPAND_MAX   64 /* macros being replaced, one in another */
#define PP_ARGS_MAX     64 /* a macro's arguments */

/* One #IF, #IFDEF or #IFNDEF: where it stands. */
typedef struct {
    bool active;    /* its lines are read */
    bool taken;     /* one of its parts was, or the #IF it is in is left out */
    bool else_seen; /* #ELSE came */
} pp_level_t;

/* A file being read. */
typedef struct {
    const pp_source_t *source;
    uint32_t           pos;  /* the next character */
    uint32_t           mark; /* a line mark to write before the next line; 0: none */
    pp_level_t         levels[PP_LEVELS_MAX];
    uint32_t           depth;
} pp_file_t;

/* A piece of text. */
typedef struct {
    const char *text;
    uint32_t    length;
} pp_text_t;

/* preprocessor.c */
void  pp_run_file(preprocessor_t *pp, const pp_source_t *source);
void  pp_put(preprocessor_t *pp, const char *text, uint32_t length);
void  pp_put_char(preprocessor_t *pp, char c);
void  pp_put_number(preprocessor_t *pp, int64_t n);
char *pp_hold(preprocessor_t *pp, uint64_t from, uint32_t *length);
void  pp_release(preprocessor_t *pp, uint32_t length);
bool  pp_active(const pp_file_t *f);

/* text.c */
bool     pp_name_start(const char *text, uint32_t pos, uint32_t end);
bool     pp_name_char(char c);
char     pp_upper(char c);
uint32_t pp_name_end(const char *text, uint32_t pos, uint32_t end);
uint32_t pp_skip_blanks(const char *text, uint32_t pos, uint32_t end, uint32_t *lines);
bool     pp_escaped(const char *text, uint32_t pos);
uint32_t pp_skip_string(const char *text, uint32_t pos, uint32_t end);
uint32_t pp_continuation(const char *text, uint32_t pos, uint32_t end);
bool     pp_same(const char *a, uint32_t a_length, const char *b, uint32_t b_length);
bool     pp_word(const char *text, uint32_t length, const char *word);

/* directive.c */
void pp_directive(preprocessor_t *pp, pp_file_t *f);

/* macro.c */
pp_macro_t *pp_find(preprocessor_t *pp, const char *name, uint32_t length);
bool        pp_defined(preprocessor_t *pp, const char *name, uint32_t length);
void        pp_define(preprocessor_t *pp, const pp_macro_t *macro, uint32_t line);
void        pp_undefine(preprocessor_t *pp, const char *name, uint32_t length);
bool        pp_keyword(const preprocessor_t *pp, const char *name, uint32_t length);
bool        pp_main_variable(const char *name, uint32_t length);

/* expand.c */
uint32_t pp_line(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end);
uint32_t pp_skip_line(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end);
void     pp_expand(preprocessor_t *pp, const char *text, uint32_t length, bool condition);

/* condition.c */
bool pp_condition(preprocessor_t *pp, const char *text, uint32_t length, uint32_t line);
void pp_evaluate(preprocessor_t *pp, const char *text, uint32_t length);
bool pp_evaluate_holds(preprocessor_t *pp, const char *text, uint32_t length);

/* intrinsic.c */
int  pp_intrinsic(const preprocessor_t *pp, const char *name, uint32_t length);
int  pp_intrinsic_function(int which);
void pp_define_builtins(preprocessor_t *pp);
bool pp_put_intrinsic(preprocessor_t *pp, int which);

/* function.c */
int  pp_function(const char *name, uint32_t length);
void pp_call_function(preprocessor_t *pp, int which, const pp_text_t *args, uint32_t count);

#endif
