/*
 * Replacing macros (pp.h): a line's text is written out as it is, but for
 * every name of a macro, which is replaced by its text, its parameters by
 * the arguments it is given, and that read again for the macros in it
 * (fbc's lexer, lexPreprocessor and hLoadMacro in pp-define.bas).
 * Strings and comments are written out as they are.
 */
#include "basic/preprocessor/pp.h"

/* What is being read. */
typedef enum {
    SCAN_LINE,      /* a line of a file: up to and with its line end */
    SCAN_TEXT,      /* a macro's text, put together: all of it */
    SCAN_CONDITION, /* an #IF's expression: all of it, defined(name) as it is */
} scan_mode_t;

static uint32_t scan(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end,
                     scan_mode_t mode);

/**
 * Where a block comment, /' to '/ with others nested in it, ends.
 *
 * @param text   the text
 * @param pos    its "/'"
 * @param end    where the text ends
 * @param lines  counts the line ends in it
 * @return       the place after it, or the end if it does not end
 */
static uint32_t block_comment_end(const char *text, uint32_t pos, uint32_t end, uint32_t *lines) {
    uint32_t depth = 0;
    while (pos < end) {
        if (text[pos] == '/' && pos + 1 < end && text[pos + 1] == '\'') {
            depth++;
            pos += 2;
        } else if (text[pos] == '\'' && pos + 1 < end && text[pos + 1] == '/') {
            pos += 2;
            if (--depth == 0) {
                return pos;
            }
        } else {
            *lines += text[pos] == '\n';
            pos++;
        }
    }
    return end;
}

/**
 * Where the rest of a line ends: at its line end, which it leaves.
 *
 * @param text  the text
 * @param pos   the place
 * @param end   where the text ends
 * @return      the line end's place, or the end
 */
static uint32_t line_end(const char *text, uint32_t pos, uint32_t end) {
    while (pos < end && text[pos] != '\n' && text[pos] != PP_NEWLINE) {
        pos++;
    }
    return pos;
}

/**
 * Where a number that starts at a place ends: its digits, letters (an
 * exponent, a suffix, &H's digits) and point, with the sign of an
 * exponent.
 *
 * @param text  the text
 * @param pos   its first character
 * @param end   where the text ends
 * @return      the place after it
 */
static uint32_t number_end(const char *text, uint32_t pos, uint32_t end) {
    pos++;
    while (pos < end) {
        char c = text[pos], e = pp_upper(text[pos - 1]);
        if (pp_name_char(c) || c == '.' || ((c == '+' || c == '-') && (e == 'E' || e == 'D'))) {
            pos++;
        } else {
            break;
        }
    }
    return pos;
}

/**
 * Whether a number with a prefix starts here: &H, &O, &B or & and a digit,
 * or $ and a hexadecimal digit, not just after a name (a&, a$ are names
 * with a suffix).
 *
 * @param text   the text
 * @param pos    the place
 * @param start  where the text being read starts
 * @param end    where it ends
 * @return       true if one does
 */
static bool prefixed_number(const char *text, uint32_t pos, uint32_t start, uint32_t end) {
    char c = text[pos];
    if ((c != '&' && c != '$') || pos + 1 >= end || (pos > start && pp_name_char(text[pos - 1]))) {
        return false;
    }
    char d = pp_upper(text[pos + 1]);
    if (c == '&') {
        return d == 'H' || d == 'O' || d == 'B' || (d >= '0' && d <= '9');
    }
    return (d >= '0' && d <= '9') || (d >= 'A' && d <= 'F');
}

/**
 * Reads the arguments of a macro with parameters, in parentheses after
 * its name, split at the commas outside parentheses and strings, each
 * without the blanks around it. They may go on over line continuations,
 * not past a line end.
 *
 * @param pp     the preprocessor
 * @param text   the text
 * @param pos    the "("
 * @param end    where the text ends
 * @param args   gets the arguments
 * @param count  gets their count: one, empty, for "()"
 * @param lines  counts the line continuations taken
 * @return       the place after the ")"
 */
