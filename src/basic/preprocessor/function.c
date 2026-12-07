/*
 * FreeBASIC's own macros with parameters (pp.h), as fbc 1.10.1 works them
 * out (symb-define.bas): __FB_QUOTE__, __FB_UNQUOTE__, __FB_EVAL__,
 * __FB_IIF__, __FB_JOIN__, the __FB_ARG_...__ ones and the
 * __FB_UNIQUEID...__ ones. Each is given its arguments with their macros
 * replaced, split at the commas only then (so a macro standing for "1, 2"
 * is two arguments), and writes what it stands for, which is read again
 * for macros. An argument that is empty counts as left out, as in fbc.
 *
 * __FB_QUERY_SYMBOL__ is not here: it asks about the program's variables
 * and types, which the preprocessor, reading the text before the program
 * is checked, does not know.
 */
#include "basic/preprocessor/pp.h"
#include "lib/lib.h"

typedef void (*function_run_t)(preprocessor_t *pp, const pp_text_t *args, uint32_t count);

/**
 * Raises ARGUMENT COUNT MISMATCH, as fbc says, if one of the first
 * arguments is left out or empty.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 * @param first  how many must be there
 */
static void need(preprocessor_t *pp, const pp_text_t *args, uint32_t count, uint32_t first) {
    for (uint32_t i = 0; i < first; i++) {
        if (i >= count || args[i].length == 0) {
            pp_raise(pp, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, pp->line);
        }
    }
}

/**
 * __FB_QUOTE__(arg): the argument as a string, $"arg", a quote in it
 * written twice; "" for an empty one.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_quote(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    (void)count;
    if (args[0].length == 0) {
        pp_put(pp, "\"\"", 2);
        return;
    }
    pp_put(pp, "$\"", 2);
    for (uint32_t i = 0; i < args[0].length; i++) {
        if (args[0].text[i] == '"') {
            pp_put_char(pp, '"');
        }
        pp_put_char(pp, args[0].text[i]);
    }
    pp_put_char(pp, '"');
}

/**
 * __FB_UNQUOTE__(arg): a string's text, "text" or $"text", a quote
 * written twice in it written once; anything else as it is.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_unquote(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    (void)count;
    const char *text = args[0].text;
    uint32_t    n    = args[0].length;
    uint32_t    skip = n >= 3 && text[0] == '$' && text[1] == '"' ? 2 : text[0] == '"' ? 1 : 0;
    if (skip == 0 || n < skip + 1 || text[n - 1] != '"') {
        pp_put(pp, text, n);
        return;
    }

    /* fbc turns every "" into ", between the first quote and the last. */
    for (uint32_t i = skip; i < n - 1; i++) {
        pp_put_char(pp, text[i]);
        i += text[i] == '"' && i + 1 < n - 1 && text[i + 1] == '"';
    }
}

/**
 * __FB_EVAL__(expr): the expression's value (pp_evaluate); nothing for
 * an empty one.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_eval(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    (void)count;
    if (args[0].length > 0) {
        pp_evaluate(pp, args[0].text, args[0].length);
    }
}

/**
 * __FB_IIF__(cond, a, b): a if the condition holds, else b.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_iif(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    need(pp, args, count, 3);
    const pp_text_t *pick =
        pp_evaluate_holds(pp, args[0].text, args[0].length) ? &args[1] : &args[2];
    pp_put(pp, pick->text, pick->length);
}

/**
 * __FB_JOIN__(a, b): the two, one right after the other.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_join(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    need(pp, args, count, 2);
    pp_put(pp, args[0].text, args[0].length);
    pp_put(pp, args[1].text, args[1].length);
}

/**
 * __FB_ARG_COUNT__(args...): how many arguments there are; "()" has none.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_arg_count(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    pp_put_number(pp, count == 1 && args[0].length == 0 ? 0 : count);
}

/**
 * Reads __FB_ARG_EXTRACT__'s place: worked out as __FB_EVAL__ does, it
 * must be a whole number written in decimal, 0 or more; else SYNTAX, as
 * fbc says.
 *
 * @param pp   the preprocessor
 * @param arg  the place's expression
 * @return     the place
 */
