/*
 * Tests for BASIC's lexer and tokens (src/basic/lexer.c, token.c), and for
 * raising errors through it (errors.c, jump.asm).
 */
#include <stdarg.h>
#include <string.h>
#include "test.h"
#include "basic/lexer.h"

static basic_error_t errors;

/**
 * Starts a lexer on a NUL-terminated string.
 *
 * @param lx   the lexer
 * @param src  the source text
 */
static void start(lexer_t *lx, const char *src) {
    lexer_init(lx, src, (uint32_t)strlen(src), &errors);
}

/**
 * Whether a source text lexes to exactly the given token types, then the end.
 *
 * @param src  the source text
 * @param ...  the expected types, ended by TOK_SOURCE_END
 * @return     true if they all match (peeking only, so errors do not raise)
 */
static bool lexes_to(const char *src, ...) {
    lexer_t lx;
    va_list ap;
    bool    ok = true;

    start(&lx, src);
    va_start(ap, src);
    for (;;) {
        token_type_t want = (token_type_t)va_arg(ap, int);
        token_t      got  = lexer_peek(&lx);
        ok                = ok && got.type == want;
        if (want == TOK_SOURCE_END || got.type == TOK_BAD || got.type == TOK_SOURCE_END) {
            ok = ok && want == got.type;
            break;
        }
        lexer_next(&lx);
    }
    va_end(ap);
    return ok;
}

/**
 * The first token of a source text.
 *
 * @param src  the source text
 * @return     the token
 */
static token_t first(const char *src) {
    lexer_t lx;
    start(&lx, src);
    return lexer_peek(&lx);
}

/**
 * Whether a source text is one number token with the given value.
 *
 * @param src    the source text
 * @param value  the value it should have
 * @return       true if it is, with nothing after it
 */
static bool number_is(const char *src, double value) {
    lexer_t lx;
    start(&lx, src);
    return lexer_peek(&lx).type == TOK_NUMBER && lexer_peek(&lx).number == value
        && lexer_lookahead(&lx) == TOK_SOURCE_END;
}

/**
 * Whether a source text's first token is an error with the given code.
 *
 * @param src   the source text
 * @param code  the error expected
 * @return      true if it is
 */
static bool error_is(const char *src, basic_error_code_t code) {
    token_t t = first(src);
    return t.type == TOK_BAD && t.error == (uint32_t)code;
}

/**
 * The keyword table: sorted, every keyword found again by its spelling, in
 * any case.
 */
static void test_keywords(void) {
    for (int t = TOK_KEYWORD_FIRST; t < TOK_KEYWORD_END; t++) {
        const char *name = token_name((token_type_t)t);
        CHECK((int)token_keyword(name, (uint32_t)strlen(name)) == t);
        if (t > TOK_KEYWORD_FIRST) {
            CHECK(strcmp(token_name((token_type_t)(t - 1)), name) < 0);
        }
    }
    CHECK(token_keyword("print", 5) == TOK_PRINT);
    CHECK(token_keyword("Print", 5) == TOK_PRINT);
    CHECK(token_keyword("PRINTX", 6) == TOK_IDENTIFIER);
    CHECK(token_keyword("PRIN", 4) == TOK_IDENTIFIER);
    CHECK(token_keyword("peek32", 6) == TOK_PEEK32);
    CHECK(token_keyword("A", 1) == TOK_IDENTIFIER);
    CHECK(token_keyword("ZZZ", 3) == TOK_IDENTIFIER);
}

/**
 * The prompt examples from docs/basic.md.
 */
