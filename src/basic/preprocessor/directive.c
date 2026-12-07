/*
 * The directives (pp.h): a line that starts with "#" and a word, read to
 * its end, line continuations and all; a comment ends it (fbc's pp.bas,
 * pp-cond.bas, pp-define.bas and pp-pragma.bas). In lines an #IF leaves
 * out, only #IF and the directives that end one count; any other is
 * passed over.
 */
#include "basic/preprocessor/pp.h"

/* A directive's line. */
typedef struct {
    const char *text;  /* the file's text */
    uint32_t    start; /* after its word */
    uint32_t    end;   /* where what follows its word ends: a comment or the line end */
    uint32_t    line;
} directive_t;

/* FreeBASIC's file.bi, which is no file here: its constants, as it has
 * them; its functions are built in, keywords once it is included. */
const char     pp_file_bi_text[] = "CONST fbFileAttrMode = 1\n"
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
const uint32_t pp_file_bi_length = sizeof pp_file_bi_text - 1;

/**
 * Finds where a directive's line ends: at a comment (outside strings) or
 * the line end, line continuations taken.
 *
 * @param text   the file's text
 * @param pos    after the directive's word
 * @param end    where the text ends
 * @param stop   gets where what follows its word ends
 * @param lines  counts the line ends taken, the last one too
 * @return       the place after the line end
 */
static uint32_t logical_line(const char *text, uint32_t pos, uint32_t end, uint32_t *stop,
                             uint32_t *lines) {
    *stop = 0;
    while (pos < end && text[pos] != '\n') {
        uint32_t after = pp_continuation(text, pos, end);
        if (pp_name_start(text, pos, end)) {
            pos = pp_name_end(text, pos, end); /* a "_" at its end is part of it */
        } else if (after != pos) {
            (*lines)++;
            pos = after;
        } else if (text[pos] == '"') {
            pos = pp_skip_string(text, pos, end);
        } else if (text[pos] == '\'') {
            *stop = pos;
            while (pos < end && text[pos] != '\n') {
                pos++;
            }
        } else {
            pos++;
        }
    }
    *stop = *stop ? *stop : pos;
    if (pos < end) {
        (*lines)++;
        pos++;
    }
    return pos;
}

/**
 * Where a directive's text starts and ends, without the blanks around it.
 *
 * @param d     the directive
 * @param from  gets its start
 * @return      its end
 */
static uint32_t trimmed(const directive_t *d, uint32_t *from) {
    uint32_t end = d->end;
    *from        = pp_skip_blanks(d->text, d->start, end, NULL);
    while (end > *from
           && (d->text[end - 1] == ' ' || d->text[end - 1] == '\t' || d->text[end - 1] == '\r')) {
        end--;
    }
    return end;
}

/**
 * Reads the name after a directive's word, a type suffix after it passed
 * over; none there is EXPECTED IDENTIFIER, as fbc says.
 *
 * @param pp   the preprocessor
 * @param d    the directive
 * @param pos  where to look, at blanks maybe; gets the place after it
 * @return     the name
 */
static pp_text_t read_name(preprocessor_t *pp, const directive_t *d, uint32_t *pos) {
    uint32_t at = pp_skip_blanks(d->text, *pos, d->end, NULL);
    if (at >= d->end || !pp_name_start(d->text, at, d->end)) {
        pp_raise(pp, BASIC_ERR_EXPECTED_IDENTIFIER, d->line);
    }
    uint32_t stop = pp_name_end(d->text, at, d->end);
    *pos          = stop;
    if (stop < d->end) {
        char c = d->text[stop];
        *pos += c == '%' || c == '&' || c == '!' || c == '#' || c == '$';
    }
    return (pp_text_t){ d->text + at, stop - at };
}

/**
 * Starts an #IF, #IFDEF or #IFNDEF: its lines are read if it holds and
 * the #IF it is in, if any, is read.
 *
 * @param pp     the preprocessor
 * @param f      the file
 * @param holds  whether its condition holds (not asked if left out)
 * @param line   its line
 */