static uint64_t extract_place(preprocessor_t *pp, pp_text_t arg) {
    uint64_t from = pp->used;
    pp_evaluate(pp, arg.text, arg.length);
    uint32_t    n;
    const char *text  = pp_hold(pp, from, &n);
    uint64_t    place = 0;
    bool        good  = n > 0;
    for (uint32_t i = 0; i < n; i++) {
        good  = good && text[i] >= '0' && text[i] <= '9';
        place = place * 10 + (uint64_t)(text[i] - '0');
    }
    pp_release(pp, n);
    if (!good) {
        pp_raise(pp, BASIC_ERR_SYNTAX, pp->line);
    }
    return place;
}

/**
 * __FB_ARG_EXTRACT__(n, args...): the argument at place n among the rest,
 * counted from 0; nothing past the last.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_arg_extract(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    need(pp, args, count, 1);
    uint64_t place = extract_place(pp, args[0]);
    if (place < count - 1) {
        pp_put(pp, args[place + 1].text, args[place + 1].length);
    }
}

/**
 * The words of a text, split at the blanks, as fbc splits
 * __FB_ARG_LEFTOF__'s (hStr2Tok): the next one after a place.
 *
 * @param arg  the text
 * @param pos  the place; moved past the word
 * @return     the word; empty at the end
 */
static pp_text_t next_word(pp_text_t arg, uint32_t *pos) {
    while (*pos < arg.length && (arg.text[*pos] == ' ' || arg.text[*pos] == '\t')) {
        (*pos)++;
    }
    uint32_t start = *pos;
    while (*pos < arg.length && arg.text[*pos] != ' ' && arg.text[*pos] != '\t') {
        (*pos)++;
    }
    return (pp_text_t){ arg.text + start, *pos - start };
}

/**
 * __FB_ARG_LEFTOF__(arg, sep [, ret]) and __FB_ARG_RIGHTOF__: the words
 * of arg before or after the first that is sep (in either case), one
 * blank between them; ret if there are none.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 * @param right  true for the words after
 */
static void words_beside(preprocessor_t *pp, const pp_text_t *args, uint32_t count, bool right) {
    need(pp, args, count, 2);
    uint32_t pos = 0, sep = 0, written = 0;
    bool     found = false;
    for (pp_text_t w = next_word(args[0], &pos); w.length > 0 && !found;
         w           = next_word(args[0], &pos)) {
        found = pp_same(w.text, w.length, args[1].text, args[1].length);
        sep += !found;
    }

    /* The words on the chosen side of it, if it was found. */
    pos = 0;
    for (uint32_t i = 0; found; i++) {
        pp_text_t w = next_word(args[0], &pos);
        if (w.length == 0 || (!right && i == sep)) {
            break;
        }
        if (!right || i > sep) {
            if (written++ > 0) {
                pp_put_char(pp, ' ');
            }
            pp_put(pp, w.text, w.length);
        }
    }
    if (written == 0 && count > 2) {
        const pp_text_t *last = &args[count - 1];
        pp_put(pp, args[2].text, (uint32_t)(last->text + last->length - args[2].text));
    }
}

/**
 * __FB_ARG_LEFTOF__(arg, sep [, ret]).
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_arg_leftof(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    words_beside(pp, args, count, false);
}

/**
 * __FB_ARG_RIGHTOF__(arg, sep [, ret]).
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_arg_rightof(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    words_beside(pp, args, count, true);
}

/**
 * The newest unique name pushed under an id, which is told apart in its
 * case, as in fbc.
 *
 * @param pp  the preprocessor
 * @param id  the id
 * @return    its place among the names, or -1 if none is
 */
static int newest_unique(const preprocessor_t *pp, pp_text_t id) {
    for (uint32_t i = pp->unique_count; i > 0; i--) {
        const pp_unique_t *u = &pp->uniques[i - 1];
        if (u->length == id.length && memcmp(u->id, id.text, id.length) == 0) {
            return (int)(i - 1);
        }
    }
    return -1;
}