static uint32_t read_args(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end,
                          pp_text_t *args, uint32_t *count, uint32_t *lines) {
    uint32_t start = ++pos, depth = 0;
    *count = 0;
    while (pos < end && text[pos] != '\n' && text[pos] != PP_NEWLINE) {
        char     c     = text[pos];
        uint32_t after = pp_continuation(text, pos, end);
        if (pp_name_start(text, pos, end)) {
            pos = pp_name_end(text, pos, end); /* a "_" at its end is part of it */
            continue;
        }
        if (after != pos) {
            (*lines)++;
            pos = after;
            continue;
        }
        if (c == '"') {
            pos = pp_skip_string(text, pos, end);
            continue;
        }

        /* A comma or the closing parenthesis outside parentheses ends one. */
        bool last = c == ')' && depth == 0;
        if ((c == ',' && depth == 0) || last) {
            if (*count == PP_ARGS_MAX) {
                pp_raise(pp, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, pp->line);
            }
            uint32_t stop = pos;
            start         = pp_skip_blanks(text, start, pos, NULL);
            while (stop > start && (text[stop - 1] == ' ' || text[stop - 1] == '\t')) {
                stop--;
            }
            args[(*count)++] = (pp_text_t){ text + start, stop - start };
            start            = pos + 1;
            if (last) {
                return pos + 1;
            }
        }
        depth += c == '(';
        depth -= c == ')';
        pos++;
    }
    pp_raise(pp, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, pp->line);
}

/**
 * Reads a macro's parameters: names, split by commas; the last may end in
 * "...", which takes the arguments left over (a variadic macro).
 *
 * @param m         the macro
 * @param names     gets the names
 * @param variadic  set if the last ends in "..."
 * @return          their count
 */
static uint32_t read_params(const pp_macro_t *m, pp_text_t *names, bool *variadic) {
    const char *p   = m->params;
    uint32_t    end = m->params_length, pos = 0, count = 0;
    *variadic = false;
    while (count < PP_ARGS_MAX) {
        pos = pp_skip_blanks(p, pos, end, NULL);
        if (pos >= end || !pp_name_start(p, pos, end)) {
            break;
        }
        uint32_t stop  = pp_name_end(p, pos, end);
        names[count++] = (pp_text_t){ p + pos, stop - pos };
        pos            = pp_skip_blanks(p, stop, end, NULL);
        if (pos + 2 < end && p[pos] == '.' && p[pos + 1] == '.' && p[pos + 2] == '.') {
            *variadic = true;
            break;
        }
        pos++; /* the comma */
    }
    return count;
}

/**
 * Writes an argument as written, a line continuation in it as a blank.
 *
 * @param pp   the preprocessor
 * @param arg  the argument
 */
static void put_raw(preprocessor_t *pp, pp_text_t arg) {
    for (uint32_t pos = 0; pos < arg.length;) {
        uint32_t after = pp_continuation(arg.text, pos, arg.length);
        if (pp_name_start(arg.text, pos, arg.length)) {
            after = pp_name_end(arg.text, pos, arg.length);
            pp_put(pp, arg.text + pos, after - pos);
            pos = after;
            continue;
        }
        if (after != pos) {
            pp_put_char(pp, ' ');
            pos = after;
            continue;
        }
        pp_put_char(pp, arg.text[pos++]);
    }
}

/**
 * Writes an argument as a string, for "#" before a parameter: in quotes,
 * a quote in it written twice.
 *
 * @param pp   the preprocessor
 * @param arg  the argument
 */
static void put_quoted(preprocessor_t *pp, pp_text_t arg) {
    pp_put_char(pp, '"');
    for (uint32_t pos = 0; pos < arg.length; pos++) {
        if (arg.text[pos] == '"') {
            pp_put_char(pp, '"');
        }
        pp_put_char(pp, arg.text[pos]);
    }
    pp_put_char(pp, '"');
}

/* A macro's parameters and the arguments it is given. */
typedef struct {
    pp_text_t names[PP_ARGS_MAX];
    pp_text_t args[PP_ARGS_MAX];
    uint32_t  count;
} binding_t;

/**
 * Which parameter a name is, if it is one.
 *
 * @param b       the parameters
 * @param name    the name
 * @param length  its length
 * @return        its place, or -1
 */