static void push(preprocessor_t *pp, pp_file_t *f, bool holds, uint32_t line) {
    if (f->depth == PP_LEVELS_MAX) {
        pp_raise(pp, BASIC_ERR_RECURSION_TOO_DEEP, line);
    }
    bool outer            = pp_active(f);
    f->levels[f->depth++] = (pp_level_t){ outer && holds, !outer || holds, false };
}

/**
 * #IF expression: its lines are read if the expression holds.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_if(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    bool holds = false;
    if (pp_active(f)) {
        holds = pp_condition(pp, d->text + d->start, d->end - d->start, d->line);
    }
    push(pp, f, holds, d->line);
}

/**
 * #IFDEF name and #IFNDEF name: whether a macro, a keyword or one of
 * FreeBASIC's own macros is so named.
 *
 * @param pp       the preprocessor
 * @param f        the file
 * @param d        the directive
 * @param defined  true for #IFDEF
 */
static void run_ifdef(preprocessor_t *pp, pp_file_t *f, const directive_t *d, bool defined) {
    bool holds = false;
    if (pp_active(f)) {
        uint32_t  pos  = d->start;
        pp_text_t name = read_name(pp, d, &pos);
        if (pp_skip_blanks(d->text, pos, d->end, NULL) < d->end) {
            pp_raise(pp, BASIC_ERR_EXPECTED_END_OF_LINE, d->line);
        }
        holds = pp_defined(pp, name.text, name.length) == defined;
    }
    push(pp, f, holds, d->line);
}

/**
 * The #IF an #ELSEIF, #ELSE or #ENDIF belongs to: none is ILLEGAL OUTSIDE
 * A COMPOUND STATEMENT, and none comes after #ELSE (SYNTAX), as fbc says.
 *
 * @param pp     the preprocessor
 * @param f      the file
 * @param d      the directive
 * @param after  true for #ELSEIF and #ELSE, which may not follow #ELSE
 * @return       the #IF
 */
static pp_level_t *level(preprocessor_t *pp, pp_file_t *f, const directive_t *d, bool after) {
    if (f->depth == 0) {
        pp_raise(pp, BASIC_ERR_ILLEGAL_OUTSIDE_COMPOUND, d->line);
    }
    pp_level_t *l = &f->levels[f->depth - 1];
    if (after && l->else_seen) {
        pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
    }
    return l;
}

/**
 * #ELSEIF expression: its lines are read if no part before was and the
 * expression holds.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_elseif(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    pp_level_t *l = level(pp, f, d, true);
    l->active     = false;
    if (!l->taken) {
        l->active = pp_condition(pp, d->text + d->start, d->end - d->start, d->line);
        l->taken  = l->active;
    }
}

/**
 * #ELSE: its lines are read if no part before was.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_else(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    pp_level_t *l = level(pp, f, d, true);
    l->active     = !l->taken;
    l->taken      = true;
    l->else_seen  = true;
}

/**
 * #ENDIF: ends the #IF.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_endif(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    level(pp, f, d, false);
    f->depth--;
}

/**
 * Checks a macro's parameters, as fbc reads them: names split by commas,
 * the last maybe ending in "..."; a name missing is EXPECTED IDENTIFIER,
 * anything else after one EXPECTED ')'.
 *
 * @param pp    the preprocessor
 * @param d     the directive
 * @param pos   the place after the "("
 * @return      the place of the ")"
 */
static uint32_t check_params(preprocessor_t *pp, const directive_t *d, uint32_t pos) {
    const char *t  = d->text;
    uint32_t    at = pp_skip_blanks(t, pos, d->end, NULL);
    if (at < d->end && t[at] == ')') {
        return at;
    }
    for (;;) {
        read_name(pp, d, &at);
        at = pp_skip_blanks(t, at, d->end, NULL);
        if (at + 2 < d->end && t[at] == '.' && t[at + 1] == '.' && t[at + 2] == '.') {
            at = pp_skip_blanks(t, at + 3, d->end, NULL);
            break;
        }
        if (at >= d->end || t[at] != ',') {
            break;
        }
        at++;
    }
    if (at >= d->end || t[at] != ')') {
        pp_raise(pp, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, d->line);
    }
    return at;
}

