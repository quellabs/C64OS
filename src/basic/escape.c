/*
 * A string literal's characters (escape.h), as fbc reads them: lex.bas
 * finds where the literal ends, hlp-str.bas (hReEscape, hUnescape,
 * hRemapChar) turns its escape sequences into characters.
 */
#include "basic/escape.h"

/* Where the reading of a literal's text is. */
typedef struct {
    const char *text;
    uint32_t    length;
    uint32_t    pos;
} reader_t;

/**
 * The value of a digit in a radix.
 *
 * @param c      the character
 * @param radix  2, 8, 10 or 16
 * @return       its value, or -1 if it is no digit of the radix
 */
static int digit_value(char c, uint32_t radix) {
    int d = -1;
    if (c >= '0' && c <= '9') {
        d = c - '0';
    } else if (c >= 'a' && c <= 'f') {
        d = c - 'a' + 10;
    } else if (c >= 'A' && c <= 'F') {
        d = c - 'A' + 10;
    }
    return d >= 0 && (uint32_t)d < radix ? d : -1;
}

/**
 * Reads a number of up to a count of digits, as many as there are.
 *
 * @param r      the reader, at the first digit
 * @param radix  the digits' radix
 * @param most   how many digits it takes at most
 * @return       the number, 0 if no digit is there
 */
static uint32_t read_number(reader_t *r, uint32_t radix, uint32_t most) {
    uint32_t value = 0;
    for (uint32_t i = 0; i < most && r->pos < r->length; i++) {
        int d = digit_value(r->text[r->pos], radix);
        if (d < 0) {
            break;
        }
        value = value * radix + (uint32_t)d;
        r->pos++;
    }
    return value;
}

/**
 * A character code written as a number: above 255 it is 255, as fbc
 * makes it (with a warning).
 *
 * @param value  the number
 * @return       the code
 */
static int byte(uint32_t value) {
    return value > 255 ? 255 : (int)value;
}

/**
 * The character a letter after a backslash stands for (fbc's hRemapChar):
 * \a, \b, \f, \l and \n, \r, \t and \v; any other stands for itself, so
 * \\ is a backslash, \" a quote and \' an apostrophe.
 *
 * @param c  the letter
 * @return   the character
 */
static char remapped(char c) {
    switch (c) {
    case 'a':
        return '\a';
    case 'b':
        return '\b';
    case 'f':
        return '\f';
    case 'l':
    case 'n':
        return '\n';
    case 'r':
        return '\r';
    case 't':
        return '\t';
    case 'v':
        return '\v';
    default:
        return c;
    }
}

/**
 * Reads an escape that starts \&: \&h with up to 2 hexadecimal digits,
 * \&o with up to 3 octal, \&b with up to 8 binary ones; with any other
 * letter it is that letter.
 *
 * @param r  the reader, after the "&"
 * @return   the character's code, or -1 if the text ends there
 */
static int radix_escape(reader_t *r) {
    if (r->pos >= r->length) {
        return -1;
    }
    char c = r->text[r->pos++];
    switch (c) {
    case 'h':
    case 'H':
        return byte(read_number(r, 16, 2));
    case 'o':
    case 'O':
        return byte(read_number(r, 8, 3));
    case 'b':
    case 'B':
        return byte(read_number(r, 2, 8));
    default:
        return (unsigned char)c;
    }
}

/**
 * Reads an escape sequence: up to 3 decimal digits (\65), \x with up to 2
 * hexadecimal ones, \&h, \&o or \&b (radix_escape), \u with 4 or \U with
 * 8 hexadecimal ones (a character above 255, which a STRING cannot hold,
 * is "?"), or a letter (remapped).
 *
 * @param r  the reader, after the backslash
 * @return   the character's code, or -1 if the text ends there, which ends
 *           the string, as in fbc
 */
static int escape(reader_t *r) {
    if (r->pos >= r->length) {
        return -1;
    }
    char c = r->text[r->pos++];
    if (c >= '0' && c <= '9') {
        r->pos--;
        return byte(read_number(r, 10, 3));
    }
    if (c == 'x' || c == 'X') {
        return r->pos < r->length ? byte(read_number(r, 16, 2)) : -1;
    }
    if (c == '&') {
        return radix_escape(r);
    }
    if (c == 'u' || c == 'U') {
        uint32_t code = read_number(r, 16, c == 'u' ? 4 : 8);
        return code > 255 ? '?' : (int)code;
    }
    return (unsigned char)remapped(c);
}

/**
 * A string literal's characters: a quote written twice is one, and if the
 * literal is escaped (!"..."), each escape sequence is the character it
 * stands for. The characters are never more than the text.
 *
 * @param text     the text between the quotes, as written
 * @param length   its length
 * @param escapes  whether it is escaped
 * @param out      gets the characters, room for length of them
 * @return         how many there are
 */
uint32_t escape_string(const char *text, uint32_t length, bool escapes, char *out) {
    reader_t r = { text, length, 0 };
    uint32_t n = 0;
    while (r.pos < length) {
        char c = text[r.pos++];
        if (c == '"') {
            r.pos++; /* the second of the two */
        } else if (c == '\\' && escapes) {
            int code = escape(&r);
            if (code < 0) {
                break;
            }
            c = (char)code;
        }
        out[n++] = c;
    }
    return n;
}