static void test_spec_examples(void) {
    CHECK(lexes_to("PRINT \"HELLO\"", TOK_PRINT, TOK_STRING_LITERAL, TOK_SOURCE_END));
    CHECK(lexes_to("FOR i AS INTEGER = 1 TO 10: PRINT i; i * i: NEXT", TOK_FOR, TOK_IDENTIFIER,
                   TOK_AS, TOK_INTEGER, TOK_EQUAL, TOK_NUMBER, TOK_TO, TOK_NUMBER, TOK_COLON,
                   TOK_PRINT, TOK_IDENTIFIER, TOK_SEMICOLON, TOK_IDENTIFIER, TOK_STAR,
                   TOK_IDENTIFIER, TOK_COLON, TOK_NEXT, TOK_SOURCE_END));
    CHECK(lexes_to("VAR x = 7: IF x > 5 THEN PRINT \"BIG\" ELSE PRINT \"SMALL\"", TOK_VAR,
                   TOK_IDENTIFIER, TOK_EQUAL, TOK_NUMBER, TOK_COLON, TOK_IF, TOK_IDENTIFIER,
                   TOK_GREATER, TOK_NUMBER, TOK_THEN, TOK_PRINT, TOK_STRING_LITERAL, TOK_ELSE, TOK_PRINT,
                   TOK_STRING_LITERAL, TOK_SOURCE_END));
    CHECK(lexes_to("POKE32 $1004, RGB(255, 0, 0)", TOK_POKE32, TOK_NUMBER, TOK_COMMA, TOK_RGB,
                   TOK_PAREN_OPEN, TOK_NUMBER, TOK_COMMA, TOK_NUMBER, TOK_COMMA, TOK_NUMBER,
                   TOK_PAREN_CLOSE, TOK_SOURCE_END));
    CHECK(lexes_to("OPEN \"SCORES.TXT\" FOR INPUT AS #1", TOK_OPEN, TOK_STRING_LITERAL, TOK_FOR,
                   TOK_INPUT, TOK_AS, TOK_HASH, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(lexes_to("print \"x\": Print 1", TOK_PRINT, TOK_STRING_LITERAL, TOK_COLON, TOK_PRINT,
                   TOK_NUMBER, TOK_SOURCE_END));
}

/**
 * Decimal numbers, exponents, and the limits of a double.
 */
static void test_decimal(void) {
    CHECK(number_is("42", 42));
    CHECK(number_is("3.5", 3.5));
    CHECK(number_is(".5", 0.5));
    CHECK(number_is("0.1", 0.1));
    CHECK(number_is("3.14159", 3.14159));
    CHECK(number_is("0.005", 0.005));
    CHECK(number_is("1.5E3", 1500));
    CHECK(number_is("1e-3", 0.001));
    CHECK(number_is("1E+2", 100));
    CHECK(number_is("1D2", 100));
    CHECK(number_is("007", 7));
    CHECK(number_is("9007199254740993", 9007199254740992.0)); /* 2^53 + 1 rounds */
    CHECK(number_is("123456789012345678901234", 123456789012345678901234.0));
    CHECK(number_is("1E308", 1e308));
    CHECK(number_is("1E-400", 0));
    CHECK(number_is("1E400", __builtin_inf())); /* too big for a double: infinite, as in fbc */
    CHECK(lexes_to("1E", TOK_NUMBER, TOK_IDENTIFIER, TOK_SOURCE_END)); /* E without digits is a name */
}

/**
 * Hex, octal and binary numbers, in every spelling.
 */
static void test_radix(void) {
    CHECK(number_is("&HFF", 255));
    CHECK(number_is("&hff", 255));
    CHECK(number_is("&O17", 15));
    CHECK(number_is("&B101", 5));
    CHECK(number_is("$FF", 255));
    CHECK(number_is("$10000", 65536));
    CHECK(number_is("0xFF", 255));
    CHECK(number_is("0XfF", 255));
    CHECK(number_is("0b101", 5));
    CHECK(number_is("&HFFFFFFFFFFFFFFFF", -1.0));
    CHECK(error_is("&H1FFFFFFFFFFFFFFFF", BASIC_ERR_OVERFLOW));
    CHECK(lexes_to("$", TOK_STRAY, TOK_SOURCE_END)); /* the parser says what it wants there */
    CHECK(lexes_to("a&h", TOK_IDENTIFIER, TOK_IDENTIFIER, TOK_SOURCE_END)); /* a&, as fbc */
    CHECK(lexes_to("a & \"x\"", TOK_IDENTIFIER, TOK_AMPERSAND, TOK_STRING_LITERAL, TOK_SOURCE_END));
    CHECK(lexes_to("0.5", TOK_NUMBER, TOK_SOURCE_END));
}

/**
 * Strings: their text, doubled quotes, a missing closing quote (the line
 * end closes it, as in fbc), and escaped strings, in which \" is no
 * closing quote.
 */
static void test_strings(void) {
    const char *src = "\"HELLO\"";
    token_t     t   = first(src);
    CHECK(t.type == TOK_STRING_LITERAL && t.length == 5 && memcmp(src + t.offset, "HELLO", 5) == 0);
    CHECK(!t.quotes);

    src = "\"SAY \"\"HI\"\"\"";
    t   = first(src);
    CHECK(t.type == TOK_STRING_LITERAL && t.quotes && t.length == 10);
    CHECK(first("\"\"").type == TOK_STRING_LITERAL && first("\"\"").length == 0);
    t = first("\"ABC");
    CHECK(t.type == TOK_STRING_LITERAL && t.length == 3);
    CHECK(lexes_to("\"ABC\nPRINT", TOK_STRING_LITERAL, TOK_NEWLINE, TOK_PRINT, TOK_SOURCE_END));

    src = "!\"A\\\"B\"";
    t   = first(src);
    CHECK(t.type == TOK_STRING_LITERAL && t.escapes && t.length == 4);
    CHECK(!first("$\"A\"").escapes && !first("\"A\\\"").escapes);
    CHECK(lexes_to("\"A\\\" B\"", TOK_STRING_LITERAL, TOK_IDENTIFIER, TOK_STRING_LITERAL,
                   TOK_SOURCE_END));
    CHECK(lexes_to("A!\"X\"", TOK_IDENTIFIER, TOK_STRING_LITERAL, TOK_SOURCE_END));
    CHECK(first("!\"\\").length == 1); /* a backslash at the line end is the last */
    CHECK(lexes_to("\"IT'S\"", TOK_STRING_LITERAL, TOK_SOURCE_END)); /* no comment inside a string */
}

/**
 * Comments of all three kinds, and the lines they span.
 */
static void test_comments(void) {
    lexer_t lx;

    CHECK(lexes_to("PRINT 1 ' a comment", TOK_PRINT, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(lexes_to("PRINT 1: REM a comment", TOK_PRINT, TOK_NUMBER, TOK_COLON, TOK_SOURCE_END));
    CHECK(lexes_to("rem\nPRINT", TOK_NEWLINE, TOK_PRINT, TOK_SOURCE_END));
    CHECK(lexes_to("REMARK = 1", TOK_IDENTIFIER, TOK_EQUAL, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(lexes_to("/' one /' two '/ still '/ PRINT", TOK_PRINT, TOK_SOURCE_END));
    CHECK(error_is("/' never closed", BASIC_ERR_SYNTAX));

    /* A block comment over two lines is no line end, but moves the line on. */
    start(&lx, "PRINT /' a\nb '/ 1");
    lexer_next(&lx);
    CHECK(lexer_peek(&lx).type == TOK_NUMBER && lexer_line(&lx) == 2);
}

/**
 * Line continuations and line numbers.
 */
static void test_lines(void) {
    lexer_t lx;

    CHECK(lexes_to("PRINT 1, _\n 2", TOK_PRINT, TOK_NUMBER, TOK_COMMA, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(lexes_to("PRINT 1, _ ' more\r\n 2", TOK_PRINT, TOK_NUMBER, TOK_COMMA, TOK_NUMBER,
                   TOK_SOURCE_END));
    CHECK(lexes_to("PRINT _ x", TOK_PRINT, TOK_BAD));
    CHECK(lexes_to("a_b", TOK_IDENTIFIER, TOK_SOURCE_END));

    /* Newlines, LF or CR LF, are tokens; each moves the line on. */
    start(&lx, "A\nB\r\nC");
    CHECK(lexer_line(&lx) == 1);
    lexer_next(&lx);
    CHECK(lexer_peek(&lx).type == TOK_NEWLINE);
    lexer_next(&lx);
    CHECK(lexer_line(&lx) == 2);
    lexer_next(&lx);
    lexer_next(&lx);
    CHECK(lexer_peek(&lx).type == TOK_IDENTIFIER && lexer_line(&lx) == 3);
}

/**
 * Operators, compound assignments and punctuation.
 */
static void test_operators(void) {
    CHECK(lexes_to("+ - * / \\ ^ & = <> < > <= >=", TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH,
                   TOK_BACKSLASH, TOK_CARET, TOK_AMPERSAND, TOK_EQUAL, TOK_UNEQUAL, TOK_LESS,
                   TOK_GREATER, TOK_LESS_EQUAL, TOK_GREATER_EQUAL, TOK_SOURCE_END));
    /* A compound assignment is its operator and "=", as for FreeBASIC. */
    CHECK(lexes_to("x += 1: s &= \"!\"", TOK_IDENTIFIER, TOK_PLUS, TOK_EQUAL, TOK_NUMBER,
                   TOK_COLON, TOK_IDENTIFIER, TOK_AMPERSAND, TOK_EQUAL, TOK_STRING_LITERAL,
                   TOK_SOURCE_END));
    CHECK(lexes_to("a SHL b SHR c EQV d IMP e ANDALSO f ORELSE g", TOK_IDENTIFIER, TOK_SHL,
                   TOK_IDENTIFIER, TOK_SHR, TOK_IDENTIFIER, TOK_EQV, TOK_IDENTIFIER, TOK_IMP,
                   TOK_IDENTIFIER, TOK_ANDALSO, TOK_IDENTIFIER, TOK_ORELSE, TOK_IDENTIFIER,
                   TOK_SOURCE_END));
    CHECK(lexes_to("OPERATOR V.CAST LET", TOK_OPERATOR, TOK_IDENTIFIER, TOK_DOT, TOK_CAST,
                   TOK_LET, TOK_SOURCE_END));
    CHECK(lexes_to("IF a=-1", TOK_IF, TOK_IDENTIFIER, TOK_EQUAL, TOK_MINUS, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(lexes_to("? 2 + 3", TOK_PRINT, TOK_NUMBER, TOK_PLUS, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(lexes_to("@ ~ | !", TOK_AT, TOK_STRAY, TOK_STRAY, TOK_STRAY, TOK_SOURCE_END));
    CHECK(lexes_to("p->x - >", TOK_IDENTIFIER, TOK_ARROW, TOK_IDENTIFIER, TOK_MINUS, TOK_GREATER,
                   TOK_SOURCE_END));

    /* A "." between names is a record's field; before a digit, a number. */
    CHECK(lexes_to("r(1).spot.x = .5", TOK_IDENTIFIER, TOK_PAREN_OPEN, TOK_NUMBER,
                   TOK_PAREN_CLOSE, TOK_DOT, TOK_IDENTIFIER, TOK_DOT, TOK_IDENTIFIER, TOK_EQUAL,
                   TOK_NUMBER, TOK_SOURCE_END));
}

/**
 * Names: a type suffix after any name, which it is not part of (as in
 * fbc), and the length limit.
 */
static void test_names(void) {
    token_t t = first("LEFT$(s, 1)");
    CHECK(t.type == TOK_LEFT && t.suffixed && t.length == 4);
    CHECK(first("LEFT(s, 1)").type == TOK_LEFT && !first("LEFT(s, 1)").suffixed);
    CHECK(first("chr$(34)").type == TOK_CHR);
    t = first("score$ = 1");
    CHECK(t.type == TOK_IDENTIFIER && t.suffixed && t.length == 5);
    t = first("PRINT$ 1");
    CHECK(t.type == TOK_PRINT && t.suffixed && t.length == 5);

    /* %, &, !, # and $ are suffixes; ## is not. */
    t = first("a% = 1");
    CHECK(t.type == TOK_IDENTIFIER && t.suffixed && t.length == 1);
    CHECK(lexes_to("a& b!", TOK_IDENTIFIER, TOK_IDENTIFIER, TOK_SOURCE_END));
    CHECK(lexes_to("PRINT#1", TOK_PRINT, TOK_NUMBER, TOK_SOURCE_END));
    CHECK(first("a##").length == 1 && !first("a##").suffixed);

    /* 40 characters are fine, 41 are too many. */
    CHECK(first("abcdefghijabcdefghijabcdefghijabcdefghij").type == TOK_IDENTIFIER);
    CHECK(error_is("abcdefghijabcdefghijabcdefghijabcdefghijk", BASIC_ERR_SYNTAX));
}

/**
 * Taking tokens: errors raised on the right line, lookahead, save and restore.
 */
static void test_taking(void) {
    lexer_t                lx;
    volatile int           raised = 0;
    lexer_state_t          saved;

    /* Matching the wrong token raises a SYNTAX error on its line. */
    start(&lx, "PRINT\nGOTO");
    if (basic_setjmp(&errors.jump) == 0) {
        lexer_match(&lx, TOK_PRINT);
        lexer_match(&lx, TOK_NEWLINE);
        lexer_match(&lx, TOK_PRINT);
    } else {
        raised = 1;
    }
    CHECK(raised && errors.code == BASIC_ERR_SYNTAX && errors.line == 2);

    /* Taking a token the lexer could not read raises its own error. */
    raised = 0;
    start(&lx, "&H1FFFFFFFFFFFFFFFF");
    if (basic_setjmp(&errors.jump) == 0) {
        lexer_next(&lx);
    } else {
        raised = 1;
    }
    CHECK(raised && errors.code == BASIC_ERR_OVERFLOW && errors.line == 1);

    /* Lookahead, optional matches, and going back. */
    token_t t;
    start(&lx, "a = 1");
    CHECK(lexer_lookahead(&lx) == TOK_EQUAL);
    saved = lexer_save(&lx);
    CHECK(!lexer_optional_match(&lx, TOK_NUMBER, &t));
    CHECK(lexer_optional_match(&lx, TOK_IDENTIFIER, &t) && t.offset == 0);
    CHECK(lexer_optional_match(&lx, TOK_EQUAL, NULL));
    lexer_restore(&lx, saved);
    CHECK(lexer_peek(&lx).type == TOK_IDENTIFIER);
    CHECK(strcmp(basic_error_message(BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS), "OUT OF BOUNDS ARRAY ACCESS")
          == 0);
}

/**
 * Runs the lexer's tests.
 */
void test_lexer(void) {
    test_keywords();
    test_spec_examples();
    test_decimal();
    test_radix();
    test_strings();
    test_comments();
    test_lines();
    test_operators();
    test_names();
    test_taking();
}
