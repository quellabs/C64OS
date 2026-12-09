#include "basic/lexer.h"
#include "basic/numeric.h"
#include "basic/preprocessor/preprocessor.h"
#include <float.h>
#include <stddef.h>

#define EXPONENT_MAX 10000 /* written exponents are kept within +/- this */
#define DIGITS_MAX   19    /* significant digits that fit a uint64_t exactly */

/* Exact powers of ten: every one up to 10^27 fits the x87's 80-bit long
 * double (64-bit mantissa) without rounding. Numbers are scaled in long
 * double and rounded to a double once, at the end. */
#define POWER_MAX 27
static const long double powers_of_ten[POWER_MAX + 1] = {
    1e0L,  1e1L,  1e2L,  1e3L,  1e4L,  1e5L,  1e6L,  1e7L,  1e8L,  1e9L,
    1e10L, 1e11L, 1e12L, 1e13L, 1e14L, 1e15L, 1e16L, 1e17L, 1e18L, 1e19L,
    1e20L, 1e21L, 1e22L, 1e23L, 1e24L, 1e25L, 1e26L, 1e27L,
};

static token_t scan_token(lexer_t *lx);

/**
 * The character a number of places ahead of the scanning position.
 *
 * @param lx     the lexer
 * @param ahead  0 for the current character, 1 for the next, ...
 * @return       the character, or '\0' past the end of the source
 */
static char char_at(const lexer_t *lx, uint32_t ahead) {
    uint32_t pos = lx->state.pos + ahead;
    return pos < lx->length ? lx->source[pos] : '\0';
}

/**
 * Whether a character is a letter.
 *
 * @param c  the character
 * @return   true for A-Z and a-z
 */