static int parameter(const binding_t *b, const char *name, uint32_t length) {
    for (uint32_t i = 0; i < b->count; i++) {
        if (pp_same(b->names[i].text, b->names[i].length, name, length)) {
            return (int)i;
        }
    }
    return -1;
}

/**
 * Matches a macro's arguments to its parameters: as many as there are,
 * the leftovers to a variadic one; any other count is ARGUMENT COUNT
 * MISMATCH, as fbc says.
 *
 * @param pp     the preprocessor
 * @param m      the macro
 * @param b      its arguments, as read; gets the parameters
 * @param count  the arguments' count
 */
static void bind(preprocessor_t *pp, const pp_macro_t *m, binding_t *b, uint32_t count) {
    bool variadic;
    b->count = read_params(m, b->names, &variadic);
    if (b->count == 0 && count == 1 && b->args[0].length == 0) {
        count = 0; /* "()" for a macro without parameters */
    }
    bool fits = variadic ? count + 1 >= b->count : count == b->count;
    if (!fits) {
        pp_raise(pp, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, pp->line);
    }

    /* The variadic one takes the rest, commas and all; one left out is
     * empty. */
    if (variadic && count > b->count) {
        const pp_text_t *last = &b->args[count - 1];
        b->args[b->count - 1].length =
            (uint32_t)(last->text + last->length - b->args[b->count - 1].text);
    }
    for (uint32_t i = count; i < b->count; i++) {
        b->args[i] = (pp_text_t){ "", 0 };
    }
}

/**
 * Whether "##" comes next, after blanks: the name before it is pasted as
 * it is written.
 *
 * @param body  the macro's text
 * @param pos   the place after the name
 * @param end   where the text ends
 * @return      true if it does
 */
static bool pasted_after(const char *body, uint32_t pos, uint32_t end) {
    pos = pp_skip_blanks(body, pos, end, NULL);
    return pos + 1 < end && body[pos] == '#' && body[pos + 1] == '#';
}

/**
 * Writes a name of a macro's text: the argument for a parameter, its
 * macros replaced first (as written next to "##"); any other as it is.
 *
 * @param pp      the preprocessor
 * @param b       the parameters
 * @param body    the macro's text
 * @param pos     the name's place
 * @param end     where the text ends
 * @param pasted  true after "##"
 * @return        the place after the name
 */
static uint32_t put_name(preprocessor_t *pp, const binding_t *b, const char *body, uint32_t pos,
                         uint32_t end, bool pasted) {
    uint32_t stop = pp_name_end(body, pos, end);
    int      i    = parameter(b, body + pos, stop - pos);
    if (i < 0) {
        pp_put(pp, body + pos, stop - pos);
    } else if (pasted || pasted_after(body, stop, end)) {
        put_raw(pp, b->args[i]);
    } else {
        scan(pp, b->args[i].text, 0, b->args[i].length, SCAN_TEXT);
    }
    return stop;
}

/**
 * Writes "#name", the argument as a string, if name is a parameter; else
 * the "#".
 *
 * @param pp    the preprocessor
 * @param b     the parameters
 * @param body  the macro's text
 * @param pos   the "#"
 * @param end   where the text ends
 * @return      the place after what it wrote
 */
static uint32_t put_hash(preprocessor_t *pp, const binding_t *b, const char *body, uint32_t pos,
                         uint32_t end) {
    uint32_t at = pp_skip_blanks(body, pos + 1, end, NULL);
    if (at < end && pp_name_start(body, at, end)) {
        uint32_t stop = pp_name_end(body, at, end);
        int      i    = parameter(b, body + at, stop - at);
        if (i >= 0) {
            put_quoted(pp, b->args[i]);
            return stop;
        }
    }
    pp_put_char(pp, '#');
    return pos + 1;
}

/**
 * Writes one piece of a macro's text that is no name and no "#": a
 * string, a number, a comment (left out), a line end of a #MACRO (as
 * PP_NEWLINE), a line continuation (as a blank) or a character.
 *
 * @param pp    the preprocessor
 * @param body  the text
 * @param pos   the piece
 * @param end   where the text ends
 * @return      the place after it
 */