/**
 * Reads a macro's name and parameters: "(" right after the name starts
 * them; a blank before it makes it part of the text.
 *
 * @param pp  the preprocessor
 * @param d   the directive
 * @param m   gets the name and parameters
 * @return    the place after them
 */
static uint32_t macro_head(preprocessor_t *pp, const directive_t *d, pp_macro_t *m) {
    uint32_t  pos  = d->start;
    pp_text_t name = read_name(pp, d, &pos);
    *m             = (pp_macro_t){ .name = name.text, .length = name.length };
    if (pos < d->end && d->text[pos] == '(') {
        uint32_t close   = check_params(pp, d, pos + 1);
        m->params        = d->text + pos + 1;
        m->params_length = close - pos - 1;
        pos              = close + 1;
    }
    return pos;
}

/**
 * #DEFINE name[(parameters)] text.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_define(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    pp_macro_t  m;
    directive_t body = *d;
    body.start       = macro_head(pp, d, &m);
    uint32_t from, to = trimmed(&body, &from);
    m.body        = d->text + from;
    m.body_length = to - from;
    pp_define(pp, &m, d->line);
}

/**
 * #UNDEF name.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_undef(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    uint32_t  pos  = d->start;
    pp_text_t name = read_name(pp, d, &pos);
    pp_undefine(pp, name.text, name.length);
}

/**
 * Whether a line of a #MACRO is its #ENDMACRO.
 *
 * @param text  the file's text
 * @param pos   the line's start
 * @param end   where the text ends
 * @return      true if it is
 */
static bool at_endmacro(const char *text, uint32_t pos, uint32_t end) {
    pos = pp_skip_blanks(text, pos, end, NULL);
    if (pos >= end || text[pos] != '#') {
        return false;
    }
    pos           = pp_skip_blanks(text, pos + 1, end, NULL);
    uint32_t stop = pos < end && pp_name_start(text, pos, end) ? pp_name_end(text, pos, end) : pos;
    return pp_word(text + pos, stop - pos, "ENDMACRO");
}

/**
 * #MACRO name[(parameters)], its lines, and #ENDMACRO: a macro whose text
 * is lines. None is EXPECTED 'ENDMACRO', at the file's end, as fbc says.
 *
 * @param pp  the preprocessor
 * @param f   the file, after the #MACRO line
 * @param d   the directive
 */
static void run_macro(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    pp_macro_t m;
    macro_head(pp, d, &m);
    m.lines = true;
    m.body  = f->source->text + f->pos;

    /* The lines up to #ENDMACRO, each left empty. */
    const char *text = f->source->text;
    uint32_t    end  = f->source->length;
    while (f->pos < end && !at_endmacro(text, f->pos, end)) {
        while (f->pos < end && text[f->pos] != '\n') {
            f->pos++;
        }
        if (f->pos < end) {
            f->pos++;
            pp_put_char(pp, '\n');
            pp->line++;
        }
    }
    if (f->pos >= end) {
        pp_raise(pp, BASIC_ERR_EXPECTED_ENDMACRO, pp->line);
    }
    m.body_length = (uint32_t)(text + f->pos - m.body);
    pp_define(pp, &m, d->line);

    /* The #ENDMACRO line. */
    f->pos = pp_skip_line(pp, text, f->pos, end);
}

/**
 * #ENDMACRO without #MACRO: SYNTAX, as fbc says.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_endmacro(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
}

/**
 * Reads a string in quotes, the rest of a directive: a file's name. A "$"
 * or "!" may stand before it; fbc takes the name as written either way,
 * backslashes and all (pp.bas, ppInclude).
 *
 * @param pp   the preprocessor
 * @param d    the directive
 * @param pos  where it starts, at blanks maybe
 * @return     what is between the quotes; SYNTAX if no string is there
 */
