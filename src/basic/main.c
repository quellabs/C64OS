/*
 * BASIC.PRG, for now: shows BASIC's lexer at work. Each line typed is cut
 * into tokens, which are listed with their text; an empty line ends it.
 * This is a stepping stone: the READY. loop takes its place once the parser
 * and the virtual machine exist.
 */
#include "sdk/c64os.h"
#include "basic/lexer.h"

#define LINE_MAX 256

/**
 * Prints part of a line.
 *
 * @param text    where the part starts
 * @param length  how many characters
 */
static void put_text(const char *text, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        k_putchar(text[i]);
    }
}

/**
 * Prints one token: its name, and for names, numbers and strings the text
 * as written.
 *
 * @param line  the line it came from
 * @param t     the token
 */
static void put_token(const char *line, token_t t) {
    k_puts(" ");
    k_puts(token_name(t.type));

    bool literal = t.type == TOK_IDENTIFIER || t.type == TOK_NUMBER || t.type == TOK_STRING_LITERAL;
    if (literal) {
        k_puts(" [");
        put_text(line + t.offset, t.length);
        k_puts("]");
    }
    k_puts(t.dollar ? "$\n" : "\n");
}

/**
 * Lists the tokens of one line, or the error that stops the lexer.
 *
 * @param line    the line
 * @param length  its length
 */
static void list_tokens(const char *line, uint32_t length) {
    basic_error_t errors = { .code = BASIC_OK };
    lexer_t       lx;

    if (basic_setjmp(&errors.jump) != 0) {
        k_puts("?");
        k_puts(basic_error_message(errors.code));
        k_puts(" ERROR\n");
        return;
    }

    lexer_init(&lx, line, length, &errors);
    while (lexer_peek(&lx).type != TOK_SOURCE_END) {
        put_token(line, lexer_next(&lx));
    }
}

/**
 * Reads lines and lists their tokens until an empty line.
 *
 * @return  0
 */
int main(void) {
    char line[LINE_MAX];

    k_puts("BASIC LEXER TEST. TYPE A LINE; AN EMPTY LINE ENDS.\n");
    for (;;) {
        int length = k_readline(line, LINE_MAX);
        if (length <= 0) {
            return 0;
        }
        list_tokens(line, (uint32_t)length);
    }
}