static uint32_t put_piece(preprocessor_t *pp, const char *body, uint32_t pos, uint32_t end) {
    char     c     = body[pos];
    uint32_t after = pp_continuation(body, pos, end);
    if (after != pos) {
        pp_put_char(pp, ' ');
        return after;
    }
    if (c == '"' || (c >= '0' && c <= '9')) {
        uint32_t stop = c == '"' ? pp_skip_string(body, pos, end) : number_end(body, pos, end);
        pp_put(pp, body + pos, stop - pos);
        return stop;
    }
    if (c == '\'') {
        return line_end(body, pos, end);
    }
    pp_put_char(pp, c == '\n' ? PP_NEWLINE : c);
    return pos + 1;
}

/**
 * Writes a macro's text with its parameters replaced by the arguments:
 * "#name" makes one a string, "##" is left out, so that what is right
 * next to it on either side is joined (fbc leaves blanks around it).
 *
 * @param pp  the preprocessor
 * @param m   the macro
 * @param b   the parameters and arguments
 */
static void substitute(preprocessor_t *pp, const pp_macro_t *m, const binding_t *b) {
    const char *body = m->body;
    uint32_t    end = m->body_length, pos = 0;
    bool        pasted = false;
    while (pos < end) {
        char c = body[pos];
        if (c == '#' && pos + 1 < end && body[pos + 1] == '#') {
            pos += 2;
            pasted = true;
            continue;
        }
        if (c == '#') {
            pos = put_hash(pp, b, body, pos, end);
        } else if (pp_name_start(body, pos, end)) {
            pos = put_name(pp, b, body, pos, end, pasted);
        } else {
            pos = put_piece(pp, body, pos, end);
        }
        pasted = false;
    }
}

/**
 * Writes the lines a macro's arguments went on over, joined, after what
 * it stands for.
 *
 * @param pp     the preprocessor
 * @param lines  their count
 */
static void put_lines(preprocessor_t *pp, uint32_t lines) {
    for (uint32_t i = 0; i < lines; i++) {
        pp_put(pp, " _\n", 3);
        pp->line++;
    }
}

/**
 * Replaces a macro, its name read: takes its arguments, if it has
 * parameters (without "(" after it, its name stays as it is), writes its
 * text with them, and reads that again for the macros in it, the macro
 * itself excluded (RECURSIVE DEFINE NOT ALLOWED, as fbc says).
 *
 * @param pp    the preprocessor
 * @param m     the macro
 * @param text  the text being read
 * @param pos   the name's place
 * @param end   where the text ends
 * @param mode  what is being read
 * @return      the place after the name and its arguments
 */
static uint32_t replace(preprocessor_t *pp, pp_macro_t *m, const char *text, uint32_t pos,
                        uint32_t end, scan_mode_t mode) {
    static binding_t bindings[PP_EXPAND_MAX];
    if (pp->expanding == PP_EXPAND_MAX) {
        pp_raise(pp, BASIC_ERR_RECURSION_TOO_DEEP, pp->line);
    }
    binding_t *b     = &bindings[pp->expanding];
    uint32_t   start = pos, count = 0, lines = 0;
    pos = pp_name_end(text, pos, end);
    if (m->params) {
        uint32_t at = pp_skip_blanks(text, pos, end, &lines);
        if (at >= end || text[at] != '(') {
            pp_put(pp, text + start, pos - start);
            return pos;
        }
        pos = read_args(pp, text, at, end, b->args, &count, &lines);
    }
    if (m->active) {
        pp_raise(pp, BASIC_ERR_RECURSIVE_DEFINE, pp->line);
    }

    /* The text with its arguments, put together and read again. */
    pp->expanding++;
    bind(pp, m, b, count);
    uint64_t from = pp->used;
    substitute(pp, m, b);
    uint32_t    length;
    const char *held = pp_hold(pp, from, &length);
    m->active        = true;
    scan(pp, held, 0, length, mode == SCAN_CONDITION ? SCAN_CONDITION : SCAN_TEXT);
    m->active = false;
    pp_release(pp, length);
    pp->expanding--;
    put_lines(pp, lines);
    return pos;
}