static pp_text_t read_string(preprocessor_t *pp, const directive_t *d, uint32_t pos) {
    uint32_t at = pp_skip_blanks(d->text, pos, d->end, NULL);
    if (at + 1 < d->end && (d->text[at] == '$' || d->text[at] == '!') && d->text[at + 1] == '"') {
        at++;
    }
    if (at >= d->end || d->text[at] != '"') {
        pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
    }
    uint32_t stop = pp_skip_string(d->text, at, d->end);
    if (d->text[stop - 1] != '"' || stop - at < 2) {
        pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
    }
    return (pp_text_t){ d->text + at + 1, stop - at - 2 };
}

/**
 * #INCLUDE [ONCE] "name": the file's text in its place, read now; with
 * ONCE, or after #PRAGMA ONCE in it, not if it was read before. The line
 * after the directive is marked with its number again.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_include(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    uint32_t pos = pp_skip_blanks(d->text, d->start, d->end, NULL), stop = pos;
    if (pos < d->end && pp_name_start(d->text, pos, d->end)) {
        stop = pp_name_end(d->text, pos, d->end);
        if (!pp_word(d->text + pos, stop - pos, "ONCE")) {
            pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
        }
    }
    bool        once = stop != pos;
    pp_text_t   name = read_string(pp, d, stop);
    pp_source_t source;
    if (pp->include) {
        pp->include(pp, name.text, name.length, d->line, &source);
    } else if (pp_word(name.text, name.length, "FILE.BI")) {
        source = (pp_source_t){ pp_file_bi_text, pp_file_bi_length, 1, "file.bi", true };
    } else {
        pp_raise(pp, BASIC_ERR_FILE_NOT_FOUND, d->line); /* a text alone includes no files */
    }
    if ((once && pp->included[source.index]) || pp->once[source.index]) {
        return;
    }
    pp_run_file(pp, &source);
    f->mark = pp->line;
}

/**
 * #PRINT text: shows the text while the program is checked, as fbc shows
 * it while compiling; not again when it is checked again.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_print(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    uint32_t from, to = trimmed(d, &from);
    if (pp->io && !pp->errors->halt) {
        pp->io->write(pp->io, d->text + from, to - from);
        pp->io->write(pp->io, "\n", 1);
    }
}

/**
 * #ERROR text: an error whose message is the text.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_error(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    uint32_t from, to = trimmed(d, &from);
    pp->errors->text        = d->text + from;
    pp->errors->text_length = to - from;
    pp_raise(pp, BASIC_ERR_USER_ERROR, d->line);
}

/**
 * #ASSERT expression: #ASSERT CONDITION FAILED if it does not hold.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_assert(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    if (!pp_condition(pp, d->text + d->start, d->end - d->start, d->line)) {
        pp_raise(pp, BASIC_ERR_ASSERT_FAILED, d->line);
    }
}

/**
 * #PRAGMA: ONCE reads the file only once; fbc's others, which change
 * nothing here, are passed over; any other word is SYNTAX, as fbc says.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_pragma(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    uint32_t  pos  = d->start;
    pp_text_t word = read_name(pp, d, &pos);
    if (pp_word(word.text, word.length, "ONCE")) {
        pp->once[f->source->index] = true;
        return;
    }
    static const char *const others[] = { "MSBITFIELDS", "CONSTNESS", "RESERVE", "PUSH", "POP" };
    for (uint32_t i = 0; i < sizeof others / sizeof others[0]; i++) {
        if (pp_word(word.text, word.length, others[i])) {
            return;
        }
    }
    pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
}

/**
 * #LANG "fb": FreeBASIC's own dialect, the only one here; any other is
 * SYNTAX.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_lang(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)f;
    pp_text_t name = read_string(pp, d, d->start);
    if (!pp_word(name.text, name.length, "FB")) {
        pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
    }
}

/**
 * #LINE n: the line after it is n + 1, as fbc numbers it; a file name
 * after the number changes nothing here.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_line(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    uint32_t pos = pp_skip_blanks(d->text, d->start, d->end, NULL), n = 0;
    if (pos >= d->end || d->text[pos] < '0' || d->text[pos] > '9') {
        pp_raise(pp, BASIC_ERR_SYNTAX, d->line);
    }
    while (pos < d->end && d->text[pos] >= '0' && d->text[pos] <= '9' && n < 1000000) {
        n = n * 10 + (uint32_t)(d->text[pos++] - '0');
    }
    pp->line = BASIC_LINE(f->source->index, n + 1);
    f->mark  = pp->line;
}

/**
 * #INCLIB, #LIBPATH and #CMDLINE, which change nothing here: passed over.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_nothing(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    (void)pp;
    (void)f;
    (void)d;
}

/**
 * Runs #IFDEF.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_ifdef_on(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    run_ifdef(pp, f, d, true);
}

/**
 * Runs #IFNDEF.
 *
 * @param pp  the preprocessor
 * @param f   the file
 * @param d   the directive
 */
