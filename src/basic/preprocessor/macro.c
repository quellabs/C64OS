/*
 * The macros (pp.h): found by name, in either case, through a small hash;
 * defined by #DEFINE and #MACRO, taken away by #UNDEF (fbc's
 * symb-define.bas).
 */
#include "basic/preprocessor/pp.h"
#include "basic/token.h"

/**
 * A name's hash: its length, first and last characters.
 *
 * @param name    the name
 * @param length  its length, at least 1
 * @return        its bucket
 */
static uint32_t hash(const char *name, uint32_t length) {
    return (pp_upper(name[0]) * 31u + pp_upper(name[length - 1]) + length) % 64;
}

/**
 * Finds a macro by name.
 *
 * @param pp      the preprocessor
 * @param name    the name
 * @param length  its length
 * @return        the macro, or NULL if none is defined
 */
pp_macro_t *pp_find(preprocessor_t *pp, const char *name, uint32_t length) {
    for (uint32_t i = pp->buckets[hash(name, length)]; i != 0; i = pp->macros[i - 1].next) {
        pp_macro_t *m = &pp->macros[i - 1];
        if (pp_same(m->name, m->length, name, length)) {
            return m;
        }
    }
    return NULL;
}

/**
 * Whether a name is one of FreeBASIC's keywords, as fbc sees it in a
 * program: SIXTYFOUR OS's commands are not, file.bi's functions are once
 * it is included.
 *
 * @param pp      the preprocessor
 * @param name    the name
 * @param length  its length
 * @return        true if it is
 */
bool pp_keyword(const preprocessor_t *pp, const char *name, uint32_t length) {
    token_type_t type = token_keyword(name, length);
    if (type == TOK_IDENTIFIER || token_command_only(type) || token_member_only(type)
        || token_macro(type) || token_declared_only(type)) {
        return false; /* datetime.bi's and string.bi's are names until their DECLARE */
    }
    return !token_file_bi(type) || pp->file_bi;
}

/**
 * Whether a name is one of the variables of fbc's main procedure, which
 * every program has: __FB_ARGC__ and __FB_ARGV__ (fb-main.bas).
 *
 * @param name    the name
 * @param length  its length
 * @return        true if it is
 */
bool pp_main_variable(const char *name, uint32_t length) {
    return pp_word(name, length, "__FB_ARGC__") || pp_word(name, length, "__FB_ARGV__");
}

/**
 * Whether a name is defined, for #IFDEF and defined(): a macro, one of
 * FreeBASIC's own, a keyword, or one of the main procedure's variables,
 * as fbc finds it among its symbols.
 *
 * @param pp      the preprocessor
 * @param name    the name
 * @param length  its length
 * @return        true if it is
 */
bool pp_defined(preprocessor_t *pp, const char *name, uint32_t length) {
    return pp_find(pp, name, length) || pp_intrinsic(pp, name, length) >= 0
           || pp_keyword(pp, name, length) || pp_main_variable(name, length);
}

/**
 * Whether two texts are the same but for their blanks, which count as one
 * between words and not at the ends, as a macro defined again must be.
 *
 * @param a         one
 * @param a_length  its length
 * @param b         the other
 * @param b_length  its length
 * @return          true if they are
 */
static bool same_text(const char *a, uint32_t a_length, const char *b, uint32_t b_length) {
    uint32_t i = pp_skip_blanks(a, 0, a_length, NULL), j = pp_skip_blanks(b, 0, b_length, NULL);
    while (i < a_length && j < b_length) {
        uint32_t next_i = pp_skip_blanks(a, i, a_length, NULL);
        uint32_t next_j = pp_skip_blanks(b, j, b_length, NULL);
        if ((next_i != i) != (next_j != j)) {
            return false;
        }
        if (next_i != i) {
            i = next_i;
            j = next_j;
            continue;
        }
        if (a[i++] != b[j++]) {
            return false;
        }
    }
    return pp_skip_blanks(a, i, a_length, NULL) == a_length
           && pp_skip_blanks(b, j, b_length, NULL) == b_length;
}

/**
 * Whether a macro defined again is the same as before: its parameters and
 * its text.
 *
 * @param old  the macro defined before
 * @param m    the new one
 * @return     true if it is
 */
static bool same_macro(const pp_macro_t *old, const pp_macro_t *m) {
    if ((old->params == NULL) != (m->params == NULL) || old->lines != m->lines) {
        return false;
    }
    if (m->params && !same_text(old->params, old->params_length, m->params, m->params_length)) {
        return false;
    }
    return same_text(old->body, old->body_length, m->body, m->body_length);
}

/**
 * Defines a macro. A keyword, one of FreeBASIC's own macros or of the
 * main procedure's variables (pp_main_variable) may not be its name, and a macro defined again must be the same as before (one of
 * FreeBASIC's, never): else DUPLICATED DEFINITION, as fbc says.
 *
 * @param pp     the preprocessor
 * @param macro  the macro
 * @param line   the line defining it
 */
void pp_define(preprocessor_t *pp, const pp_macro_t *macro, uint32_t line) {
    if (pp_keyword(pp, macro->name, macro->length) || pp_main_variable(macro->name, macro->length)
        || pp_intrinsic(pp, macro->name, macro->length) >= 0) {
        pp_raise(pp, BASIC_ERR_DUPLICATED_DEFINITION, line);
    }
    const pp_macro_t *old = pp_find(pp, macro->name, macro->length);
    if (old) {
        if (old->builtin || !same_macro(old, macro)) {
            pp_raise(pp, BASIC_ERR_DUPLICATED_DEFINITION, line);
        }
        return;
    }
    if (pp->macro_count == PP_MACROS_MAX) {
        pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, line);
    }

    /* Added first in its bucket. */
    uint32_t    bucket  = hash(macro->name, macro->length);
    pp_macro_t *m       = &pp->macros[pp->macro_count++];
    *m                  = *macro;
    m->active           = false;
    m->next             = pp->buckets[bucket];
    pp->buckets[bucket] = pp->macro_count;
}

/**
 * Takes a macro away (#UNDEF): it is left in the table, nameless. One of
 * FreeBASIC's own macros may be taken away too; any other name is passed
 * over.
 *
 * @param pp      the preprocessor
 * @param name    the name
 * @param length  its length
 */
void pp_undefine(preprocessor_t *pp, const char *name, uint32_t length) {
    pp_macro_t *m = pp_find(pp, name, length);
    if (m) {
        m->length = 0;
        return;
    }
    int which = pp_intrinsic(pp, name, length);
    if (which >= 0) {
        pp->undefined |= 1ull << which;
    }
}