/**
 * Replaces one of FreeBASIC's macros with parameters, its name read: its
 * arguments get their macros replaced first and are split at the commas
 * only then, as in fbc; what it stands for (function.c) is read again.
 * Without "(" after it, its name stays as it is.
 *
 * @param pp        the preprocessor
 * @param function  the macro (pp_function)
 * @param text      the text being read
 * @param pos       the name's place
 * @param end       where the text ends
 * @param mode      what is being read
 * @return          the place after the name and its arguments
 */
static uint32_t call(preprocessor_t *pp, int function, const char *text, uint32_t pos, uint32_t end,
                     scan_mode_t mode) {
    static pp_text_t args[PP_EXPAND_MAX][PP_ARGS_MAX];
    uint32_t         start = pos, count = 0, lines = 0, ignored = 0;
    scan_mode_t      inner = mode == SCAN_CONDITION ? SCAN_CONDITION : SCAN_TEXT;
    pos                    = pp_name_end(text, pos, end);
    uint32_t at            = pp_skip_blanks(text, pos, end, &lines);
    if (at >= end || text[at] != '(') {
        pp_put(pp, text + start, pos - start);
        return pos;
    }
    if (pp->expanding == PP_EXPAND_MAX) {
        pp_raise(pp, BASIC_ERR_RECURSION_TOO_DEEP, pp->line);
    }
    pp_text_t *a = args[pp->expanding];
    pos          = read_args(pp, text, at, end, a, &count, &lines);

    /* The arguments with their macros replaced, in their parentheses, then
     * split. */
    pp->expanding++;
    uint64_t from = pp->used;
    pp_put_char(pp, '(');
    scan(pp, text, at + 1, pos - 1, inner);
    pp_put_char(pp, ')');
    uint32_t    length;
    const char *held = pp_hold(pp, from, &length);
    read_args(pp, held, 0, length, a, &count, &ignored);

    /* What it stands for, read again. */
    from = pp->used;
    pp_call_function(pp, function, a, count);
    uint32_t    n;
    const char *result = pp_hold(pp, from, &n);
    scan(pp, result, 0, n, inner);
    pp_release(pp, n);
    pp_release(pp, length);
    pp->expanding--;
    put_lines(pp, lines);
    return pos;
}

/**
 * Writes "defined(name)" of an #IF's expression as it is, the name not
 * replaced.
 *
 * @param pp    the preprocessor
 * @param text  the text
 * @param pos   the place after "defined"
 * @param end   where the text ends
 * @return      the place after the ")", or after "defined" if no "(" follows
 */
static uint32_t put_defined(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end) {
    uint32_t at = pp_skip_blanks(text, pos, end, NULL);
    if (at >= end || text[at] != '(') {
        return pos;
    }
    while (at < end && text[at] != ')' && text[at] != '\n') {
        at++;
    }
    at += at < end && text[at] == ')';
    pp_put(pp, text + pos, at - pos);
    return at;
}

/**
 * Reads a name: a macro's is replaced, one of FreeBASIC's own macros' is
 * replaced by its value; REM makes the rest of the line a comment.
 *
 * @param pp    the preprocessor
 * @param text  the text
 * @param pos   the name's first character
 * @param end   where the text ends
 * @param mode  what is being read
 * @return      the place after it
 */
static uint32_t name(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end,
                     scan_mode_t mode) {
    uint32_t    stop   = pp_name_end(text, pos, end);
    const char *word   = text + pos;
    uint32_t    length = stop - pos;
    if (mode == SCAN_CONDITION && pp_word(word, length, "DEFINED")) {
        pp_put(pp, word, length);
        return put_defined(pp, text, stop, end);
    }
    if (mode != SCAN_CONDITION && pp_word(word, length, "REM")) {
        stop = line_end(text, stop, end);
        pp_put(pp, word, stop - pos);
        return stop;
    }

    pp_macro_t *m = pp_find(pp, word, length);
    if (m) {
        return replace(pp, m, text, pos, end, mode);
    }
    int which = pp_intrinsic(pp, word, length);
    if (which >= 0 && pp_intrinsic_function(which) >= 0) {
        return call(pp, pp_intrinsic_function(which), text, pos, end, mode);
    }
    if (which < 0 || !pp_put_intrinsic(pp, which)) {
        pp_put(pp, word, length);
    }
    return stop;
}