static bool is_letter(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/**
 * Whether a character is a decimal digit.
 *
 * @param c  the character
 * @return   true for 0-9
 */
static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

/**
 * Whether a character can be part of a name after its first letter.
 *
 * @param c  the character
 * @return   true for letters, digits and "_"
 */
static bool is_name_char(char c) {
    return is_letter(c) || is_digit(c) || c == '_';
}

/**
 * The value of a digit in a number base.
 *
 * @param c      the character
 * @param radix  2, 8, 10 or 16
 * @return       its value, or -1 if it is no digit of that base
 */
static int digit_value(char c, uint32_t radix) {
    int v = -1;
    if (is_digit(c)) {
        v = c - '0';
    } else if (c >= 'A' && c <= 'F') {
        v = c - 'A' + 10;
    } else if (c >= 'a' && c <= 'f') {
        v = c - 'a' + 10;
    }
    return v >= 0 && (uint32_t)v < radix ? v : -1;
}

/**
 * Makes a token that starts at a given place.
 *
 * @param lx     the lexer, scanned up to just after the token
 * @param type   the token's type
 * @param start  where its text starts
 * @param line   the line it is on
 * @return       the token, its text running up to the scanning position
 */
static token_t make_token(const lexer_t *lx, token_type_t type, uint32_t start, uint32_t line) {
    token_t t = { 0 };
    t.type    = type;
    t.line    = line;
    t.offset  = start;
    t.length  = lx->state.pos - start;
    return t;
}

/**
 * Makes a token for something the lexer cannot read.
 *
 * @param lx     the lexer, scanned past the unreadable text
 * @param error  what is wrong with it
 * @param start  where it starts
 * @param line   the line it is on
 * @return       a TOK_BAD token
 */
static token_t make_error(const lexer_t *lx, basic_error_code_t error, uint32_t start,
                          uint32_t line) {
    token_t t = make_token(lx, TOK_BAD, start, line);
    t.error   = (uint32_t)error;
    return t;
}

/**
 * Moves to the end of the line, leaving the newline itself to be scanned.
 *
 * @param lx  the lexer
 */
static void skip_to_line_end(lexer_t *lx) {
    while (lx->state.pos < lx->length && lx->source[lx->state.pos] != '\n'
           && lx->source[lx->state.pos] != PP_NEWLINE) {
        lx->state.pos++;
    }
}

/**
 * Reads a mark the preprocessor left in the text (preprocessor.h): "L",
 * the next line's number and ";", or "M" before a name (scan_name reads
 * it).
 *
 * @param lx  the lexer, at the mark
 */
static void skip_mark(lexer_t *lx) {
    lx->state.pos++;
    if (char_at(lx, 0) == 'M') {
        lx->state.pos++;
        return;
    }

    /* "L", the number, ";". */
    uint32_t line = 0;
    lx->state.pos++;
    while (char_at(lx, 0) >= '0' && char_at(lx, 0) <= '9') {
        line = line * 10 + (uint32_t)(char_at(lx, 0) - '0');
        lx->state.pos++;
    }
    lx->state.pos++;
    lx->state.line = line;
}

/**
 * Skips a block comment, /' to '/, with block comments nested inside it.
 *
 * @param lx  the lexer, at the comment's "/'"
 * @return    false if the source ends before the comment does
 */
static bool skip_block_comment(lexer_t *lx) {
    uint32_t depth = 0;

    while (lx->state.pos < lx->length) {
        char c = char_at(lx, 0), d = char_at(lx, 1);
        if (c == '/' && d == '\'') {
            depth++;
            lx->state.pos += 2;
        } else if (c == '\'' && d == '/') {
            lx->state.pos += 2;
            if (--depth == 0) {
                return true;
            }
        } else {
            lx->state.line += c == '\n';
            lx->state.pos++;
        }
    }
    return false;
}

/**
 * Skips a line continuation: "_", then optionally spaces and a comment, then
 * the newline, so the next line goes on with this one.
 *
 * @param lx  the lexer, at the "_"
 * @return    false if something else follows the "_" on its line
 */
static bool skip_continuation(lexer_t *lx) {
    lx->state.pos++;
    while (char_at(lx, 0) == ' ' || char_at(lx, 0) == '\t' || char_at(lx, 0) == '\r') {
        lx->state.pos++;
    }
    if (char_at(lx, 0) == '\'') {
        skip_to_line_end(lx);
    }

    /* The newline is swallowed: no statement ends here. */
    if (char_at(lx, 0) == '\n') {
        lx->state.pos++;
        lx->state.line++;
        return true;
    }
    return lx->state.pos >= lx->length;
}

/**
 * Skips what lies between tokens: spaces, tabs, carriage returns, comments
 * and line continuations. Newlines are tokens, so they stay.
 *
 * @param lx  the lexer
 * @return    BASIC_OK, or BASIC_ERR_SYNTAX for an unterminated block comment
 *            or text after a line continuation
 */
static basic_error_code_t skip_blanks(lexer_t *lx) {
    for (;;) {
        char c = char_at(lx, 0), d = char_at(lx, 1);
        if (c == ' ' || c == '\t' || c == '\r') {
            lx->state.pos++;
        } else if (c == '/' && d == '\'') {
            if (!skip_block_comment(lx)) {
                return BASIC_ERR_SYNTAX;
            }
        } else if (c == '\'') {
            skip_to_line_end(lx);
        } else if (c == PP_MARK) {
            skip_mark(lx);
        } else if (c == '_' && !is_name_char(d)) {
            if (!skip_continuation(lx)) {
                return BASIC_ERR_SYNTAX;
            }
        } else {
            return BASIC_OK;
        }
    }
}

/**
 * A letter in upper case; any other character as it is.
 *
 * @param c  the character
 * @return   it in upper case
 */
static char upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Gives a number token its type and value.
 *
 * @param t      the token
 * @param kind   the type
 * @param whole  the value, for a whole-number type
 * @param x      the value, for a floating-point type
 */
static void number_kind(token_t *t, token_type_t kind, uint64_t whole, double x) {
    t->kind = kind;
    if (numeric_whole(kind)) {
        t->whole  = numeric_wrap((int64_t)whole, kind);
        t->number = numeric_whole_double(t->whole, kind);
    } else {
        t->number = kind == TOK_SINGLE ? numeric_single(x) : x;
    }
}

/**
 * Reads a number's type suffix, if one follows it, as fbc does (lex.bas,
 * hReadNumber): after a whole number U (unsigned), L (LONG), LL
 * (LONGINT), UL, ULL, % (INTEGER) or & (LONG); after any number F or !
 * (SINGLE), D or # (DOUBLE).
 *
 * @param lx     the lexer, just after the number
 * @param t      the number's token, typed; its type changes
 * @param whole  its value, if it is a whole number
 */
static void scan_suffix(lexer_t *lx, token_t *t, uint64_t whole) {
    bool         is_whole = numeric_whole(t->kind), u = false;
    token_type_t kind = t->kind;
    char         c    = upper(char_at(lx, 0));
    if (is_whole && c == 'U') {
        u    = true;
        kind = numeric_signedness(kind, true);
        lx->state.pos++;
        c = upper(char_at(lx, 0));
    }

    /* The letters, then the type characters. */
    if (is_whole && c == 'L') {
        bool twice = upper(char_at(lx, 1)) == 'L';
        lx->state.pos += twice ? 2 : 1;
        kind = twice ? (u ? TOK_ULONGINT : TOK_LONGINT) : (u ? TOK_ULONG : TOK_LONG);
    } else if (!u && (c == 'F' || c == '!')) {
        lx->state.pos++;
        kind = TOK_SINGLE;
    } else if (!u && (c == 'D' || (c == '#' && char_at(lx, 1) != '#'))) {
        lx->state.pos++;
        kind = TOK_DOUBLE;
    } else if (is_whole && !u && (c == '%' || c == '&')) {
        lx->state.pos++;
        kind = c == '%' ? TOK_INTEGER : TOK_LONG;
    }
    number_kind(t, kind, whole, t->number);
}

/**
 * The type fbc gives a whole decimal number written without a suffix
 * (lex.bas, readNumberChars): an INTEGER; one of 10 digits past LONG's
 * range but within ULONG's a UINTEGER, as one of 19 digits past
 * LONGINT's and one of 20. One past 64 bits is a DOUBLE here.
 *
 * @param value   the number
 * @param digits  how many digits it has, leading zeros not counted
 * @param over    whether it is past 64 bits
 * @return        its type
 */
static token_type_t decimal_kind(uint64_t value, int digits, bool over) {
    if (over || digits > 20) {
        return TOK_DOUBLE;
    }
    if (digits == 10) {
        return value > 2147483647u && value <= 4294967295u ? TOK_UINTEGER : TOK_INTEGER;
    }
    if (digits == 19) {
        return value > INT64_MAX ? TOK_UINTEGER : TOK_INTEGER;
    }
    return digits == 20 ? TOK_UINTEGER : TOK_INTEGER;
}

/**
 * Scans the digits of a whole number in base 2, 8 or 16 (after its &H, $,
 * 0x or other prefix).
 *
 * @param lx     the lexer, at the first digit
 * @param start  where the number's text starts, prefix included
 * @param line   the line it is on
 * @param radix  2, 8 or 16
 * @return       a TOK_NUMBER, or a TOK_BAD (OVERFLOW) past 64 bits
 */
static token_t scan_radix(lexer_t *lx, uint32_t start, uint32_t line, uint32_t radix) {
    uint32_t bits  = radix == 16 ? 4 : radix == 8 ? 3 : 1;
    uint64_t value = 0;
    bool     over  = false;

    for (int d; (d = digit_value(char_at(lx, 0), radix)) >= 0; lx->state.pos++) {
        over  = over || (value >> (64 - bits)) != 0;
        value = (value << bits) | (uint64_t)d;
    }
    if (over) {
        return make_error(lx, BASIC_ERR_OVERFLOW, start, line);
    }

    /* An INTEGER of those bits, as fbc makes &HFFFFFFFFFFFFFFFF -1. */
    token_t t = make_token(lx, TOK_NUMBER, start, line);
    t.kind    = TOK_INTEGER;
    t.number  = (double)(int64_t)value;
    scan_suffix(lx, &t, value);
    t.length = lx->state.pos - start;
    return t;
}

/**
 * Multiplies a number by a power of ten, in long double, dividing by exact
 * powers for negative exponents (which rounds less than multiplying by
 * inexact ones).
 *
 * @param m  the number
 * @param e  the power, within +/-EXPONENT_MAX plus the digits of a number
 * @return   m * 10^e; above DBL_MAX if it does not fit a double
 */
long double lexer_scale10(long double m, int e) {
    while (e > POWER_MAX && m <= DBL_MAX) {
        m *= powers_of_ten[POWER_MAX];
        e -= POWER_MAX;
    }
    while (e < -POWER_MAX && m != 0) {
        m /= powers_of_ten[POWER_MAX];
        e += POWER_MAX;
    }
    if (e > POWER_MAX || e < -POWER_MAX) {
        return m; /* already too big, or 0 */
    }
    return e >= 0 ? m * powers_of_ten[e] : m / powers_of_ten[-e];
}

/**
 * Adds one decimal digit to a number being scanned. Leading zeros are not
 * significant; digits past the 19th are dropped, keeping their place value.
 *
 * @param mant      the significant digits so far
 * @param digits    how many there are
 * @param exponent  the power of ten the digits are scaled by
 * @param d         the digit, 0-9
 * @param fraction  whether the digit is after the decimal point
 */
void lexer_add_digit(uint64_t *mant, int *digits, int *exponent, int d, bool fraction) {
    if (*mant == 0 && d == 0) {
        *exponent -= fraction; /* a leading zero only moves the point */
    } else if (*digits < DIGITS_MAX) {
        *mant = *mant * 10 + (uint64_t)d;
        (*digits)++;
        *exponent -= fraction;
    } else if (!fraction) {
        (*exponent)++; /* a dropped whole-number digit still counts as a place */
    }
}

/**
 * Scans the exponent of a decimal number, if there is one: E or D, an
 * optional sign and digits.
 *
 * @param lx  the lexer, just after the digits
 * @return    the exponent's value, kept within +/-EXPONENT_MAX; 0 if there is
 *            none (and nothing is scanned)
 */
static int scan_exponent(lexer_t *lx) {
    char     c    = char_at(lx, 0) & ~0x20; /* upper case */
    char     sign = char_at(lx, 1);
    uint32_t skip = sign == '+' || sign == '-' ? 2 : 1;
    if ((c != 'E' && c != 'D') || !is_digit(char_at(lx, skip))) {
        return 0;
    }
    lx->state.pos += skip;

    int e = 0;
    while (is_digit(char_at(lx, 0))) {
        e = e < EXPONENT_MAX ? e * 10 + (char_at(lx, 0) - '0') : EXPONENT_MAX;
        lx->state.pos++;
    }
    return sign == '-' ? -e : e;
}

/**
 * Scans a decimal number: digits, an optional fraction, an optional
 * exponent.
 *
 * @param lx  the lexer, at the first digit or the decimal point
 * @return    a TOK_NUMBER, typed as fbc types it (decimal_kind, a suffix)
 */
static token_t scan_decimal(lexer_t *lx) {
    uint32_t start = lx->state.pos, line = lx->state.line;
    uint64_t mant = 0, exact = 0;
    int      digits = 0, exponent = 0, places = 0;
    bool     over = false;

    /* The whole part, also exactly, as long as it fits 64 bits. */
    for (; is_digit(char_at(lx, 0)); lx->state.pos++) {
        uint64_t d = (uint64_t)(char_at(lx, 0) - '0');
        lexer_add_digit(&mant, &digits, &exponent, (int)d, false);
        over  = over || exact > (UINT64_MAX - d) / 10;
        exact = exact * 10 + d;
        places += places > 0 || d != 0;
    }
    bool fraction = char_at(lx, 0) == '.';
    if (fraction) {
        for (lx->state.pos++; is_digit(char_at(lx, 0)); lx->state.pos++) {
            lexer_add_digit(&mant, &digits, &exponent, char_at(lx, 0) - '0', true);
        }
    }

    /* The value: the significant digits, scaled by the place and exponent. */
    /* One too big for a double is an infinity, as in fbc. */
    uint32_t    before = lx->state.pos;
    long double value  = lexer_scale10((long double)mant, exponent + scan_exponent(lx));
    token_t     t      = make_token(lx, TOK_NUMBER, start, line);
    t.number           = value > DBL_MAX ? __builtin_inf() : (double)value;
    t.kind = fraction || lx->state.pos != before ? TOK_DOUBLE : decimal_kind(exact, places, over);
    number_kind(&t, t.kind, exact, t.number);
    scan_suffix(lx, &t, exact);
    t.length = lx->state.pos - start;
    return t;
}

/**
 * Scans a number with a base prefix if one starts here: &H, &O, &B, $, 0x
 * or 0b followed by a digit of that base.
 *
 * @param lx   the lexer
 * @param out  receives the number
 * @return     false (scanning nothing) if no such number starts here
 */
static bool scan_prefixed(lexer_t *lx, token_t *out) {
    char     c = char_at(lx, 0), p = char_at(lx, 1) & ~0x20;
    uint32_t skip = 2, radix = 0;
    if (c == '&' || c == '0') {
        radix = p == 'H' || p == 'X' ? 16 : p == 'O' ? 8 : p == 'B' ? 2 : 0;
        radix = (c == '0' && p != 'X' && p != 'B') || (c == '&' && p == 'X') ? 0 : radix;
    } else if (c == '$') {
        radix = 16;
        skip  = 1;
    }
    if (radix == 0 || digit_value(char_at(lx, skip), radix) < 0) {
        return false;
    }

    uint32_t start = lx->state.pos;
    lx->state.pos += skip;
    *out = scan_radix(lx, start, lx->state.line, radix);
    return true;
}

/**
 * Whether a character ends a line, and so a string not closed before it.
 *
 * @param c  the character
 * @return   true if it does
 */
static bool line_ends(char c) {
    return c == '\0' || c == '\n' || c == '\r' || c == PP_NEWLINE;
}

/**
 * Scans a string in double quotes. A quote inside it is written twice; in
 * an escaped string (!"...") a backslash also takes the character after
 * it into the string, so \" is no closing quote (escape.c reads what it
 * stands for).
 *
 * A string the line ends in ends there, as in fbc (which warns).
 *
 * @param lx       the lexer, at the opening quote
 * @param escapes  whether the string is escaped
 * @return         a TOK_STRING_LITERAL whose text is what lies between the
 *                 quotes
 */
static token_t scan_string(lexer_t *lx, bool escapes) {
    uint32_t start = ++lx->state.pos, line = lx->state.line;
    bool     quotes = false;

    for (;;) {
        char c = char_at(lx, 0);
        if (line_ends(c) || (c == '"' && char_at(lx, 1) != '"')) {
            break;
        }
        quotes = quotes || c == '"';
        lx->state.pos += c == '"' || (escapes && c == '\\' && !line_ends(char_at(lx, 1))) ? 2 : 1;
    }

    token_t t = make_token(lx, TOK_STRING_LITERAL, start, line);
    t.quotes  = quotes;
    t.escapes = escapes;
    lx->state.pos += char_at(lx, 0) == '"'; /* the closing quote */
    return t;
}

/**
 * Whether a type suffix follows a name here: %, &, !, # (but not ##) or $,
 * as fbc reads one after any name or keyword (lex.bas, hReadIdentifier).
 *
 * @param lx  the lexer, just after the name
 * @return    true if one does
 */
static bool at_suffix(const lexer_t *lx) {
    char c = char_at(lx, 0);
    if (c == '#') {
        return char_at(lx, 1) != '#';
    }
    return c == '%' || c == '&' || c == '!' || c == '$';
}

/**
 * Scans a name or keyword, with an optional type suffix after it (%, &, !,
 * # or $), which fbc takes after any name and then, in its -lang fb,
 * passes over: left$ is LEFT, a% is a, PRINT# is PRINT. REM makes the rest
 * of the line a comment.
 *
 * @param lx  the lexer, at the first letter
 * @return    a keyword token, a TOK_IDENTIFIER, or a TOK_BAD (SYNTAX) for a
 *            name too long
 */
static token_t scan_name(lexer_t *lx) {
    uint32_t start = lx->state.pos, line = lx->state.line;
    while (is_name_char(char_at(lx, 0))) {
        lx->state.pos++;
    }

    uint32_t     length   = lx->state.pos - start;
    token_type_t type     = token_keyword(lx->source + start, length);
    bool         declared = lx->declared & token_runtime_bit(type);
    bool         file_bi  = lx->mode & (LEXER_COMMANDS | LEXER_FILE_BI);
    if (((token_command_only(type) || token_macro(type)) && !(lx->mode & LEXER_COMMANDS))
        || token_member_only(type) || (token_file_bi(type) && !file_bi && !declared)
        || (token_declared_only(type) && !declared)) {
        type = TOK_IDENTIFIER; /* a name in a program (lexer_mode) */
    }
    if (type == TOK_REM) {
        skip_to_line_end(lx);
        return scan_token(lx);
    }

    /* The suffix is not part of the name. */
    bool suffixed = at_suffix(lx);
    lx->state.pos += suffixed;
    if (length > BASIC_NAME_MAX) {
        return make_error(lx, BASIC_ERR_SYNTAX, start, line);
    }
    token_t t  = make_token(lx, type, start, line);
    t.length   = length;
    t.suffixed = suffixed;
    t.macro    = start >= 2 && lx->source[start - 1] == 'M' && lx->source[start - 2] == PP_MARK;
    return t;
}

/**
 * The token for a comparison: <, <=, <>, > or >=.
 *
 * @param lx  the lexer, just after the "<" or ">"
 * @param c   which of the two it was
 * @return    the comparison's token, taking a second character if it belongs
 */
static token_type_t comparison(lexer_t *lx, char c) {
    char d = char_at(lx, 0);
    if (c == '<' && (d == '>' || d == '=')) {
        lx->state.pos++;
        return d == '>' ? TOK_UNEQUAL : TOK_LESS_EQUAL;
    }
    if (c == '>' && d == '=') {
        lx->state.pos++;
        return TOK_GREATER_EQUAL;
    }
    return c == '<' ? TOK_LESS : TOK_GREATER;
}

/**
 * The token for an operator or punctuation character.
 *
 * @param lx  the lexer, just after the character
 * @param c   the character
 * @return    its token, or TOK_STRAY for a character BASIC does not use
 */
static token_type_t symbol(lexer_t *lx, char c) {
    switch (c) {
    case ':':
        return TOK_COLON;
    case ',':
        return TOK_COMMA;
    case ';':
        return TOK_SEMICOLON;
    case '(':
        return TOK_PAREN_OPEN;
    case ')':
        return TOK_PAREN_CLOSE;
    case '{':
        return TOK_BRACE_OPEN;
    case '}':
        return TOK_BRACE_CLOSE;
    case '[':
        return TOK_BRACKET_OPEN;
    case ']':
        return TOK_BRACKET_CLOSE;
    case '#':
        return TOK_HASH;
    case '.':
        return TOK_DOT;
    case '?':
        return TOK_PRINT;
    case '=':
        /* "=>" is FreeBASIC's other "=" of an assignment or a starting
         * value, no comparison: a TOK_EQUAL two characters long. */
        lx->state.pos += char_at(lx, 0) == '>';
        return TOK_EQUAL;
    case '+':
        return TOK_PLUS;
    case '-':
        if (char_at(lx, 0) == '>') {
            lx->state.pos++;
            return TOK_ARROW;
        }
        return TOK_MINUS;
    case '@':
        return TOK_AT;
    case '*':
        return TOK_STAR;
    case '/':
        return TOK_SLASH;
    case '\\':
        return TOK_BACKSLASH;
    case '^':
        return TOK_CARET;
    case '&':
        return TOK_AMPERSAND;
    case '<':
    case '>':
        return comparison(lx, c);
    default:
        return TOK_STRAY;
    }
}

/**
 * Scans the next token from the scanning position.
 *
 * @param lx  the lexer
 * @return    the token; TOK_SOURCE_END at the end (again and again)
 */
static token_t scan_token(lexer_t *lx) {
    uint32_t           start = lx->state.pos, line = lx->state.line;
    basic_error_code_t error = skip_blanks(lx);
    if (error != BASIC_OK) {
        return make_error(lx, error, start, line);
    }

    /* Words, numbers and strings. */
    char    c = char_at(lx, 0);
    token_t t;
    start = lx->state.pos;
    line  = lx->state.line;
    if (start >= lx->length || (lx->halt && lx->source + start >= lx->halt)) {
        return make_token(lx, TOK_SOURCE_END, start, line);
    }
    /* A name starts with a letter or "_" ("_" alone is a line continuation,
     * skipped above). */
    if (is_letter(c) || c == '_') {
        return scan_name(lx);
    }
    if (scan_prefixed(lx, &t)) {
        return t;
    }
    if (is_digit(c) || (c == '.' && is_digit(char_at(lx, 1)))) {
        return scan_decimal(lx);
    }
    /* A string, also with "$" before it (FreeBASIC's string without
     * escapes, as every string is without "!"), or with "!" before it,
     * escaped. */
    bool escapes = c == '!' && char_at(lx, 1) == '"';
    if ((c == '$' || escapes) && char_at(lx, 1) == '"') {
        lx->state.pos++;
        c = '"';
    }
    if (c == '"') {
        return scan_string(lx, escapes);
    }

    /* A newline (a #MACRO's lines are on one: PP_NEWLINE), or an operator
     * or punctuation. */
    lx->state.pos++;
    if (c == '\n' || c == PP_NEWLINE) {
        lx->state.line += c == '\n';
        return make_token(lx, TOK_NEWLINE, start, line);
    }
    return make_token(lx, symbol(lx, c), start, line);
}

/**
 * Starts lexing a source text: scans the first two tokens ahead.
 *
 * @param lx      the lexer
 * @param source  the text (not NUL-terminated); it must stay in place while
 *                the lexer is used, as tokens point into it
 * @param length  its length in bytes
 * @param errors  where lexer_next and lexer_match raise errors to
 */
void lexer_init(lexer_t *lx, const char *source, uint32_t length, basic_error_t *errors) {
    lexer_init_at(lx, source, length, 1, errors);
}

/**
 * Starts reading a text whose first line has a number other than 1 (a
 * file a program #INCLUDEs: BASIC_LINE).
 *
 * @param lx          the lexer
 * @param source      the text
 * @param length      its length
 * @param first_line  the first line's number
 * @param errors      where errors are raised to
 */
void lexer_init_at(lexer_t *lx, const char *source, uint32_t length, uint32_t first_line,
                   basic_error_t *errors) {
    bool inside     = errors->halt >= source && errors->halt <= source + length;
    lx->source      = source;
    lx->length      = length;
    lx->errors      = errors;
    lx->halt        = errors->halt && inside ? errors->halt : NULL;
    lx->mode        = LEXER_COMMANDS;
    lx->declared    = 0;
    lx->state       = (lexer_state_t){ 0 };
    lx->state.line  = first_line;
    lx->state.next  = scan_token(lx);
    lx->state.after = scan_token(lx);
}

/**
 * Sets which words are keywords besides FreeBASIC's: SIXTYFOUR OS's
 * commands at READY. (LEXER_COMMANDS, as a lexer starts), and in a program
 * the functions of file.bi once it is included (LEXER_FILE_BI). The two
 * tokens already scanned ahead are scanned again.
 *
 * @param lx    the lexer
 * @param mode  LEXER_COMMANDS and LEXER_FILE_BI
 */
void lexer_mode(lexer_t *lx, uint32_t mode) {
    /* A string's text starts after its opening quote, an escaped one's
     * after the "!" before it. */
    token_t  next   = lx->state.next;
    uint32_t before = next.type == TOK_STRING_LITERAL ? 1u + next.escapes : 0u;
    lx->mode        = mode;
    lx->state.pos   = next.offset - before;
    lx->state.line  = lx->state.next.line;
    lx->state.next  = scan_token(lx);
    lx->state.after = scan_token(lx);
}

/**
 * Makes one of file.bi's or datetime.bi's functions a keyword from here on, as its DECLARE
 * with fbc's ALIAS makes it known in FreeBASIC (token_runtime_alias). The
 * two tokens already scanned ahead are scanned again.
 *
 * @param lx    the lexer
 * @param type  the function's token
 */
void lexer_declare(lexer_t *lx, token_type_t type) {
    lx->declared |= token_runtime_bit(type);
    lexer_mode(lx, lx->mode);
}

/**
 * The next token, without taking it.
 *
 * @param lx  the lexer
 * @return    the token (TOK_BAD too: only taking it raises the error)
 */
token_t lexer_peek(const lexer_t *lx) {
    return lx->state.next;
}

/**
 * Whether the source has been read up to where it was stopped for a parse
 * error found before (basic_error_t's halt): it ends there.
 *
 * @param lx  the lexer
 * @return    true if it has
 */
bool lexer_halted(const lexer_t *lx) {
    return lx->halt && lx->state.next.type == TOK_SOURCE_END;
}

/**
 * Whether the next token is "=>", FreeBASIC's other "=" of an assignment,
 * which is no comparison.
 *
 * @param lx  the lexer
 * @return    true if it is
 */
bool lexer_at_arrow(const lexer_t *lx) {
    return lx->state.next.type == TOK_EQUAL && lx->state.next.length == 2;
}

/**
 * The line fbc reports an error on that it finds now, past what was
 * taken: the next token's, where its lexer stands (in 1 + _ / "a", the
 * second line).
 *
 * @param lx  the lexer
 * @return    the line
 */
uint32_t lexer_report_line(const lexer_t *lx) {
    return lx->state.next.line;
}

/**
 * The type of the token after the next one, without taking anything.
 *
 * @param lx  the lexer
 * @return    its type
 */
token_type_t lexer_lookahead(const lexer_t *lx) {
    return lx->state.after.type;
}

/**
 * Takes the next token. A token the lexer could not read raises its error.
 *
 * @param lx  the lexer
 * @return    the token
 */
token_t lexer_next(lexer_t *lx) {
    token_t t = lx->state.next;
    if (t.type == TOK_BAD) {
        lx->errors->position = lx->source + t.offset;
        basic_raise(lx->errors, (basic_error_code_t)t.error, t.line);
    }

    lx->state.next  = lx->state.after;
    lx->state.after = scan_token(lx);
    return t;
}

/**
 * The error for a token missing where one of a type must be: fbc's
 * "Expected ..." for the tokens it names (parser-*.bas, hMatchExpr and
 * the like), SYNTAX for the others.
 *
 * @param type  the type wanted
 * @return      the error
 */
static basic_error_code_t expected_error(token_type_t type) {
    switch (type) {
    case TOK_PAREN_CLOSE:
        return BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS;
    case TOK_EQUAL:
        return BASIC_ERR_EXPECTED_EQUAL;
    case TOK_THEN:
        return BASIC_ERR_EXPECTED_THEN;
    case TOK_TO:
        return BASIC_ERR_EXPECTED_TO;
    case TOK_COMMA:
        return BASIC_ERR_EXPECTED_COMMA;
    case TOK_MINUS:
        return BASIC_ERR_EXPECTED_MINUS;
    case TOK_IDENTIFIER:
        return BASIC_ERR_EXPECTED_IDENTIFIER;
    default:
        return BASIC_ERR_SYNTAX;
    }
}

/**
 * Takes the next token, which must be of a given type.
 *
 * @param lx    the lexer
 * @param type  the type it must have
 * @return      the token; any other raises fbc's error for the one missing
 *              (or its own error if the lexer could not read it). Where
 *              the source was stopped (lexer_halted), it is taken as there,
 *              unless it would be a name or value to make up
 */
token_t lexer_match(lexer_t *lx, token_type_t type) {
    token_t t = lx->state.next;
    if (lexer_halted(lx) && type != TOK_IDENTIFIER && type != TOK_NUMBER
        && type != TOK_STRING_LITERAL) {
        t.type = type;
        return t;
    }
    if (t.type != type && t.type != TOK_BAD) {
        lx->errors->position = lx->source + t.offset;
        basic_raise(lx->errors, expected_error(type), t.line);
    }
    return lexer_next(lx);
}

/**
 * Takes the next token if it is of a given type.
 *
 * @param lx    the lexer
 * @param type  the type wanted
 * @param out   receives the token if taken; may be NULL
 * @return      true if it was of that type and has been taken
 */
bool lexer_optional_match(lexer_t *lx, token_type_t type, token_t *out) {
    if (lx->state.next.type != type) {
        return false;
    }

    token_t t = lexer_next(lx);
    if (out) {
        *out = t;
    }
    return true;
}

/**
 * The line the next token is on, for errors.
 *
 * @param lx  the lexer
 * @return    the line, from 1
 */
uint32_t lexer_line(const lexer_t *lx) {
    return lx->state.next.line;
}

/**
 * Whether a character ends a bare word: a blank, the end of the line or
 * of the statement, or a comment.
 *
 * @param c  the character; 0 past the end of the source
 * @return   true if it does
 */
static bool ends_word(char c) {
    return c == 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ':' || c == '\'';
}

/**
 * Whether a character may be in a bare word: not a quote, a parenthesis
 * or a comma, which belong to expressions.
 *
 * @param c  the character
 * @return   true if it may
 */
static bool word_char(char c) {
    return c != '"' && c != '(' && c != ')' && c != ',';
}

/**
 * Takes a bare word, such as a path after KILL (KILL GAMES/OLD.BAS, NAME
 * A.TXT, B.TXT): the characters from the next token on up to a blank or a comma,
 * if after it the statement ends or a comma follows. Anything else, such
 * as a string or an expression, is left for the parser.
 *
 * @param lx      the lexer
 * @param start   receives where the word starts in the source
 * @param length  receives its length
 * @return        true if a word was taken
 */
bool lexer_word(lexer_t *lx, uint32_t *start, uint32_t *length) {
    uint32_t from = lx->state.next.offset;
    uint32_t end  = from;
    while (end < lx->length && !ends_word(lx->source[end]) && lx->source[end] != ',') {
        if (!word_char(lx->source[end])) {
            return false;
        }
        end++;
    }

    /* After the word and its blanks, the statement must end, or the next
     * value follow a comma. */
    uint32_t rest = end;
    while (rest < lx->length && (lx->source[rest] == ' ' || lx->source[rest] == '\t')) {
        rest++;
    }
    char after = rest < lx->length ? lx->source[rest] : 0;
    if (end == from || !(ends_word(after) || after == ',')) {
        return false;
    }

    /* Go on scanning from just after the word. */
    lx->state.pos   = end;
    lx->state.line  = lx->state.next.line;
    lx->state.next  = scan_token(lx);
    lx->state.after = scan_token(lx);
    *start          = from;
    *length         = end - from;
    return true;
}

/**
 * Remembers where the lexer is, to come back with lexer_restore.
 *
 * @param lx  the lexer
 * @return    its state
 */
lexer_state_t lexer_save(const lexer_t *lx) {
    return lx->state;
}

/**
 * Goes back to where lexer_save was called.
 *
 * @param lx     the lexer
 * @param state  what lexer_save returned
 */
void lexer_restore(lexer_t *lx, lexer_state_t state) {
    lx->state = state;
}