/**
 * __FB_UNIQUEID_PUSH__(id): makes a new name, one no other has, the
 * newest under the id; it stands for nothing.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_unique_push(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    need(pp, args, count, 1);
    if (pp->unique_count == PP_UNIQUES_MAX) {
        pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, pp->line);
    }

    /* The id is kept once, for all its names. */
    int         old = newest_unique(pp, args[0]);
    const char *id  = old >= 0 ? pp->uniques[old].id : NULL;
    if (!id) {
        if (args[0].length > PP_UNIQUE_TEXT - pp->unique_text_used) {
            pp_raise(pp, BASIC_ERR_OUT_OF_MEMORY, pp->line);
        }
        char *copy = pp->unique_text + pp->unique_text_used;
        memcpy(copy, args[0].text, args[0].length);
        pp->unique_text_used += args[0].length;
        id = copy;
    }
    pp->uniques[pp->unique_count++] =
        (pp_unique_t){ .id = id, .length = args[0].length, .number = pp->unique_next++ };
}

/**
 * __FB_UNIQUEID__(id): the newest name under the id, as fbc writes it,
 * Lt_ and its number in four hexadecimal digits; nothing if there is none.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_unique(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    need(pp, args, count, 1);
    int which = newest_unique(pp, args[0]);
    if (which < 0) {
        return;
    }
    static const char hex[] = "0123456789ABCDEF";
    uint32_t          n     = pp->uniques[which].number;
    char              name[16];
    uint32_t          length = 3, digits = 4;
    memcpy(name, "Lt_", 3);
    while (n >> (4 * digits)) {
        digits++;
    }
    while (digits > 0) {
        name[length++] = hex[(n >> (4 * --digits)) & 15];
    }
    pp_put(pp, name, length);
}

/**
 * __FB_UNIQUEID_POP__(id): forgets the newest name under the id; SYNTAX,
 * as fbc says, if there is none.
 *
 * @param pp     the preprocessor
 * @param args   the arguments
 * @param count  their count
 */
static void run_unique_pop(preprocessor_t *pp, const pp_text_t *args, uint32_t count) {
    need(pp, args, count, 1);
    int which = newest_unique(pp, args[0]);
    if (which < 0) {
        pp_raise(pp, BASIC_ERR_SYNTAX, pp->line);
    }
    pp->unique_count--;
    for (uint32_t i = (uint32_t)which; i < pp->unique_count; i++) {
        pp->uniques[i] = pp->uniques[i + 1];
    }
}

/* The macros: their parameters' count, and whether the last takes the
 * arguments left over. */
static const struct {
    const char    *name;
    uint32_t       params;
    bool           variadic;
    function_run_t run;
} functions[] = {
    { "__FB_UNIQUEID_PUSH__", 1, false, run_unique_push },
    { "__FB_UNIQUEID__",      1, false, run_unique      },
    { "__FB_UNIQUEID_POP__",  1, false, run_unique_pop  },
    { "__FB_ARG_COUNT__",     1, true,  run_arg_count   },
    { "__FB_ARG_EXTRACT__",   2, true,  run_arg_extract },
    { "__FB_ARG_LEFTOF__",    3, true,  run_arg_leftof  },
    { "__FB_ARG_RIGHTOF__",   3, true,  run_arg_rightof },
    { "__FB_JOIN__",          2, false, run_join        },
    { "__FB_QUOTE__",         1, false, run_quote       },
    { "__FB_UNQUOTE__",       1, false, run_unquote     },
    { "__FB_EVAL__",          1, false, run_eval        },
    { "__FB_IIF__",           3, false, run_iif         },
};

/**
 * Which of FreeBASIC's macros with parameters a name is.
 *
 * @param name    the name
 * @param length  its length
 * @return        its place among them, or -1
 */
int pp_function(const char *name, uint32_t length) {
    for (uint32_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (pp_word(name, length, functions[i].name)) {
            return (int)i;
        }
    }
    return -1;
}

/**
 * Writes what one of FreeBASIC's macros with parameters stands for. Too
 * few or too many arguments is ARGUMENT COUNT MISMATCH, as fbc says; a
 * last parameter that takes the rest may be left out.
 *
 * @param pp     the preprocessor
 * @param which  the macro (pp_function)
 * @param args   its arguments, their macros replaced
 * @param count  their count; "()" is one, empty
 */
void pp_call_function(preprocessor_t *pp, int which, const pp_text_t *args, uint32_t count) {
    uint32_t params = functions[which].params;
    bool     fits   = functions[which].variadic ? count + 1 >= params : count == params;
    if (!fits) {
        pp_raise(pp, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, pp->line);
    }
    functions[which].run(pp, args, count);
}
