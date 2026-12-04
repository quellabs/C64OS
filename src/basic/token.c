#include "basic/token.h"

#define BASIC_KEYWORD_ENTRY(name, text, dollar) { text, TOK_##name, dollar },

typedef struct {
    const char  *text;
    token_type_t type;
    bool         dollar; /* may be written with "$" */
} keyword_t;

/* The keywords in ASCII order, for a binary search. */
static const keyword_t keywords[] = { BASIC_KEYWORDS(BASIC_KEYWORD_ENTRY) };

#define KEYWORD_COUNT (sizeof keywords / sizeof keywords[0])

_Static_assert(KEYWORD_COUNT == TOK_KEYWORD_END - TOK_KEYWORD_FIRST, "a table entry per keyword");

/* The names of the tokens that are not keywords, for messages and tests. */
static const char *const symbol_names[] = {
    [TOK_NONE]             = "NONE",
    [TOK_SOURCE_END]       = "END OF FILE",
    [TOK_ERROR]            = "ERROR",
    [TOK_NEWLINE]          = "NEWLINE",
    [TOK_COLON]            = ":",
    [TOK_COMMA]            = ",",
    [TOK_SEMICOLON]        = ";",
    [TOK_PAREN_OPEN]       = "(",
    [TOK_PAREN_CLOSE]      = ")",
    [TOK_BRACE_OPEN]       = "{",
    [TOK_BRACE_CLOSE]      = "}",
    [TOK_HASH]             = "#",
    [TOK_DOT]              = ".",
    [TOK_PLUS]             = "+",
    [TOK_MINUS]            = "-",
    [TOK_STAR]             = "*",
    [TOK_SLASH]            = "/",
    [TOK_BACKSLASH]        = "\\",
    [TOK_CARET]            = "^",
    [TOK_AMPERSAND]        = "&",
    [TOK_EQUAL]            = "=",
    [TOK_UNEQUAL]          = "<>",
    [TOK_LESS]             = "<",
    [TOK_GREATER]          = ">",
    [TOK_LESS_EQUAL]       = "<=",
    [TOK_GREATER_EQUAL]    = ">=",
    [TOK_PLUS_ASSIGN]      = "+=",
    [TOK_MINUS_ASSIGN]     = "-=",
    [TOK_STAR_ASSIGN]      = "*=",
    [TOK_SLASH_ASSIGN]     = "/=",
    [TOK_BACKSLASH_ASSIGN] = "\\=",
    [TOK_CARET_ASSIGN]     = "^=",
    [TOK_AMPERSAND_ASSIGN] = "&=",
    [TOK_NUMBER]           = "NUMBER",
    [TOK_STRING_LITERAL]   = "STRING LITERAL",
    [TOK_IDENTIFIER]       = "NAME",
};

#define SYMBOL_COUNT (sizeof symbol_names / sizeof symbol_names[0])

/**
 * Compares a word with a keyword's spelling, ignoring case.
 *
 * @param text     the word
 * @param length   its length
 * @param keyword  the keyword's spelling, in capitals, NUL-terminated
 * @return         below 0, 0 or above 0 as the word sorts before, equal to
 *                 or after the keyword
 */
static int compare_word(const char *text, uint32_t length, const char *keyword) {
    for (uint32_t i = 0; i < length; i++) {
        char c = text[i] >= 'a' && text[i] <= 'z' ? (char)(text[i] - 'a' + 'A') : text[i];
        if (keyword[i] == '\0' || c != keyword[i]) {
            return keyword[i] == '\0' ? 1 : c - keyword[i];
        }
    }
    return keyword[length] == '\0' ? 0 : -1;
}

/**
 * Looks a word up among the keywords, ignoring case.
 *
 * @param text            the word (not NUL-terminated)
 * @param length          its length
 * @param dollar_allowed  receives whether the keyword may be written with
 *                        "$"; may be NULL
 * @return                the keyword's token, or TOK_IDENTIFIER if the word
 *                        is not a keyword
 */
token_type_t token_keyword(const char *text, uint32_t length, bool *dollar_allowed) {
    uint32_t low = 0, high = KEYWORD_COUNT;

    /* Halve the range until the word is found or the range is empty. */
    while (low < high) {
        uint32_t mid = (low + high) / 2;
        int      cmp = compare_word(text, length, keywords[mid].text);
        if (cmp == 0) {
            if (dollar_allowed) {
                *dollar_allowed = keywords[mid].dollar;
            }
            return keywords[mid].type;
        }
        if (cmp < 0) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return TOK_IDENTIFIER;
}

/**
 * A token type's name, for messages and tests: the keyword's spelling, the
 * symbol itself, or a description such as "NUMBER".
 *
 * @param type  the token type
 * @return      its name; "?" for a value that is no token type
 */
const char *token_name(token_type_t type) {
    uint32_t i = (uint32_t)type;

    if (i < SYMBOL_COUNT) {
        return symbol_names[i] ? symbol_names[i] : "?";
    }
    if (i >= TOK_KEYWORD_FIRST && i < TOK_KEYWORD_END) {
        return keywords[i - TOK_KEYWORD_FIRST].text;
    }
    return "?";
}
