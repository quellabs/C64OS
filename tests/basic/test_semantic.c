/*
 * Tests for BASIC's semantic analysis (src/basic/semantic.c, symbols.c,
 * builtins.c and the passes in visitors/): programs that must pass, and
 * ones that must raise a given error on a given line.
 */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "basic/parser.h"
#include "basic/semantic.h"

static uint8_t       tree_memory[256 * 1024];
static uint8_t       symbol_memory[64 * 1024];
static basic_error_t errors;
static ast_node_t   *program;
static symbols_t     symbols;
static ast_arena_t   symbol_arena;

/**
 * Parses and analyses a source text, as the session does (check_line):
 * after REPARSE only parsed, to the cut.
 *
 * @param src     the source text
 * @param prompt  true for a line at READY.
 * @param arena   where the tree goes
 * @param p       the parser to use
 * @param s       the analysis to use
 * @return        its tree
 */
static ast_node_t *check(const char *src, bool prompt, ast_arena_t *arena, parser_t *p,
                         semantic_t *s) {
    errors.position = NULL;
    ast_arena_init(arena, tree_memory, sizeof tree_memory, &errors);
    parser_init(p, src, (uint32_t)strlen(src), prompt, arena, &errors);
    semantic_init(s, &symbols, arena, prompt, &errors);
    ast_node_t *tree = parser_parse(p);
    errors.position  = NULL;
    if (errors.cut) {
        basic_raise(&errors, BASIC_ERR_SYNTAX, errors.line);
    }
    semantic_analyze(s, tree);
    return tree;
}

/**
 * Parses and analyzes a source text with the given symbols: the main
 * program's, or the prompt's.
 *
 * @param src     the source text
 * @param prompt  true for a line at READY.
 * @return        true if it passed; program holds its tree
 */
static bool analyze_with(const char *src, bool prompt) {
    static ast_arena_t    arena;
    static parser_t       p;
    static semantic_t     s;
    static symbols_mark_t mark;

    mark = symbols_mark(&symbols);
    if (basic_setjmp(&errors.jump) != 0) {
        /* Some errors are checked again, to find the one fbc reports. */
        if (semantic_again(&errors)) {
            symbols_rollback(&symbols, mark);
            check(src, prompt, &arena, &p, &s);
        }
        semantic_done(&errors);
        return false;
    }
    program = check(src, prompt, &arena, &p, &s);
    return true;
}

/**
 * Analyzes a program, with symbols of its own.
 *
 * @param src  the source text
 * @return     true if it passed
 */
static bool analyze(const char *src) {
    ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
    symbols_init(&symbols, &symbol_arena);
    return analyze_with(src, false);
}

/**
 * Whether a program passes the analysis; prints the error if not.
 *
 * @param src  the source text
 * @return     true if it does
 */
static bool passes(const char *src) {
    bool ok = analyze(src);
    if (!ok) {
        printf("  source: %s\n  got error %d line %u\n", src, (int)errors.code, errors.line);
    }
    return ok;
}

/**
 * Whether a line at READY. raises the given error on the given line.
 *
 * @param src   the line
 * @param code  the error expected
 * @param line  the line expected
 * @return      true if it does
 */
static bool ready_fails(const char *src, basic_error_code_t code, uint32_t line) {
    ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
    symbols_init(&symbols, &symbol_arena);
    bool ok = !analyze_with(src, true) && errors.code == code && errors.line == line;
    if (!ok) {
        printf("  line: %s\n  wanted error %d line %u, got %d line %u\n", src, (int)code, line,
               (int)errors.code, errors.line);
    }
    return ok;
}

/**
 * Whether a program raises the given error on the given line.
 *
 * @param src   the source text
 * @param code  the error expected
 * @param line  the line expected
 * @return      true if it does
 */
static bool fails(const char *src, basic_error_code_t code, uint32_t line) {
    bool ok = !analyze(src) && errors.code == code && errors.line == line;
    if (!ok) {
        printf("  source: %s\n  wanted error %d line %u, got %d line %u\n", src, (int)code, line,
               (int)errors.code, errors.line);
    }
    return ok;
}

/**
 * Declarations and scopes.
 */
/**
 * Tests the errors fbc gives before a program runs for constants: "\\" or
 * MOD by 0, and an index outside a fixed array's bounds (as with -exx).
 */