static void run_ifndef(preprocessor_t *pp, pp_file_t *f, const directive_t *d) {
    run_ifdef(pp, f, d, false);
}

static const struct {
    const char *word;
    void        (*run)(preprocessor_t *pp, pp_file_t *f, const directive_t *d);
    bool        always; /* also in lines an #IF leaves out */
} directives[] = {
    { "IF",       run_if,       true  },
    { "IFDEF",    run_ifdef_on, true  },
    { "IFNDEF",   run_ifndef,   true  },
    { "ELSEIF",   run_elseif,   true  },
    { "ELSE",     run_else,     true  },
    { "ENDIF",    run_endif,    true  },
    { "DEFINE",   run_define,   false },
    { "UNDEF",    run_undef,    false },
    { "MACRO",    run_macro,    false },
    { "ENDMACRO", run_endmacro, false },
    { "INCLUDE",  run_include,  false },
    { "PRINT",    run_print,    false },
    { "ERROR",    run_error,    false },
    { "ASSERT",   run_assert,   false },
    { "PRAGMA",   run_pragma,   false },
    { "LANG",     run_lang,     false },
    { "LINE",     run_line,     false },
    { "INCLIB",   run_nothing,  false },
    { "LIBPATH",  run_nothing,  false },
    { "CMDLINE",  run_nothing,  false },
};

/**
 * Reads a directive: its word, and the rest of its line, which is left
 * empty in the text; then does what it says. A word that is no directive
 * is SYNTAX, as fbc says.
 *
 * @param pp  the preprocessor
 * @param f   the file, at the "#"
 */
void pp_directive(preprocessor_t *pp, pp_file_t *f) {
    const char *text = f->source->text;
    uint32_t    end  = f->source->length;
    uint32_t    pos  = pp_skip_blanks(text, f->pos + 1, end, NULL);
    uint32_t stop = pos < end && pp_name_start(text, pos, end) ? pp_name_end(text, pos, end) : pos;
    directive_t d = { .text = text, .start = stop, .line = pp->line };
    uint32_t    lines = 0;
    f->pos            = logical_line(text, stop, end, &d.end, &lines);
    for (uint32_t i = 0; i < lines; i++) {
        pp_put_char(pp, '\n');
    }
    pp->line += lines;

    for (uint32_t i = 0; i < sizeof directives / sizeof directives[0]; i++) {
        if (pp_word(text + pos, stop - pos, directives[i].word)) {
            if (directives[i].always || pp_active(f)) {
                directives[i].run(pp, f, &d);
            }
            return;
        }
    }
    if (pp_active(f)) {
        pp_raise(pp, BASIC_ERR_SYNTAX, d.line);
    }
}