/**
 * Reads a piece that holds no macro and writes it as it is: a string, a
 * comment, a number, a line continuation, a character.
 *
 * @param pp     the preprocessor
 * @param text   the text
 * @param pos    the piece
 * @param start  where the text being read starts
 * @param end    where it ends
 * @param mode   what is being read
 * @return       the place after it
 */
static uint32_t copy_piece(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t start,
                           uint32_t end, scan_mode_t mode) {
    char     c = text[pos], d = pos + 1 < end ? text[pos + 1] : '\0';
    uint32_t stop, lines      = 0;
    if (c == '"') {
        stop = pp_skip_string(text, pos, end);
    } else if (c == '\'') {
        stop = line_end(text, pos, end);
    } else if (c == '/' && d == '\'') {
        stop = block_comment_end(text, pos, end, &lines);
    } else if ((c >= '0' && c <= '9') || (c == '.' && d >= '0' && d <= '9')
               || prefixed_number(text, pos, start, end)) {
        stop = number_end(text, pos, end);
    } else if ((stop = pp_continuation(text, pos, end)) != pos) {
        if (mode != SCAN_LINE) {
            pp_put_char(pp, ' '); /* in an argument: the line it went on to follows */
            return stop;
        }
        lines = 1;
    } else {
        stop = pos + 1;
    }
    pp_put(pp, text + pos, stop - pos);
    pp->line += lines;
    return stop;
}

/**
 * Reads text and writes it with its macros replaced.
 *
 * @param pp    the preprocessor
 * @param text  the text
 * @param pos   where to start
 * @param end   where it ends
 * @param mode  what is being read: a line stops after its line end
 * @return      the place after what was read
 */
static uint32_t scan(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end,
                     scan_mode_t mode) {
    uint32_t start = pos;
    while (pos < end) {
        if (text[pos] == '\n') {
            pp_put_char(pp, '\n');
            pp->line++;
            if (mode == SCAN_LINE) {
                return pos + 1;
            }
            pos++;
        } else if (pp_name_start(text, pos, end)) {
            pos = name(pp, text, pos, end, mode);
        } else {
            pos = copy_piece(pp, text, pos, start, end, mode);
        }
    }
    return pos;
}

/**
 * Reads one line of a file and writes it with its macros replaced.
 *
 * @param pp    the preprocessor
 * @param text  the file's text
 * @param pos   the line's start
 * @param end   where the text ends
 * @return      the place after its line end
 */
uint32_t pp_line(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end) {
    return scan(pp, text, pos, end, SCAN_LINE);
}

/**
 * Writes text with its macros replaced: an #IF's expression, whose
 * defined(name) stays as it is, or other text (#ASSERT's).
 *
 * @param pp         the preprocessor
 * @param text       the text
 * @param length     its length
 * @param condition  true for an expression
 */
void pp_expand(preprocessor_t *pp, const char *text, uint32_t length, bool condition) {
    scan(pp, text, 0, length, condition ? SCAN_CONDITION : SCAN_TEXT);
}

/**
 * Passes over a line an #IF leaves out, and a block comment or string
 * that starts in it: only its line ends are written.
 *
 * @param pp    the preprocessor
 * @param text  the file's text
 * @param pos   the line's start
 * @param end   where the text ends
 * @return      the place after its line end
 */
uint32_t pp_skip_line(preprocessor_t *pp, const char *text, uint32_t pos, uint32_t end) {
    while (pos < end && text[pos] != '\n') {
        uint32_t lines = 0, stop = pos + 1;
        if (text[pos] == '"') {
            stop = pp_skip_string(text, pos, end);
        } else if (text[pos] == '\'') {
            stop = line_end(text, pos, end);
        } else if (text[pos] == '/' && pos + 1 < end && text[pos + 1] == '\'') {
            stop = block_comment_end(text, pos, end, &lines);
        }
        for (uint32_t i = 0; i < lines; i++) {
            pp_put_char(pp, '\n');
        }
        pp->line += lines;
        pos = stop;
    }
    if (pos < end) {
        pp_put_char(pp, '\n');
        pp->line++;
        pos++;
    }
    return pos;
}