static void test_constant_errors(void) {
    CHECK(fails("DIM n AS INTEGER\nCONST k = IIF(n, 1, 2)", BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("PRINT CINT<12>(5)", BASIC_ERR_INVALID_SIZE, 1));
    CHECK(fails("DIM n AS INTEGER\nPRINT CINT<n>(5)", BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("PRINT CINT<16(5)", BASIC_ERR_EXPECTED_GREATER, 1));
    CHECK(fails("PRINT CINT<16>5", BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT CINT 5", BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT CINT(1, 2)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("PRINT CINT()", BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DIM cint AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("PRINT CAST(STRING, 5)", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("VIEW PRINT \"a\" TO 4", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("VIEW PRINT 2 TO \"a\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("PRINT CAST(5, 1)", BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT CAST(T, 1)", BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT CAST(ANY, 1)", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM n AS INTEGER\nPRINT CAST(INTEGER n)", BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nDIM a AS T\nPRINT CINT(a)",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE OPERATOR CAST() AS DOUBLE\nEND TYPE\n"
                "OPERATOR T.CAST() AS DOUBLE\n    RETURN x\nEND OPERATOR\nDIM a AS T\n"
                "PRINT CINT(a)",
                BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nPRINT CAST(T, 5).x", BASIC_ERR_TYPE_MISMATCH,
                4));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nDIM a AS T\nPRINT CSIGN(a)",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("DIM n AS INTEGER\nPRINT IIF(n, 1, \"a\")", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("PRINT IIF(\"a\", 1, 2)", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM n AS INTEGER\nPRINT IIF(n, 1)", BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("PRINT IIF(1, 1, 2, 3)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("DIM n AS INTEGER\nIIF(n, 1, 2)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("IIF(zz, 1, 2)", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
#define ASSIGN_HEAD                                                                                \
    "DIM n AS INTEGER\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\n"                     \
    "FUNCTION g(x AS INTEGER) AS INTEGER\n    RETURN x\nEND FUNCTION\n"
    CHECK(fails(ASSIGN_HEAD "(n + 1) = 5", BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails(ASSIGN_HEAD "(5) = 5", BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails(ASSIGN_HEAD "(n)", BASIC_ERR_EXPECTED_EQUAL, 8));
    CHECK(fails(ASSIGN_HEAD "(n), 5", BASIC_ERR_EXPECTED_EQUAL, 8));
    CHECK(fails(ASSIGN_HEAD "(f()) = 5", BASIC_ERR_EXPECTED_END_OF_LINE, 8));
    CHECK(fails(ASSIGN_HEAD "f() = 5", BASIC_ERR_EXPECTED_END_OF_LINE, 8));
    CHECK(fails(ASSIGN_HEAD "f() + 1", BASIC_ERR_EXPECTED_END_OF_LINE, 8));
    CHECK(fails(ASSIGN_HEAD "f = 5", BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 8));
    CHECK(fails(ASSIGN_HEAD "g(1, 2) = 5", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 8));
    CHECK(fails(ASSIGN_HEAD "g(1) += 5", BASIC_ERR_EXPECTED_END_OF_LINE, 8));
    CHECK(fails(ASSIGN_HEAD "n = > 5", BASIC_ERR_EXPECTED_EXPRESSION, 8));
    CHECK(fails(ASSIGN_HEAD "n += > 5", BASIC_ERR_EXPECTED_EXPRESSION, 8));
    CHECK(fails(ASSIGN_HEAD "IF n => 5 THEN PRINT 1", BASIC_ERR_EXPECTED_THEN, 8));
    CHECK(fails(ASSIGN_HEAD "n = \"a\"", BASIC_ERR_INVALID_ASSIGNMENT, 8));
    CHECK(fails(ASSIGN_HEAD "n += \"a\"", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(ASSIGN_HEAD "n = \"a\" + 1", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(ASSIGN_HEAD "DIM m AS INTEGER = \"a\"", BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails(ASSIGN_HEAD "CONST k AS INTEGER = \"a\"", BASIC_ERR_INVALID_DATA_TYPES, 8));
#undef ASSIGN_HEAD
#define LOOP_HEAD "DIM n AS INTEGER, s AS STRING\n"
#define PAIR_HEAD "TYPE Vec\n    x AS INTEGER\n    y AS INTEGER\nEND TYPE\n"
#define METHOD_HEAD "TYPE T\n    x AS INTEGER\n    DECLARE SUB m()\nEND TYPE\nSUB T.m()\n"
    CHECK(fails(LOOP_HEAD "FOR (n) = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails(LOOP_HEAD "FOR 5 = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails(LOOP_HEAD "FOR = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails(LOOP_HEAD "FOR \"a\" = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails(LOOP_HEAD "FOR CINT(n) = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails(LOOP_HEAD "FOR LEN(s) = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails(LOOP_HEAD "FOR LEFT(s, 1) = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails(LOOP_HEAD "FOR IIF(n, n, n) = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails(LOOP_HEAD "FOR CAST(INTEGER, n) = 1 TO 2\nNEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails(LOOP_HEAD "FOR PRINT = 1 TO 2\nNEXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails(LOOP_HEAD "FOR TIMER = 1 TO 2\nNEXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails(LOOP_HEAD "FOR left = 1 TO 2\nNEXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails(LOOP_HEAD "FOR left$ = 1 TO 2\nNEXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails(LOOP_HEAD "FOR n = \"a\" TO 2\nNEXT", BASIC_ERR_MISSING_LET, 2));
    CHECK(fails(LOOP_HEAD "FOR n = 1 TO 2 STEP \"a\"\nNEXT", BASIC_ERR_MISSING_LET, 2));
    CHECK(fails(LOOP_HEAD "SELECT CASE n\nCASE IS => 1\nEND SELECT",
                BASIC_ERR_EXPECTED_RELATIONAL, 3));
    CHECK(fails(LOOP_HEAD "SELECT CASE n\nCASE IS 1\nEND SELECT",
                BASIC_ERR_EXPECTED_RELATIONAL, 3));
    CHECK(fails(LOOP_HEAD "SELECT CASE n\nCASE 1, IS => 1\nEND SELECT",
                BASIC_ERR_EXPECTED_RELATIONAL, 3));
    CHECK(fails(LOOP_HEAD "WITH s\nEND WITH", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(LOOP_HEAD "WITH 5\nEND WITH", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(PAIR_HEAD "DIM v AS Vec = (1, (\"A\"))", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails(PAIR_HEAD "DIM v AS Vec = (\"A\")", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(passes(PAIR_HEAD "DIM v AS Vec = ((1), (2))"));
    CHECK(fails(PAIR_HEAD "DIM v AS Vec\nWITH v\n    FOR .x = 1 TO 2\n    NEXT\nEND WITH",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 7));
    CHECK(fails(METHOD_HEAD "    FOR this.x = 1 TO 2\n    NEXT\nEND SUB",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 6));
    CHECK(fails(METHOD_HEAD "    FOR x = 1 TO 2\n    NEXT\nEND SUB",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER,
                6));
#undef LOOP_HEAD
#undef METHOD_HEAD
#undef PAIR_HEAD
    CHECK(fails("END \"a\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("END 1, 2", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("END 1 PRINT 2", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("END zz", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCINT(d) = 5", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCBYTE(n) = 5", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCINT(n + 1) = 5", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCINT(5) = 5", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nIIF(n, n, n) = 5", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCINT(n)", BASIC_ERR_EXPECTED_EQUAL, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCINT(n), 5", BASIC_ERR_EXPECTED_EQUAL, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nIIF(1, n, n)", BASIC_ERR_EXPECTED_EQUAL, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCDBL(n)", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nCINT(f()) = 5", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\n"
                "CINT(f())",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM s AS STRING\nCINT(s) = 5", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM s AS STRING\nCINT(s)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM a(3) AS INTEGER\nCINT(a) = 1", BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nSWAP CBYTE(n), d", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nREAD CBYTE(n)", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER, d AS DOUBLE\nFUNCTION f() AS INTEGER\n    RETURN 1\nEND FUNCTION\nINPUT CINT(n + 1)", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nDIM a AS T, n AS INTEGER\n"
                "PRINT IIF(n, a, 1).x",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DATA CHR(0)", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("DATA CHR(65, 0)", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("DIM s AS STRING = CHR(1, \"a\")", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM s AS STRING = CHR(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, "
                "18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("DIM n AS INTEGER\nn = 1_000", BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM n AS INTEGER\nn = &HFF_FF", BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("PRINT 1 _a", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("DIM n AS INTEGER\nDATA n", BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("DATA 1, UCASE(\"a\")", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("DATA VAL(\"5\")", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("DATA 7 \\ 0", BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(fails("DATA -\"a\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("IF 1 THEN\n    DATA 1\nEND IF", BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("SCOPE\n    DATA 1\nEND SCOPE", BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("SUB f()\n    DATA 1\nEND SUB", BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("DIM n AS INTEGER = 3\nCONST k = n", BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("CONST k = LEFT(\"abc\", 1)", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("CONST k = HEX(255)", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("TYPE T\n    CONST k = SPACE(2)\n    x AS INTEGER\nEND TYPE", BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(passes("CONST a = 5\nCONST b = a + LEN(\"xy\") * SQR(4)\nCONST c = CHR(65) + STR(b)\nDATA c, ASC(\"A\"), culng((culng(cubyte(1)) shl 16) or (culng(cubyte(2)) shl 8) or culng(cubyte(3)) or (&hFF000000ul))"));
    CHECK(fails("DIM x AS INTEGER = 3\nPRINT x \\ 0", BASIC_ERR_DIVISION_BY_ZERO, 2));
    CHECK(fails("DIM x AS INTEGER = 3\nPRINT x MOD 0.2", BASIC_ERR_DIVISION_BY_ZERO, 2));
    CHECK(fails("CONST z = 0\nDIM x AS INTEGER = 3\nx \\= z", BASIC_ERR_DIVISION_BY_ZERO, 3));
    CHECK(passes("DIM x AS DOUBLE = 3\nPRINT x / 0; x \\ 0.6"));
    CHECK(fails("DIM a(2) AS INTEGER\na(5) = 1", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 2));
    CHECK(fails("DIM a(2, 3) AS INTEGER\nPRINT a(1, 4)", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 2));
    CHECK(fails("CONST k = 7\nDIM a(2) AS INTEGER\nPRINT a(k)", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 3));
    CHECK(fails("DIM a(1 TO 3) AS INTEGER\nPRINT a(0)", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 2));
    CHECK(fails("DIM a(2) AS INTEGER\nPRINT a(2.6)", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 2));
    CHECK(fails("TYPE T\n    v(2) AS INTEGER\nEND TYPE\nDIM r AS T\nPRINT r.v(3)",
                BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 5));
    CHECK(passes("DIM a() AS INTEGER\nREDIM a(2)\nPRINT a(5)"));
}

static void test_declarations(void) {
    CHECK(passes("DIM x AS DOUBLE\nx = 1"));
    CHECK(fails("x = 1", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("PRINT x\nDIM x AS DOUBLE", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("DIM x AS DOUBLE\nDIM x AS STRING", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DIM x AS DOUBLE\nDIM x AS DOUBLE", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DIM AS DOUBLE a, a", BASIC_ERR_DUPLICATED_DEFINITION, 1));

    /* A block's names are its own, and may hide those outside. */
    CHECK(passes("DIM x AS DOUBLE\nIF 1 THEN\nDIM x AS STRING\nx = \"A\"\nEND IF\nx = 1"));
    CHECK(fails("IF 1 THEN\nDIM y AS DOUBLE\nEND IF\ny = 1", BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("FOR i AS INTEGER = 1 TO 3\nNEXT\nPRINT i", BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(fails("IF 1 THEN DIM z AS DOUBLE ELSE z = 1", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));

    /* VAR takes its value's type; CONST cannot change. */
    CHECK(passes("VAR t = \"A\", n = 2 * 3\nt = \"B\": n = 1"));
    CHECK(fails("VAR t = \"A\"\nt = 1", BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails("CONST W = 320\nW = 1", BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("CONST S AS STRING = 1", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM s AS STRING = 5", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("PRINT \"a\" ANDALSO 1", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM s AS STRING\ns MOD= 2", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("VAR v = v", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
}

/**
 * Arrays: indexes, whole arrays, REDIM.
 */
static void test_arrays(void) {
    CHECK(passes("DIM g(1 TO 8, 1 TO 8) AS DOUBLE\ng(1, 2) = 3\nPRINT UBOUND(g), LBOUND(g, 2)"));
    CHECK(fails("DIM g(8, 8) AS DOUBLE\ng(1) = 3", BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 2));
    CHECK(fails("DIM x AS DOUBLE\nx(1) = 2", BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM a(3) AS DOUBLE\nPRINT a", BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("DIM a(3) AS DOUBLE\na = 1", BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("DIM a(3) AS DOUBLE\na(\"1\") = 2", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM a(3) AS DOUBLE = 1", BASIC_ERR_EXPECTED_OPENING_BRACE, 1));

    /* Starting values of arrays: a list per dimension, at most as long. */
    CHECK(passes("CONST N = 2\nDIM a(N * 2 - 1) AS DOUBLE = {1, 2, 3, 4}, b(1 TO 3) AS STRING = {\"A\"}\n"
                 "DIM g(1, 2) AS INTEGER = {{1, 2, 3}, {4}}\nSUB s\n    DIM x AS DOUBLE = 1\n"
                 "    DIM c(1) AS DOUBLE = {x, x * 2}\nEND SUB"));
    CHECK(fails("DIM a(2) AS DOUBLE = {1, 2, 3, 4}", BASIC_ERR_EXPECTED_CLOSING_BRACE, 1));
    CHECK(fails("DIM g(1, 1) AS DOUBLE = {1, 2, 3, 4}", BASIC_ERR_EXPECTED_OPENING_BRACE, 1));
    CHECK(fails("DIM a(2) AS DOUBLE = {{1}, 2, 3}", BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DIM a() AS DOUBLE = {1, 2}", BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, 1));
    CHECK(fails("DIM a(ANY) AS DOUBLE = {1, 2}", BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, 1));
    CHECK(fails("DIM n AS DOUBLE = 2\nDIM a(n) AS DOUBLE = {1, 2}",
                BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, 2));
    CHECK(fails("DIM x AS DOUBLE = {1}", BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("DIM a(1) AS DOUBLE = {1, \"A\"}", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM x AS DOUBLE = (1, 2)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("DIM x AS DOUBLE = ()", BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DIM x AS DOUBLE\nPRINT UBOUND(x)", BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("DIM x AS DOUBLE\nPRINT LBOUND(x + 1)", BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("DIM s AS STRING\nPRINT UBOUND(s, 1)", BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("PRINT LBOUND(\"a\")", BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("FUNCTION f() AS INTEGER\nEND FUNCTION\nPRINT LBOUND(f())",
                BASIC_ERR_EXPECTED_ARRAY, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nDIM r AS T\nPRINT LBOUND(r.x)",
                BASIC_ERR_EXPECTED_ARRAY, 5));
    CHECK(fails("DIM n AS INTEGER\nPRINT LBOUND(-n)", BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails("PRINT LBOUND(1.5)", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("CONST k = 3\nPRINT LBOUND(k)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM n AS INTEGER\nPRINT LBOUND(5 + n)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM a(3) AS INTEGER\nPRINT LBOUND(a(1))", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM a(3) AS INTEGER\nPRINT LBOUND(a + 1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));

    /* REDIM sizes arrays declared without bounds, or declares new ones. */
    CHECK(passes("DIM n() AS STRING\nREDIM n(5)\nREDIM PRESERVE n(20)\nn(1) = \"A\""));
    CHECK(passes("REDIM b(5) AS DOUBLE\nb(0) = 1"));
    CHECK(fails("DIM a(3) AS DOUBLE\nREDIM a(5)", BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(fails("REDIM c(5)", BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM n() AS DOUBLE\nREDIM n(5)\nREDIM n(2, 2)", BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS,
                3));
    CHECK(fails("DIM n() AS DOUBLE\nREDIM n(5) AS STRING", BASIC_ERR_DUPLICATED_DEFINITION, 2));
}

/**
 * Types of operators, assignments and statements.
 */
static void test_types(void) {
    CHECK(fails("DIM s AS STRING\ns = \"A\" + 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(passes("DIM s AS STRING\ns = \"A\" + \"B\" & 1: s &= 5: s += \"C\""));
    CHECK(fails("DIM s AS STRING\ns -= 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("PRINT -\"A\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("PRINT NOT \"A\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(passes("PRINT \"A\" < \"B\", 1 < 2, (1 < 2) AND 3"));
    CHECK(fails("PRINT \"A\" < 1", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("IF \"A\" THEN PRINT 1", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DO WHILE \"A\"\nLOOP", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM s AS STRING\nFOR s = 1 TO 2\nNEXT", BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails("FOR i AS STRING = 1 TO 2: NEXT", BASIC_ERR_EXPECTED_SCALAR_COUNTER, 1));
    CHECK(fails("FOR i AS INTEGER = 1 TO \"9\": NEXT", BASIC_ERR_MISSING_LET, 1));

    /* INPUT and READ fill variables; LINE INPUT a string. */
    CHECK(passes("DIM a AS DOUBLE, s AS STRING\nINPUT \"N\"; a, s\nLINE INPUT s\nREAD a"));
    CHECK(fails("DIM a AS DOUBLE\nLINE INPUT a", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("CONST C = 1\nREAD C", BASIC_ERR_INVALID_DATA_TYPES, 2));

    /* SELECT CASE: the tests have the value's type. */
    CHECK(passes("DIM key AS STRING, running AS DOUBLE, digit AS DOUBLE\n"
                 "SELECT CASE key\nCASE \"Q\", \"q\"\nrunning = 0\nCASE \"0\" TO \"9\"\n"
                 "digit = VAL(key)\nCASE IS < \" \"\nCASE ELSE\nPRINT key;\nEND SELECT"));
    CHECK(fails("DIM k AS STRING\nSELECT CASE k\nCASE 1\nEND SELECT", BASIC_ERR_TYPE_MISMATCH, 3));
}

/* Two TYPEs, lines 1 to 9, for the tests of records; a program goes on at
 * line 10. */
#define VEC  "TYPE Vec\n    x AS DOUBLE\n    y AS INTEGER\nEND TYPE\n"
#define ROOM VEC "TYPE Room\n    title AS STRING\n    exits(1 TO 4) AS INTEGER\n    spot AS Vec\nEND TYPE\n"

#define METHODS                                                                               \
    "TYPE T\n    x AS INTEGER\n    DECLARE SUB go(a AS INTEGER)\n"                               \
    "    DECLARE SUB go(a AS STRING)\n    DECLARE FUNCTION f() AS T\n"                            \
    "    DECLARE SUB later()\nEND TYPE\n"                                                      \
    "SUB T.go(a AS INTEGER)\nEND SUB\nSUB T.go(a AS STRING)\nEND SUB\n"                         \
    "FUNCTION T.f() AS T\nEND FUNCTION\nDIM r AS T\n"

/**
 * Member procedures: declarations, definitions, calls and overloads.
 */
static void test_member_procedures(void) {
    CHECK(passes(METHODS "r.go 1: r.go \"A\": r.f().go(2): PRINT r.f.f.x; r.f().x"));
    CHECK(passes(METHODS "WITH r\n    .go 1\nEND WITH"));

    /* Definitions must match a declaration, once. */
    CHECK(fails(METHODS "SUB T.go(a AS DOUBLE)\nEND SUB", BASIC_ERR_DECLARATION_OUTSIDE_CLASS,
                15));
    CHECK(fails(METHODS "SUB T.other()\nEND SUB", BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 15));
    CHECK(fails(METHODS "FUNCTION T.later() AS INTEGER\nEND FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 15));
    CHECK(fails(METHODS "SUB T.go(a AS INTEGER)\nEND SUB", BASIC_ERR_DUPLICATED_DEFINITION, 15));
    CHECK(fails("SUB U.go()\nEND SUB", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE SUB x()\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE SUB s(a AS INTEGER)\n"
                "    DECLARE SUB s(BYVAL b AS INTEGER)\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));

    /* Calls: of a SUB as a statement, with arguments that fit. */
    CHECK(fails(METHODS "r.later", BASIC_ERR_UNDEFINED_REFERENCE, 15));
    CHECK(fails(METHODS "PRINT r.go(1)", BASIC_ERR_SYNTAX, 15));
    CHECK(fails(METHODS "r.x", BASIC_ERR_EXPECTED_EQUAL, 15));
    CHECK(fails(METHODS "r.go r", BASIC_ERR_NO_MATCHING_OVERLOAD, 15));
    CHECK(fails(METHODS "r.f 1", BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails(METHODS "r.f() = r", BASIC_ERR_EXPECTED_END_OF_LINE, 15));
    CHECK(fails(METHODS "r.nothing", BASIC_ERR_ELEMENT_NOT_DEFINED, 15));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE SUB s(a AS INTEGER)\n"
                "    DECLARE SUB s(a AS INTEGER, b AS INTEGER)\nEND TYPE\nDIM r AS T\nr.s",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 7));

    /* THIS only inside a member procedure. */
    CHECK(fails("PRINT THIS.x", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("SUB s()\n    PRINT this.x\nEND SUB", BASIC_ERR_VARIABLE_NOT_DECLARED, 2));

    CHECK(fails("SCOPE\n    DIM y AS INTEGER\nEND SCOPE\nPRINT y", BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
}

/* A TYPE with one constructor, which takes a number: the line after it is
 * line 8. */
#define CTOR                                                                                       \
    "TYPE T\n    x AS INTEGER\n    DECLARE CONSTRUCTOR (v AS INTEGER)\nEND TYPE\n"                \
    "CONSTRUCTOR T (v AS INTEGER)\n    x = v\nEND CONSTRUCTOR\n"

/**
 * Constructors and destructors: definitions that match, records that can
 * be made, the errors FreeBASIC gives.
 */
static void test_constructors(void) {
    CHECK(passes(CTOR "DIM r AS T = 1: DIM q AS T = T(2): r = T(3): PRINT T(4).x"));
    CHECK(passes(CTOR "SUB s (BYVAL a AS T)\nEND SUB\ns 5: s T(6)"));
    CHECK(passes("TYPE T\n    x AS INTEGER\n    DECLARE CONSTRUCTOR ()\nEND TYPE\n"
                 "CONSTRUCTOR T ()\n    RETURN\nEND CONSTRUCTOR\nDIM r AS T"));

    /* Records made without arguments need a constructor that takes none. */
    CHECK(fails(CTOR "DIM r AS T", BASIC_ERR_NO_DEFAULT_CONSTRUCTOR, 8));
    CHECK(fails(CTOR "DIM a(1 TO 2) AS T", BASIC_ERR_NO_DEFAULT_CONSTRUCTOR, 8));
    CHECK(fails(CTOR "REDIM a(1 TO 2) AS T", BASIC_ERR_NO_DEFAULT_CONSTRUCTOR, 8));
    CHECK(fails(CTOR "TYPE U\n    a AS INTEGER\n    w AS T\nEND TYPE",
                BASIC_ERR_NO_DEFAULT_CONSTRUCTOR, 10));
    CHECK(fails(CTOR "PRINT T().x", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 8));
    CHECK(fails(CTOR "DIM r AS T = T(1, 2)", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 8));

    /* Values that are no record of the TYPE, nor one a constructor takes. */
    CHECK(fails(CTOR "DIM r AS T = 1\nr = 5", BASIC_ERR_INVALID_ASSIGNMENT, 9));
    CHECK(fails(CTOR "DIM r AS T = \"x\"", BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails("TYPE P\n    x AS INTEGER\nEND TYPE\nPRINT P(1).x", BASIC_ERR_VARIABLE_NOT_DECLARED,
                4));

    /* Declarations and definitions. */
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                "    DECLARE CONSTRUCTOR (w AS INTEGER)\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE DESTRUCTOR ()\n    DECLARE DESTRUCTOR ()\n"
                "END TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nCONSTRUCTOR T ()\nEND CONSTRUCTOR",
                BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 4));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND TYPE\nDESTRUCTOR T ()\nEND DESTRUCTOR",
                BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 4));
    CHECK(fails("CONSTRUCTOR Q ()\nEND CONSTRUCTOR", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("Constructor()\nEND CONSTRUCTOR", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("DESTRUCTOR()\nEND DESTRUCTOR", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("CONSTRUCTOR\nEND CONSTRUCTOR", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("CONSTRUCTOR print()\nEND CONSTRUCTOR", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("CONSTRUCTOR x.()\nEND CONSTRUCTOR", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("PROPERTY () AS INTEGER\nEND PROPERTY", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("PROPERTY x.() AS INTEGER\nEND PROPERTY", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails(CTOR "CONSTRUCTOR T ()\nEND CONSTRUCTOR", BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 8));
    CHECK(fails(CTOR "CONSTRUCTOR T (k AS INTEGER)\nEND CONSTRUCTOR",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE CONSTRUCTOR ()\nEND TYPE\nDIM r AS T",
                BASIC_ERR_UNDEFINED_REFERENCE, 5));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE DESTRUCTOR ()\nEND TYPE\nSCOPE\n"
                "    DIM r AS T\nEND SCOPE",
                BASIC_ERR_UNDEFINED_REFERENCE, 6));

    /* EXIT CONSTRUCTOR and EXIT DESTRUCTOR only in their blocks, where
     * EXIT SUB is no use. */
    CHECK(fails("SUB s ()\n    EXIT CONSTRUCTOR\nEND SUB", BASIC_ERR_ILLEGAL_OUTSIDE_CONSTRUCTOR, 2));
    CHECK(fails("SUB s ()\n    EXIT DESTRUCTOR\nEND SUB", BASIC_ERR_ILLEGAL_OUTSIDE_DESTRUCTOR, 2));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE CONSTRUCTOR ()\nEND TYPE\n"
                "CONSTRUCTOR T ()\n    EXIT SUB\nEND CONSTRUCTOR",
                BASIC_ERR_ILLEGAL_OUTSIDE_SUB, 6));
}

/* A TYPE with a getter and setter v, an indexed getter and setter w, a
 * getter only g and a setter only s: the line after it is line 28. */
#define PROPS                                                                                      \
    "TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY v () AS INTEGER\n"                             \
    "    DECLARE PROPERTY v (n AS INTEGER)\n    DECLARE PROPERTY w (i AS INTEGER) AS INTEGER\n"   \
    "    DECLARE PROPERTY w (i AS INTEGER, n AS INTEGER)\n    DECLARE PROPERTY g () AS INTEGER\n" \
    "    DECLARE PROPERTY s (n AS INTEGER)\nEND TYPE\n"                                            \
    "PROPERTY T.v () AS INTEGER\n    RETURN x\nEND PROPERTY\n"                                     \
    "PROPERTY T.v (n AS INTEGER)\n    x = n\nEND PROPERTY\n"                                       \
    "PROPERTY T.w (i AS INTEGER) AS INTEGER\n    RETURN i\nEND PROPERTY\n"                         \
    "PROPERTY T.w (i AS INTEGER, n AS INTEGER)\nEND PROPERTY\n"                                    \
    "PROPERTY T.g () AS INTEGER\n    g = 1\nEND PROPERTY\n"                                        \
    "PROPERTY T.s (n AS INTEGER)\n    RETURN\nEND PROPERTY\nDIM a AS T\n"

/* A TYPE with a getter only: the line after it is line 8. */
#define GETTER                                                                                     \
    "TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\nEND TYPE\n"                   \
    "PROPERTY U.g () AS INTEGER\nEND PROPERTY\nDIM a AS U\n"

/**
 * Properties: getters and setters chosen by how they are used, and the
 * errors FreeBASIC gives.
 */
static void test_properties(void) {
    CHECK(passes(PROPS "a.v = 1: a.w(1) = 2: PRINT a.v + a.w(2) + a.g: a.s = 3: a.g: a.w(1)"));
    CHECK(passes(PROPS "WITH a\n    .v = .w(1)\nEND WITH"));

    /* The TYPE must have an accessor of the kind; then the name. */
    CHECK(fails(GETTER "a.g = 5", BASIC_ERR_NO_SET, 8));
    CHECK(fails(GETTER "PRINT a.g(1)", BASIC_ERR_NO_INDEXED_GET, 8));
    CHECK(fails(GETTER "PRINT a.g()", BASIC_ERR_NO_INDEXED_GET, 8));
    CHECK(fails(GETTER "a.g(1) = 2", BASIC_ERR_NO_INDEXED_SET, 8));
    CHECK(fails(PROPS "a.g = 5", BASIC_ERR_INVALID_DATA_TYPES, 28));
    CHECK(fails(PROPS "PRINT a.s", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 28));
    CHECK(fails(PROPS "a.v = \"x\"", BASIC_ERR_NO_MATCHING_OVERLOAD, 28));
    CHECK(fails(PROPS "PRINT a.v(1)", BASIC_ERR_NO_MATCHING_OVERLOAD, 28));
    CHECK(fails(PROPS "PRINT a.w", BASIC_ERR_NO_MATCHING_OVERLOAD, 28));
    CHECK(fails(PROPS "a.s = \"x\"", BASIC_ERR_TYPE_MISMATCH, 28));
    CHECK(fails(PROPS "PRINT a.w(1, 2)", BASIC_ERR_NO_MATCHING_OVERLOAD, 28));
    CHECK(fails(PROPS "a.s", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 28));
    CHECK(fails(PROPS "a.g 5", BASIC_ERR_INVALID_DATA_TYPES, 28));

    /* As a statement, one index; only "=" sets. */
    CHECK(fails(PROPS "a.s() = 4", BASIC_ERR_EXPECTED_EXPRESSION, 28));
    CHECK(fails(PROPS "a.w(1, 2) = 3", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 28));
    CHECK(fails(PROPS "a.v += 1", BASIC_ERR_EXPECTED_EXPRESSION, 28));
    CHECK(fails(PROPS "INPUT a.v", BASIC_ERR_EXPECTED_IDENTIFIER, 28));
    CHECK(fails(PROPS "READ a.g", BASIC_ERR_EXPECTED_IDENTIFIER, 28));

    /* Declarations and definitions. */
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY x () AS INTEGER\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\n"
                "    DECLARE SUB g ()\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\n"
                "    DECLARE PROPERTY g () AS STRING\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails(GETTER "SUB U.g ()\nEND SUB", BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails(GETTER "PROPERTY U.g () AS STRING\nEND PROPERTY",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\nEND TYPE\n"
                "PROPERTY U.g () AS STRING\nEND PROPERTY",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 5));
    CHECK(fails(GETTER "PROPERTY U.g (n AS INTEGER)\nEND PROPERTY",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 8));
    CHECK(fails(GETTER "PROPERTY U.h () AS INTEGER\nEND PROPERTY",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 8));
    CHECK(fails("PROPERTY Q.g () AS INTEGER\nEND PROPERTY", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("PROPERTY g () AS INTEGER\nEND PROPERTY", BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 1));
    CHECK(fails("TYPE U\n    x AS INTEGER\nEND TYPE\nPROPERTY U.g () AS INTEGER\nEND PROPERTY",
                BASIC_ERR_EXPECTED_CLASS_IDENTIFIER, 4));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\nEND TYPE\n"
                "DIM a AS U\nPRINT a.g",
                BASIC_ERR_UNDEFINED_REFERENCE, 6));

    /* Inside them: PROPERTY = value in a getter, the right RETURN. */
    CHECK(fails(PROPS "PROPERTY = 5", BASIC_ERR_ILLEGAL_OUTSIDE_PROPERTY, 28));
    CHECK(fails("SUB s\n    EXIT PROPERTY\nEND SUB", BASIC_ERR_ILLEGAL_OUTSIDE_PROPERTY, 2));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE FUNCTION f () AS INTEGER\nEND TYPE\n"
                "FUNCTION U.f () AS INTEGER\n    PROPERTY = 1\nEND FUNCTION",
                BASIC_ERR_ILLEGAL_OUTSIDE_PROPERTY, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\nEND TYPE\n"
                "PROPERTY U.g () AS INTEGER\n    FUNCTION = 1\nEND PROPERTY",
                BASIC_ERR_EXPECTED_PROPERTY, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY s (n AS INTEGER)\nEND TYPE\n"
                "PROPERTY U.s (n AS INTEGER)\n    PROPERTY = 1\nEND PROPERTY",
                BASIC_ERR_SYNTAX, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY s (n AS INTEGER)\nEND TYPE\n"
                "PROPERTY U.s (n AS INTEGER)\n    RETURN 5\nEND PROPERTY",
                BASIC_ERR_SYNTAX, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\nEND TYPE\n"
                "PROPERTY U.g () AS INTEGER\n    RETURN\nEND PROPERTY",
                BASIC_ERR_EXPECTED_EXPRESSION, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY s (n AS INTEGER)\nEND TYPE\n"
                "PROPERTY U.s (n AS INTEGER)\n    EXIT SUB\nEND PROPERTY",
                BASIC_ERR_ILLEGAL_OUTSIDE_SUB, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY g () AS INTEGER\nEND TYPE\n"
                "PROPERTY U.g () AS INTEGER\n    EXIT FUNCTION\nEND PROPERTY",
                BASIC_ERR_ILLEGAL_OUTSIDE_FUNCTION, 6));
    CHECK(fails("TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY w (i AS INTEGER) AS INTEGER\n"
                "END TYPE\nPROPERTY U.w (i AS INTEGER) AS INTEGER\n    w = 5\nEND PROPERTY",
                BASIC_ERR_NO_SET, 6));

    /* A field of a getter's record may be set, not of one with a setter. */
    CHECK(passes(VEC "TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY p () AS Vec\nEND TYPE\n"
                     "PROPERTY U.p () AS Vec\nEND PROPERTY\nDIM a AS U\na.p.x = 1"));
    CHECK(fails(VEC "TYPE U\n    x AS INTEGER\n    DECLARE PROPERTY p () AS Vec\n"
                    "    DECLARE PROPERTY p (v AS Vec)\nEND TYPE\nPROPERTY U.p () AS Vec\n"
                    "END PROPERTY\nPROPERTY U.p (v AS Vec)\nEND PROPERTY\nDIM a AS U\na.p.x = 1",
                BASIC_ERR_UNDEFINED_SYMBOL, 15));
}

/**
 * Member procedures of a TYPE that is no class, as fbc sees it: one that
 * declares no member procedure, constructor or destructor.
 */
static void test_no_class(void) {
    CHECK(fails("TYPE U\n    x AS INTEGER\nEND TYPE\nSUB U.h ()\nEND SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(fails("TYPE U\n    x AS INTEGER\nEND TYPE\nFUNCTION U.h () AS INTEGER\nEND FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 4));
    CHECK(fails("FUNCTION Q.h () AS INTEGER\nEND FUNCTION", BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("TYPE A AS INTEGER\nSUB A.h ()\nEND SUB", BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails(CTOR "SUB T.h ()\nEND SUB", BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 8));
}

/**
 * TYPEs, their records and fields: what may be done with them.
 */
static void test_records(void) {
    CHECK(passes(ROOM "DIM r AS Room, m(3) AS Room\n"
                      "r.title = \"HALL\": r.exits(2) = 7: r.spot.x = 1.5: r.exits(1) += 1\n"
                      "m(1) = r: m(2).spot = r.spot\n"
                      "PRINT m(1).title; m(1).exits(2) + r.spot.y; UBOUND(m)"));
    CHECK(passes("DIM r AS Room\nTYPE Room\n    v AS Vec\nEND TYPE\n"
                 "TYPE Vec\n    x AS DOUBLE\nEND TYPE\nr.v.x = 1"));
    CHECK(passes(ROOM "SUB moveto(BYREF r AS Room, x AS DOUBLE)\n    r.spot.x = x\nEND SUB\n"
                      "FUNCTION origin() AS Vec\n    DIM v AS Vec\n    RETURN v\nEND FUNCTION\n"
                      "SUB visit(m() AS Room)\nEND SUB\n"
                      "DIM r AS Room, m(2) AS Room\nmoveto r, 3: moveto m(1), r.spot.x\n"
                      "r.spot = origin(): visit m()\nVAR copy = r\ncopy.title = \"X\""));
    CHECK(passes(ROOM "DIM m() AS Room\nREDIM m(5)\nREDIM PRESERVE m(9) AS Room"));
    CHECK(passes("CONST N = 3\nTYPE T\n    a(1 TO N * 2) AS DOUBLE\nEND TYPE"));

    /* The TYPEs themselves. */
    CHECK(fails("DIM r AS Room", BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE T\n    a AS U\nEND TYPE", BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails(VEC "TYPE Vec\n    z AS DOUBLE\nEND TYPE", BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(fails("TYPE T\n    a AS DOUBLE\n    a AS STRING\nEND TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(passes(VEC "DIM Vec AS DOUBLE"));
    CHECK(passes(VEC "SUB Vec\nEND SUB"));
    CHECK(fails(VEC "PRINT Vec", BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(fails("TYPE A\n    a AS A\nEND TYPE", BASIC_ERR_RECURSIVE_TYPE, 1));
    CHECK(fails("TYPE A\n    b AS B\nEND TYPE\nTYPE B\n    a(2) AS A\nEND TYPE",
                BASIC_ERR_RECURSIVE_TYPE, 1));
    CHECK(fails("DIM n AS DOUBLE\nTYPE T\n    a(n) AS DOUBLE\nEND TYPE",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(fails("TYPE T\n    a(\"X\") AS DOUBLE\nEND TYPE", BASIC_ERR_TYPE_MISMATCH, 2));

    /* Starting values see what a SUB sees; a variable of the main
     * program's own is LOCAL SYMBOLS CAN'T BE REFERENCED, as fbc says. */
    CHECK(passes("CONST N = 2\nDIM SHARED s AS STRING\nFUNCTION f() AS DOUBLE\n    RETURN 1\n"
                 "END FUNCTION\nTYPE T\n    a AS DOUBLE = N + f()\n    AS STRING b = s, c\nEND TYPE"));
    CHECK(fails("DIM n AS DOUBLE\nTYPE T\n    a AS DOUBLE = n\nEND TYPE",
                BASIC_ERR_LOCAL_REFERENCED, 3));
    CHECK(fails("TYPE T\n    a AS DOUBLE = n\nEND TYPE\nDIM n AS DOUBLE",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails("TYPE T\n    a AS DOUBLE = \"X\"\nEND TYPE", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(VEC "TYPE T\n    v AS Vec = 1\nEND TYPE", BASIC_ERR_INVALID_DATA_TYPES, 6));

    /* Fields. */
    CHECK(fails(ROOM "DIM r AS Room\nr.z = 1", BASIC_ERR_ELEMENT_NOT_DEFINED, 11));
    CHECK(fails(ROOM "DIM r AS Room\nr.title = 1", BASIC_ERR_INVALID_ASSIGNMENT, 11));
    CHECK(fails(ROOM "DIM x AS DOUBLE\nx.y = 1", BASIC_ERR_NOT_A_TYPE, 11));
    CHECK(fails(ROOM "DIM m(2) AS Room\nm.title = \"\"", BASIC_ERR_ARRAY_INDEX_EXPECTED, 11));
    CHECK(fails(ROOM "DIM r AS Room\nr.exits = 1", BASIC_ERR_ARRAY_INDEX_EXPECTED, 11));
    CHECK(fails(ROOM "DIM r AS Room\nr.exits(1, 2) = 1", BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS,
                11));
    CHECK(fails(ROOM "DIM r AS Room\nr.title(1) = \"\"", BASIC_ERR_EXPECTED_EQUAL, 11));
    CHECK(passes(ROOM "FUNCTION f() AS Room\nEND FUNCTION\nPRINT f().spot.x; f().exits(2)"));
    CHECK(passes(ROOM "FUNCTION f() AS Vec\nEND FUNCTION\nf().x = 1"));
    CHECK(passes(ROOM "FUNCTION f() AS Vec\nEND FUNCTION\nINPUT f().x"));
    CHECK(fails(ROOM "FUNCTION f() AS DOUBLE\nEND FUNCTION\nPRINT f().x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 12));

    /* Records made on the spot. */
    CHECK(passes(ROOM "SUB s(BYVAL v AS Vec)\nEND SUB\nFUNCTION f() AS Vec\n    RETURN TYPE(1, 2)\n"
                      "END FUNCTION\nDIM r AS Room = TYPE<Room>()\nDIM v AS Vec = (1, 2), w AS Vec = (v)\n"
                      "r.spot = TYPE(1, 2): r.spot = TYPE<Vec>(v): s TYPE(3, 4): s TYPE(5)\n"
                      "VAR u = TYPE<Vec>(1): PRINT TYPE<Vec>(1, 2).y\nDIM q AS Room = r, z AS Vec = (5)\n"
                      "DIM m(1) AS Vec = {(1, 2), TYPE(3, 4)}"));
    CHECK(fails(VEC "DIM v AS Vec = (1, 2, 3)", BASIC_ERR_TOO_MANY_EXPRESSIONS, 5));
    CHECK(fails(VEC "DIM v AS Vec = TYPE<Vec>(1, 2, 3)", BASIC_ERR_TOO_MANY_EXPRESSIONS, 5));
    CHECK(fails(VEC "DIM v AS Vec = (\"A\", 2)", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails(VEC "DIM m(1) AS Vec = {(1, 2), 3}", BASIC_ERR_INVALID_DATA_TYPES, 5));

    /* A TYPE with a constructor of FreeBASIC's making: empty, or a copy. */
    CHECK(fails(ROOM "DIM r AS Room = (\"A\", 2)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 10));
    CHECK(fails(ROOM "DIM r AS Room = (\"A\")", BASIC_ERR_INVALID_DATA_TYPES, 10));
    CHECK(fails(ROOM "DIM r AS Room = TYPE<Room>(\"A\")", BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(fails("TYPE T\n    n AS DOUBLE = 5\nEND TYPE\nDIM r AS T = (1)", BASIC_ERR_INVALID_DATA_TYPES,
                4));
    CHECK(fails("TYPE T\n    a(ANY) AS DOUBLE\nEND TYPE\nDIM r AS T = TYPE(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 4));
    CHECK(fails("TYPE S\n    s AS STRING\nEND TYPE\nTYPE T\n    n AS DOUBLE\n    v AS S\nEND TYPE\n"
                "DIM r AS T = (1)",
                BASIC_ERR_INVALID_DATA_TYPES, 8));

    /* Array fields with starting values, also in a record made on the spot. */
    CHECK(passes(VEC "TYPE T\n    n AS DOUBLE\n    a(1 TO 2) AS INTEGER\nEND TYPE\n"
                     "TYPE U\n    a(1) AS Vec = {(1, 2), (3, 4)}\n    v AS Vec = (5, 6)\nEND TYPE\n"
                     "DIM x AS T = (1, {2, 3}), q AS T = TYPE<T>(1, {2})"));
    CHECK(fails("TYPE T\n    a(1) AS DOUBLE\nEND TYPE\nDIM x AS T = (5)",
                BASIC_ERR_EXPECTED_OPENING_BRACE, 4));
    CHECK(fails("TYPE T\n    n AS DOUBLE\nEND TYPE\nDIM x AS T = ({5})", BASIC_ERR_EXPECTED_ARRAY, 4));
    CHECK(fails("TYPE T\n    a(1) AS DOUBLE = {1, 2, 3}\nEND TYPE", BASIC_ERR_EXPECTED_CLOSING_BRACE, 2));
    CHECK(fails("TYPE T\n    x(2) AS DOUBLE = 1\nEND TYPE", BASIC_ERR_EXPECTED_OPENING_BRACE, 2));
    CHECK(passes(VEC "DIM x AS DOUBLE = TYPE(1)"));
    CHECK(fails(VEC "PRINT TYPE<Nope>(1).x", BASIC_ERR_EXPECTED_IDENTIFIER, 5));
    CHECK(fails(VEC "PRINT TYPE(1, 2).x", BASIC_ERR_INCOMPLETE_TYPE, 5));

    /* WITH: the innermost one's record; its own scope. */
    CHECK(passes(ROOM "FUNCTION f() AS Room\nEND FUNCTION\nDIM m(2) AS Room\nWITH m(1)\n"
                      "    .title = \"A\"\n    WITH .spot\n        .x = 1\n    END WITH\n"
                      "    PRINT .title\nEND WITH\nWITH f()\n    PRINT .title\nEND WITH\n"
                      "WITH TYPE<Vec>(1, 2)\n    PRINT .x\nEND WITH"));
    CHECK(fails(VEC "PRINT .x", BASIC_ERR_UNDEFINED_SYMBOL, 5)); /* no WITH: the program's x */

    /* Aliases: another name for a type, written before or after it. */
    CHECK(passes(VEC "TYPE Score AS INTEGER\nTYPE Place AS Spot\nTYPE Spot AS Vec\n"
                     "SUB s(p AS Place, n AS Score)\nEND SUB\nDIM v AS Vec, p AS Place = v, n AS Score\n"
                     "FOR i AS Score = 1 TO 2: NEXT\nCONST c AS Score = 2\ns v, c: p = TYPE<Place>(1, 2)\n"
                     "REDIM a(2) AS Score"));
    CHECK(fails("TYPE A AS B\nTYPE B AS A", BASIC_ERR_RECURSIVE_TYPE, 1));
    CHECK(passes("TYPE A AS Nope")); /* an incomplete type, as fbc */
    CHECK(fails("TYPE A AS Nope\nDIM x AS A", BASIC_ERR_INCOMPLETE_TYPE, 2));
    CHECK(fails("TYPE A AS INTEGER\nTYPE A AS DOUBLE", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(passes("TYPE Score AS INTEGER\nPRINT TYPE<Score>(1)")); /* TYPE<INTEGER>(1) */
    CHECK(fails(VEC "CONST c AS Vec = 1", BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails(VEC "FOR i AS Vec = 1 TO 2: NEXT", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE S AS STRING\nDIM n AS S = 1", BASIC_ERR_INVALID_DATA_TYPES, 2));

    /* Array fields sized later. */
    CHECK(passes(VEC "TYPE T\n    list(ANY) AS DOUBLE\n    vs(ANY, ANY) AS Vec\nEND TYPE\n"
                     "SUB fill(a() AS DOUBLE)\nEND SUB\nDIM x AS T, m(2) AS T\n"
                     "REDIM x.list(5): REDIM PRESERVE m(1).vs(1 TO 2, 3) AS Vec\n"
                     "fill x.list(): PRINT UBOUND(m(1).list); LBOUND(x.vs, 2)\n"
                     "DIM d(ANY) AS DOUBLE\nREDIM d(3)\nWITH x\n    REDIM .list(2)\nEND WITH"));
    CHECK(fails("TYPE T\n    a(3) AS DOUBLE\nEND TYPE\nDIM x AS T\nREDIM x.a(5)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(fails("TYPE T\n    a AS DOUBLE\nEND TYPE\nDIM x AS T\nREDIM x.a(5)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(fails("TYPE T\n    a(ANY) AS DOUBLE\nEND TYPE\nDIM x AS T\nREDIM x.a(1, 2)",
                BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 5));
    CHECK(fails("TYPE T\n    a(ANY) AS DOUBLE\nEND TYPE\nDIM x AS T\nREDIM x.a(2) AS STRING",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE T\n    a(ANY) AS DOUBLE\nEND TYPE\nFUNCTION f() AS T\nEND FUNCTION\n"
                "REDIM f().a(2)",
                BASIC_ERR_SYNTAX, 6));
    CHECK(fails("TYPE T\n    a(ANY) AS DOUBLE\nEND TYPE\nSUB s(x() AS STRING)\nEND SUB\n"
                "DIM x AS T\ns x.a()",
                BASIC_ERR_TYPE_MISMATCH, 7));
    CHECK(fails("TYPE T\n    a(ANY) AS DOUBLE\nEND TYPE\nDIM m(2) AS T\nPRINT UBOUND(m(\"X\").a)",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("DIM d(ANY) AS DOUBLE\nREDIM d(1, 2)", BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 2));
    CHECK(fails(VEC "DIM x AS DOUBLE\nWITH x\nEND WITH", BASIC_ERR_INVALID_DATA_TYPES, 6));
    CHECK(fails(VEC "DIM m(2) AS Vec\nWITH m\nEND WITH", BASIC_ERR_ARRAY_INDEX_EXPECTED, 6));
    CHECK(fails(VEC "DIM v AS Vec\nWITH v.x + 1\nEND WITH", BASIC_ERR_INVALID_DATA_TYPES, 6));
    CHECK(fails(VEC "DIM v AS Vec\nWITH v\n    .z = 1\nEND WITH", BASIC_ERR_ELEMENT_NOT_DEFINED, 7));
    CHECK(fails(VEC "DIM v AS Vec\nWITH v\n    DIM k AS DOUBLE\nEND WITH\nPRINT k",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 9));
    CHECK(passes(VEC "DIM v AS Vec\nGOTO in\nWITH v\nin:\nEND WITH"));
    CHECK(passes(VEC "FUNCTION f() AS Vec\nEND FUNCTION\nWITH f()\n    .x = 1\nEND WITH"));

    /* Whole records: only put or passed, and only as the same TYPE. */
    CHECK(fails(ROOM "DIM r AS Room, v AS Vec\nr = v", BASIC_ERR_INVALID_ASSIGNMENT, 11));
    CHECK(fails(ROOM "DIM r AS Room\nPRINT r", BASIC_ERR_INVALID_DATA_TYPES, 11));
    CHECK(fails(ROOM "DIM r AS Room\nIF r = r THEN PRINT 1", BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails(ROOM "DIM r AS Room\nr += r", BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails(ROOM "DIM r AS Room\nINPUT r", BASIC_ERR_INVALID_DATA_TYPES, 11));
    CHECK(passes(ROOM "DIM r AS Room\nPRINT LEN(r)")); /* its SIZEOF, 72 */
    CHECK(fails(ROOM "DIM r AS Room\nDIM v AS Vec = r", BASIC_ERR_INVALID_DATA_TYPES, 11));
    CHECK(fails(ROOM "DIM r AS Room\nCONST c = r", BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails(ROOM "SUB s(v AS Vec)\nEND SUB\nDIM r AS Room\ns r", BASIC_ERR_TYPE_MISMATCH,
                13));
    CHECK(fails(ROOM "SUB s(m() AS Vec)\nEND SUB\nDIM m(2) AS Room\ns m()",
                BASIC_ERR_TYPE_MISMATCH, 13));
    CHECK(fails(ROOM "FUNCTION f() AS Vec\n    DIM r AS Room\n    RETURN r\nEND FUNCTION",
                BASIC_ERR_TYPE_MISMATCH, 12));
    CHECK(fails(ROOM "DIM m() AS Room\nREDIM m(5) AS Vec", BASIC_ERR_DUPLICATED_DEFINITION, 11));
}

/**
 * Tests BOOLEAN's errors, as fbc gives them: the operators and functions
 * that take no BOOLEAN, strings, a FOR loop, SELECT CASE, CBOOL, a BYREF
 * parameter of another type, and TRUE and FALSE as names.
 */
static void test_boolean_errors(void) {
#define BOOL_HEAD "DIM b AS BOOLEAN, n AS INTEGER, s AS STRING\n"
#define BOOL_RECORD "TYPE T\n" "    x AS INTEGER\n" "END TYPE\n" "DIM r AS T\n"
#define BOOL_CAST "TYPE T\n" "    x AS INTEGER\n" "    DECLARE OPERATOR CAST() AS BOOLEAN\n" \
    "END TYPE\n" "OPERATOR T.CAST() AS BOOLEAN\n" "    RETURN x <> 0\n" "END OPERATOR\n" \
    "DIM r AS T\n"
#define BOOL_INT_CAST "TYPE T\n" "    x AS INTEGER\n" "    DECLARE OPERATOR CAST() AS INTEGER\n" \
    "END TYPE\n" "OPERATOR T.CAST() AS INTEGER\n" "    RETURN x\n" "END OPERATOR\n" \
    "DIM r AS T\n"
#define BOOL_BYREF                                                                         \
    "DIM y AS BYTE, l AS LONGINT, u AS UINTEGER, g AS SINGLE, a(2) AS BYTE, b AS BOOLEAN\n" \
    "SUB q(BYREF x AS INTEGER)\n" "    x = 7\n" "END SUB\n" "SUB w(BYREF x AS BOOLEAN)\n" \
    "    x = 7\n" "END SUB\n"
    CHECK(fails(BOOL_HEAD "PRINT TRUE + 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT TRUE < FALSE", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT -TRUE", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT +TRUE", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT TRUE SHL 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT TRUE MOD 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT TRUE ^ 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT TIMER + TRUE", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT b * 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "b += 1", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "s = TRUE", BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails(BOOL_HEAD "b = \"true\"", BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails(BOOL_HEAD "DIM e AS BOOLEAN = \"true\"", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "CONST k AS BOOLEAN = \"a\"", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "FUNCTION f() AS BOOLEAN\n    RETURN \"a\"\nEND FUNCTION",
                BASIC_ERR_INVALID_ASSIGNMENT, 3));
    CHECK(fails(BOOL_HEAD "FOR b = FALSE TO TRUE\nNEXT", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT ABS(TRUE)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "PRINT SGN(b)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "PRINT INT(TRUE)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "PRINT SQR(TRUE)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "PRINT COS(TRUE)", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "PRINT VAL(TRUE)", BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails(BOOL_HEAD "PRINT LCASE(TRUE)", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT \"x\" + TRUE", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "PRINT TRUE = \"a\"", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails(BOOL_HEAD "SELECT CASE b\nCASE IS > FALSE\nEND SELECT",
                BASIC_ERR_INVALID_DATA_TYPES, 3));
    CHECK(fails(BOOL_HEAD "SELECT CASE b\nCASE FALSE TO TRUE\nEND SELECT",
                BASIC_ERR_INVALID_DATA_TYPES, 3));
    CHECK(fails(BOOL_HEAD "PRINT CBOOL()", BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails(BOOL_HEAD "PRINT CBOOL(1, 2)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails(BOOL_HEAD "PRINT IIF(b, TRUE, \"a\")", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_RECORD "PRINT CBOOL(r)", BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails(BOOL_INT_CAST "PRINT CBOOL(r)", BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(fails(BOOL_CAST "PRINT r + 1", BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(fails(BOOL_HEAD "DIM true AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails(BOOL_HEAD "SUB p(true AS INTEGER)\nEND SUB", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails(BOOL_HEAD "SUB p\n    DIM false AS STRING\nEND SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails(BOOL_HEAD "FUNCTION true() AS INTEGER\n    RETURN 1\nEND FUNCTION",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails(BOOL_HEAD "true = 5", BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails(BOOL_HEAD "READ true\nDATA 1", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "SWAP true, false", BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails(BOOL_HEAD "FOR true = 1 TO 2\nNEXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails(BOOL_HEAD "CONST c = 5\nFOR c = 1 TO 2\nNEXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(fails(BOOL_HEAD "PRINT TRUE(1)", BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails(BOOL_HEAD "PRINT true.x", BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails(BOOL_HEAD "CONST c = 5\nPRINT c.x", BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails(BOOL_HEAD "DIM boolean AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails(BOOL_BYREF "q b", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(BOOL_BYREF "DIM n AS INTEGER\nw n", BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(fails(BOOL_BYREF "q y", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(BOOL_BYREF "q g", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(BOOL_BYREF "q (g)", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(BOOL_BYREF "q a(1)", BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(passes(BOOL_BYREF "q l: q u: q CINT(g): q y + 0: w TRUE"));
    CHECK(passes(BOOL_HEAD "PRINT TRUE & 1; \"x\" & b"));
#undef BOOL_HEAD
#undef BOOL_RECORD
#undef BOOL_CAST
#undef BOOL_INT_CAST
#undef BOOL_BYREF
}

/**
 * Tests OVERLOAD's errors, as fbc gives them: a second SUB or FUNCTION of
 * a name whose first is not written OVERLOAD, or that takes the same
 * parameters as another, however passed; a call that none fits, or two
 * fit as well; a SUB where a value is wanted.
 */
static void test_overload_errors(void) {
#define OV_HEAD "SUB p OVERLOAD (x AS INTEGER)\n" "END SUB\n" \
    "SUB p (x AS STRING)\n" "END SUB\n"
    CHECK(fails("SUB p (x AS INTEGER)\n" "END SUB\n" "SUB p (x AS STRING)\n" "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("SUB p (x AS INTEGER)\n" "END SUB\n" "SUB p OVERLOAD (x AS STRING)\n" "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("SUB p OVERLOAD (x AS INTEGER)\n" "END SUB\n" "SUB p OVERLOAD (y AS INTEGER)\n"
                "END SUB", BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("SUB p OVERLOAD ()\n" "END SUB\n" "SUB p OVERLOAD\n" "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("FUNCTION f OVERLOAD (x AS INTEGER) AS INTEGER\n" "    RETURN 1\n"
                "END FUNCTION\n" "FUNCTION f (x AS INTEGER) AS STRING\n" "    RETURN \"a\"\n"
                "END FUNCTION", BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("SUB p OVERLOAD (BYVAL x AS INTEGER)\n" "END SUB\n" "SUB p (BYREF x AS INTEGER)\n"
                "END SUB", BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("DECLARE SUB p OVERLOAD (x AS INTEGER)\n" "DECLARE SUB p OVERLOAD (x AS INTEGER)",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DECLARE FUNCTION f OVERLOAD (x AS INTEGER) AS INTEGER\n"
                "FUNCTION f (x AS INTEGER) AS STRING\n" "    RETURN \"a\"\n" "END FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(fails("DECLARE SUB p OVERLOAD (BYVAL x AS INTEGER)\n" "SUB p (BYREF x AS INTEGER)\n"
                "END SUB", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("TYPE T\n" "    x AS INTEGER\n" "    DECLARE SUB m (BYVAL v AS INTEGER)\n"
                "    DECLARE SUB m (BYREF v AS INTEGER)\n" "END TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("TYPE T\n" "    x AS INTEGER\n" "END TYPE\n"
                "OPERATOR + (BYVAL a AS T, BYVAL b AS T) AS T\n" "    RETURN a\n" "END OPERATOR\n"
                "OPERATOR + (BYREF a AS T, BYREF b AS T) AS T\n" "    RETURN b\n" "END OPERATOR",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("DIM overload AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("OVERLOAD", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("SUB p (x AS INTEGER) OVERLOAD\nEND SUB", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("SUB p OVERLOAD OVERLOAD (x AS INTEGER)\n" "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails(OV_HEAD "p 1, 2", BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(fails(OV_HEAD "p", BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(fails(OV_HEAD "p 1.5, \"a\"", BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(fails(OV_HEAD "PRINT p(1)", BASIC_ERR_SYNTAX, 5));
    CHECK(fails(OV_HEAD "DIM n AS INTEGER = p(1)", BASIC_ERR_SYNTAX, 5));
    CHECK(fails(OV_HEAD "DIM p AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(fails("SUB p OVERLOAD (x AS INTEGER)\n" "END SUB\n"
                "FUNCTION p (x AS STRING) AS INTEGER\n" "    RETURN 1\n" "END FUNCTION\n"
                "PRINT p(1)", BASIC_ERR_SYNTAX, 6));
    CHECK(fails("FUNCTION f OVERLOAD (x AS INTEGER) AS INTEGER\n" "    RETURN 1\n"
                "END FUNCTION\n" "FUNCTION f (x AS STRING) AS INTEGER\n" "    RETURN 2\n"
                "END FUNCTION\n" "PRINT f", BASIC_ERR_NO_MATCHING_OVERLOAD, 7));
    CHECK(fails("SUB p OVERLOAD (x AS SINGLE)\n" "END SUB\n" "SUB p (x AS DOUBLE)\n" "END SUB\n"
                "DIM s AS STRING\n" "p s", BASIC_ERR_NO_MATCHING_OVERLOAD, 6));
    CHECK(fails("SUB p OVERLOAD (BYREF x AS INTEGER)\n" "END SUB\n" "SUB p (BYREF x AS DOUBLE)\n"
                "END SUB\n" "DIM b AS BYTE\n" "p b", BASIC_ERR_TYPE_MISMATCH, 6));
    CHECK(fails("SUB p OVERLOAD (x AS INTEGER, y AS DOUBLE)\n" "END SUB\n"
                "SUB p (x AS DOUBLE, y AS INTEGER)\n" "END SUB\n" "p 1, 1",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 5));
    CHECK(fails("DECLARE SUB p OVERLOAD (x AS INTEGER)\n" "DECLARE SUB p (x AS STRING)\n"
                "SUB p (x AS INTEGER)\n" "END SUB\n" "p \"a\"", BASIC_ERR_UNDEFINED_REFERENCE, 5));
    CHECK(fails("SUB q\nEND SUB\nDIM n AS INTEGER\nn = q", BASIC_ERR_SYNTAX, 4));
    CHECK(fails("SUB q (x AS INTEGER)\n" "END SUB\n" "DIM n AS INTEGER\n" "n = q(1) + 1",
                BASIC_ERR_SYNTAX, 4));
#undef OV_HEAD
}

/**
 * Built-in functions and statements against their signatures.
 */
static void test_builtins(void) {
    CHECK(passes("PRINT LEFT(\"ABC\", 2), MID(\"ABC\", 2), INSTR(\"AB\", \"B\"), "
                 "INSTR(2, \"AB\", \"B\"), STRING(3, \"*\"), STRING(3, 42), INKEY, TIMER"));
    CHECK(fails("PRINT LEFT(\"ABC\")", BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(passes("PRINT LEN(5)")); /* a number's size, as fbc's SIZEOF */
    CHECK(fails("PRINT INSTR(\"A\", 2)", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("PRINT INKEY(1)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(passes("COLOR , 2: COLOR 14, 1: LOCATE 1: POKE32 $1004, culng((culng(cubyte(1)) shl 16) or (culng(cubyte(2)) shl 8) or culng(cubyte(3)) or (&hFF000000ul)): CLS"));
    CHECK(fails("POKE 1", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("POKE , 1", BASIC_ERR_SYNTAX, 1));
    CHECK(ready_fails("BORDER \"RED\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(ready_fails("LOAD 5", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("SixtyFour.Border \"RED\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("SixtyFour.Show 5", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM s AS STRING = PEEK32(1)", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(passes("DIM border AS INTEGER, load AS STRING, help AS DOUBLE\nborder = 1"));
    CHECK(fails("DIM poke32 AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1)); /* a keyword */
    CHECK(fails("KILL OLD.TXT", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("RUN \"OTHER.BAS\"", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(passes("DIM w AS DOUBLE, h AS DOUBLE\nSCREENINFO w, h"));
    CHECK(fails("SCREENINFO 1", BASIC_ERR_SYNTAX, 1));
    CHECK(passes("PSET (1, 2), 3: LINE -(4, 5), , B"));
    CHECK(fails("PSET (1, \"2\")", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(passes("DIM p AS ANY PTR, a(9) AS LONG\n"
                 "GET (0, 0)-(1, 1), a(2): PUT (0, 0), a: PUT p, (0, 0), p"));
    CHECK(fails("DIM x AS LONG\nPUT (1, 2), x", BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(fails("DIM x AS LONG\nPUT x", BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(fails("DIM p AS ANY PTR\nPUT p", BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM p AS ANY PTR\nPUT (1, 2), p, CUSTOM, 5", BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("FUNCTION f(BYVAL a AS ULONG, BYVAL b AS ULONG, BYVAL c AS INTEGER) AS ULONG\n"
                "  RETURN 0\n"
                "END FUNCTION\n"
                "DIM p AS ANY PTR\n"
                "PUT (1, 2), p, CUSTOM, @f",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(passes("DIM p AS ANY PTR\nDRAW STRING p, (1, 2), \"A\", 3, p, ALPHA, 4"));
    CHECK(fails("DRAW STRING (1, 2), 5", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DRAW STRING (1, 2), \"A\", \"red\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM n AS LONG\nDRAW STRING (1, 2), \"A\", , n", BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(fails("DIM n AS LONG\nDRAW STRING n, (1, 2), \"A\"", BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(fails("DIM p AS ANY PTR\nDRAW STRING (1, 2), \"A\", , p, CUSTOM, 5",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM p AS ANY PTR = IMAGECREATE(1)", BASIC_ERR_EXPECTED_COMMA, 1));
    CHECK(fails("DIM p AS ANY PTR = IMAGECREATE(1, 2, 3, 4, 5)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(passes("DIM s AS STRING\nOPEN \"F\" FOR INPUT AS #1\nLINE INPUT #1, s\nCLOSE #1"));
    CHECK(fails("OPEN 1 FOR INPUT AS #1", BASIC_ERR_TYPE_MISMATCH, 1));
}

/**
 * SUBs and FUNCTIONs: calls, arguments, scopes, slots.
 */
static void test_procedures(void) {
    const char *box = "\nSUB box (x AS DOUBLE, y AS DOUBLE)\nPRINT x + y\nEND SUB";
    char        src[256];

    /* Called before or after where they are written, with their arguments. */
    snprintf(src, sizeof src, "box 1, 2%s", box);
    CHECK(passes(src));
    snprintf(src, sizeof src, "box 1%s", box);
    CHECK(fails(src, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    snprintf(src, sizeof src, "box \"A\", 2%s", box);
    CHECK(fails(src, BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(passes("PRINT max(3, 7)\nFUNCTION max (a AS DOUBLE, b AS DOUBLE) AS DOUBLE\n"
                 "IF a > b THEN RETURN a\nRETURN b\nEND FUNCTION"));
    CHECK(passes("FUNCTION fact (n AS DOUBLE) AS DOUBLE\nIF n < 2 THEN RETURN 1\n"
                 "RETURN n * fact(n - 1)\nEND FUNCTION"));
    CHECK(fails("FUNCTION f AS STRING\nRETURN 1\nEND FUNCTION", BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails("FUNCTION f AS STRING\nFUNCTION = 1\nEND FUNCTION", BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails("SUB s\nEND SUB\nPRINT s", BASIC_ERR_SYNTAX, 3));
    CHECK(fails("prnt 5", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("DIM v AS DOUBLE\nv", BASIC_ERR_EXPECTED_EQUAL, 2));

    /* Names: their own, and the main program's only if shared. */
    CHECK(fails("SUB s\nDIM x AS DOUBLE\nEND SUB\nx = 1", BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("DIM x AS DOUBLE\nSUB s\nx = 1\nEND SUB", BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(passes("DIM SHARED x AS DOUBLE\nSUB s\nx = 1\nEND SUB"));
    CHECK(passes("CONST W = 3\nSUB s\nPRINT W\nEND SUB"));
    CHECK(fails("SUB s\nEND SUB\nSUB s\nEND SUB", BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("DIM s AS DOUBLE\nSUB s\nEND SUB", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("SUB s (a AS DOUBLE, a AS STRING)\nEND SUB", BASIC_ERR_DUPLICATED_DEFINITION, 1));

    /* Arrays are passed whole, to array parameters. */
    CHECK(passes("DIM a(3) AS DOUBLE\ntotal a()\nSUB total (list() AS DOUBLE)\n"
                 "PRINT UBOUND(list)\nEND SUB"));
    CHECK(fails("DIM a AS DOUBLE\ntotal a\nSUB total (list() AS DOUBLE)\nEND SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM a(3) AS STRING\ntotal a()\nSUB total (list() AS DOUBLE)\nEND SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
}

/**
 * DECLARE in the program itself: a SUB or FUNCTION defined later, which
 * the definition must match, as fbc checks it.
 */
static void test_declare(void) {
    CHECK(passes("DECLARE SUB f (n AS INTEGER)\nf 1\nSUB f (k AS INTEGER)\nEND SUB"));
    CHECK(passes("DECLARE FUNCTION f AS INTEGER\nPRINT f\nFUNCTION f AS INTEGER\nRETURN 3\n"
                 "END FUNCTION"));
    CHECK(passes("DECLARE SUB f ()\nPRINT 1"));
    CHECK(fails("DECLARE SUB f (n AS INTEGER)\nSUB f (k AS DOUBLE)\nEND SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DECLARE SUB f (BYREF n AS INTEGER)\nSUB f (n AS INTEGER)\nEND SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DECLARE SUB f (n AS INTEGER)\nSUB f (k AS INTEGER, j AS INTEGER)\nEND SUB",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
    CHECK(fails("DECLARE FUNCTION f () AS INTEGER\nFUNCTION f () AS DOUBLE\nRETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(fails("DECLARE SUB f ()\nFUNCTION f () AS INTEGER\nRETURN 1\nEND FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(fails("DECLARE FUNCTION f () AS INTEGER\nSUB f ()\nEND SUB",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(fails("DECLARE SUB f ()\nDECLARE SUB f ()\nSUB f ()\nEND SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DECLARE SUB f ()\nDECLARE FUNCTION f () AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("SUB f ()\nEND SUB\nDECLARE SUB f ()", BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("DECLARE SUB f (n AS INTEGER)\nSUB f (n AS INTEGER)\nEND SUB\n"
                "SUB f (n AS INTEGER)\nEND SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("DECLARE SUB f ()\nDIM f AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DECLARE SUB f ()\nf", BASIC_ERR_UNDEFINED_REFERENCE, 2));
    CHECK(fails("DECLARE FUNCTION f () AS INTEGER\nPRINT f()", BASIC_ERR_UNDEFINED_REFERENCE, 2));
    CHECK(fails("SUB g ()\nDECLARE SUB f ()\nEND SUB", BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("IF 1 THEN\nDECLARE SUB f ()\nEND IF", BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("DECLARE CONSTRUCTOR f ()", BASIC_ERR_SYNTAX, 1));
}

/* A TYPE for the OPERATOR tests: their own lines start at 4. */
#define OP_TYPE "TYPE V\n    x AS INTEGER\nEND TYPE\n"

/**
 * Checks FOR loops whose variable is a record: the values the TYPE takes,
 * and its FOR, STEP and NEXT operators, with the errors fbc gives.
 */
static void test_for_operators(void) {
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "DIM a AS T, b AS T\n"
                "a.x = 1\n"
                "b.x = 3\n"
                "FOR i AS T = a TO b\n"
                "NEXT",
                BASIC_ERR_INVALID_DATA_TYPES, 21));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "DIM a AS T, b AS T\n"
                "a.x = 1\n"
                "b.x = 3\n"
                "FOR i AS T = a TO b STEP a\n"
                "NEXT",
                BASIC_ERR_MISSING_FOR_STEP, 21));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "DIM i AS T\n"
                "FOR i = 1 TO 3\n"
                "NEXT",
                BASIC_ERR_INVALID_DATA_TYPES, 28));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM a AS V\n"
                "FOR i AS V = a TO a\n"
                "NEXT",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE DESTRUCTOR ()\n"
                "    DECLARE OPERATOR FOR (s AS T)\n"
                "    DECLARE OPERATOR STEP (s AS T)\n"
                "    DECLARE OPERATOR NEXT (e AS T, s AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "DESTRUCTOR T ()\n"
                "    PRINT \"d\"; x;\n"
                "END DESTRUCTOR\n"
                "OPERATOR T.FOR (s AS T)\n"
                "    PRINT \"FS\"; s.x;\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP (s AS T)\n"
                "    PRINT \"SS\"; s.x;\n"
                "    x += s.x\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T, s AS T) AS INTEGER\n"
                "    PRINT \"NS\"; x;\n"
                "    IF s.x >= 0 THEN RETURN x <= e.x\n"
                "    RETURN x >= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3\n"
                "NEXT",
                BASIC_ERR_MISSING_FOR_NO_STEP, 32));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = \"a\" TO 3\n"
                "NEXT",
                BASIC_ERR_INVALID_DATA_TYPES, 27));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO \"a\"\n"
                "NEXT",
                BASIC_ERR_INVALID_DATA_TYPES, 27));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR FOR (s AS T)\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR STEP (s AS T)\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "    DECLARE OPERATOR NEXT (e AS T, s AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.FOR (s AS T)\n"
                "    PRINT \"FS\"; s.x;\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP (s AS T)\n"
                "    PRINT \"SS\"; s.x;\n"
                "    x += s.x\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T, s AS T) AS INTEGER\n"
                "    PRINT \"NS\"; x;\n"
                "    IF s.x >= 0 THEN RETURN x <= e.x\n"
                "    RETURN x >= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3 STEP \"a\"\n"
                "NEXT",
                BASIC_ERR_INVALID_DATA_TYPES, 42));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3\n"
                "    PRINT i.x\n"
                "NEXT",
                BASIC_ERR_MISSING_STEP, 24));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3\n"
                "    PRINT i.x\n"
                "NEXT",
                BASIC_ERR_MISSING_NEXT, 24));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3\n"
                "    PRINT i.x\n"
                "NEXT",
                BASIC_ERR_MISSING_FOR, 23));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR (s AS T)\n"
                "    DECLARE OPERATOR STEP (s AS T)\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR (s AS T)\n"
                "    PRINT \"FS\"; s.x;\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP (s AS T)\n"
                "    PRINT \"SS\"; s.x;\n"
                "    x += s.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3 STEP 1\n"
                "    PRINT i.x\n"
                "NEXT",
                BASIC_ERR_MISSING_NEXT, 24));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR (s AS T)\n"
                "    DECLARE OPERATOR NEXT (e AS T, s AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR (s AS T)\n"
                "    PRINT \"FS\"; s.x;\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T, s AS T) AS INTEGER\n"
                "    PRINT \"NS\"; x;\n"
                "    IF s.x >= 0 THEN RETURN x <= e.x\n"
                "    RETURN x >= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3 STEP 1\n"
                "    PRINT i.x\n"
                "NEXT",
                BASIC_ERR_MISSING_STEP, 25));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 3\n"
                "    PRINT i.y\n"
                "NEXT",
                BASIC_ERR_ELEMENT_NOT_DEFINED, 23));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE CONSTRUCTOR ()\n"
                "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "    DECLARE OPERATOR FOR ()\n"
                "    DECLARE OPERATOR STEP ()\n"
                "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T ()\n"
                "    PRINT \"c0\";\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "    x = n\n"
                "    PRINT \"c\"; n;\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "    PRINT \"F\";\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "    PRINT \"S\";\n"
                "    x += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (e AS T) AS INTEGER\n"
                "    PRINT \"N\"; x;\n"
                "    RETURN x <= e.x\n"
                "END OPERATOR\n"
                "FOR i AS T = 1 TO 2\n"
                "NEXT\n"
                "PRINT i.x",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 29));
}

/**
 * Checks records where a number or string is wanted: converted by a CAST
 * of their TYPE, else the error fbc gives for the place.
 */
static void test_casts(void) {
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "DIM a(3) AS INTEGER\n"
                "PRINT a(r)",
                BASIC_ERR_INVALID_ARRAY_INDEX, 6));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM a(3) AS INTEGER\n"
                "PRINT a(k)",
                BASIC_ERR_INVALID_ARRAY_INDEX, 11));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "SELECT CASE k\n"
                "END SELECT",
                BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "TYPE M\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go (n AS INTEGER)\n"
                "    DECLARE SUB go (s AS STRING)\n"
                "END TYPE\n"
                "SUB M.go (n AS INTEGER)\n"
                "    PRINT \"go INTEGER\"\n"
                "END SUB\n"
                "SUB M.go (s AS STRING)\n"
                "    PRINT \"go STRING\"\n"
                "END SUB\n"
                "DIM o AS M\n"
                "o.go(k)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 22));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT ABS(k)",
                BASIC_ERR_INVALID_DATA_TYPES, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM s AS STRING\n"
                "s = \"a\" & k",
                BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "FOR i AS INTEGER = 1 TO k\n"
                "NEXT",
                BASIC_ERR_MISSING_LET, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "INPUT k",
                BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "POKE k, 1",
                BASIC_ERR_INVALID_DATA_TYPES, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT \"2\" = k",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "TYPE M\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go (d AS DOUBLE)\n"
                "    DECLARE SUB go (l AS LONG)\n"
                "END TYPE\n"
                "SUB M.go (d AS DOUBLE)\n"
                "    PRINT \"go DOUBLE\"\n"
                "END SUB\n"
                "SUB M.go (l AS LONG)\n"
                "    PRINT \"go LONG\"\n"
                "END SUB\n"
                "DIM o AS M\n"
                "o.go(k)",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 22));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "TYPE M\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go (s AS STRING)\n"
                "END TYPE\n"
                "SUB M.go (s AS STRING)\n"
                "    PRINT \"go STRING\"\n"
                "END SUB\n"
                "DIM o AS M\n"
                "o.go(k)",
                BASIC_ERR_TYPE_MISMATCH, 18));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS DOUBLE\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS DOUBLE\n"
                "    PRINT \"[D]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "TYPE M\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go (n AS INTEGER)\n"
                "    DECLARE SUB go (l AS LONG)\n"
                "END TYPE\n"
                "SUB M.go (n AS INTEGER)\n"
                "    PRINT \"go INTEGER\"\n"
                "END SUB\n"
                "SUB M.go (l AS LONG)\n"
                "    PRINT \"go LONG\"\n"
                "END SUB\n"
                "DIM o AS M\n"
                "o.go(k)",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 22));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS DOUBLE\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "OPERATOR C.CAST () AS DOUBLE\n"
                "    PRINT \"[D]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "TYPE M\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go (n AS INTEGER)\n"
                "    DECLARE SUB go (d AS DOUBLE)\n"
                "END TYPE\n"
                "SUB M.go (n AS INTEGER)\n"
                "    PRINT \"go INTEGER\"\n"
                "END SUB\n"
                "SUB M.go (d AS DOUBLE)\n"
                "    PRINT \"go DOUBLE\"\n"
                "END SUB\n"
                "DIM o AS M\n"
                "o.go(k)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 27));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "SUB f (s AS STRING)\n"
                "END SUB\n"
                "f(k)",
                BASIC_ERR_TYPE_MISMATCH, 12));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT -k",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "PRINT -r",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "PRINT ABS(r)",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "IF r THEN PRINT 1",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "DIM n AS INTEGER = r",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "PRINT r + 1",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "PRINT r & \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT k + 1",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "IF k THEN PRINT 1",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "DIM n AS INTEGER\n"
                "n += r",
                BASIC_ERR_TYPE_MISMATCH, 6));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM n AS INTEGER\n"
                "n += k",
                BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM s AS STRING\n"
                "s += k",
                BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "SUB f (n AS INTEGER)\n"
                "END SUB\n"
                "f(r)",
                BASIC_ERR_TYPE_MISMATCH, 7));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM s AS STRING\n"
                "s = k",
                BASIC_ERR_INVALID_ASSIGNMENT, 11));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT LEFT(\"abc\", k)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT SPACE(k)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "PRINT LEFT(r, 1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "WHILE r\n"
                "WEND",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT MID(k, 1, 1)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT INSTR(k, \"2\")",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT UCASE(k)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT STR(k)",
                BASIC_ERR_INVALID_DATA_TYPES, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT VAL(k)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT CHR(k)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "PRINT HEX(k)",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "COLOR k",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM a(k) AS INTEGER",
                BASIC_ERR_INVALID_DATA_TYPES, 10));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "DIM n AS INTEGER\n"
                "n = r",
                BASIC_ERR_INVALID_ASSIGNMENT, 6));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM s AS STRING = k",
                BASIC_ERR_INVALID_DATA_TYPES, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS INTEGER\n"
                "    PRINT \"[I]\";\n"
                "    RETURN 2\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "DIM s AS STRING\n"
                "s &= k",
                BASIC_ERR_TYPE_MISMATCH, 11));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM k AS C\n"
                "FOR i AS INTEGER = k TO 3\n"
                "NEXT",
                BASIC_ERR_MISSING_LET, 10));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM SHARED k AS C\n"
                "FUNCTION f () AS INTEGER\n"
                "    RETURN k\n"
                "END FUNCTION",
                BASIC_ERR_INVALID_ASSIGNMENT, 11));
    CHECK(fails("TYPE C\n"
                "    x AS INTEGER\n"
                "    DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR C.CAST () AS STRING\n"
                "    PRINT \"[S]\";\n"
                "    RETURN \"2\"\n"
                "END OPERATOR\n"
                "DIM SHARED k AS C\n"
                "FUNCTION f () AS INTEGER\n"
                "    f = k\n"
                "END FUNCTION",
                BASIC_ERR_INVALID_ASSIGNMENT, 11));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "DO\n"
                "LOOP UNTIL r",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 6));
    CHECK(fails("TYPE V\n"
                "    x AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS V\n"
                "PRINT r = r",
                BASIC_ERR_TYPE_MISMATCH, 5));
}

/**
 * Checks OPERATORs: where they may stand, their heads as fbc checks them,
 * and the operations that find none.
 */
static void test_operators(void) {
    CHECK(passes(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\nRETURN a\nEND OPERATOR\n"
                         "DIM p AS V\np = p + p"));
    CHECK(passes("TYPE T\ncast AS INTEGER\nlet AS INTEGER\noperator AS INTEGER\nEND TYPE"));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\n    FUNCTION = a\nEND OPERATOR",
                BASIC_ERR_EXPECTED_OPERATOR, 5));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\n    PROPERTY = a\nEND OPERATOR",
                BASIC_ERR_ILLEGAL_OUTSIDE_PROPERTY, 5));
    CHECK(fails(OP_TYPE "SUB s\n    OPERATOR = 1\nEND SUB", BASIC_ERR_ILLEGAL_OUTSIDE_OPERATOR, 5));
    CHECK(fails(OP_TYPE "SUB s\n    EXIT OPERATOR\nEND SUB", BASIC_ERR_ILLEGAL_OUTSIDE_OPERATOR, 5));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\n    RETURN\nEND OPERATOR",
                BASIC_ERR_EXPECTED_EXPRESSION, 5));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\nEND FUNCTION",
                BASIC_ERR_EXPECTED_END_OPERATOR, 5));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\n    PRINT 1",
                BASIC_ERR_EXPECTED_END_OPERATOR, 4));
    CHECK(fails(OP_TYPE "OPERATOR ANDALSO (a AS V, b AS V) AS V\nEND OPERATOR",
                BASIC_ERR_EXPECTED_OPERATOR, 4));
    CHECK(fails(OP_TYPE "OPERATOR = 1", BASIC_ERR_EXPECTED_RESULT_TYPE, 4));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V)\nEND OPERATOR", BASIC_ERR_EXPECTED_RESULT_TYPE,
                4));

    /* The same parameters twice, whatever the result or the names. */
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\nRETURN a\nEND OPERATOR\n"
                        "OPERATOR + (q AS V, r AS V) AS V\nRETURN q\nEND OPERATOR",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\nEND OPERATOR\n"
                        "OPERATOR + (a AS V, b AS V) AS INTEGER\nEND OPERATOR",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails(OP_TYPE "OPERATOR NOT (a AS V) AS V\nRETURN a\nEND OPERATOR\n"
                        "OPERATOR NOT (a AS V, b AS V) AS V\nRETURN a\nEND OPERATOR",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 7));

    /* Members and the others. */
    CHECK(fails(OP_TYPE "OPERATOR CAST (a AS V) AS INTEGER\nEND OPERATOR",
                BASIC_ERR_OPERATOR_MUST_BE_MEMBER, 4));
    CHECK(fails(OP_TYPE "OPERATOR LET (a AS V, b AS INTEGER)\nEND OPERATOR",
                BASIC_ERR_OPERATOR_MUST_BE_MEMBER, 4));
    CHECK(fails(OP_TYPE "OPERATOR FOR (a AS V)\nEND OPERATOR", BASIC_ERR_OPERATOR_MUST_BE_MEMBER,
                4));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR + (b AS V) AS V\nEND TYPE",
                BASIC_ERR_OPERATOR_CANNOT_BE_MEMBER, 3));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR += (b AS V) AS V\nEND TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS INTEGER, b AS INTEGER) AS INTEGER\nRETURN 1\n"
                        "END OPERATOR",
                BASIC_ERR_NEED_UDT_PARAMETER, 4));
    CHECK(fails(OP_TYPE "OPERATOR - (a AS INTEGER) AS INTEGER\nRETURN 1\nEND OPERATOR",
                BASIC_ERR_NEED_UDT_PARAMETER, 4));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR LET (BYVAL b AS V)\nEND TYPE",
                BASIC_ERR_CLONING_BYVAL, 3));
    CHECK(passes("TYPE V\nx AS INTEGER\nDECLARE OPERATOR LET (b AS V)\nEND TYPE"));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR CAST () AS V\nEND TYPE",
                BASIC_ERR_SAME_PARAMETER_AND_RESULT, 3));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR FOR (n AS INTEGER)\nEND TYPE",
                BASIC_ERR_PARAMETER_NOT_PARENT, 3));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR NEXT (BYREF e AS V) AS DOUBLE\nEND TYPE",
                BASIC_ERR_INVALID_RESULT_TYPE, 3));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR NEXT () AS INTEGER\nEND TYPE",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR STEP () AS INTEGER\nEND TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR LET (n AS INTEGER)\nEND TYPE\n"
                "OPERATOR V.LET (n AS INTEGER)\nEND OPERATOR\nOPERATOR V.LET (b AS V)\n"
                "END OPERATOR",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 7));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR LET (n AS INTEGER)\nEND TYPE\n"
                "OPERATOR V.LET (n AS INTEGER)\n    RETURN 1\nEND OPERATOR",
                BASIC_ERR_SYNTAX, 6));
    CHECK(fails("TYPE V\nx AS INTEGER\nDECLARE OPERATOR LET (n AS INTEGER)\nEND TYPE\n"
                "OPERATOR V.LET (n AS INTEGER)\n    OPERATOR = 1\nEND OPERATOR",
                BASIC_ERR_SYNTAX, 6));

    /* DECLARE OPERATOR, and its definition. */
    CHECK(fails(OP_TYPE "DECLARE OPERATOR + (a AS V, b AS V) AS V\nDIM p AS V\np = p + p",
                BASIC_ERR_UNDEFINED_REFERENCE, 6));
    CHECK(fails(OP_TYPE "DECLARE OPERATOR + (a AS V, b AS V) AS V\n"
                        "OPERATOR + (a AS V, b AS V) AS INTEGER\nEND OPERATOR",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 5));
    CHECK(fails(OP_TYPE "DECLARE OPERATOR + (a AS V, b AS V) AS V\n"
                        "DECLARE OPERATOR + (a AS V, b AS V) AS V",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));

    /* Operations no OPERATOR takes. */
    CHECK(fails(OP_TYPE "DIM p AS V\np = -p", BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails(OP_TYPE "OPERATOR <> (a AS V, b AS V) AS INTEGER\nRETURN 0\nEND OPERATOR\n"
                        "DIM p AS V\nPRINT p = p",
                BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\nRETURN a\nEND OPERATOR\n"
                        "DIM p AS V\nPRINT 1 + p",
                BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\nRETURN a\nEND OPERATOR\n"
                        "DIM p AS V, q AS V\np += q\np -= q",
                BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(fails(OP_TYPE "OPERATOR + (a AS V, b AS V) AS V\n    RETURN 1\nEND OPERATOR",
                BASIC_ERR_INVALID_ASSIGNMENT, 5));
    CHECK(fails(OP_TYPE "FUNCTION f () AS V\n    RETURN 1\nEND FUNCTION",
                BASIC_ERR_INVALID_ASSIGNMENT, 5));

    /* LET alone neither takes += nor values of other types. */
    const char *let = "TYPE L\nx AS INTEGER\nDECLARE OPERATOR LET (n AS INTEGER)\nEND TYPE\n"
                      "OPERATOR L.LET (n AS INTEGER)\nEND OPERATOR\n";
    char src[512];
    snprintf(src, sizeof src, "%sDIM l1 AS L\nl1 += 1", let);
    CHECK(fails(src, BASIC_ERR_TYPE_MISMATCH, 8));
    snprintf(src, sizeof src, "%sDIM l1 AS L\nl1 = \"7\"", let);
    CHECK(fails(src, BASIC_ERR_INVALID_ASSIGNMENT, 8));
    snprintf(src, sizeof src, "%sDIM l2 AS L = 3", let);
    CHECK(fails(src, BASIC_ERR_INVALID_DATA_TYPES, 7));
}

/**
 * The slots values live in: parameters and own variables in the frame,
 * STATIC and the main program's in global slots.
 */
static void test_slots(void) {
    CHECK(passes("DIM g AS DOUBLE\nSUB s (a AS DOUBLE)\nDIM b AS DOUBLE\nSTATIC c AS DOUBLE\n"
                 "END SUB\nDIM h AS DOUBLE"));
    symbol_t *sub = symbols_find(symbols.main.symbols, "s", 1);
    CHECK(sub && sub->kind == SYM_SUB && sub->frame == 2 && sub->parameters == 1);

    /* g is global 0, c (STATIC) global 1, h global 2; a and b in s's frame. */
    const ast_node_t *body = program->next->body;
    CHECK(program->a->symbol->slot == 0 && !(program->a->symbol->flags & SYM_LOCAL));
    CHECK(program->next->a->symbol->slot == 0 && (program->next->a->symbol->flags & SYM_LOCAL));
    CHECK(body->a->symbol->slot == 1 && (body->a->symbol->flags & SYM_LOCAL));
    CHECK(body->next->a->symbol->slot == 1 && (body->next->a->symbol->flags & SYM_STATIC));
    CHECK(program->next->next->a->symbol->slot == 2 && symbols.globals == 3);
}

/**
 * The offset of a field of a TYPE of the main program, as the layout
 * pass noted it.
 *
 * @param type   the TYPE's name
 * @param field  the field's name
 * @return       its offset; UINT64_MAX if there is no such field
 */
static uint64_t offset_of(const char *type, const char *field) {
    const symbol_t *t = symbols_find_kind(symbols.main.symbols, type, strlen(type), true);
    const symbol_t *f = t ? symbols_find(t->fields, field, strlen(field)) : NULL;
    return f ? f->offset : UINT64_MAX;
}

/**
 * The size of a record of a TYPE of the main program, as the layout pass
 * noted it.
 *
 * @param type  the TYPE's name
 * @return      its size
 */
static uint64_t size_of(const char *type) {
    return symbols_find_kind(symbols.main.symbols, type, strlen(type), true)->size;
}

/**
 * The layout of records, as fbc's OFFSETOF and SIZEOF give it: fields at
 * their natural alignment, or FIELD = n's; a base first, OBJECT's table
 * address first of all; an array field's elements, or its descriptor.
 */
static void test_record_layout(void) {
    CHECK(passes("TYPE T\na AS BYTE\nb AS INTEGER\ns AS STRING\nz AS STRING * 3\nd AS DOUBLE\n"
                 "w AS ZSTRING * 5\narr(1 TO 3) AS SHORT\nq AS LONG\nEND TYPE\n"
                 "TYPE P FIELD = 2\na AS BYTE\nb AS LONG\nc AS DOUBLE\nEND TYPE\n"
                 "TYPE B EXTENDS OBJECT\nx AS BYTE\nEND TYPE\n"
                 "TYPE D EXTENDS B\ny AS INTEGER\ndyn(ANY) AS INTEGER\nEND TYPE"));
    CHECK(offset_of("T", "a") == 0 && offset_of("T", "b") == 8 && offset_of("T", "s") == 16);
    CHECK(offset_of("T", "z") == 40 && offset_of("T", "d") == 48 && offset_of("T", "w") == 56);
    CHECK(offset_of("T", "arr") == 62 && offset_of("T", "q") == 68 && size_of("T") == 72);
    CHECK(offset_of("P", "a") == 0 && offset_of("P", "b") == 2 && offset_of("P", "c") == 6);
    CHECK(size_of("P") == 14 && offset_of("B", "x") == 8 && size_of("B") == 16);
    CHECK(offset_of("D", "y") == 16 && offset_of("D", "dyn") == 24 && size_of("D") == 96);

    /* A fixed array field's bounds, for the interpreter. */
    const symbol_t *t   = symbols_find_kind(symbols.main.symbols, "T", 1, true);
    const symbol_t *arr = symbols_find(t->fields, "arr", 3);
    CHECK(arr->bounds && arr->bounds[0] == 1 && arr->bounds[1] == 3 && arr->size == 2);
}

/**
 * A procedure's frame: each variable at the next offset its slot's
 * alignment allows, an address for a BYREF parameter, a descriptor for an
 * array.
 */
static void test_frame_layout(void) {
    CHECK(passes("SUB s (BYVAL a AS BYTE, b AS INTEGER, c() AS LONG)\nDIM d AS SHORT\n"
                 "DIM e(3) AS BYTE\nDIM f AS STRING\nEND SUB"));
    const symbol_t   *sub   = symbols_find(symbols.main.symbols, "s", 1);
    const ast_node_t *param = program->a;
    const ast_node_t *body  = program->body;
    CHECK(param->symbol->offset == 0 && param->next->symbol->offset == 8);
    CHECK(param->next->next->symbol->offset == 16);
    CHECK(body->a->symbol->offset == 24 && body->next->a->symbol->offset == 32);
    CHECK(body->next->next->a->symbol->offset == 104 && sub->size == 128);
}

/**
 * Statements where they may stand.
 */
static void test_placement(void) {
    CHECK(fails("EXIT FOR", BASIC_ERR_ILLEGAL_OUTSIDE_FOR, 1));
    CHECK(passes("FOR i AS INTEGER = 1 TO 2\nIF i THEN EXIT FOR\nCONTINUE FOR\nNEXT"));
    CHECK(fails("DO\nCONTINUE FOR\nLOOP", BASIC_ERR_ILLEGAL_OUTSIDE_FOR, 2));
    CHECK(fails("FOR i AS INTEGER = 1 TO 2\nEXIT DO\nNEXT", BASIC_ERR_ILLEGAL_OUTSIDE_DO, 2));
    CHECK(fails("CONTINUE WHILE", BASIC_ERR_ILLEGAL_OUTSIDE_WHILE, 1));
    CHECK(fails("RETURN", BASIC_ERR_ILLEGAL_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("RETURN 1", BASIC_ERR_ILLEGAL_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("SUB s\nRETURN 1\nEND SUB", BASIC_ERR_SYNTAX, 2));
    CHECK(fails("FUNCTION f AS DOUBLE\nRETURN\nEND FUNCTION", BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("FUNCTION = 1", BASIC_ERR_ILLEGAL_OUTSIDE_FUNCTION, 1));
    CHECK(fails("SUB s\nEXIT FUNCTION\nEND SUB", BASIC_ERR_ILLEGAL_OUTSIDE_FUNCTION, 2));
    CHECK(fails("EXIT SUB", BASIC_ERR_ILLEGAL_OUTSIDE_SUB, 1));
    CHECK(passes("SUB s\nEXIT SUB\nRETURN\nEND SUB"));
    CHECK(fails("IF 1 THEN\nDIM SHARED x AS DOUBLE\nEND IF", BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("SUB s\nDIM SHARED x AS DOUBLE\nEND SUB", BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(passes("OPEN \"X\" FOR OUTPUT AS 1: OPEN \"Y\" FOR APPEND AS 2"));
}

/**
 * Labels: GOTO and RESTORE.
 */
static void test_labels(void) {
    CHECK(passes("GOTO done\nPRINT 1\ndone:"));
    CHECK(fails("GOTO nowhere", BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("a:\na:", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("top:\nSUB s\nGOTO top\nEND SUB", BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 3));
    CHECK(passes("SUB s\ntop:\nGOTO top\nEND SUB\ntop:"));
    CHECK(passes("levels:\nDATA 1\nSUB s\nRESTORE levels\nEND SUB"));

    /* GOTO out of blocks, within one, and into one, as in fbc. */
    CHECK(passes("again:\nFOR i AS INTEGER = 1 TO 3\nIF i = 2 THEN GOTO again\nNEXT"));
    CHECK(passes("FOR i AS INTEGER = 1 TO 3\nGOTO skip\nPRINT i\nskip:\nNEXT"));
    CHECK(passes("DO\nIF INKEY <> \"\" THEN GOTO done\nLOOP\ndone:"));
    CHECK(passes("GOTO inside\nFOR i AS INTEGER = 1 TO 3\ninside:\nNEXT"));
    CHECK(passes("IF 1 THEN\na:\nELSE\nGOTO a\nEND IF"));
    CHECK(passes("WHILE 1\nx:\nWEND\nWHILE 1\nGOTO x\nWEND"));
}

/**
 * Lines at READY.: declarations live on, and may be run again with the
 * same type; a line with an error leaves nothing behind.
 *
 * @param src  the line
 * @return     true if it passed (else the prompt's symbols are as before)
 */
static bool prompt_line(const char *src) {
    symbols_mark_t mark = symbols_mark(&symbols);
    bool           ok   = analyze_with(src, true);
    if (!ok) {
        symbols_rollback(&symbols, mark);
    }
    return ok;
}

/**
 * The prompt's lines, one after another.
 */
static void test_prompt(void) {
    ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
    symbols_init(&symbols, &symbol_arena);

    CHECK(prompt_line("VAR a = 5: PRINT a * 2"));
    uint32_t slot = symbols_find(symbols.main.symbols, "a", 1)->slot;
    CHECK(prompt_line("VAR a = 6: PRINT a * 2"));
    CHECK(symbols_find(symbols.main.symbols, "A", 1)->slot == slot);
    CHECK(!prompt_line("VAR a = \"X\"") && errors.code == BASIC_ERR_DUPLICATED_DEFINITION);
    CHECK(prompt_line("a = 1"));

    /* A line with an error declares nothing. */
    CHECK(!prompt_line("DIM b AS STRING: PRINT nosuch"));
    CHECK(!prompt_line("PRINT b") && errors.code == BASIC_ERR_VARIABLE_NOT_DECLARED);
    CHECK(prompt_line("DIM b AS STRING: b = \"OK\""));

    /* A FOR loop's own variable is gone after the line. */
    CHECK(prompt_line("FOR i AS INTEGER = 1 TO 3: PRINT i: NEXT"));
    CHECK(!prompt_line("PRINT i") && errors.code == BASIC_ERR_VARIABLE_NOT_DECLARED);
}

/**
 * The spec's example program (docs/basic.md, "An example").
 */
static void test_example(void) {
    CHECK(passes("CONST TOP = 100\n"
                 "DIM AS DOUBLE secret, guess, tries\n"
                 "RANDOMIZE TIMER\n"
                 "secret = INT(RND * TOP) + 1\n"
                 "PRINT \"I'M THINKING OF A NUMBER FROM 1 TO\"; TOP\n"
                 "DO\n"
                 "    INPUT \"YOUR GUESS\"; guess\n"
                 "    tries += 1\n"
                 "    IF guess < secret THEN\n"
                 "        PRINT \"HIGHER\"\n"
                 "    ELSEIF guess > secret THEN\n"
                 "        PRINT \"LOWER\"\n"
                 "    END IF\n"
                 "LOOP UNTIL guess = secret\n"
                 "celebrate tries\n"
                 "END\n"
                 "SUB celebrate (n AS DOUBLE)\n"
                 "    SixtyFour.Border culng((culng(cubyte(255)) shl 16) or (culng(cubyte(0)) shl 8) or culng(cubyte(0)) or (&hFF000000ul))\n"
                 "    PRINT \"GOT IT IN\"; n; \" TRIES!\"\n"
                 "END SUB\n"));

    /* Types are noted on the tree: secret = INT(RND * TOP) + 1 */
    const ast_node_t *assign = program->next->next->next;
    CHECK(assign->kind == AST_ASSIGN && assign->b->type == TYPE_DOUBLE);
    CHECK(assign->a->symbol && assign->a->symbol->kind == SYM_VARIABLE);
}

/**
 * Access to a TYPE's members: PRIVATE, PUBLIC and PROTECTED, as fbc checks it; PRIVATE and PUBLIC before procedures and declarations.
 */
static void test_access(void) {
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.x",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "PRIVATE\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_COLON, 2));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  DECLARE SUB s()\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "END SUB\n"
                "DIM v AS T\n"
                "v.s()",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = T(1)\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v.x = 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "PROTECTED:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.x",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR + (a AS T, b AS T) AS INTEGER\n"
                "  RETURN a.x + b.x\n"
                "END OPERATOR\n"
                "DIM v AS T\n"
                "PRINT v + v",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR LET (a AS INTEGER)\n"
                "END TYPE\n"
                "OPERATOR T.LET (a AS INTEGER)\n"
                "  x = a\n"
                "END OPERATOR\n"
                "DIM v AS T\n"
                "v = 5",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR CAST () AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR T.CAST () AS INTEGER\n"
                "  RETURN x\n"
                "END OPERATOR\n"
                "DIM v AS T\n"
                "PRINT v + 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.p AS INTEGER\n"
                "  RETURN x\n"
                "END PROPERTY\n"
                "DIM v AS T\n"
                "PRINT v.p",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = (1)\n"
                "PRINT 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 5));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v = TYPE(1)\n"
                "PRINT 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "WITH v\n"
                "  PRINT .x\n"
                "END WITH",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 7));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s(a AS INTEGER)\n"
                "PRIVATE:\n"
                "  DECLARE SUB s(a AS STRING)\n"
                "END TYPE\n"
                "SUB T.s(a AS INTEGER)\n"
                "  PRINT \"i\"\n"
                "END SUB\n"
                "SUB T.s(a AS STRING)\n"
                "  PRINT \"s\"\n"
                "END SUB\n"
                "DIM v AS T\n"
                "v.s(1)\n"
                "v.s(\"a\")",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 15));
    CHECK(fails("TYPE T\n"
                "PRIVATE: x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.x",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 5));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  a(3) AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.a(1)",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE A\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE B\n"
                "  a AS A\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB B.s()\n"
                "  PRINT a.x\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE A\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DESTRUCTOR A()\n"
                "END DESTRUCTOR\n"
                "TYPE B\n"
                "  a AS A\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 9));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "  DECLARE OPERATOR STEP ()\n"
                "  DECLARE OPERATOR NEXT (last AS T) AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR FOR ()\n"
                "END TYPE\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "  this.n = n\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "  n += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (last AS T) AS INTEGER\n"
                "  RETURN n <= last.n\n"
                "END OPERATOR\n"
                "FOR d AS T = 1 TO 3\n"
                "  PRINT d.n;\n"
                "NEXT",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 20));
    CHECK(fails("TYPE A\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR A()\n"
                "END CONSTRUCTOR\n"
                "TYPE B\n"
                "  a AS A\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, 9));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR LET (o AS T)\n"
                "END TYPE\n"
                "OPERATOR T.LET (o AS T)\n"
                "END OPERATOR\n"
                "DIM v AS T, u AS T\n"
                "u = v",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR(o AS T)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(o AS T)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T\n"
                "DIM u AS T = v\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 12));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "DIM a(3) AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "FUNCTION f() AS T\n"
                "  DIM r AS T\n"
                "  RETURN r\n"
                "END FUNCTION\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 9));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "  DECLARE OPERATOR FOR ()\n"
                "  DECLARE OPERATOR NEXT (last AS T) AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR STEP ()\n"
                "END TYPE\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "  this.n = n\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "  n += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (last AS T) AS INTEGER\n"
                "  RETURN n <= last.n\n"
                "END OPERATOR\n"
                "FOR d AS T = 1 TO 3\n"
                "  PRINT d.n;\n"
                "NEXT",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 22));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR CAST () AS STRING\n"
                "END TYPE\n"
                "OPERATOR T.CAST () AS STRING\n"
                "  RETURN \"a\"\n"
                "END OPERATOR\n"
                "DIM v AS T\n"
                "PRINT v",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE PROPERTY p (a AS INTEGER)\n"
                "END TYPE\n"
                "PROPERTY T.p AS INTEGER\n"
                "  RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.p (a AS INTEGER)\n"
                "  x = a\n"
                "END PROPERTY\n"
                "DIM v AS T\n"
                "PRINT v.p\n"
                "v.p = 3",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 15));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR += (a AS INTEGER)\n"
                "END TYPE\n"
                "OPERATOR T.+= (a AS INTEGER)\n"
                "  x += a\n"
                "END OPERATOR\n"
                "DIM v AS T\n"
                "v += 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("SUB s()\n"
                "PRIVATE:\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("PRIVATE:\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = 5\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 11));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "SUB s()\n"
                "  DIM v AS T\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 9));
    CHECK(fails("TYPE T\n"
                "PUBLIC\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_COLON, 2));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "  DECLARE OPERATOR FOR ()\n"
                "  DECLARE OPERATOR STEP ()\n"
                "PRIVATE:\n"
                "  DECLARE OPERATOR NEXT (last AS T) AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "  this.n = n\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "  n += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (last AS T) AS INTEGER\n"
                "  RETURN n <= last.n\n"
                "END OPERATOR\n"
                "FOR d AS T = 1 TO 3\n"
                "  PRINT d.n;\n"
                "NEXT",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 22));
    CHECK(fails("PRIVATE PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("SUB s()\n"
                "  PRIVATE DIM x AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("SCOPE\n"
                "  PRIVATE DIM x AS INTEGER\n"
                "END SCOPE",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("PRIVATE DECLARE SUB s()",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRIVATE x AS INTEGER",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DIM PRIVATE AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("TYPE T\n"
                "  PRIVATE AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_COLON, 2));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(fails("IF 1 THEN PRIVATE SUB s()",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 1));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = (1, 2)\n"
                "PRINT v.x",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM a(3) AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "VAR v = T(1)\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 11));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "PRINT T(1).x",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 11));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "REDIM a(3) AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, 11));
    CHECK(fails("TYPE T\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS T\n"
                "  DIM r AS T\n"
                "  RETURN r\n"
                "END FUNCTION\n"
                "PRINT f().x",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION T.g() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "DIM v AS T\n"
                "PRINT v.g() + 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "SUB s()\n"
                "  STATIC v AS T\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 9));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM SHARED v AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "REDIM a(3) AS T\n"
                "PRINT 1",
                BASIC_ERR_NO_ACCESS_TO_DESTRUCTOR, 8));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE OPERATOR FOR ()\n"
                "  DECLARE OPERATOR STEP ()\n"
                "  DECLARE OPERATOR NEXT (last AS T) AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T (n AS INTEGER)\n"
                "  this.n = n\n"
                "END CONSTRUCTOR\n"
                "OPERATOR T.FOR ()\n"
                "END OPERATOR\n"
                "OPERATOR T.STEP ()\n"
                "  n += 1\n"
                "END OPERATOR\n"
                "OPERATOR T.NEXT (last AS T) AS INTEGER\n"
                "  RETURN n <= last.n\n"
                "END OPERATOR\n"
                "FOR d AS T = 1 TO 3\n"
                "  PRINT d.n;\n"
                "NEXT",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 20));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR(o AS T)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(o AS T)\n"
                "END CONSTRUCTOR\n"
                "SUB s(BYVAL a AS T)\n"
                "END SUB\n"
                "DIM v AS T\n"
                "s(v)",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 14));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PROTECTED:\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "END SUB\n"
                "DIM v AS T\n"
                "v.s()",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
}

/**
 * STATIC fields, STATIC member procedures, CONSTs and REDIM fields in a TYPE, as fbc checks them.
 */
static void test_statics(void) {
    /* fbc finds the field by its basic type and pointer depth, then
     * wants the same TYPE or procedure behind them. */
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC p AS LONG PTR\n"
                "END TYPE\n"
                "DIM T.p AS LONG PTR PTR\n",
                BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC g AS FUNCTION (a AS LONG) AS LONG\n"
                "END TYPE\n"
                "DIM T.g AS FUNCTION (a AS SHORT) AS LONG\n",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE A\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE B\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC r AS A\n"
                "END TYPE\n"
                "DIM T.r AS B\n",
                BASIC_ERR_TYPE_MISMATCH, 11));

    /* A start value known before the program runs: a field's address or
     * a variable of the main program's is none, as in fbc. */
    CHECK(fails("TYPE T\n"
                "  a AS LONG\n"
                "  b AS LONG\n"
                "END TYPE\n"
                "DIM SHARED t1 AS T\n"
                "DIM SHARED p AS LONG PTR = @t1.b\n",
                BASIC_ERR_EXPECTED_CONSTANT, 6));
    CHECK(fails("DIM x AS LONG\nDIM SHARED p AS LONG PTR = @x\n",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("SUB s ()\n  DIM x AS LONG\n  STATIC p AS LONG PTR = @x\nEND SUB\n",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "PRINT T.count",
                BASIC_ERR_UNDEFINED_REFERENCE, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "DIM T.count AS INTEGER\n"
                "DIM T.count AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM T.x AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 4));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "DIM T.count AS STRING\n"
                "PRINT 1",
                BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC count AS INTEGER = 3\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXTERN_INITIALIZED, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC a(3) AS INTEGER\n"
                "END TYPE\n"
                "DIM T.a(4) AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_EXTERN_BOUNDS_MISMATCH, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC s AS STRING\n"
                "END TYPE\n"
                "DIM T.s AS STRING = \"hi\"\n"
                "PRINT T.s; LEN(T.s)",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 5));
    CHECK(fails("TYPE T\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "DIM T.count AS INTEGER = 2\n"
                "PRINT T.count",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "SUB s()\n"
                "  DIM T.count AS INTEGER\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "DIM T.count AS INTEGER = 3\n"
                "PRINT T.count",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 7));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC count AS INTEGER\n"
                "END TYPE\n"
                "DIM T.count\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC x AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB hello()\n"
                "END TYPE\n"
                "SUB T.hello()\n"
                "  PRINT x\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB hello()\n"
                "END TYPE\n"
                "SUB T.hello()\n"
                "  PRINT this.x\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB hello()\n"
                "  DECLARE SUB other()\n"
                "END TYPE\n"
                "SUB T.hello()\n"
                "  other()\n"
                "END SUB\n"
                "SUB T.other()\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_MEMBER_NOT_STATIC, 7));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "T.m()",
                BASIC_ERR_MEMBER_NOT_STATIC, 7));
    CHECK(fails("STATIC SUB s()\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_STATIC_NON_MEMBER, 1));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC PROPERTY p AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_MEMBER_CANNOT_BE_STATIC, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC OPERATOR CAST() AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_OPERATOR_CANNOT_BE_STATIC, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC CONSTRUCTOR()\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_MEMBER_CANNOT_BE_STATIC, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "STATIC SUB T.s()\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_STATIC_NOT_IN_DECLARE, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB s(a AS INTEGER)\n"
                "  DECLARE SUB s(a AS STRING)\n"
                "END TYPE\n"
                "SUB T.s(a AS INTEGER)\n"
                "END SUB\n"
                "SUB T.s(a AS STRING)\n"
                "END SUB\n"
                "T.s(\"a\")",
                BASIC_ERR_MEMBER_NOT_STATIC, 10));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE STATIC SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "END SUB\n"
                "T.s()",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB s()\n"
                "END TYPE\n"
                "T.s()",
                BASIC_ERR_UNDEFINED_REFERENCE, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC OPERATOR + (a AS T, b AS T) AS T\n"
                "END TYPE\n"
                "OPERATOR T.+ (a AS T, b AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.x = a.x + b.x\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "DIM v AS T, w AS T\n"
                "v.x = 1: w.x = 2\n"
                "PRINT (v + w).x",
                BASIC_ERR_OPERATOR_CANNOT_BE_MEMBER, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  CONST n = 3\n"
                "END TYPE\n"
                "PRINT T.n",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  REDIM a() AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "REDIM v.a(2)\n"
                "PRINT UBOUND(v.a)",
                BASIC_ERR_EXPECTED_EXPRESSION, 3));
    CHECK(fails("TYPE T\n"
                "  CONST n = 3\n"
                "END TYPE\n"
                "PRINT T.n",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  CONST x = 3\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  CONST n = 3\n"
                "END TYPE\n"
                "T.n = 4",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT T.x",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "END TYPE\n"
                "DIM a AS INTEGER = 5\n"
                "DIM T.k AS INTEGER = a\n"
                "PRINT T.k",
                BASIC_ERR_EXPECTED_CONSTANT, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM T.zz AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 4));
    CHECK(fails("DIM Q.zz AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "END TYPE\n"
                "SCOPE\n"
                "  DIM T.k AS INTEGER\n"
                "END SCOPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "  DECLARE SUB k()\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "DIM T.k AS INTEGER\n"
                "SUB T.s()\n"
                "  DIM T.k AS INTEGER\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT T",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  k = 1\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_UNDEFINED_REFERENCE, 7));
    CHECK(fails("CONST c = 1\n"
                "c = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC a(3) AS INTEGER\n"
                "END TYPE\n"
                "DIM T.a() AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC a(1 TO 3) AS INTEGER\n"
                "END TYPE\n"
                "DIM T.a(3) AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_EXTERN_BOUNDS_MISMATCH, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "END TYPE\n"
                "DIM T.k(3) AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC a(3) AS INTEGER\n"
                "END TYPE\n"
                "DIM T.a AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS LONG\n"
                "END TYPE\n"
                "DIM T.k AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "END TYPE\n"
                "TYPE U\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB U.s()\n"
                "  DIM T.k AS INTEGER\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_DECLARATION_OUTSIDE_NAMESPACE, 10));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  CONST c = 1\n"
                "END TYPE\n"
                "DIM T.c AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB s()\n"
                "END TYPE\n"
                "DIM T.s AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  REDIM y AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_ARRAY, 3));
    CHECK(fails("DECLARE STATIC SUB s()\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  REDIM a(2) AS INTEGER = {1, 2, 3}\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, 3));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  CONST k = x\n"
                "END TYPE\n"
                "PRINT T.k",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 3));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER = 2\n"
                "  b AS INTEGER = a + 1\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.b",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 3));
    CHECK(fails("DIM SHARED a AS INTEGER = 5\n"
                "TYPE T\n"
                "  a AS INTEGER = 2\n"
                "  b AS INTEGER = a + 1\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.b",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 4));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE FUNCTION f() AS INTEGER\n"
                "  b AS INTEGER = f()\n"
                "END TYPE\n"
                "FUNCTION T.f() AS INTEGER\n"
                "  RETURN 9\n"
                "END FUNCTION\n"
                "DIM v AS T\n"
                "PRINT v.b",
                BASIC_ERR_MEMBER_NOT_STATIC, 4));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT T.zz",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  PRINT \"s\"\n"
                "END SUB\n"
                "T.s = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 8));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "END TYPE\n"
                "DIM T.k AS INTEGER\n"
                "T.k",
                BASIC_ERR_EXPECTED_EQUAL, 6));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "  CONST n = 2\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  n = 3\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 7));
}

/**
 * Inheritance (EXTENDS, BASE, VIRTUAL, ABSTRACT, OVERRIDE, IS), with the errors fbc gives.
 */
static void test_inheritance(void) {
    CHECK(fails("TYPE TB EXTENDS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_CLASS_TYPE, 1));
    CHECK(fails("TYPE TB EXTENDS Q\n"
                "  y AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE TB EXTENDS TB\n"
                "  y AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB\n"
                "DIM va AS TA\n"
                "vb = va",
                BASIC_ERR_INVALID_ASSIGNMENT, 9));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE VIRTUAL SUB s()\n"
                "END TYPE",
                BASIC_ERR_VIRTUAL_WITHOUT_RTTI, 3));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s() OVERRIDE\n"
                "END TYPE",
                BASIC_ERR_OVERRIDING_NOTHING, 5));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "DIM va AS TA",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 4));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "END SUB",
                BASIC_ERR_ABSTRACT_BODY, 4));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "SUB t(BYREF va AS TA)\n"
                "  PRINT va IS TB; va IS TA\n"
                "END SUB\n"
                "DIM va AS TA\n"
                "DIM vb AS TB\n"
                "t(va)\n"
                "t(vb)",
                BASIC_ERR_TYPES_NOT_RELATED, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA\n"
                "PRINT va IS TB",
                BASIC_ERR_NO_RTTI, 8));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TC EXTENDS OBJECT\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA\n"
                "PRINT va IS TC",
                BASIC_ERR_TYPES_NOT_RELATED, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  x = v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TB()\n"
                "  base(7)\n"
                "  y = 2\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB\n"
                "PRINT vb.x; vb.y",
                BASIC_ERR_NEED_COPY_CONSTRUCTOR, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  x = v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TB()\n"
                "  y = 2\n"
                "END CONSTRUCTOR",
                BASIC_ERR_NEED_COPY_CONSTRUCTOR, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  x = v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TB()\n"
                "  y = 2\n"
                "  base(7)\n"
                "END CONSTRUCTOR",
                BASIC_ERR_NEED_COPY_CONSTRUCTOR, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  x = v\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_NEED_DEFAULT_CONSTRUCTOR, 7));
    CHECK(fails("TYPE TA\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  x = 3\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
    CHECK(fails("TYPE TA\n"
                "PROTECTED:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB\n"
                "vb.x = 1",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
    CHECK(fails("PRINT base.x",
                BASIC_ERR_ILLEGAL_OUTSIDE_METHOD, 1));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "  PRINT base.x\n"
                "END SUB",
                BASIC_ERR_CLASS_NOT_DERIVED, 6));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "  PRINT \"A\"\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "TYPE TC EXTENDS TB\n"
                "  DECLARE SUB s() OVERRIDE\n"
                "END TYPE",
                BASIC_ERR_OVERRIDING_NOTHING, 11));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL FUNCTION f() AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE FUNCTION f() AS STRING\n"
                "END TYPE",
                BASIC_ERR_OVERRIDE_RESULT_DIFFERS, 5));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "  PRINT \"A\"\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s(BYVAL k AS INTEGER)\n"
                "END TYPE\n"
                "SUB TB.s(BYVAL k AS INTEGER)\n"
                "  PRINT \"B\"; k\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s(3)\n"
                "vb.s()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 15));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "  PRINT \"A\"\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s(BYVAL k AS INTEGER) OVERRIDE\n"
                "END TYPE",
                BASIC_ERR_OVERRIDING_NOTHING, 8));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "VIRTUAL SUB TA.s()\n"
                "END SUB",
                BASIC_ERR_VIRTUAL_NOT_IN_DECLARE, 4));
    CHECK(fails("DECLARE VIRTUAL SUB s()",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL CONSTRUCTOR()\n"
                "END TYPE",
                BASIC_ERR_VIRTUAL_CONSTRUCTOR, 2));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT DESTRUCTOR()\n"
                "END TYPE",
                BASIC_ERR_ABSTRACT_DESTRUCTOR, 2));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  base.s()\n"
                "END SUB",
                BASIC_ERR_CALL_TO_ABSTRACT, 8));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 7));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "SUB t(BYVAL va AS TA)\n"
                "END SUB",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 4));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "FUNCTION f() AS TA\n"
                "END FUNCTION",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 4));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "TYPE TQ\n"
                "  a AS TA\n"
                "END TYPE",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 5));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB\n"
                "DIM va AS TA\n"
                "PRINT va IS TB = 0\n"
                "PRINT NOT va IS TB\n"
                "PRINT 1 + 2 IS TB",
                BASIC_ERR_EXPECTED_UDT_TYPE, 11));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM k AS INTEGER\n"
                "PRINT k IS TA",
                BASIC_ERR_EXPECTED_UDT_TYPE, 5));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA\n"
                "PRINT va IS INTEGER",
                BASIC_ERR_EXPECTED_UDT_TYPE, 8));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA\n"
                "PRINT va IS Q",
                BASIC_ERR_EXPECTED_END_OF_LINE, 5));
    CHECK(fails("DIM o AS OBJECT\n"
                "PRINT o IS OBJECT",
                BASIC_ERR_TYPES_NOT_RELATED, 2));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE STATIC SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  PRINT base.x\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_OUTSIDE_METHOD, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  base()\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_OUTSIDE_CONSTRUCTOR, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "  base()\n"
                "END CONSTRUCTOR",
                BASIC_ERR_CLASS_NOT_DERIVED, 6));
    CHECK(fails("TYPE TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "  PRINT \"A\"\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s(BYVAL k AS INTEGER)\n"
                "END TYPE\n"
                "SUB TB.s(BYVAL k AS INTEGER)\n"
                "  PRINT \"B\"\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s()",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(fails("TYPE TA\n"
                "PRIVATE:\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB t()\n"
                "END TYPE\n"
                "SUB TB.t()\n"
                "  s()\n"
                "END SUB",
                BASIC_ERR_EMPTY_TYPE, 4));
    CHECK(fails("TYPE TA\n"
                "  k AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "  PRINT \"A\"\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s(BYVAL k AS INTEGER)\n"
                "END TYPE\n"
                "SUB TB.s(BYVAL k AS INTEGER)\n"
                "  PRINT \"B\"\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 15));
    CHECK(fails("TYPE TA\n"
                "  k AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB t()\n"
                "END TYPE\n"
                "SUB TB.t()\n"
                "  s()\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 12));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "SUB s(a() AS TA)\n"
                "END SUB\n"
                "DIM arr(2) AS TB\n"
                "s(arr())",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE TA\n"
                "  k AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "  PRINT \"cA\"\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB",
                BASIC_ERR_NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, 11));
    CHECK(fails("TYPE TA\n"
                "  k AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR TA()\n"
                "  PRINT \"dA\"\n"
                "END DESTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB",
                BASIC_ERR_NO_ACCESS_TO_BASE_DESTRUCTOR, 11));
    CHECK(fails("VIRTUAL SUB s()\n"
                "END SUB",
                BASIC_ERR_VIRTUAL_NON_MEMBER, 1));
    CHECK(fails("DECLARE ABSTRACT SUB s()",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE STATIC VIRTUAL SUB s()\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "  DECLARE VIRTUAL OPERATOR + (BYREF o AS TA) AS TA\n"
                "END TYPE",
                BASIC_ERR_OPERATOR_CANNOT_BE_MEMBER, 3));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL SUB s()\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "END SUB\n"
                "SUB TB.s() OVERRIDE\n"
                "  PRINT \"B\"\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 9));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL SUB s()\n"
                "END TYPE\n"
                "ABSTRACT SUB TA.s()\n"
                "END SUB",
                BASIC_ERR_ABSTRACT_NOT_IN_DECLARE, 4));
    CHECK(fails("DIM object AS INTEGER\n"
                "object = 3\n"
                "PRINT object",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("TYPE Object\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM o AS Object\n"
                "PRINT o.x",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB = TYPE<TB>(1, 2, 3)",
                BASIC_ERR_TOO_MANY_EXPRESSIONS, 7));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA = TYPE<TA>(3)\n"
                "PRINT va.x",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 4));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS TA\n"
                "  RETURN TYPE<TA>(1)\n"
                "END FUNCTION\n"
                "PRINT f() IS TB",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  base(1)\n"
                "  base(2)\n"
                "END CONSTRUCTOR",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 16));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  IF 1 THEN\n"
                "    base(1)\n"
                "  END IF\n"
                "END CONSTRUCTOR",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 16));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  DIM k AS INTEGER = 4\n"
                "  base(1)\n"
                "END CONSTRUCTOR",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 16));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  base(\"x\")\n"
                "END CONSTRUCTOR",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 15));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  PRINT base\n"
                "END SUB",
                BASIC_ERR_EXPECTED_PERIOD, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  PRINT base.y\n"
                "END SUB",
                BASIC_ERR_ELEMENT_NOT_DEFINED, 9));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  WITH base\n"
                "    .x = 4\n"
                "  END WITH\n"
                "  PRINT base.x; x\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s()",
                BASIC_ERR_EXPECTED_PERIOD, 9));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "SUB p(BYREF va AS TA)\n"
                "  va.x = 6\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  p(base)\n"
                "  PRINT base.x; x\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s()",
                BASIC_ERR_EXPECTED_PERIOD, 12));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  DIM va AS TA\n"
                "  va.x = 8\n"
                "  base = va\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM vb AS TB\n"
                "vb.s()",
                BASIC_ERR_ILLEGAL_OUTSIDE_CONSTRUCTOR, 11));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "PRINT TB.x",
                BASIC_ERR_ILLEGAL_NON_STATIC_ACCESS, 7));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  STATIC k AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM TB.k AS INTEGER = 1",
                BASIC_ERR_DEFAULT_TYPES, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TC\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA\n"
                "DIM vc AS TC\n"
                "va = vc",
                BASIC_ERR_INVALID_ASSIGNMENT, 9));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TC\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "SUB s(BYREF va AS TA)\n"
                "END SUB\n"
                "DIM vc AS TC\n"
                "s(vc)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "SUB s(BYREF vb AS TB)\n"
                "END SUB\n"
                "DIM va AS TA\n"
                "s(va)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "SUB s(BYVAL vb AS TB)\n"
                "END SUB\n"
                "DIM va AS TA\n"
                "s(va)",
                BASIC_ERR_TYPE_MISMATCH, 10));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL FUNCTION f() AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE FUNCTION f() AS LONG\n"
                "END TYPE",
                BASIC_ERR_OVERRIDE_RESULT_DIFFERS, 5));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL FUNCTION f() AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE FUNCTION f() AS DOUBLE\n"
                "END TYPE",
                BASIC_ERR_OVERRIDE_RESULT_DIFFERS, 5));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  DIM t AS TA\n"
                "  base(1)\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 17));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "TYPE TC EXTENDS TA\n"
                "  z AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TC()\n"
                "  base(1)\n"
                "END CONSTRUCTOR",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 12));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  base(1)\n"
                "END CONSTRUCTOR",
                BASIC_ERR_NO_ACCESS_TO_CONSTRUCTOR, 16));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  PRINT \"x\"\n"
                "  PRINT \"y\"\n"
                "END CONSTRUCTOR",
                BASIC_ERR_NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, 11));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR TA()\n"
                "END DESTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR TB()\n"
                "  PRINT \"x\"\n"
                "  PRINT \"y\"\n"
                "END DESTRUCTOR",
                BASIC_ERR_NO_ACCESS_TO_BASE_DESTRUCTOR, 15));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "SUB t(BYREF va AS TA)\n"
                "END SUB\n"
                "t(TYPE<TA>())",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 6));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "DIM arr(3) AS TA",
                BASIC_ERR_ABSTRACT_UNIMPLEMENTED, 4));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR TA()\n"
                "END DESTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE DESTRUCTOR() OVERRIDE\n"
                "END TYPE",
                BASIC_ERR_OVERRIDING_NOTHING, 7));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA\n"
                "DIM vb AS TB = va",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TA.s()\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE SUB t()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "END SUB",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 11));
    CHECK(fails("TYPE TA\n"
                "PRIVATE:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  PRINT base.x\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 10));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  base(1)\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, 15));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL k AS INTEGER)\n"
                "END TYPE",
                BASIC_ERR_NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, 15));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "TYPE TI\n"
                "  k AS INTEGER = 4\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  DIM t AS TI\n"
                "  base(1)\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 20));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "TYPE TI\n"
                "  k AS STRING\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  DIM t AS TI\n"
                "  base(1)\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 20));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  DIM t(3) AS INTEGER\n"
                "  base(1)\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_BASE_INIT_NOT_FIRST, 17));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "PRIVATE:\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR TA()\n"
                "END DESTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "END SUB\n"
                "DESTRUCTOR TB()\n"
                "END DESTRUCTOR",
                BASIC_ERR_NO_ACCESS_TO_BASE_DESTRUCTOR, 16));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "PRIVATE:\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"A\"; v\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL k AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR TB(BYVAL k AS INTEGER)\n"
                "  base(k)\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB = TB(2)",
                BASIC_ERR_NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, 15));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "TYPE TC EXTENDS TB\n"
                "  z AS INTEGER\n"
                "END TYPE\n"
                "TYPE TK\n"
                "  k AS INTEGER\n"
                "  DECLARE SUB s(BYREF va AS TA, BYREF vb AS TB)\n"
                "  DECLARE SUB s(BYREF vb AS TB, BYREF va AS TA)\n"
                "END TYPE\n"
                "SUB TK.s(BYREF va AS TA, BYREF vb AS TB)\n"
                "  PRINT \"AB\"\n"
                "END SUB\n"
                "SUB TK.s(BYREF vb AS TB, BYREF va AS TA)\n"
                "  PRINT \"BA\"\n"
                "END SUB\n"
                "DIM vc AS TC\n"
                "DIM kk AS TK\n"
                "kk.s(vc, vc)",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 23));
    CHECK(fails("TYPE TA\n"
                "PROTECTED:\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB\n"
                "PRINT vb.x",
                BASIC_ERR_ILLEGAL_MEMBER_ACCESS, 9));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC SUB s()\n"
                "END TYPE\n"
                "STATIC SUB TA.s()\n"
                "  PRINT \"s\"\n"
                "END SUB\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "TB.s()\n"
                "PRINT TB.x",
                BASIC_ERR_ILLEGAL_NON_STATIC_ACCESS, 12));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "TYPE TC EXTENDS TB\n"
                "  z AS INTEGER\n"
                "END TYPE\n"
                "SUB t(arr() AS TA)\n"
                "END SUB\n"
                "DIM b(3) AS TB\n"
                "t(b())",
                BASIC_ERR_TYPE_MISMATCH, 13));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                "  PRINT \"cA\"; v\n"
                "  x = v\n"
                "END CONSTRUCTOR\n"
                "FUNCTION f() AS INTEGER\n"
                "  PRINT \"init\"\n"
                "  RETURN 5\n"
                "END FUNCTION\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER = f()\n"
                "  DECLARE CONSTRUCTOR(BYVAL k AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR TB(BYVAL k AS INTEGER)\n"
                "  base(k * 2)\n"
                "  PRINT \"cB\"; x; y\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB = TB(3)",
                BASIC_ERR_NEED_COPY_CONSTRUCTOR, 16));
    CHECK(fails("TYPE TA\n"
                "  x AS INTEGER\n"
                "  w AS STRING\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TB()\n"
                "  base(5, \"hi\")\n"
                "  PRINT x; w; y\n"
                "END CONSTRUCTOR\n"
                "DIM vb AS TB",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(fails("TYPE TA EXTENDS OBJECT\n"
                "  DECLARE ABSTRACT SUB s()\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  DECLARE SUB s() OVERRIDE\n"
                "END TYPE\n"
                "SUB TB.s()\n"
                "  base.s()\n"
                "END SUB",
                BASIC_ERR_CALL_TO_ABSTRACT, 8));
}

/**
 * The names of FreeBASIC's run-time procedures (LEFT, CLS, RND ...), which it declares rather than reserves, as fbc treats them.
 */
static void test_runtime_names(void) {
    CHECK(fails("DIM left AS INTEGER = 3\n"
                "PRINT left",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB s()\n"
                "  DIM left AS INTEGER = 5\n"
                "  PRINT left\n"
                "END SUB\n"
                "s()",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("SUB s(BYVAL left AS INTEGER)\n"
                "  PRINT left\n"
                "END SUB\n"
                "s(6)",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM left$ = \"q\"\n"
                "PRINT left$",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("CONST left = 9\n"
                "PRINT left",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB s()\n"
                "  DIM left AS INTEGER = 5\n"
                "  PRINT LEFT(\"HELLO\", 2)\n"
                "END SUB\n"
                "s()",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("PRINT left",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT left(\"HELLO\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("DIM SHARED left AS INTEGER\n"
                "left = 2\n"
                "PRINT left",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("left = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(fails("PRINT RND(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT SPACE()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("CLS 1, 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT HEX()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("LOCATE 1, 2, 3, 4, 5, 6",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT TIMER(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("PRINT INKEY(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("PRINT LEFT(\"A\", 1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT RIGHT(\"A\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("SLEEP 1, 2, 3",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT EOF()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT LEFT(1, 1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT LEFT(\"A\", \"B\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT HEX(\"A\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("SUB locate(BYVAL k AS INTEGER)\n"
                "  PRINT \"mine\"; k\n"
                "END SUB\n"
                "locate 5\n"
                "locate(1)",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB cls()\n"
                "  PRINT \"mine\"\n"
                "END SUB\n"
                "cls",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("FUNCTION rnd() AS INTEGER\n"
                "  RETURN 4\n"
                "END FUNCTION\n"
                "PRINT rnd()",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM SHARED timer AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("FOR left = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "PRINT a(left)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("SUB s(left() AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("left",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("VAR left = 3",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("REDIM left(3) AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM r AS INTEGER\n"
                "r = left",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("SUB s()\n"
                "  STATIC left AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("TYPE T\n"
                "    mid$ AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
}

/**
 * Labels as fbc checks them: UNDEFINED LABEL (no line) at a procedure's END, BRANCHING TO
 * OTHER FUNCTIONS OR TO MODULE-LEVEL for the main program's at the end of the source, and
 * the order of these against other errors. The cases and errors come from fbc.
 */
static void test_label_errors(void) {
    CHECK(fails("left:\n"
                "PRINT 1",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("GOTO left\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("GOTO cls\n"
                "cls:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("GOTO timer\n"
                "PRINT 1\n"
                "timer:\n"
                "PRINT 2",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("hex:\n"
                "PRINT 1",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("SUB f\n"
                "left:\n"
                "END SUB",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("kill:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("eof:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("space:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("bin:",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("GOTO left\n"
                "PRINT 1\n"
                "left: PRINT 2",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 3));
    CHECK(fails("PRINT 1: left:",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("left: PRINT 1",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("GOTO csrlin\n"
                "csrlin:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("lof:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("rmdir:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("right:",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("oct:",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("chdir:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("mkdir:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("screenres:",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("GOTO left",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("IF 1 THEN left:",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("IF 1 THEN\n"
                "left:\n"
                "END IF",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("x:\n"
                "SUB f\n"
                "    GOTO x\n"
                "END SUB",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 3));
    CHECK(fails("SUB f\n"
                "    GOTO y\n"
                "END SUB\n"
                "PRINT LEFT(1)",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("GOTO y\n"
                "SUB f\n"
                "END SUB\n"
                "PRINT LEFT(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 4));
    CHECK(fails("SUB f\n"
                "    GOTO left\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    x:\n"
                "END SUB\n"
                "SUB g\n"
                "    GOTO x\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    x:\n"
                "END SUB\n"
                "GOTO x",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 4));
    CHECK(fails("SUB f\n"
                "    GOTO y\n"
                "    PRINT LEFT(1)\n"
                "END SUB",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 3));
    CHECK(fails("SUB f\n"
                "    GOTO cls\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("FUNCTION g() AS INTEGER\n"
                "    GOTO z\n"
                "    RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    GOTO a\n"
                "    GOTO b\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    GOTO b\n"
                "    GOTO a\n"
                "    a:\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "END SUB\n"
                "SUB g\n"
                "    GOTO f\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    DIM v AS INTEGER\n"
                "    GOTO v\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("GOTO x\n"
                "x:\n"
                "GOTO nowhere",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 3));
    CHECK(fails("PRINT 1\n"
                "GOTO left\n"
                "PRINT LEFT(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 3));
    CHECK(fails("DIM SHARED v AS INTEGER\n"
                "SUB f\n"
                "    GOTO v\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("RESTORE nowhere\n"
                "PRINT 1",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    RESTORE nowhere\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("RESTORE nowhere\n"
                "PRINT LEFT(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("SUB f\n"
                "    RESTORE nowhere\n"
                "END SUB\n"
                "PRINT LEFT(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 4));
    CHECK(fails("SUB f\n"
                "    d:\n"
                "    DATA 1\n"
                "END SUB\n"
                "RESTORE d",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 3));
    CHECK(fails("RESTORE left",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    GOTO y\n"
                "END SUB\n"
                "\n"
                "\n"
                "PRINT LEFT(1)",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    GOTO y\n"
                "END SUB: PRINT LEFT(1)",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("GOTO nowhere\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("SUB f\n"
                "    GOTO nowhere\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    GOTO x\n"
                "END SUB\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("GOTO x\n"
                "GOTO x\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("GOTO nowhere\n"
                "PRINT LEFT(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("PRINT LEFT(1)\n"
                "GOTO nowhere",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("x:\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("SUB f\n"
                "END SUB\n"
                "GOTO f",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 3));
    CHECK(fails("DIM v AS INTEGER\n"
                "GOTO v",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 2));
    CHECK(fails("GOTO nowhere\n"
                "GOTO elsewhere",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
}

/**
 * A "(" after a name that takes none: ARRAY NOT DIMENSIONED for a variable with indexes,
 * else the error fbc's parser gives where the operand ends before the "(". The cases
 * and errors come from fbc.
 */
static void test_parenthesis_errors(void) {
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x(1) = 2",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM s AS STRING\n"
                "PRINT s(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("CONST c = 1\n"
                "PRINT c(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("SUB f(x AS INTEGER)\n"
                "    PRINT x(1)\n"
                "END SUB",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("TYPE U\n"
                "    left AS INTEGER\n"
                "END TYPE\n"
                "DIM t AS U\n"
                "PRINT t.left(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 5));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "    PRINT n(1)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "    PRINT this.n(1)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "    n(1) = 2\n"
                "END SUB",
                BASIC_ERR_EXPECTED_EQUAL, 7));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1, 2)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT LEN(x(1))",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("VAR v = 1\n"
                "PRINT v(0)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "DIM y AS INTEGER = x(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "IF x(1) THEN PRINT 1",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "FOR x(1) = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "INPUT x(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "READ x(1)\n"
                "DATA 1",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS STRING\n"
                "x(1) = \"a\"",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM SHARED g AS INTEGER\n"
                "SUB f\n"
                "    g(1) = 2\n"
                "END SUB",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 3));
    CHECK(fails("TYPE U\n"
                "    m AS INTEGER\n"
                "END TYPE\n"
                "TYPE V\n"
                "    u AS U\n"
                "END TYPE\n"
                "DIM t AS V\n"
                "PRINT t.u(1)",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x (1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x(1) += 2",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x(1).n = 2",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS DOUBLE\n"
                "PRINT -x(1) * 2",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("FUNCTION f() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "PRINT f()(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "PRINT a(1)(2)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM a(3) AS T\n"
                "PRINT a(1).n(2)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.n(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v.n(1) = 2",
                BASIC_ERR_EXPECTED_EQUAL, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.n(1) + 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v.n(1) += 2",
                BASIC_ERR_EXPECTED_EQUAL, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "DIM y AS INTEGER = v.n(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "IF v.n(1) THEN PRINT 1",
                BASIC_ERR_EXPECTED_THEN, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.n(1); 5",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT LEN(v.n(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.s(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v.m(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v.n = v.n(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT ABS(v.n(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT MID(v.s(1), 1)",
                BASIC_ERR_EXPECTED_COMMA, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "WHILE v.n(1)\n"
                "WEND",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "DO UNTIL v.n(1)\n"
                "LOOP",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "FOR i AS INTEGER = v.n(1) TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_TO, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "FOR i AS INTEGER = 1 TO v.n(1)\n"
                "NEXT",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SELECT CASE v.n(1)\n"
                "END SELECT",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT (v.n(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "INPUT v.n(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "READ v.n(1)\n"
                "DATA 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "FOR v.n(1) = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.n(1), 5",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "LOCATE v.n(1), 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
}

/**
 * More of test_parenthesis_errors: the "(" in other statements and argument lists.
 */
static void test_parenthesis_contexts(void) {
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "RETURN v.n(1)",
                BASIC_ERR_ILLEGAL_OUTSIDE_PROCEDURE, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "DIM a(v.n(1)) AS INTEGER",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "IF 1 THEN v.n(1) = 2",
                BASIC_ERR_EXPECTED_EQUAL, 7));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT 1 + v.n(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE U\n"
                "    m AS INTEGER\n"
                "END TYPE\n"
                "TYPE V\n"
                "    u AS U\n"
                "END TYPE\n"
                "DIM w AS V\n"
                "PRINT w.u(1)",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails("TYPE U\n"
                "    m AS INTEGER\n"
                "END TYPE\n"
                "TYPE V\n"
                "    u AS U\n"
                "END TYPE\n"
                "DIM w AS V\n"
                "w.u(1) = 2",
                BASIC_ERR_EXPECTED_EQUAL, 8));
    CHECK(fails("TYPE U\n"
                "    m AS INTEGER\n"
                "END TYPE\n"
                "TYPE V\n"
                "    u AS U\n"
                "END TYPE\n"
                "DIM w AS V\n"
                "PRINT w.u(1).m",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(fails("CONST c = 1\n"
                "DIM y AS INTEGER\n"
                "y = c(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("CONST c = 1\n"
                "DIM y AS INTEGER\n"
                "PRINT c(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("CONST c = 1\n"
                "DIM y AS INTEGER\n"
                "IF c(1) THEN PRINT 1",
                BASIC_ERR_EXPECTED_THEN, 3));
    CHECK(fails("CONST c = 1\n"
                "DIM y AS INTEGER\n"
                "PRINT LEN(c(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("CONST c = 1\n"
                "DIM y AS INTEGER\n"
                "c(1) = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(fails("FUNCTION f() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM y AS INTEGER = f()(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "DIM y AS INTEGER = a(1)(2)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "PRINT LEN(a(1)(2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x() = 1",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT LEN(x())",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SUB T.m()\n"
                "    n(1) = 2\n"
                "END SUB",
                BASIC_ERR_EXPECTED_EQUAL, 8));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SUB T.m()\n"
                "    PRINT n(1)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 8));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SUB T.m()\n"
                "    DIM y AS INTEGER = n(1)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 8));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SUB T.m()\n"
                "    PRINT LEN(n(1))\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SUB T.m()\n"
                "    this.n(1) = 2\n"
                "END SUB",
                BASIC_ERR_EXPECTED_EQUAL, 8));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 6));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "v(1) = v",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 6));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v()",
                BASIC_ERR_INVALID_DATA_TYPES, 6));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "FOR a(1) = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "FOR v.n = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 6));
    CHECK(fails("CONST c = 1\n"
                "c() = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("CONST c = 1\n"
                "INPUT c(1)",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("CONST c = 1\n"
                "FOR c(1) = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "FOR x() = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(LEFT(1))",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.n(LEFT(1))",
                BASIC_ERR_EXPECTED_END_OF_LINE, 6));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.m(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("SUB f(x AS INTEGER)\n"
                "END SUB\n"
                "DIM y AS INTEGER\n"
                "f y(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 4));
    CHECK(fails("SUB f(x AS INTEGER)\n"
                "END SUB\n"
                "DIM y AS INTEGER\n"
                "f(y(1))",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 4));
    CHECK(fails("FUNCTION g(x AS INTEGER) AS INTEGER\n"
                "    RETURN x\n"
                "END FUNCTION\n"
                "CONST c = 1\n"
                "PRINT g(c(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(fails("FUNCTION g(x AS INTEGER, y AS INTEGER) AS INTEGER\n"
                "    RETURN x\n"
                "END FUNCTION\n"
                "CONST c = 1\n"
                "PRINT g(c(1), 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 5));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "CONST c = 1\n"
                "PRINT a(c(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("CONST c = 1\n"
                "PRINT c(1); 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("CONST c = 1\n"
                "DO WHILE c(1)\n"
                "LOOP",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("CONST c = 1\n"
                "SELECT CASE 1\n"
                "CASE c(1)\n"
                "END SELECT",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("CONST c = 1\n"
                "DIM x AS INTEGER\n"
                "FOR x = 1 TO 3 STEP c(1)\n"
                "NEXT",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("CONST c = 1\n"
                "PRINT -c(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("CONST c = 1\n"
                "PRINT c(1) = 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("CONST c = 1\n"
                "PRINT MID(\"abc\", c(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("CONST c = 1\n"
                "PRINT MID(\"abc\", c(1), 1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("CONST c = 1\n"
                "LOCATE 1, c(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("CONST c = 1\n"
                "COLOR c(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("CONST c = 1\n"
                "DIM s AS STRING\n"
                "PRINT LEFT(s, c(1))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x()()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "    PRINT m(1)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
}

/**
 * fbc's errors for a token missing (EXPECTED ')', '=', 'THEN', 'TO', ',', END-OF-LINE),
 * for arguments to a procedure without parameters, RETURN outside procedures, DATA inside
 * them and keywords with "$" as names. The cases and errors come from fbc.
 */
static void test_expected_tokens(void) {
    CHECK(fails("SUB f\n"
                "END SUB\n"
                "f(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "PRINT g(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 4));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f 1, 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("FUNCTION g(a AS INTEGER) AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "PRINT g(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f(1)(2)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("RETURN 1",
                BASIC_ERR_ILLEGAL_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("RETURN",
                BASIC_ERR_ILLEGAL_OUTSIDE_PROCEDURE, 1));
    CHECK(fails("DIM a AS INTEGER, b AS INTEGER\n"
                "PRINT a b",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM x AS DOUBLE\n"
                "x(1) = 2",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("TYPE Vec\n"
                "    x AS INTEGER\n"
                "    y AS INTEGER\n"
                "END TYPE\n"
                "TYPE Room\n"
                "    title AS STRING\n"
                "    exits(1 TO 4) AS INTEGER\n"
                "    spot AS Vec\n"
                "END TYPE\n"
                "DIM r AS Room\n"
                "r.title(1) = \"\"",
                BASIC_ERR_EXPECTED_EQUAL, 11));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go(a AS INTEGER)\n"
                "    DECLARE SUB go(a AS STRING)\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE SUB later()\n"
                "END TYPE\n"
                "SUB T.go(a AS INTEGER)\n"
                "END SUB\n"
                "SUB T.go(a AS STRING)\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.f 1",
                BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB go(a AS INTEGER)\n"
                "    DECLARE SUB go(a AS STRING)\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE SUB later()\n"
                "END TYPE\n"
                "SUB T.go(a AS INTEGER)\n"
                "END SUB\n"
                "SUB T.go(a AS STRING)\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.f(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 15));
    CHECK(fails("SUB s\n"
                "END SUB\n"
                "s 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "g 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(fails("DIM a AS STRING, b AS STRING\n"
                "LINE INPUT \"p\"; a, b",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("SUB f\n"
                "    DATA 1\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("IF 1 THEN PRINT 1 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.later 1",
                BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.f 1",
                BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.g 1",
                BASIC_ERR_INVALID_DATA_TYPES, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.later(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "r.g(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "PRINT r.g(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 15));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    DECLARE SUB later()\n"
                "    DECLARE FUNCTION f() AS T\n"
                "    DECLARE FUNCTION g() AS INTEGER\n"
                "END TYPE\n"
                "SUB T.later()\n"
                "END SUB\n"
                "FUNCTION T.f() AS T\n"
                "END FUNCTION\n"
                "FUNCTION T.g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM r AS T\n"
                "PRINT r.g 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 15));
    CHECK(fails("SUB s\n"
                "END SUB\n"
                "s 1, 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("SUB s\n"
                "END SUB\n"
                "s (1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("SUB s(a AS INTEGER)\n"
                "END SUB\n"
                "s",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("DIM mid$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM mid AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM left$ = 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM mid$ = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM AS INTEGER left$",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM chr$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM SHARED left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("VAR left$ = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("CONST left$ = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB f(left$ AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM str$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("REDIM left$(3) AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("STATIC left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
}

/**
 * A parse error after something fbc reports first (an undeclared name, a "(" after a
 * scalar, a count of arguments): the checks run again on the source up to the parse
 * error (semantic_again). The cases and errors come from fbc.
 */
static void test_parse_error_order(void) {
    CHECK(fails("DIM a$ = 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("SUB f$(n AS INTEGER)\n"
                "    PRINT n\n"
                "END SUB\n"
                "f 3",
                BASIC_ERR_INVALID_CHARACTER, 1));
    CHECK(fails("FUNCTION g$(n AS INTEGER) AS INTEGER\n"
                "    RETURN n\n"
                "END FUNCTION\n"
                "PRINT g(2)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT \"a\" 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PRINT 1 \"a\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("DIM s AS STRING = \"a\"\n"
                "PRINT s \"b\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x 1",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "a(1) 2",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "a(1) + 2",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x(",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT a(",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT a(1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("PRINT y(",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("FUNCTION g(n AS INTEGER) AS INTEGER\n"
                "    RETURN n\n"
                "END FUNCTION\n"
                "PRINT g(",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1 +",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "IF x( THEN",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("PRINT CLS",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT 1 + CLS",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("x = LOCATE",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("DIM x AS INTEGER\n"
                "x = RANDOMIZE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(fails("y = 5",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("PRINT 1\n"
                "100 PRINT 2",
                BASIC_ERR_ONLY_VALID_IN_LANG, 2));
    CHECK(fails("100",
                BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("PRINT 1: 100",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("RESUME 5",
                BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("DIM x AS INTEGER\n"
                "x =",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x = )",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("PRINT 1 +",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT 1 + )",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT (",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT (1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("IF THEN PRINT 1",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DIM x AS INTEGER\n"
                "x = 1 + * 2",
                BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(fails("PRINT -",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT NOT",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT a(,1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("PRINT LEFT(",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT LEFT(\"a\",",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("FOR i AS INTEGER = TO 3\n"
                "NEXT",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("WHILE\n"
                "WEND",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DIM x AS INTEGER = ",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT ABS()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT x(",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "a(",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "a(1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "a(1) =",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("SUB s(n AS INTEGER)\n"
                "END SUB\n"
                "s(",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("SUB s(n AS INTEGER)\n"
                "END SUB\n"
                "s(1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("SUB s(n AS INTEGER)\n"
                "END SUB\n"
                "s 1 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("SUB s(n AS INTEGER)\n"
                "END SUB\n"
                "s(1)(2)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(fails("DIM x AS INTEGER\n"
                "x",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("CONST c = 1\n"
                "c 1",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("CONST c = 1\n"
                "c(",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "r 1",
                BASIC_ERR_EXPECTED_EQUAL, 5));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "r.n 1",
                BASIC_ERR_EXPECTED_EQUAL, 5));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "r.n(",
                BASIC_ERR_EXPECTED_EQUAL, 5));
    CHECK(fails("DIM x AS INTEGER, y AS INTEGER\n"
                "PRINT y + x(",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT zz + x(",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT a(1)(",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
}

/**
 * fbc's parse errors: EXPECTED EXPRESSION for a missing operand, EXPECTED '(' after an
 * intrinsic function, statements that start with a variable, "$" after names, line
 * numbers and RESUME. The cases and errors come from fbc.
 */
static void test_parse_errors_fbc(void) {
    CHECK(fails("FUNCTION g(n AS INTEGER) AS INTEGER\n"
                "    RETURN n\n"
                "END FUNCTION\n"
                "PRINT g(1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 4));
    CHECK(fails("FUNCTION g(n AS INTEGER) AS INTEGER\n"
                "    RETURN n\n"
                "END FUNCTION\n"
                "PRINT g(1,",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("FUNCTION g(n AS INTEGER) AS INTEGER\n"
                "    RETURN n\n"
                "END FUNCTION\n"
                "PRINT g(1, 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "PRINT g(1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 4));
    CHECK(fails("DIM x AS INTEGER\n"
                "IF 1 THEN\n"
                "    PRINT x(\n"
                "END IF",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 3));
    CHECK(fails("SUB f\n"
                "    DIM x AS INTEGER\n"
                "    PRINT x(\n"
                "END SUB",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 3));
    CHECK(fails("DIM x AS INTEGER\n"
                "FOR i AS INTEGER = x( TO 3\n"
                "NEXT",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1 2)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1)) + 1",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x(1); y(",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x = 1 +",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x = PRINT",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x == 1",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("PRINT {1}",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "PRINT LEN(a(1)(2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("PRINT \"HELLO\"\n"
                "PRINT 1 +",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a = 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM a",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM a, b AS INTEGER",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM a(3)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM SHARED a",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("STATIC a",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("FUNCTION g$(n AS INTEGER)\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "PRINT g(1)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("SUB f$\n"
                "END SUB",
                BASIC_ERR_INVALID_CHARACTER, 1));
    CHECK(fails("FUNCTION g$() AS STRING\n"
                "END FUNCTION",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DECLARE SUB f$(n AS INTEGER)",
                BASIC_ERR_INVALID_CHARACTER, 1));
    CHECK(fails("DECLARE FUNCTION g$(n AS INTEGER) AS STRING",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE T\n"
                "    DECLARE SUB m$()\n"
                "END TYPE",
                BASIC_ERR_INVALID_CHARACTER, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT x() 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x()",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x() = 1",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("PRINT 1: 100: PRINT 2",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("PRINT 1\n"
                " 100 PRINT 2",
                BASIC_ERR_ONLY_VALID_IN_LANG, 2));
    CHECK(fails("100: PRINT 1",
                BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("1.5 PRINT 1",
                BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("&H10 PRINT 1",
                BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("RESUME: PRINT 1",
                BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("DIM resume AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM left$ = 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM mid$ = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM AS INTEGER left$",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM print$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM chr$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM SHARED left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("VAR left$ = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("CONST left$ = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM cls$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM timer$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB f(left$ AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM if$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM str$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("REDIM left$(3) AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("STATIC left$ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM a$",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("a$ = \"x\"",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("PRINT cls$",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE T\n"
                "    a$ AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(fails("PRINT ABS",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT LEN",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
}

/**
 * More of test_parse_errors_fbc.
 */
static void test_parse_errors_more(void) {
    CHECK(fails("PRINT SQR",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT LEFT",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT CHR",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT ASC",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT HEX",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT MID",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT INSTR",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT VAL",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT STR",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT UCASE",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT SPACE",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT INT",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT SGN",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT FIX",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT FRAC",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT SIN",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT EXP",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT LOG",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT ATN",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT LCASE",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT LTRIM",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT TRIM",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT RIGHT",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT OCT",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT BIN",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT EOF",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT LOF",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT PEEK",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT POINT",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT ABS()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT LEN()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT SQR()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT LEFT()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT CHR()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT ASC()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT HEX()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT MID()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT INSTR()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT VAL()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT STR()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT UCASE()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT SPACE()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT INT()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT SGN()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT FIX()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT FRAC()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT SIN()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT EXP()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT LOG()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT ATN()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT LCASE()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT LTRIM()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT TRIM()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT RIGHT()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT OCT()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT BIN()",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT EOF()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT LOF()",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("PRINT PEEK()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT POINT()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
}

/**
 * SWAP's errors: operands that are no variables, types that differ, a whole array, a
 * missing operand or ",". The cases and errors come from fbc.
 */
static void test_swap_errors(void) {
    CHECK(fails("TYPE A\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "TYPE B\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM p AS A, q AS B\n"
                "SWAP p, q",
                BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(fails("TYPE A\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM p AS A, x AS INTEGER\n"
                "SWAP p, x",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("DIM a(2) AS INTEGER, b(2) AS INTEGER\n"
                "SWAP a(), b()",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM a(2) AS INTEGER, b(2) AS INTEGER\n"
                "SWAP a, b",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("CONST c = 1\n"
                "DIM x AS INTEGER\n"
                "SWAP c, x",
                BASIC_ERR_INVALID_DATA_TYPES, 3));
    CHECK(fails("CONST c = 1\n"
                "DIM x AS INTEGER\n"
                "SWAP x, c",
                BASIC_ERR_INVALID_DATA_TYPES, 3));
    CHECK(fails("DIM x AS INTEGER, y AS INTEGER\n"
                "SWAP x + 1, y",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM x AS INTEGER, y AS INTEGER\n"
                "SWAP x, y + 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("FUNCTION f() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM x AS INTEGER\n"
                "SWAP f(), x",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM x AS INTEGER, y AS INTEGER\n"
                "SWAP x, y, x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "SWAP x,",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails("SWAP",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE PROPERTY p AS INTEGER\n"
                "    DECLARE PROPERTY p(v AS INTEGER)\n"
                "END TYPE\n"
                "PROPERTY T.p AS INTEGER\n"
                "    RETURN n\n"
                "END PROPERTY\n"
                "PROPERTY T.p(v AS INTEGER)\n"
                "    n = v\n"
                "END PROPERTY\n"
                "DIM r AS T\n"
                "DIM x AS INTEGER\n"
                "SWAP r.p, x",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 14));
    CHECK(fails("DIM x AS INTEGER\n"
                "SWAP \"a\", x",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("DIM x AS INTEGER, s AS STRING\n"
                "SWAP x, s",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "SWAP x, 1",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "SWAP x",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "SWAP x(1), x",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM t AS T\n"
                "SWAP t.n(1), t.n",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SWAP v.n(1), v.n",
                BASIC_ERR_EXPECTED_COMMA, 7));
    CHECK(fails("DIM x AS INTEGER\n"
                "SWAP x, x(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 2));
    CHECK(fails("TYPE T\n"
                "    n AS INTEGER\n"
                "    DECLARE SUB m()\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "SWAP v.n, v.n(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 6));
}

/**
 * The errors fbc gives for INPUT, LINE INPUT and READ: prompts, separators, what may be
 * filled, and a whole array a(), which fbc ends at its "(" everywhere. The cases and
 * errors come from fbc.
 */
static void test_input_errors(void) {
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT 5; s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_TYPE_MISMATCH, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\" s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\";\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; s, t\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; \"q\"\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT c\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; c\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT \"p\" n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT t; n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT \"p\" + \"q\"; n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT \"p\";\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT n,\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT c\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT \"p\"\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT 5\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT n; s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT ,n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT n s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT #1, n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT #1 s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT # 1, s, t\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; zz\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT zz\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT zz; s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT a(), s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
}

/**
 * More of test_input_errors.
 */
static void test_input_errors_more(void) {
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; a()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    READ 5\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    READ a()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    READ s + t\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT s + t\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT q\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT a()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT n + 1\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT g()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT 1 + 2\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT q\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\"; s + t\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT #1, s + t\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT #1, c\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"p\" ; 5\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT s, 5\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_INVALID_DATA_TYPES, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT ; ; n\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT ;\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT ;\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    INPUT \"a\" \"b\"; s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 17));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    DECLARE FUNCTION m() AS STRING\n"
                "END TYPE\n"
                "FUNCTION R.m() AS STRING\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION f() AS STRING\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "FUNCTION g() AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                "CONST c = \"k\"\n"
                "IF 0 THEN\n"
                "    LINE INPUT -n; s\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_TYPE_MISMATCH, 17));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    INPUT a.v\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    READ a.v\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    INPUT a.p\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    READ a.p\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"q\"; a.p\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    INPUT a.m\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    READ a.m\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    READ a.m()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    INPUT a.m()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
}

/**
 * The rest of test_input_errors.
 */
static void test_input_errors_rest(void) {
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"q\"; a.m\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    LINE INPUT \"q\"; a.m()\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "IF 0 THEN\n"
                "    READ a.k\n"
                "END IF\n"
                "PRINT \"ok\"",
                BASIC_ERR_EXPECTED_IDENTIFIER, 37));
    CHECK(fails("TYPE T\n"
                "    x AS INTEGER\n"
                "    s AS STRING\n"
                "    DECLARE PROPERTY v () AS INTEGER\n"
                "    DECLARE PROPERTY v (n AS INTEGER)\n"
                "    DECLARE PROPERTY p () AS STRING\n"
                "    DECLARE PROPERTY p (n AS STRING)\n"
                "    DECLARE FUNCTION m () AS STRING\n"
                "    DECLARE FUNCTION k () AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v () AS INTEGER\n"
                "    RETURN x\n"
                "END PROPERTY\n"
                "PROPERTY T.v (n AS INTEGER)\n"
                "    x = n\n"
                "END PROPERTY\n"
                "PROPERTY T.p () AS STRING\n"
                "    RETURN s\n"
                "END PROPERTY\n"
                "PROPERTY T.p (n AS STRING)\n"
                "    s = n\n"
                "END PROPERTY\n"
                "FUNCTION T.m () AS STRING\n"
                "    PRINT \"m\";\n"
                "    RETURN s\n"
                "END FUNCTION\n"
                "FUNCTION T.k () AS INTEGER\n"
                "    RETURN 1\n"
                "END FUNCTION\n"
                "FUNCTION f () AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM a AS T\n"
                "DATA \"d1\", \"d2\", 3\n"
                "READ a.m: READ a.s: PRINT a.s",
                BASIC_ERR_EXPECTED_IDENTIFIER, 36));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "PRINT a()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "s = a()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "PRINT LEN(a())",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "PRINT a",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "x = n() + 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "IF n() THEN PRINT 1",
                BASIC_ERR_EXPECTED_THEN, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "PRINT a(), 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "PRINT UBOUND(a())",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "s = \"x\" + a()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("SUB f(x() AS INTEGER)\n"
                "    PRINT UBOUND(x);\n"
                "END SUB\n"
                "TYPE R\n"
                "    m(2) AS INTEGER\n"
                "END TYPE\n"
                "DIM n(2) AS INTEGER, q AS R\n"
                "f(n)",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 8));
    CHECK(fails("SUB f(x() AS INTEGER)\n"
                "    PRINT UBOUND(x);\n"
                "END SUB\n"
                "TYPE R\n"
                "    m(2) AS INTEGER\n"
                "END TYPE\n"
                "DIM n(2) AS INTEGER, q AS R\n"
                "PRINT LBOUND(n())",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("SUB f(x() AS INTEGER)\n"
                "    PRINT UBOUND(x);\n"
                "END SUB\n"
                "TYPE R\n"
                "    m(2) AS INTEGER\n"
                "END TYPE\n"
                "DIM n(2) AS INTEGER, q AS R\n"
                "PRINT UBOUND(q.m())",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("SUB f(x() AS INTEGER)\n"
                "    PRINT UBOUND(x);\n"
                "END SUB\n"
                "TYPE R\n"
                "    m(2) AS INTEGER\n"
                "END TYPE\n"
                "DIM n(2) AS INTEGER, q AS R\n"
                "PRINT UBOUND(n(), 1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "CONST c = \"k\"\n"
                "CONST k = 5\n"
                "DATA 1, 2\n"
                "READ k\n"
                "READ n\n"
                "PRINT k; n",
                BASIC_ERR_INVALID_DATA_TYPES, 13));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "CONST c = \"k\"\n"
                "CONST k = 5\n"
                "DATA 1, 2\n"
                "READ 1 + 2",
                BASIC_ERR_INVALID_DATA_TYPES, 13));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "CONST c = \"k\"\n"
                "CONST k = 5\n"
                "DATA 3, 2\n"
                "READ -n\n"
                "PRINT n",
                BASIC_ERR_EXPECTED_IDENTIFIER, 13));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "CONST c = \"k\"\n"
                "CONST k = 5\n"
                "DATA 3, 2\n"
                "READ ABS(n)\n"
                "PRINT n",
                BASIC_ERR_INVALID_DATA_TYPES, 13));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS STRING\n"
                "    PRINT \"f\";\n"
                "    RETURN \"x\"\n"
                "END FUNCTION\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "CONST c = \"k\"\n"
                "CONST k = 5\n"
                "DIM a(2) AS INTEGER\n"
                "DATA 3, 2\n"
                "READ a\n"
                "PRINT a(0)",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 14));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "DATA 4, 7, 9\n"
                "READ q, n\n"
                "READ s\n"
                "PRINT n; s",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "DATA 4, 7, 9\n"
                "READ n, q, s\n"
                "READ s\n"
                "PRINT n; s",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
    CHECK(fails("TYPE R\n"
                "    s AS STRING\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "DIM s AS STRING, n AS INTEGER, q AS R\n"
                "DATA 4, 7, 9\n"
                "READ q = 5\n"
                "PRINT n",
                BASIC_ERR_EXPECTED_END_OF_LINE, 7));
}

/**
 * The errors fbc gives for GOTO: into blocks past a local STRING, array or record
 * with a constructor (105, at the procedure's END or after everything else), and a
 * bare name as a statement. The cases and errors come from fbc.
 */
static void test_goto_errors(void) {
    CHECK(fails("TYPE P\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "TYPE Q\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "TYPE C\n"
                "    n AS INTEGER\n"
                "    DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR C()\n"
                "    n = 7\n"
                "END CONSTRUCTOR\n"
                "GOTO x\n"
                "DIM vq AS Q\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_CROSSING, 14));
    CHECK(fails("TYPE P\n"
                "    n AS INTEGER\n"
                "END TYPE\n"
                "TYPE Q\n"
                "    s AS STRING\n"
                "END TYPE\n"
                "TYPE C\n"
                "    n AS INTEGER\n"
                "    DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR C()\n"
                "    n = 7\n"
                "END CONSTRUCTOR\n"
                "GOTO x\n"
                "DIM vc AS C\n"
                "x:\n"
                "PRINT vc.n",
                BASIC_ERR_BRANCH_CROSSING, 14));
    CHECK(fails("GOTO x\n"
                "VAR s = \"a\"\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_CROSSING, 1));
    CHECK(fails("GOTO x\n"
                "DIM s AS STRING\n"
                "x:\n"
                "PRINT 1\n"
                "PRINT zz",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(fails("GOTO x\n"
                "DIM s AS STRING\n"
                "x:\n"
                "PRINT 1\n"
                "SUB f\n"
                "    PRINT zz\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 6));
    CHECK(fails("SUB f\n"
                "    GOTO x\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "END SUB\n"
                "PRINT zz",
                BASIC_ERR_BRANCH_CROSSING, 2));
    CHECK(fails("SUB f\n"
                "    GOTO x\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "    PRINT zz\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(fails("SCOPE\n"
                "    GOTO x\n"
                "END SCOPE\n"
                "DIM s AS STRING\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_CROSSING, 2));
    CHECK(fails("GOTO x\n"
                "IF 1 THEN\n"
                "    PRINT 1\n"
                "ELSE\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "    PRINT 2\n"
                "END IF",
                BASIC_ERR_BRANCH_CROSSING, 1));
    CHECK(fails("GOTO x\n"
                "DIM s AS STRING\n"
                "SCOPE\n"
                "    x:\n"
                "    PRINT 2\n"
                "END SCOPE",
                BASIC_ERR_BRANCH_CROSSING, 1));
    CHECK(fails("SCOPE\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "    PRINT 2\n"
                "    END\n"
                "END SCOPE\n"
                "GOTO x",
                BASIC_ERR_BRANCH_CROSSING, 7));
    CHECK(fails("SUB f\n"
                "    GOTO x\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "END SUB\n"
                "PRINT y",
                BASIC_ERR_BRANCH_CROSSING, 2));
    CHECK(fails("SUB f\n"
                "    GOTO x\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "    PRINT y\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(fails("GOTO x\n"
                "DIM s AS STRING\n"
                "x:\n"
                "PRINT y",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("GOTO x\n"
                "DIM a(3) AS INTEGER\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_CROSSING, 1));
    CHECK(fails("GOTO x\n"
                "VAR s = \"a\"\n"
                "x:\n"
                "PRINT 1",
                BASIC_ERR_BRANCH_CROSSING, 1));
    CHECK(fails("GOTO x\n"
                "SCOPE\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "    PRINT 1\n"
                "END SCOPE",
                BASIC_ERR_BRANCH_CROSSING, 1));
    CHECK(fails("SUB f\n"
                "    GOTO x\n"
                "    DIM s AS STRING\n"
                "    x:\n"
                "END SUB\n"
                "SUB g\n"
                "    GOTO y\n"
                "    DIM t AS STRING\n"
                "    y:\n"
                "END SUB",
                BASIC_ERR_BRANCH_CROSSING, 2));
    CHECK(fails("GOTO x\n"
                "DIM s AS STRING\n"
                "x:\n"
                "SUB f\n"
                "    GOTO y\n"
                "    DIM t AS STRING\n"
                "    y:\n"
                "END SUB",
                BASIC_ERR_BRANCH_CROSSING, 5));
    CHECK(fails("DIM x AS INTEGER\n"
                "PRINT 1: x",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM x AS INTEGER\n"
                "x",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("x = ",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
}

/**
 * The errors fbc gives for ON ERROR GOTO, ON n GOTO, ERROR, ERR and ERL. The cases
 * and errors come from fbc.
 */
static void test_on_errors(void) {
    CHECK(fails("ON ERROR GOTO h\n"
                "ERROR 5\n"
                "END\n"
                "h:\n"
                "RESUME NEXT",
                BASIC_ERR_ONLY_VALID_IN_LANG, 5));
    CHECK(fails("ON LOCAL ERROR GOTO h\n"
                "h:",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("ON ERROR GOTO nolabel\n"
                "PRINT 1",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("ON 1 GOSUB a\n"
                "a:",
                BASIC_ERR_ONLY_VALID_IN_FBLITE, 1));
    CHECK(fails("ON ERROR GOSUB a\n"
                "a:",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("ERROR \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("ON ERROR h",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DIM erl AS INTEGER\n"
                "PRINT erl",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM on AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM local AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM error AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM gosub AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM err AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("PRINT ERR(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("ERR = \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("ERR 5",
                BASIC_ERR_EXPECTED_EQUAL, 1));
    CHECK(fails("ERR += 1\n"
                "PRINT ERR",
                BASIC_ERR_EXPECTED_EQUAL, 1));
    CHECK(fails("SUB erl\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("ON 1 GOTO nolabel\n"
                "PRINT 1",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    ON 1 GOTO nolabel\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("SUB f\n"
                "    ON ERROR GOTO nolabel\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("ON 1 GOTO\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("ON 1 GOTO a,\n"
                "a:",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("ON 1 GOTO a b\n"
                "a:",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("ON 1 GOTO 10",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("ON \"a\" GOTO a\n"
                "a:",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("ON GOTO a\n"
                "a:",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("ON",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("ON ERROR",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("ON ERROR GOTO",
                BASIC_ERR_UNDEFINED_LABEL, 0));
}

/**
 * More of test_on_errors.
 */
static void test_on_errors_more(void) {
    CHECK(fails("ON ERROR GOTO 0 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("ON ERROR GOTO 1\n"
                "PRINT 1",
                BASIC_ERR_UNDEFINED_LABEL, 0));
    CHECK(fails("ON ERROR GOTO a b\n"
                "a:",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("ERROR",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("ERROR 1, 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("ERROR 1 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("SUB f\n"
                "    ON LOCAL GOTO a\n"
                "    a:\n"
                "END SUB",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM n AS INTEGER = 1\n"
                "ON n GOTO a\n"
                "PRINT y\n"
                "a:",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(fails("ON ERROR GOTO a\n"
                "PRINT y\n"
                "a:",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
}

/**
 * Errors of optional parameters and arguments left out, with fbc's codes and lines.
 */
static void test_optional_errors(void) {
    CHECK(fails("SUB p (a AS INTEGER = 1, b AS INTEGER)\n"
                "  PRINT a; b\n"
                "END SUB\n"
                "p 1",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("SUB p (a AS INTEGER = 1)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p 1, 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("SUB p (a() AS INTEGER = 1)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("SUB p (a AS INTEGER = \"x\")\n"
                "END SUB",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DECLARE SUB p (a AS INTEGER)\n"
                "SUB p (a AS INTEGER = 8)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 5));
    CHECK(fails("DIM k AS INTEGER = 3\n"
                "SUB p (a AS INTEGER = k)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_LOCAL_REFERENCED, 2));
    CHECK(fails("SUB p (a AS INTEGER, b AS INTEGER = a)\n"
                "  PRINT a; b\n"
                "END SUB\n"
                "p 2",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("SUB p OVERLOAD (a AS INTEGER, b AS INTEGER = 1)\n"
                "  PRINT \"two\"\n"
                "END SUB\n"
                "SUB p (a AS INTEGER)\n"
                "  PRINT \"one\"\n"
                "END SUB\n"
                "p 1",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 7));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE SUB show (a AS INTEGER = 3)\n"
                "END TYPE\n"
                "SUB T.show (a AS INTEGER)\n"
                "  PRINT n + a\n"
                "END SUB\n"
                "DIM t AS T\n"
                "t.n = 1\n"
                "t.show\n"
                "t.show 5",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE CONSTRUCTOR (a AS INTEGER = 9)\n"
                "END TYPE\n"
                "CONSTRUCTOR T (a AS INTEGER)\n"
                "  n = a\n"
                "END CONSTRUCTOR\n"
                "DIM t AS T\n"
                "PRINT t.n\n"
                "DIM u AS T = 2\n"
                "PRINT u.n",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("SUB p (a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "p , 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("FUNCTION f (a AS INTEGER, b AS INTEGER) AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "PRINT f(, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("SUB p (a AS INTEGER = a)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("SUB p (a AS INTEGER = zz)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("SUB p (a AS INTEGER = later)\n"
                "  PRINT a\n"
                "END SUB\n"
                "DIM SHARED later AS INTEGER = 4\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR + (a AS T, b AS T = TYPE<T>(1)) AS T\n"
                "  RETURN TYPE<T>(a.n + b.n)\n"
                "END OPERATOR\n"
                "PRINT \"x\"",
                BASIC_ERR_PARAMETER_NOT_OPTIONAL, 4));
    CHECK(fails("SUB p (a AS INTEGER = ANY)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("SUB p (a AS INTEGER = 1 +)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("SUB p (a AS INTEGER =)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("TYPE T\n"
                "  DECLARE PROPERTY v (i AS INTEGER = 2) AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY T.v (i AS INTEGER) AS INTEGER\n"
                "  RETURN i * 10\n"
                "END PROPERTY\n"
                "DIM r AS T\n"
                "PRINT r.v(1); r.v()",
                BASIC_ERR_PARAMETER_NOT_OPTIONAL, 2));
    CHECK(fails("DIM k AS INTEGER = 3\n"
                "DECLARE SUB p (a AS INTEGER = k)\n"
                "SUB p (a AS INTEGER)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_LOCAL_REFERENCED, 2));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE SUB show (a AS INTEGER = n)\n"
                "END TYPE\n"
                "SUB T.show (a AS INTEGER)\n"
                "  PRINT a\n"
                "END SUB",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 3));
    CHECK(fails("SUB p OVERLOAD (a AS INTEGER = 1)\n"
                "  PRINT \"int\"; a\n"
                "END SUB\n"
                "SUB p (a AS STRING = \"s\")\n"
                "  PRINT \"str\"; a\n"
                "END SUB\n"
                "p",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 7));
    CHECK(fails("SUB p (a AS INTEGER = 1, b AS INTEGER = 2)\n"
                "  PRINT a; b\n"
                "END SUB\n"
                "p 1,,",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("DIM erase AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM a(3, 3) AS INTEGER\n"
                "a(, 1) = 2",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("SUB p (a AS INTEGER = 1)\n"
                "  PRINT a\n"
                "END SUB\n"
                "p ,",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("SUB p (a AS INTEGER = 1, b AS INTEGER = 2)\n"
                "  PRINT a; b\n"
                "END SUB\n"
                "p (, 5) + 1, 3",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(fails("FUNCTION f (a AS INTEGER = 1) AS INTEGER\n"
                "  RETURN a\n"
                "END FUNCTION\n"
                "DIM n AS INTEGER = f(,)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(fails("SUB q\n"
                "  DIM l AS INTEGER = 1\n"
                "END SUB\n"
                "SUB p (a AS INTEGER = l)\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
}

/**
 * Arguments left out of arrays and built-in functions: fbc's errors.
 */
static void test_omitted_errors(void) {
    CHECK(fails("DIM a(3, 3) AS INTEGER\n"
                "PRINT a(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(3, 3) AS INTEGER\n"
                "PRINT a(1, )",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("PRINT LEFT(, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT LEFT(\"a\", )",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 1));
    CHECK(fails("PRINT (, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT MID(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT SPACE(, 1)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT INSTR(, \"a\")",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT ABS(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT SQR(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT CHR(, 65)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT LEN(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT VAL(, \"1\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT STRING(, \"a\")",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT HEX(, 1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT RND(, 1)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT ASC(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT LCASE(, \"a\")",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT TRIM(, \"a\")",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT SIN(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT RND(1, )",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT STR(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT UBOUND(, 1)",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT INT(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT LTRIM(\"a\", )",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT RIGHT(\"a\", )",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT POINT(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT EOF(, 1)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT TIMER(,)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT FIX(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT SGN(, 1)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(fails("DIM a(2) AS INTEGER\n"
                "PRINT LOF(, 1)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
}

/**
 * STRING * n and ZSTRING * n errors, as fbc gives them.
 */
static void test_fixed_string_errors(void) {
    CHECK(fails("DIM s AS STRING * 0",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DIM n AS INTEGER = 3\n"
                "DIM s AS STRING * n",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("DIM s AS STRING * -1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DIM z AS ZSTRING\n"
                "PRINT z",
                BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(fails("SUB p (s AS STRING * 3)\n"
                "END SUB",
                BASIC_ERR_BYREF_FIXED_STRING, 1));
    CHECK(fails("FUNCTION f () AS STRING * 3\n"
                "END FUNCTION",
                BASIC_ERR_FIXED_STRING_RESULT, 1));
    CHECK(fails("DIM s AS STRING * \"a\"",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(fails("SUB p (BYREF s AS STRING * 3)\n"
                "END SUB",
                BASIC_ERR_BYREF_FIXED_STRING, 1));
    CHECK(fails("SUB p (BYVAL z AS ZSTRING * 3)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("FUNCTION f () AS ZSTRING * 3\n"
                "END FUNCTION",
                BASIC_ERR_FIXED_STRING_RESULT, 1));
    CHECK(fails("TYPE T\n"
                "  z AS ZSTRING\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(fails("DIM s AS STRING * 3 = 5",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM s AS STRING *\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DECLARE SUB p (s AS STRING * 3)",
                BASIC_ERR_BYREF_FIXED_STRING, 1));
    CHECK(fails("TYPE T\n"
                "  DECLARE PROPERTY v () AS STRING * 3\n"
                "END TYPE",
                BASIC_ERR_FIXED_STRING_RESULT, 2));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "  DECLARE OPERATOR LET (s AS STRING * 3)\n"
                "END TYPE",
                BASIC_ERR_BYREF_FIXED_STRING, 3));
    CHECK(fails("DIM s AS STRING * 4\n"
                "s = 5",
                BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails("SUB p (a() AS STRING)\n"
                "  PRINT a(0)\n"
                "END SUB\n"
                "DIM b(1) AS STRING * 3\n"
                "p b()",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("SUB p (a() AS STRING * 3)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("PRINT CAST(STRING * 3, \"abcdef\")",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM z AS ZSTRING * 0",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("CONST s AS STRING * 3 = \"abcdef\"\n"
                "PRINT s",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("FOR s AS STRING * 3 = \"a\" TO \"b\"\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 1));
    CHECK(fails("DIM a() AS STRING * 2\n"
                "REDIM a(3) AS STRING",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DIM a() AS STRING * 2\n"
                "REDIM a(3) AS ZSTRING * 3",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DIM a(1) AS STRING * 2, b(1) AS STRING * 2\n"
                "SWAP a, b",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("TYPE F AS STRING * 3\n"
                "SUB p (s AS F)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 2));
    CHECK(fails("PRINT CAST(ZSTRING, \"a\")",
                BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(fails("CONST z AS ZSTRING = \"a\"\n"
                "PRINT z",
                BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(fails("DIM a AS INTEGER * 3",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T * 3",
                BASIC_ERR_SYNTAX, 4));
    CHECK(fails("DIM s AS STRING = \"hello\"\n"
                "PRINT CAST(ZSTRING * 2, s); \"|\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("PRINT CAST(ZSTRING * 3, 65); \"|\"",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM n AS INTEGER = 3\n"
                "PRINT CAST(ZSTRING * n, \"abc\")",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(fails("DIM s AS STRING * 5 = \"hello\"\n"
                "PRINT CAST(ZSTRING * 2, s); \"|\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM z AS ZSTRING * 9 = \"hello\"\n"
                "PRINT CAST(ZSTRING * 0, z); \"|\"",
                BASIC_ERR_SYNTAX, 2));
    CHECK(fails("TYPE T\n"
                "  s AS STRING * 3 = 5\n"
                "END TYPE",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("TYPE T\n"
                "  s AS STRING * 0\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(fails("DIM s AS ZSTRING * 3\n"
                "PRINT LEN(s); LEN(z)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "PRINT r IS ZSTRING",
                BASIC_ERR_NO_RTTI, 5));
    CHECK(fails("DIM zstring AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM s AS ZSTRING * 3\n"
                "s = 5",
                BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(fails("SUB p (s() AS ZSTRING * 3)\n"
                "END SUB\n"
                "DIM b(1) AS ZSTRING * 3\n"
                "DIM c(1) AS STRING\n"
                "p c()",
                BASIC_ERR_TYPE_MISMATCH, 5));
}

/**
 * Errors of the MID statement, of REDIM and of "." after what holds no
 * record, as fbc gives them.
 */
static void test_mid_and_redim_errors(void) {
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID(s, 1) = 5",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("MID(\"abc\", 1) = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 1));
    CHECK(fails("CONST c = \"abc\"\n"
                "MID(c, 1) = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("DIM n AS INTEGER\n"
                "MID(n, 1) = \"x\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID(s, \"a\") = \"x\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID(s, 1)",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID(s) = \"x\"",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID(s, 1, 2, 3) = \"x\"",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID s, 1 = \"x\"",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "MID(s, 1) += \"x\"",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(fails("DIM mid AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM s AS STRING = \"abcdef\"\n"
                "MID(s, 2) = \"x\" ELSE PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM a(2) AS LONGINT",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DIM s AS STRING\n"
                "REDIM s AS STRING",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("REDIM s AS STRING",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("DIM n AS INTEGER\n"
                "REDIM n",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM a",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM a AS INTEGER",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("REDIM PRESERVE s AS STRING",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("DIM n AS INTEGER\n"
                "REDIM PRESERVE n",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("REDIM AS STRING s",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM AS INTEGER a",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("REDIM s AS STRING, b(2) AS INTEGER",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("REDIM b(2) AS INTEGER, s AS STRING",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "REDIM r.n",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(fails("REDIM SHARED s AS STRING",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("REDIM",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "PRINT s.x",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM n AS INTEGER\n"
                "PRINT n.x",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM s AS STRING\n"
                "s.x = 1",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM a(2) AS STRING\n"
                "PRINT a(1).x",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("FUNCTION f () AS STRING\n"
                "  RETURN \"a\"\n"
                "END FUNCTION\n"
                "PRINT f().x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(fails("DIM d AS DOUBLE\n"
                "d.x = 1",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM s AS STRING * 3\n"
                "PRINT s.x",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("TYPE T\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "PRINT r.s.x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 5));
    CHECK(fails("DIM n AS INTEGER\n"
                "PRINT n.x.y",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM n AS INTEGER\n"
                "n.x()",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM n AS INTEGER\n"
                "PRINT n.x(1)",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("CONST c = 5\n"
                "PRINT c.x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("PRINT \"abc\".x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("DIM b AS BOOLEAN\n"
                "PRINT b.x",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("DIM n AS INTEGER\n"
                "WITH n\n"
                "END WITH",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM n AS INTEGER\n"
                "SWAP n.x, n",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(fails("REDIM SHARED PRESERVE a(3) AS INTEGER\n"
                "PRINT UBOUND(a)",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB p\n"
                "  REDIM SHARED a(3) AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM AS DOUBLE a(2)",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("REDIM AS INTEGER a(2) AS INTEGER",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("REDIM AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("REDIM AS INTEGER s",
                BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("REDIM SHARED",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("SUB p\n"
                "  DIM SHARED a AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("IF 1 THEN\n"
                "  REDIM SHARED a(3) AS INTEGER\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("IF 1 THEN\n"
                "  DIM SHARED a AS INTEGER\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("SUB p\n"
                "  IF 1 THEN\n"
                "    REDIM SHARED a(3) AS INTEGER\n"
                "  END IF\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 3));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM SHARED a(3)",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(fails("DIM SHARED a() AS INTEGER\n"
                "REDIM SHARED a(3)\n"
                "PRINT UBOUND(a)",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(fails("REDIM SHARED a(3) AS INTEGER\n"
                "REDIM SHARED a(5)\n"
                "PRINT UBOUND(a)",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(fails("REDIM SHARED a(3)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("TYPE T\n"
                "  a(ANY) AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS T\n"
                "REDIM SHARED r.a(3)",
                BASIC_ERR_EXPECTED_ARRAY, 5));
    CHECK(fails("SCOPE\n"
                "  REDIM SHARED a(3) AS INTEGER\n"
                "END SCOPE",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("SCOPE\n"
                "  DIM SHARED a AS INTEGER\n"
                "END SCOPE",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("FOR i AS INTEGER = 1 TO 2\n"
                "DIM SHARED a AS INTEGER\n"
                "NEXT",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("DIM a AS INTEGER\n"
                "SUB p\n"
                "  REDIM SHARED b(3) AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 3));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM a(2) AS DOUBLE",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("DIM a() AS INTEGER\n"
                "REDIM AS INTEGER a(2)\n"
                "REDIM AS STRING a(2)",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "DIM a() AS T\n"
                "REDIM AS INTEGER a(2)",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
}

/**
 * LSET and RSET errors, as fbc gives them.
 */
static void test_lset_errors(void) {
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T, y AS T\n"
                "RSET x = y",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("DIM n AS INTEGER\n"
                "LSET n = \"a\"",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM s AS STRING\n"
                "LSET s = 5",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("CONST c = \"abc\"\n"
                "LSET c = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(fails("LSET \"abc\" = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 1));
    CHECK(fails("DIM s AS STRING\n"
                "LSET s \"x\"",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("LSET",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM s AS STRING\n"
                "LSET s",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM s AS STRING\n"
                "LSET s += \"x\"",
                BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("DIM lset AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "DIM s AS STRING\n"
                "LSET x = s",
                BASIC_ERR_INVALID_DATA_TYPES, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "DIM s AS STRING\n"
                "LSET s = x",
                BASIC_ERR_INVALID_DATA_TYPES, 6));
    CHECK(fails("DIM a(2) AS STRING\n"
                "LSET a = \"x\"",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(fails("DIM s AS STRING = \"abc\"\n"
                "LSET s = \"x\" ELSE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("DIM b AS BOOLEAN\n"
                "LSET b = \"x\"",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "LSET x = TYPE<T>(5)",
                BASIC_ERR_EXPECTED_IDENTIFIER, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "TYPE U\n"
                "  c AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T, y AS U\n"
                "RSET x = y",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
}

/**
 * TYPE name errors, as fbc gives them: a name below a TYPE with member
 * procedures, STATIC members or a base, and what a TYPE in a block may
 * not have.
 */
static void test_type_names_errors(void) {
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s\n"
                "END TYPE\n"
                "SUB R.s\n"
                "END SUB\n"
                "DIM r AS R",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("TYPE B\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "TYPE R EXTENDS B\n"
                "  c AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS R",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "TYPE R\n"
                "  b AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("DIM r AS INTEGER\n"
                "DIM r AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER = 6\n"
                "DIM x AS R = R(r)\n"
                "PRINT x.a",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 5));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR R(n AS INTEGER)\n"
                "  a = n\n"
                "END CONSTRUCTOR\n"
                "DIM r AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "r = 5",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "PRINT r",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(fails("TYPE T\n"
                "  show AS INTEGER\n"
                "  DECLARE SUB p\n"
                "END TYPE\n"
                "SUB T.p\n"
                "END SUB\n"
                "DIM t AS T\n"
                "t.show = 2\n"
                "PRINT t.show",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("DIM true AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SUB true\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("SCOPE\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "END SCOPE\n"
                "DIM x AS T",
                BASIC_ERR_EXPECTED_IDENTIFIER, 6));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "    DECLARE SUB q\n"
                "  END TYPE\n"
                "END SUB",
                BASIC_ERR_CLASS_IN_BLOCK, 5));
    CHECK(fails("SCOPE\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "  TYPE T\n"
                "    b AS INTEGER\n"
                "  END TYPE\n"
                "END SCOPE",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "SCOPE\n"
                "  TYPE T\n"
                "    b AS INTEGER\n"
                "  END TYPE\n"
                "  DIM x AS T\n"
                "  x.b = 5\n"
                "  PRINT x.b\n"
                "END SCOPE\n"
                "DIM y AS T\n"
                "y.a = 6\n"
                "PRINT y.a",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(fails("SUB p\n"
                "  TYPE T EXTENDS OBJECT\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "END SUB",
                BASIC_ERR_CLASS_IN_BLOCK, 4));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s\n"
                "END TYPE\n"
                "SUB R.s\n"
                "END SUB\n"
                "SUB p\n"
                "  DIM r AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s\n"
                "END TYPE\n"
                "SUB R.s\n"
                "END SUB\n"
                "SUB p(r AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s\n"
                "END TYPE\n"
                "SUB R.s\n"
                "END SUB\n"
                "CONST r = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s\n"
                "END TYPE\n"
                "SUB R.s\n"
                "END SUB\n"
                "SUB r\n"
                "END SUB",
                BASIC_ERR_EXPECTED_PERIOD, 7));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s\n"
                "END TYPE\n"
                "SUB R.s\n"
                "END SUB\n"
                "r: PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  STATIC c AS INTEGER\n"
                "END TYPE\n"
                "DIM R.c AS INTEGER\n"
                "DIM r AS INTEGER",
                BASIC_ERR_EXPECTED_PERIOD, 6));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  CONST c = 1\n"
                "END TYPE\n"
                "DIM r AS INTEGER\n"
                "PRINT r",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(fails("DIM object AS INTEGER\n"
                "PRINT object",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE CONSTRUCTOR\n"
                "END TYPE\n"
                "CONSTRUCTOR R\n"
                "END CONSTRUCTOR\n"
                "FUNCTION r() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_EXPECTED_PERIOD, 7));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER\n"
                "DIM x AS R\n"
                "PRINT x IS R",
                BASIC_ERR_NO_RTTI, 6));
    CHECK(fails("TYPE R EXTENDS OBJECT\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER\n"
                "r.a = 1",
                BASIC_ERR_NOT_A_TYPE, 5));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER\n"
                "SUB p\n"
                "  PRINT r\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 6));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER = 6\n"
                "PRINT CAST(R, r)",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR R.CAST() AS INTEGER\n"
                "  RETURN a\n"
                "END OPERATOR\n"
                "DIM r AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE R\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS INTEGER\n"
                "TYPE S EXTENDS R\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM s AS S\n"
                "s.a = 2\n"
                "PRINT s.a",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("SCOPE\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "    DECLARE SUB q\n"
                "  END TYPE\n"
                "END SCOPE",
                BASIC_ERR_CLASS_IN_BLOCK, 5));
    CHECK(fails("IF 1 THEN\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "    DECLARE SUB q\n"
                "  END TYPE\n"
                "END IF",
                BASIC_ERR_CLASS_IN_BLOCK, 5));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "    STATIC c AS INTEGER\n"
                "  END TYPE\n"
                "END SUB",
                BASIC_ERR_STATIC_IN_BLOCK, 5));
    CHECK(fails("DIM x AS Foo",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "    DECLARE CONSTRUCTOR\n"
                "  END TYPE\n"
                "END SUB",
                BASIC_ERR_CLASS_IN_BLOCK, 5));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "    DECLARE OPERATOR LET(b AS INTEGER)\n"
                "  END TYPE\n"
                "END SUB",
                BASIC_ERR_CLASS_IN_BLOCK, 5));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS STRING\n"
                "  END TYPE\n"
                "  DIM x AS T\n"
                "  x.a = \"hi\"\n"
                "  PRINT x.a\n"
                "END SUB\n"
                "p: p",
                BASIC_ERR_CLASS_IN_BLOCK, 4));
    CHECK(fails("SCOPE\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "END SCOPE\n"
                "SCOPE\n"
                "  TYPE T\n"
                "    s AS STRING\n"
                "  END TYPE\n"
                "  DIM x AS T\n"
                "  x.s = \"z\"\n"
                "  PRINT x.s\n"
                "END SCOPE",
                BASIC_ERR_CLASS_IN_BLOCK, 9));
    CHECK(fails("SUB p\n"
                "  TYPE T EXTENDS OBJECT\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_CLASS_IN_BLOCK, 4));
    CHECK(fails("SCOPE\n"
                "  TYPE T EXTENDS OBJECT\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "END SCOPE",
                BASIC_ERR_CLASS_IN_BLOCK, 4));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "END SUB\n"
                "DIM x AS T",
                BASIC_ERR_EXPECTED_IDENTIFIER, 6));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "  DIM x AS T\n"
                "  PRINT x IS T\n"
                "END SUB",
                BASIC_ERR_NO_RTTI, 6));
    CHECK(fails("SUB p\n"
                "  TYPE T\n"
                "    a AS INTEGER\n"
                "  END TYPE\n"
                "  PRINT CAST(T, 1).a\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 5));
}

/**
 * Errors of the same corners (test_fbc_corners in test_interpreter.c), as
 * fbc gives them: RGB used as a name, TYPE(...) where nothing gives it a
 * TYPE, a list in parentheses where one value goes, keywords where a
 * TYPE's name goes, and names a member procedure may not declare.
 */
static void test_fbc_corners_errors(void) {
    CHECK(ready_fails("PRINT RGB(1, 2)", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(ready_fails("PRINT RGB(1, 2, 3, 4)", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(ready_fails("CONST rgb = 1", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(ready_fails("PRINT RGB", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("SUB p\n"
                "  PRINT \"called\"\n"
                "END SUB\n"
                "GOTO p\n"
                "p:\n"
                "PRINT \"x\"",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 4));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB m\n"
                "END TYPE\n"
                "SUB T.m\n"
                "  PRINT \"m\"\n"
                "END SUB\n"
                "SUB T2\n"
                "END SUB\n"
                "DIM t AS T\n"
                "WITH t\n"
                ".m:\n"
                "END WITH",
                BASIC_ERR_DUPLICATED_DEFINITION, 10));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "PRINT TYPE(1, 2)",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "IF TYPE(1, 2) THEN PRINT 1",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "WITH TYPE(1, 2)\n"
                "END WITH",
                BASIC_ERR_INCOMPLETE_TYPE, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "SWAP x, TYPE(1, 2)",
                BASIC_ERR_INCOMPLETE_TYPE, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "SELECT CASE TYPE(1, 2)\n"
                "END SELECT",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n = TYPE(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM s AS STRING\n"
                "s = TYPE(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "PRINT TYPE(1, 2).a",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER = TYPE(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1 + TYPE(1, 2)",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "PRINT LEN(TYPE(1, 2))",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "PRINT x.a = TYPE(1)",
                BASIC_ERR_INCOMPLETE_TYPE, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS INTEGER\n"
                "  RETURN TYPE(3, 4)\n"
                "END FUNCTION",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "PRINT TYPE()",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "x = TYPE()\n"
                "PRINT x.a",
                BASIC_ERR_EXPECTED_EXPRESSION, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "WHILE TYPE(1, 2)\n"
                "WEND",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n += TYPE(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM a(2) AS INTEGER\n"
                "a(TYPE(1, 2)) = 1",
                BASIC_ERR_INCOMPLETE_TYPE, 6));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f((1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("FUNCTION f(a AS INTEGER) AS INTEGER\n"
                "  RETURN a\n"
                "END FUNCTION\n"
                "PRINT f((1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 4));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f (1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("PRINT ((1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("DIM n AS INTEGER = (1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("TYPE TO\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE AS TO x",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE 5\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("ANY",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("BYVAL",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("BYREF",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("ANY x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PRINT 1: ANY",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  DIM v AS INTEGER = 3\n"
                "  PRINT v\n"
                "END SUB\n"
                "DIM t AS T\n"
                "t.s",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "END SUB\n"
                "SUB T.m()\n"
                "  DIM s AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s(m AS INTEGER)\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.s(m AS INTEGER)\n"
                "END SUB\n"
                "SUB T.m()\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "  STATIC c AS INTEGER\n"
                "  DECLARE SUB s(c AS INTEGER)\n"
                "END TYPE\n"
                "DIM T.c AS INTEGER\n"
                "SUB T.s(c AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_EMPTY_TYPE, 4));
    CHECK(fails("TYPE T\n"
                "  CONST c = 1\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s(c AS INTEGER)\n"
                "END TYPE\n"
                "SUB T.s(c AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n = TYPE()",
                BASIC_ERR_EXPECTED_EXPRESSION, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n = TYPE(\"x\")",
                BASIC_ERR_INVALID_DATA_TYPES, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "SUB p(n AS INTEGER)\n"
                "  PRINT n\n"
                "END SUB\n"
                "p TYPE(4, 5)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n = TYPE(1, 2) + 1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T\n"
                "x = TYPE<T>()\n"
                "PRINT x.a",
                BASIC_ERR_EXPECTED_EXPRESSION, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS T = TYPE()\n"
                "PRINT x.a",
                BASIC_ERR_EXPECTED_EXPRESSION, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS T\n"
                "  RETURN TYPE()\n"
                "END FUNCTION",
                BASIC_ERR_EXPECTED_EXPRESSION, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "PRINT TYPE",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "IF n = TYPE(5) THEN PRINT 1",
                BASIC_ERR_INCOMPLETE_TYPE, 6));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "CONST c AS INTEGER = TYPE(4)\n"
                "PRINT c",
                BASIC_ERR_INCOMPLETE_TYPE, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n = TYPE(5\n"
                "PRINT n",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 6));
    CHECK(fails("PRINT CAST(STRING, 5)",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM s AS STRING\n"
                "s = CAST(STRING, 5)",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM s AS STRING\n"
                "s = TYPE(5)\n"
                "PRINT s",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "END TYPE\n"
                "DIM n AS INTEGER\n"
                "n = TYPE(T)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "  DECLARE SUB s(p AS INTEGER)\n"
                "END TYPE\n"
                "PROPERTY T.p AS INTEGER\n"
                "  RETURN 1\n"
                "END PROPERTY\n"
                "SUB T.s(p AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  CONST k = 2\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  DIM k AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  CONST k = 2\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  SCOPE\n"
                "    DIM k AS INTEGER\n"
                "  END SCOPE\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "SUB T.s()\n"
                "  FOR m AS INTEGER = 1 TO 2\n"
                "  NEXT\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "SUB T.s()\n"
                "  CONST m = 4\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.s()\n"
                "  DIM s AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s(s AS INTEGER)\n"
                "END TYPE\n"
                "SUB T.s(s AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE STATIC SUB m()\n"
                "  DECLARE SUB s(m AS INTEGER)\n"
                "END TYPE\n"
                "STATIC SUB T.m()\n"
                "END SUB\n"
                "SUB T.s(m AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "SUB T.s()\n"
                "  STATIC m AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "SUB T.s()\n"
                "  VAR m = 3\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "SUB T.s()\n"
                "  DIM m(3) AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "SUB T.s()\n"
                "  REDIM m(3) AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "  DIM m AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "  DECLARE FUNCTION f(m AS INTEGER) AS INTEGER\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "END SUB\n"
                "FUNCTION T.f(m AS INTEGER) AS INTEGER\n"
                "  RETURN 0\n"
                "END FUNCTION",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s(x AS INTEGER)\n"
                "END TYPE\n"
                "TYPE U\n"
                "  w AS INTEGER\n"
                "  DECLARE SUB q()\n"
                "END TYPE\n"
                "SUB U.q()\n"
                "END SUB\n"
                "SUB T.s(x AS INTEGER)\n"
                "END SUB\n"
                "SUB p(t AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 13));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s(x AS INTEGER)\n"
                "END TYPE\n"
                "TYPE U\n"
                "  w AS INTEGER\n"
                "  DECLARE SUB q()\n"
                "END TYPE\n"
                "SUB U.q()\n"
                "END SUB\n"
                "SUB T.s(x AS INTEGER)\n"
                "END SUB\n"
                "SUB p()\n"
                "  DIM t AS INTEGER\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 14));
    CHECK(fails("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB s(x AS INTEGER)\n"
                "END TYPE\n"
                "TYPE U\n"
                "  w AS INTEGER\n"
                "  DECLARE SUB q()\n"
                "END TYPE\n"
                "SUB U.q()\n"
                "END SUB\n"
                "SUB T.s(x AS INTEGER)\n"
                "END SUB\n"
                "SUB p(u AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 13));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f((1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("DIM n AS INTEGER = ()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "SUB f(r AS T)\n"
                "  PRINT r.a; r.b\n"
                "END SUB\n"
                "f((1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("TYPE T\n"
                "  a AS INTEGER\n"
                "  b AS INTEGER\n"
                "END TYPE\n"
                "SUB f(n AS INTEGER, r AS T)\n"
                "  PRINT r.a; r.b\n"
                "END SUB\n"
                "f(5, (1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f(3, (1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("FUNCTION g(a AS INTEGER) AS INTEGER\n"
                "  RETURN a\n"
                "END FUNCTION\n"
                "DIM n AS INTEGER = g((1, 2))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 4));
    CHECK(fails("DIM a(1) AS INTEGER = {(1, 2), 3}",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("SUB f(a AS STRING)\n"
                "END SUB\n"
                "f((\"a\", \"b\"))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f(1",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f(1,",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f(1 +",
                BASIC_ERR_EXPECTED_EXPRESSION, 3));
    CHECK(fails("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f(1, 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f((1",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(fails("SUB f(a AS INTEGER, b AS INTEGER)\n"
                "END SUB\n"
                "f(1 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(fails("TYPE AND\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE INTEGER\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE IF\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE NEXT\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE \"x\"\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE TO AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE LOOP\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE STRING\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE DIM\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM x AS TO",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM x AS 5",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM x AS Foo",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM x AS PRINT",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("SUB f(a AS TO)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("DECLARE FUNCTION f() AS TO",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM x AS IF",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM x AS",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("BYVAL x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PRINT 1: BYVAL",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("SUB f(a AS)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("SUB f(a AS 5)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("SUB f(a AS Foo)\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_SPECIFICATION, 1));
    CHECK(fails("PRINT CAST(TO, 1)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT CAST(Foo, 1)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(fails("FOR i AS TO = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("FUNCTION f() AS IF\n"
                "END FUNCTION",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("TYPE T\n"
                "  a AS TO\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails("DIM AS TO x",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("REDIM x(2) AS TO",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
}

/**
 * ERASE's errors, as fbc gives them.
 */
static void test_erase_errors(void) {
    CHECK(fails("DIM n AS INTEGER\n"
                "ERASE n",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "ERASE a()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("ERASE zz",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(fails("ERASE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "ERASE a(1)",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(fails("CONST k = 1\n"
                "ERASE k",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(fails("DIM a(3) AS INTEGER\n"
                "ERASE a,",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(fails("DIM s AS STRING\n"
                "ERASE s",
                BASIC_ERR_EXPECTED_ARRAY, 2));
    CHECK(fails("SUB q\n"
                "END SUB\n"
                "ERASE q",
                BASIC_ERR_SYNTAX, 3));
    CHECK(fails("ERASE 1",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("TYPE V\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM w AS V\n"
                "ERASE w",
                BASIC_ERR_EXPECTED_ARRAY, 5));
    CHECK(fails("TYPE V\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM w AS V\n"
                "ERASE w.x",
                BASIC_ERR_EXPECTED_ARRAY, 5));
}

/**
 * PRINT's SPC and TAB, WRITE, and the keywords they took: fbc's errors.
 */
static void test_print_errors(void) {
    CHECK(fails("PRINT SPC 3", BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("PRINT TAB(); \"a\"", BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT TAB(3; \"a\"", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("PRINT TAB(3), \"a\"", BASIC_ERR_EXPECTED_SEMICOLON, 1));
    CHECK(fails("PRINT TAB(\"a\"); \"b\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("PRINT \"x\"; SPC(3)", BASIC_ERR_EXPECTED_SEMICOLON, 1));
    CHECK(fails("PRINT \"x\"; TAB(9)", BASIC_ERR_EXPECTED_SEMICOLON, 1));
    CHECK(fails("DIM n AS INTEGER = TAB(5)", BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("PRINT 1 + TAB(3)", BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("WRITE TAB(3)", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("WRITE 1, TAB(3)", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("WRITE SPC(3)", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("WRITE USING \"#\"; 1", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("OPEN \"t.txt\" FOR OUTPUT AS #1\n"
                "WRITE #1, 1, \"a\"; 2", BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(fails("OPEN \"t.txt\" FOR OUTPUT AS #1\n"
                "WRITE #1", BASIC_ERR_EXPECTED_COMMA, 2));
    CHECK(fails("LPRINT \"a\"", BASIC_ERR_ONLY_VALID_IN_LANG, 1));
    CHECK(fails("DIM tab AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM using AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM width AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v", BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "WRITE v", BASIC_ERR_INVALID_DATA_TYPES, 5));
}

/**
 * PRINT USING and WIDTH: fbc's errors.
 */
static void test_using_errors(void) {
    CHECK(fails("PRINT USING 5; 3", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("PRINT USING \"#\"", BASIC_ERR_EXPECTED_SEMICOLON, 1));
    CHECK(fails("PRINT USING \"#\" 3", BASIC_ERR_EXPECTED_SEMICOLON, 1));
    CHECK(fails("PRINT USING \"#\"; 1, 2", BASIC_ERR_EXPECTED_SEMICOLON, 1));
    CHECK(fails("PRINT USING \"#\"; 1; USING \"#\"; 2", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PRINT USING \"#\";; 3", BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("OPEN \"t.txt\" FOR OUTPUT AS #1\n"
                "PRINT #1, USING \"x\"", BASIC_ERR_EXPECTED_SEMICOLON, 2));
    CHECK(fails("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT USING \"#\"; v", BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(fails("WIDTH", BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("WIDTH #", BASIC_ERR_EXPECTED_FILE_NUMBER, 1));
    CHECK(fails("WIDTH 1, 2, 3", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PRINT WIDTH(1, 2, 3)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("WIDTH \"a\", \"b\"", BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(fails("DIM n AS LONG = WIDTH 5", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
}

/**
 * Runs the semantic analysis's tests.
 */
void test_semantic(void) {
    test_declarations();
    test_constant_errors();
    test_arrays();
    test_types();
    test_records();
    test_member_procedures();
    test_constructors();
    test_properties();
    test_no_class();
    test_builtins();
    test_boolean_errors();
    test_overload_errors();
    test_procedures();
    test_declare();
    test_operators();
    test_casts();
    test_for_operators();
    test_access();
    test_statics();
    test_inheritance();
    test_runtime_names();
    test_label_errors();
    test_parenthesis_errors();
    test_parenthesis_contexts();
    test_expected_tokens();
    test_parse_error_order();
    test_parse_errors_fbc();
    test_parse_errors_more();
    test_swap_errors();
    test_input_errors();
    test_input_errors_more();
    test_input_errors_rest();
    test_goto_errors();
    test_on_errors();
    test_on_errors_more();
    test_print_errors();
    test_using_errors();
    test_optional_errors();
    test_omitted_errors();
    test_erase_errors();
    test_fixed_string_errors();
    test_mid_and_redim_errors();
    test_lset_errors();
    test_type_names_errors();
    test_fbc_corners_errors();
    test_slots();
    test_record_layout();
    test_frame_layout();
    test_placement();
    test_labels();
    test_prompt();
    test_example();
}
