/*
 * Reading the preprocessor's text (pp.h): names, blanks, strings and line
 * continuations, as BASIC's lexer reads them (lexer.c).
 */
#include "basic/preprocessor/pp.h"

/**
 * Whether a character may be part of a name: a letter, a digit or "_".
 *
 * @param c  the character
 * @return   true if it may
 */
bool pp_name_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

/**
 * Whether a name starts here: a letter, or "_" with a name's character
 * after it ("_" alone is a line continuation).
 *
 * @param text  the text
 * @param pos   the place
 * @param end   where the text ends
 * @return      true if one does
 */
bool pp_name_start(const char *text, uint32_t pos, uint32_t end) {
    char c = text[pos];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        return true;
    }
    return c == '_' && pos + 1 < end && pp_name_char(text[pos + 1]);
}

/**
 * A letter in upper case; any other character as it is.
 *
 * @param c  the character
 * @return   it in upper case
 */
char pp_upper(char c) {
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/**
 * Where the name that starts at a place ends.
 *
 * @param text  the text
 * @param pos   the name's first character
 * @param end   where the text ends
 * @return      the place after its last character
 */
uint32_t pp_name_end(const char *text, uint32_t pos, uint32_t end) {
    while (pos < end && pp_name_char(text[pos])) {
        pos++;
    }
    return pos;
}

/**
 * Where a line continuation that starts at a place ends: "_", blanks, a
 * comment maybe, and the line end, which it takes.
 *
 * @param text  the text
 * @param pos   the place, maybe at "_"
 * @param end   where the text ends
 * @return      the place after the line end; pos if none starts there
 */
uint32_t pp_continuation(const char *text, uint32_t pos, uint32_t end) {
    if (text[pos] != '_' || (pos + 1 < end && pp_name_char(text[pos + 1]))) {
        return pos;
    }
    uint32_t at = pos + 1;
    while (at < end && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r')) {
        at++;
    }
    if (at < end && text[at] == '\'') {
        while (at < end && text[at] != '\n') {
            at++;
        }
    }
    return at < end && text[at] == '\n' ? at + 1 : pos;
}

/**
 * Skips blanks and line continuations.
 *
 * @param text   the text
 * @param pos    the place
 * @param end    where the text ends
 * @param lines  counts the line ends taken (may be NULL)
 * @return       the first place after them
 */
uint32_t pp_skip_blanks(const char *text, uint32_t pos, uint32_t end, uint32_t *lines) {
    while (pos < end) {
        if (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r') {
            pos++;
            continue;
        }
        uint32_t after = pp_continuation(text, pos, end);
        if (after == pos) {
            break;
        }
        pos = after;
        if (lines) {
            (*lines)++;
        }
    }
    return pos;
}

/**
 * Whether the string whose opening quote is at a place is escaped: "!"
 * stands before it, and is no type suffix of a name or number (a!"x" is
 * a, then "x"), as the lexer reads it.
 *
 * @param text  the text
 * @param pos   the opening quote
 * @return      true if it is
 */
bool pp_escaped(const char *text, uint32_t pos) {
    return pos >= 1 && text[pos - 1] == '!' && !(pos >= 2 && pp_name_char(text[pos - 2]));
}

/**
 * Where a string in quotes that starts at a place ends: after its closing
 * quote (a quote written twice is one in it; in an escaped string, a
 * backslash takes the character after it in too), or at the line end if
 * it has none, as the lexer reads it.
 *
 * @param text  the text
 * @param pos   the opening quote
 * @param end   where the text ends
 * @return      the place after the string
 */
uint32_t pp_skip_string(const char *text, uint32_t pos, uint32_t end) {
    bool escapes = pp_escaped(text, pos);
    pos++;
    while (pos < end && text[pos] != '\n' && text[pos] != PP_NEWLINE) {
        bool taken = text[pos] == '"' || (escapes && text[pos] == '\\');
        if (taken && pos + 1 < end && (text[pos + 1] == '"' || text[pos] == '\\')
            && text[pos + 1] != '\n' && text[pos + 1] != PP_NEWLINE) {
            pos += 2;
            continue;
        }
        if (text[pos] == '"') {
            return pos + 1;
        }
        pos++;
    }
    return pos;
}

/**
 * Whether two names are the same, in either case.
 *
 * @param a         one
 * @param a_length  its length
 * @param b         the other
 * @param b_length  its length
 * @return          true if they are
 */
bool pp_same(const char *a, uint32_t a_length, const char *b, uint32_t b_length) {
    if (a_length != b_length) {
        return false;
    }
    for (uint32_t i = 0; i < a_length; i++) {
        if (pp_upper(a[i]) != pp_upper(b[i])) {
            return false;
        }
    }
    return true;
}

/**
 * Whether a name is a given word, in either case.
 *
 * @param text    the name
 * @param length  its length
 * @param word    the word, in capitals, NUL-terminated
 * @return        true if it is
 */
bool pp_word(const char *text, uint32_t length, const char *word) {
    uint32_t n = 0;
    while (word[n]) {
        n++;
    }
    return pp_same(text, length, word, n);
}
