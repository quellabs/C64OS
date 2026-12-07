/*
 * Tests for BASIC's interpreter (src/basic/interpreter): programs run on a
 * pretend screen and keyboard, checking what they print, the errors they
 * raise, and that the heap is all given back afterwards.
 */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "basic/interpreter/interpreter.h"
#include "basic/parser.h"
#include "basic/preprocessor/preprocessor.h"
#include "basic/semantic.h"
#include "machine.h"
#include "drive.h"
#include "shared/keys.h"

/* What a program runs with. */
static uint8_t       tree_memory[512 * 1024]; /* KEEPER.BAS takes 257 KiB */
static uint8_t       symbol_memory[64 * 1024];
static uint8_t       heap_memory[1024 * 1024] __attribute__((aligned(16)));
static basic_error_t errors;
static heap_t        heap;
static interp_t      interp;
static symbols_t     symbols;
static ast_arena_t   symbol_arena;

/**
 * Starts afresh: an empty screen, nothing to type, a new heap and
 * interpreter, and new symbols.
 */
static void reset(void) {
    machine_reset();
    heap_init(&heap, heap_memory, sizeof heap_memory, &errors);
    interp_init(&interp, &heap, &machine_io, &errors);
    ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
    symbols_init(&symbols, &symbol_arena);
}

/**
 * Parses and analyses a source text, as the session does (check_line):
 * after REPARSE only parsed, to the cut. A program goes through the
 * preprocessor first, as program.c does; it serves file.bi itself.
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
    static preprocessor_t pp;
    static char           text[64 * 1024];
    uint32_t              length = (uint32_t)strlen(src);
    errors.position              = NULL;
    if (!prompt) {
        pp_init(&pp, &errors, &machine_io, text, sizeof text);
        pp_program(&pp, &(pp_source_t){ src, length, 0, "TEST.BAS", false });
        src    = pp.out;
        length = (uint32_t)pp.used;
    }

    ast_arena_init(arena, tree_memory, sizeof tree_memory, &errors);
    parser_init(p, src, length, prompt, arena, &errors);
    semantic_init(s, &symbols, arena, prompt, &errors);
    ast_node_t *tree = prompt ? parser_parse(p) : parser_parse_program(p);
    errors.position  = NULL;
    if (errors.cut) {
        basic_raise(&errors, BASIC_ERR_SYNTAX, errors.line);
    }
    semantic_analyze(s, tree);
    return tree;
}

/**
 * Parses, analyzes and runs a source text with the current symbols and
 * interpreter, as a program or a line at READY. An error found before the
 * line runs declares nothing; one while it runs leaves the heap to be
 * cleaned up, as BASIC does.
 *
 * @param src     the source text
 * @param prompt  true for a line at READY.
 * @return        true if it ran without an error
 */
static bool execute(const char *src, bool prompt) {
    static ast_arena_t arena;
    static parser_t    p;
    static semantic_t  s;
    symbols_mark_t     mark = symbols_mark(&symbols);

    errors.code = BASIC_OK;
    static bool running;
    running = false;
    if (basic_setjmp(&errors.jump) != 0) {
        /* Some errors are checked again, to find the one fbc reports. */
        if (!running && semantic_again(&errors)) {
            symbols_rollback(&symbols, mark);
            check(src, prompt, &arena, &p, &s);
        }
        semantic_done(&errors);
        if (!running) {
            symbols_rollback(&symbols, mark);
        }
        interp_recover(&interp);
        return false;
    }
    ast_node_t *program = check(src, prompt, &arena, &p, &s);
    running             = true;
    interp.in_program = !prompt; /* a program's variables are destroyed when it ends */
    interp_run(&interp, program, symbols.globals);
    return true;
}

/**
 * Whether all of the heap is free.
 *
 * @return  true if it is
 */
static bool heap_empty(void) {
    return heap_available(&heap) == sizeof heap_memory;
}

/**
 * Whether a program prints what is expected, without an error, giving
 * back all of the heap once its variables are cleared.
 *
 * @param src     the program
 * @param wanted  what it should print
 * @return        true if it does
 */
static bool prints(const char *src, const char *wanted) {
    reset();
    bool ran = execute(src, false);
    interp_clear(&interp);
    bool ok = ran && strcmp(machine_output(), wanted) == 0 && heap_empty();
    if (!ok) {
        printf("  source: %s\n  wanted: [%s]\n  got:    [%s]\n  error %d line %u, heap %s\n", src,
               wanted, machine_output(), ran ? 0 : (int)errors.code, errors.line,
               heap_empty() ? "empty" : "NOT EMPTY");
    }
    return ok;
}

/**
 * Whether a program stops with the given error on the given line, giving
 * back all of the heap once its variables are cleared.
 *
 * @param src   the program
 * @param code  the error expected
 * @param line  the line expected
 * @return      true if it does
 */
static bool stops(const char *src, basic_error_code_t code, uint32_t line) {
    reset();
    bool ran = execute(src, false);
    interp_clear(&interp);
    bool ok = !ran && errors.code == code && errors.line == line && heap_empty();
    if (!ok) {
        printf("  source: %s\n  wanted error %d line %u, got %d line %u, heap %s\n", src, (int)code,
               line, ran ? 0 : (int)errors.code, errors.line, heap_empty() ? "empty" : "NOT EMPTY");
    }
    return ok;
}

/**
 * Whether a program leaves the pretend screen (80 by 25) as expected,
 * with the cursor where expected, without an error, giving back all of
 * the heap once its variables are cleared.
 *
 * @param src     the program
 * @param wanted  the screen's rows, up to the last one not blank, each
 *                without the blanks at its end and with a line end
 * @param row     the cursor's row, from 1
 * @param col     the cursor's column, from 1
 * @return        true if it does
 */
static bool shows(const char *src, const char *wanted, int row, int col) {
    reset();
    bool ran = execute(src, false);
    interp_clear(&interp);

    /* The screen and the cursor, as the program left them. */
    int at_col, at_row;
    machine_io.cursor_get(&machine_io, &at_col, &at_row);
    const char *screen = machine_screen();
    bool        ok     = ran && strcmp(screen, wanted) == 0 && at_row + 1 == row
              && at_col + 1 == col && heap_empty();
    if (!ok) {
        printf("  source: %s\n  wanted: [%s] at %d,%d\n  got:    [%s] at %d,%d\n  error %d\n", src,
               wanted, row, col, screen, at_row + 1, at_col + 1, ran ? 0 : (int)errors.code);
    }
    return ok;
}

/**
 * Starts afresh, as reset does, for another test file: after it, that file
 * gives the lines and keys to type, then runs a program with
 * interpreter_runs.
 */
void interpreter_reset(void) {
    reset();
}

/**
 * Runs a whole program, as RUN does, on the machine as it is; says what
 * went wrong if it raised an error or kept part of the heap.
 *
 * @param name  the program's name, for the message
 * @param src   the program
 * @return      true if it ran without an error and gave back the heap
 */
bool interpreter_runs(const char *name, const char *src) {
    bool ran = execute(src, false);
    interp_clear(&interp);
    bool ok = ran && heap_empty();
    if (!ok) {
        printf("  %s: error %d line %u, heap %s\n  output: [%s]\n", name,
               ran ? 0 : (int)errors.code, errors.line, heap_empty() ? "empty" : "NOT EMPTY",
               machine_output());
    }
    return ok;
}

/**
 * Runs a line at READY., keeping the variables of the lines before, and
 * does what it asks for (CLR, NEW).
 *
 * @param src  the line
 * @return     what it printed
 */
static const char *prompt_line(const char *src) {
    machine_clear_output();
    execute(src, true);
    if (interp.request != REQUEST_NONE) {
        interp_clear(&interp);
        ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
        symbols_init(&symbols, &symbol_arena);
    }
    return machine_output();
}

/**
 * Tests printing numbers and strings, and the operators.
 */
static void test_print_and_operators(void) {
    CHECK(prints("PRINT 1 + 2", " 3\n"));
    CHECK(prints("PRINT \"A\"; 5; \"B\"", "A 5B\n"));
    CHECK(prints("PRINT -5; 1 / 3", "-5 0.3333333333333333\n"));
    CHECK(prints("PRINT 0.5, 1E20, 1E-5", " 0.5           1e+020        1e-005\n"));
    CHECK(prints("PRINT 123456789012345; 1234567890123456", " 123456789012345 1234567890123456\n"));
    CHECK(prints("PRINT 0.001; 100000; 2 ^ 0.5", " 0.001 100000 1.414213562373095\n"));
    CHECK(prints("PRINT 2 ^ 10; 10 \\ 3; 10 MOD 3; -7 \\ 2; -7 MOD 2", " 1024 3 1-3-1\n"));
    CHECK(prints("PRINT 1 < 2; 2 < 1; \"A\" < \"B\"; NOT 0; 6 AND 3; 6 OR 3; 6 XOR 3",
                 "-1 0-1-1 2 7 5\n"));
    CHECK(prints("PRINT 6 XOR 3 OR 4; 1 + NOT 0; 5 = NOT 1 = 2; 2 ^ -1 ^ 2; NOT 1 + 1",
                 " 1 0 0 0.5-3\n"));
    CHECK(prints("PRINT 1 SHL 2 + 1; 1 + 8 SHR 1; 7 MOD 4 SHL 1; 1 SHL 65; -8 SHR 1; 2.5 SHL 1",
                 " 5 5 6 2-4 4\n"));
    CHECK(prints("PRINT 5 EQV 3; 5 IMP 3; 1 OR 2 IMP 0; 1.5 XOR 0", "-7-5-4 2\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "    PRINT \"f\";\n"
                 "    RETURN 1\n"
                 "END FUNCTION\n"
                 "PRINT 0 ANDALSO f(); 1 ORELSE f(); 1 ANDALSO f(); 0.4 ANDALSO 2",
                 " 0-1f-1-1\n"));
    CHECK(prints("DIM x AS INTEGER = 6\n"
                 "x MOD= 4: PRINT x;\n"
                 "x AND= 3: PRINT x;\n"
                 "x OR= 8: PRINT x;\n"
                 "x XOR= 1: PRINT x;\n"
                 "x SHL= 2: PRINT x;\n"
                 "x SHR= 1: PRINT x;\n"
                 "x EQV= 3: PRINT x;\n"
                 "x IMP= 0: PRINT x;\n"
                 "x + = 1: PRINT x;\n"
                 "x ORELSE= 0: PRINT x",
                 " 2 2 10 11 44 22-22 21 22-1\n"));
    CHECK(prints("PRINT \"SAY \"\"HI\"\"\"", "SAY \"HI\"\n"));
    CHECK(prints("PRINT \"N=\" & 5 & \"!\"; \"A\" + \"B\"", "N=5!AB\n"));
    CHECK(prints("PRINT 1;\nPRINT 2,\nPRINT 3", " 1 2           3\n"));
    CHECK(prints("PRINT", "\n"));
    CHECK(prints("PRINT 1\nPRINT 1 / 0", " 1\n 1.#INF\n"));
    CHECK(stops("PRINT 1\nPRINT 1 \\ LEN(\"\")", BASIC_ERR_DIVISION_BY_ZERO, 2));
    CHECK(stops("PRINT 5 MOD 0", BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(prints("PRINT 1E300 * 1E300; -1 / 0; 0 / 0", " 1.#INF-1.#INF-1.#IND\n"));
    CHECK(prints("PRINT (-8) ^ 0.5", "-1.#IND\n"));
}

/**
 * Tests the built-in functions.
 */
static void test_functions(void) {
    CHECK(prints("PRINT FRAC(2.75); FRAC(-2.75); ASIN(1); ACOS(0); ASIN(-0.5); ACOS(-1)",
                 " 0.75-0.75 1.570796326794897 1.570796326794897-0.5235987755982989 3.141592653589793\n"));
    CHECK(prints("PRINT ASIN(2); ACOS(2); ATN(1 / 0); TAN(1 / 0)", "-1.#IND-1.#IND 1.570796326794897-1.#IND\n"));
    CHECK(prints("PRINT LEFT(\"HELLO\", 2); RIGHT(\"HELLO\", 3); MID(\"HELLO\", 2, 3); "
                 "LEN(\"ABC\"); INSTR(\"HELLO\", \"L\"); UCASE(\"abc\"); \"|\"; TRIM(\"  x  \"); \"|\"",
                 "HELLOELL 3 3ABC|x|\n"));
    CHECK(prints("PRINT MID$(\"HELLO\", 4); INSTR(4, \"HELLO\", \"L\"); LCASE(\"AB\"); SPACE(2); "
                 "STRING(3, \"*\"); STRING(2, 65)",
                 "LO 4ab  ***AA\n"));
    CHECK(prints("PRINT STR(5); VAL(\"12.5abc\") + 1; CHR(65); ASC(\"A\"); HEX(255); OCT(8); "
                 "BIN(5); HEX(-1); HEX(5, 4)",
                 "5 13.5A65FF10101FFFFFFFFFFFFFFFF0005\n"));
    CHECK(prints("PRINT VAL(\"&HFF\"); VAL(\" -2E3\"); VAL(\"X\")", " 255-2000 0\n"));
    CHECK(prints("PRINT INT(-2.5); FIX(-2.5); ABS(-3); SGN(-2); SQR(16); EXP(0); LOG(1); "
                 "SIN(0); COS(0); ATN(1) * 4",
                 "-3-2 3-1 4 1 0 0 1 3.141592653589793\n"));
    CHECK(prints("PRINT EXP(1); LOG(10); TAN(0)", " 2.718281828459045 2.302585092994046 0\n"));
    CHECK(prints("RANDOMIZE 1\nDIM r AS DOUBLE = RND\nRANDOMIZE 1\nPRINT RND = r; RND(0) = r; "
                 "RND < 1",
                 "-1-1-1\n"));
    CHECK(prints("PRINT RGB(255, 128, 1); TIME", "429493452900:00:00\n"));
    CHECK(prints("PRINT SQR(-1); LOG(0); LOG(-1); EXP(1000)", "-1.#IND-1.#INF 1.#QNAN 1.#INF\n"));
    CHECK(prints("PRINT LOG(1 / 0); EXP(1 / 0); EXP(-1 / 0); SQR(1 / 0); SIN(1 / 0); COS(1 / 0)",
                 " 1.#INF 1.#INF 0 1.#INF 1.#QNAN 1.#QNAN\n"));
}

/**
 * Tests variables, whole-number types, and the loops.
 */
static void test_loops(void) {
    CHECK(prints("DIM total AS DOUBLE\nFOR i AS INTEGER = 1 TO 10\n    total += i\nNEXT\nPRINT total",
                 " 55\n"));
    CHECK(prints("FOR i AS INTEGER = 3 TO 1 STEP -1: PRINT i;: NEXT", " 3 2 1"));
    CHECK(prints("FOR x AS DOUBLE = 0 TO 1 STEP 0.25: PRINT x;: NEXT", " 0 0.25 0.5 0.75 1"));
    CHECK(prints("DIM n AS DOUBLE\nDO\n    n += 1\n    IF n = 2 THEN CONTINUE DO\n"
                 "    IF n > 4 THEN EXIT DO\n    PRINT n;\nLOOP\nPRINT\n"
                 "DO\n    n -= 1\nLOOP UNTIL n <= 0\nPRINT n",
                 " 1 3 4\n 0\n"));
    CHECK(prints("DIM k AS DOUBLE = 3\nWHILE k > 0\n    PRINT k;\n    k -= 1\nWEND", " 3 2 1"));
    CHECK(prints("DIM k AS DOUBLE\nDO WHILE k < 2\n    k += 1\nLOOP\nDO UNTIL k = 0\n    k -= 1\n"
                 "LOOP\nPRINT k",
                 " 0\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 3\n    FOR j AS INTEGER = 1 TO 3\n"
                 "        IF j = 2 THEN EXIT FOR\n        PRINT i * 10 + j;\n    NEXT\nNEXT",
                 " 11 21 31"));
    CHECK(prints("DIM b AS INTEGER = 2.5\nDIM c AS INTEGER = 3.5\nVAR s = \"AB\"\n"
                 "s &= \"C\": s += \"D\": s &= 1\nPRINT b; c; s; LEN(s)",
                 " 2 4ABCD1 5\n"));
    CHECK(prints("DIM x AS DOUBLE = 2\nx *= 3: x -= 1: x /= 2: x ^= 2: x \\= 2\nPRINT x", " 3\n"));
    CHECK(prints("DIM b AS BYTE = 100\nb += 100\nPRINT b", "-56\n"));
    CHECK(prints("DIM u AS UINTEGER = -1\nPRINT u", "18446744073709551615\n"));

    /* NEXT j, i ends both loops; a name after a comma may be left out (fbc). */
    CHECK(prints("FOR i AS INTEGER = 1 TO 2\n"
                 "    FOR j AS INTEGER = 1 TO 2\n"
                 "        PRINT i; j;\n"
                 "    NEXT j, i\n"
                 "PRINT \"/\"",
                 " 1 1 1 2 2 1 2 2/\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 2\n"
                 "    FOR j AS INTEGER = 1 TO 2\n"
                 "    NEXT j,\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 2\n"
                 "    FOR j AS INTEGER = 1 TO 1\n"
                 "        FOR k AS INTEGER = 1 TO 1\n"
                 "            PRINT i;\n"
                 " NEXT k, j, i\n"
                 "PRINT \"/\"",
                 " 1 2/\n"));
}

/**
 * Tests IF, SELECT CASE and GOTO.
 */
static void test_branches(void) {
    CHECK(prints("VAR x = 7: IF x > 5 THEN PRINT \"BIG\" ELSE PRINT \"SMALL\"", "BIG\n"));
    CHECK(prints("VAR x = 5\nIF x > 5 THEN\n    PRINT \"A\"\nELSEIF x = 5 THEN\n    PRINT \"B\"\n"
                 "ELSE\n    PRINT \"C\"\nEND IF",
                 "B\n"));
    CHECK(prints("SUB classify (k AS STRING)\n    SELECT CASE k\n        CASE \"Q\", \"q\"\n"
                 "            PRINT \"QUIT\"\n        CASE \"0\" TO \"9\"\n            PRINT \"DIGIT\"\n"
                 "        CASE IS < \" \"\n            PRINT \"CONTROL\"\n        CASE ELSE\n"
                 "            PRINT \"OTHER\"\n    END SELECT\nEND SUB\n"
                 "classify \"q\"\nclassify \"5\"\nclassify CHR(1)\nclassify \"x\"",
                 "QUIT\nDIGIT\nCONTROL\nOTHER\n"));
    CHECK(prints("SELECT CASE 3\nCASE 1 TO 2\n    PRINT \"LOW\"\nCASE IS >= 3\n    PRINT \"HIGH\"\n"
                 "END SELECT",
                 "HIGH\n"));
    CHECK(prints("DIM i AS DOUBLE\nagain:\ni += 1\nIF i < 3 THEN GOTO again\nPRINT i\n"
                 "FOR j AS INTEGER = 1 TO 10\n    IF j = 4 THEN GOTO done\nNEXT\ndone:\nPRINT \"OUT\"",
                 " 3\nOUT\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 3\n    IF i = 2 THEN GOTO skip\n    PRINT i;\nskip:\nNEXT",
                 " 1 3"));
    CHECK(prints("PRINT \"A\"\nEND\nPRINT \"B\"", "A\n"));
}

/**
 * Tests SUBs and FUNCTIONs: results, recursion, BYREF, STATIC, DIM
 * SHARED, END inside a call.
 */
static void test_procedures(void) {
    CHECK(prints("FUNCTION fact (n AS DOUBLE) AS DOUBLE\n    IF n <= 1 THEN RETURN 1\n"
                 "    RETURN n * fact(n - 1)\nEND FUNCTION\nPRINT fact(10)",
                 " 3628800\n"));
    CHECK(prints("DECLARE SUB f (n AS INTEGER)\nf 1\nSUB f (k AS INTEGER)\n    PRINT k\nEND SUB",
                 " 1\n"));
    CHECK(prints("PRINT twice(\"AB\"); empty(); \"|\"\nFUNCTION twice (s AS STRING) AS STRING\n"
                 "    FUNCTION = s & s\nEND FUNCTION\nFUNCTION empty () AS STRING\nEND FUNCTION",
                 "ABAB|\n"));
    CHECK(prints("SUB swap_them (BYREF a AS DOUBLE, BYREF b AS DOUBLE)\n    DIM t AS DOUBLE = a\n"
                 "    a = b\n    b = t\nEND SUB\nSUB change (a AS DOUBLE)\n    a = 99\nEND SUB\n"
                 "DIM x AS DOUBLE = 1\nDIM y AS DOUBLE = 2\nswap_them x, y\nchange x\nPRINT x; y",
                 " 2 1\n"));
    CHECK(prints("SUB counter\n    STATIC n AS DOUBLE = 10\n    n += 1\n    PRINT n;\nEND SUB\n"
                 "counter\ncounter\ncounter",
                 " 11 12 13"));
    CHECK(prints("DIM SHARED score AS DOUBLE\nSUB add_points\n    score += 5\n    EXIT SUB\n"
                 "    score = 0\nEND SUB\nadd_points\nadd_points\nPRINT score",
                 " 10\n"));
    CHECK(prints("SUB stop_here\n    PRINT \"IN\";\n    END\nEND SUB\nVAR s = \"KEPT\"\nstop_here\n"
                 "PRINT \"NOT HERE\"",
                 "IN"));
    CHECK(stops("FUNCTION f (n AS DOUBLE) AS DOUBLE\n    RETURN f(n + 1)\nEND FUNCTION\nPRINT f(1)",
                BASIC_ERR_OUT_OF_MEMORY, 2));
    CHECK(stops("SUB s (t AS STRING)\n    PRINT t & 1 \\ LEN(\"\")\nEND SUB\ns \"X\"",
                BASIC_ERR_DIVISION_BY_ZERO, 2));
    CHECK(prints("DIM x AS INTEGER = 1\n"
                 "SCOPE\n"
                 "    DIM x AS INTEGER = 2\n"
                 "    PRINT x\n"
                 "    SCOPE\n"
                 "        x += 1\n"
                 "        DIM y AS STRING = \"Y\"\n"
                 "        PRINT x; y\n"
                 "    END SCOPE\n"
                 "END SCOPE\n"
                 "PRINT x",
                 " 2\n"
                 " 3Y\n"
                 " 1\n"));
}

/**
 * Tests arrays: bounds, several dimensions, REDIM PRESERVE, arrays as
 * arguments.
 */
static void test_arrays(void) {
    CHECK(prints("DIM a(5) AS DOUBLE\nFOR i AS INTEGER = 0 TO 5\n    a(i) = i * i\nNEXT\n"
                 "PRINT a(3); UBOUND(a); LBOUND(a)\nDIM g(1 TO 3, 1 TO 2) AS STRING\n"
                 "g(3, 2) = \"Z\"\nPRINT g(3, 2); UBOUND(g, 2); g(1, 1); \"|\"",
                 " 9 5 0\nZ 2|\n"));
    CHECK(prints("DIM names() AS STRING\nPRINT UBOUND(names)\nREDIM names(1)\nnames(0) = \"A\"\n"
                 "names(1) = \"B\"\nREDIM PRESERVE names(2)\nnames(2) = \"C\"\n"
                 "SUB show_all (list() AS STRING)\n    FOR i AS INTEGER = LBOUND(list) TO UBOUND(list)\n"
                 "        PRINT list(i);\n    NEXT\n    PRINT\nEND SUB\nshow_all names()\n"
                 "REDIM names(0)\nshow_all names()",
                 "-1\nABC\n\n"));
    CHECK(prints("SUB grow (list() AS DOUBLE)\n    REDIM list(3)\n    list(3) = 7\nEND SUB\n"
                 "DIM v() AS DOUBLE\ngrow v()\nPRINT v(3)",
                 " 7\n"));
    CHECK(stops("DIM a(3) AS DOUBLE\nDIM i AS INTEGER = 4\nPRINT a(i)", BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 3));
    CHECK(stops("DIM a(3) AS DOUBLE\nPRINT a(4)", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 2));
    CHECK(stops("DIM a() AS DOUBLE\nPRINT a(0)", BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 2));
    CHECK(stops("DIM a(-1) AS DOUBLE", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
}

/* Two TYPEs, lines 1 to 9, for the tests of records; a program goes on at
 * line 10. */
#define ROOM                                                               \
    "TYPE Vec\n    x AS DOUBLE\n    y AS INTEGER\nEND TYPE\nTYPE Room\n" \
    "    title AS STRING\n    exits(1 TO 4) AS INTEGER\n    spot AS Vec\nEND TYPE\n"

/**
 * Tests records: fields, copies, records in SUBs and FUNCTIONs and arrays,
 * and that the heap gets them all back.
 */
static void test_records(void) {
    CHECK(prints(ROOM "DIM r AS Room\nPRINT r.title; \"|\"; r.exits(4); r.spot.x\n"
                      "r.title = \"HALL\": r.exits(2) = 7: r.spot.x = 1.5: r.exits(2) += 1\n"
                      "PRINT r.title; r.exits(2); r.spot.x",
                 "| 0 0\nHALL 8 1.5\n"));
    CHECK(prints(ROOM "DIM a AS Room, b AS Room\na.title = \"A\": a.exits(1) = 1: a.spot.x = 5\n"
                      "b = a: a = a\nb.title = \"B\": b.exits(1) = 2: b.spot.x = 6\n"
                      "PRINT a.title; a.exits(1); a.spot.x; b.title; b.exits(1); b.spot.x",
                 "A 1 5B 2 6\n"));
    CHECK(prints(ROOM "SUB keep(BYVAL r AS Room, BYVAL t AS STRING)\n    r.title = t: t = \"\"\nEND SUB\n"
                      "SUB change(t AS STRING, n AS INTEGER)\n    t = \"NEW\": n = 5\nEND SUB\n"
                      "DIM r AS Room, t AS STRING = \"OLD\", n AS INTEGER = 1\nkeep r, t\n"
                      "change t, n\nchange r.title, r.exits(1)\nPRINT t; n; r.title; r.exits(1)",
                 "NEW 1NEW 0\n"));
    CHECK(prints(ROOM "SUB rename(r AS Room)\n    r.title = \"LOST\"\nEND SUB\n"
                      "SUB move(BYREF r AS Room, x AS DOUBLE)\n    r.spot.x = x\nEND SUB\n"
                      "FUNCTION make(t AS STRING) AS Room\n    DIM r AS Room\n    r.title = t\n"
                      "    r.exits(4) = 9\n    RETURN r\nEND FUNCTION\n"
                      "DIM m(2) AS Room\nm(1) = make(\"TOWER\")\nrename m(1)\n"
                      "move m(1), 3: move m(2), 4\n"
                      "PRINT m(1).title; m(1).exits(4); m(1).spot.x; m(2).spot.x; m(0).spot.x",
                 "LOST 9 3 4 0\n"));
    CHECK(prints(ROOM "DIM m() AS Room\nREDIM m(1)\nm(1).title = \"KEEP\"\nREDIM PRESERVE m(3)\n"
                      "SUB fill(list() AS Room)\n"
                      "    FOR i AS INTEGER = LBOUND(list) TO UBOUND(list)\n"
                      "        list(i).exits(1) = i\n    NEXT\nEND SUB\n"
                      "fill m()\nPRINT m(1).title; m(3).exits(1); UBOUND(m)",
                 "KEEP 3 3\n"));
    CHECK(prints(ROOM "DIM r AS Room\nREAD r.title, r.exits(3), r.spot.y\nVAR c = r\n"
                      "c.spot.y = 0\nPRINT r.title; r.exits(3); r.spot.y; c.spot.y\n"
                      "DATA \"CAVE\", 2, 7.4",
                 "CAVE 2 7 0\n"));
    CHECK(prints("CONST N = 2\nTYPE Grid\n    cells(1 TO N, 1 TO N) AS STRING\nEND TYPE\n"
                 "DIM g AS Grid\ng.cells(2, 2) = \"X\"\nPRINT g.cells(2, 2); g.cells(1, 1); \"|\"",
                 "X|\n"));
    CHECK(prints("DIM SHARED made AS INTEGER\nFUNCTION count() AS INTEGER\n    made += 1\n"
                 "    RETURN made\nEND FUNCTION\nTYPE Inner\n    n AS INTEGER = count()\nEND TYPE\n"
                 "TYPE Outer\n    AS STRING a = \"A\", b\n    in AS Inner\n    k AS DOUBLE = 2.5\n"
                 "END TYPE\nDIM o AS Outer, list() AS Outer\nREDIM list(1 TO 2)\n"
                 "PRINT o.a; o.b; \"|\"; o.in.n; list(2).in.n; o.k; made\n"
                 "REDIM PRESERVE list(1 TO 3)\nPRINT list(3).in.n; list(1).in.n",
                 "A| 1 3 2.5 3\n 4 2\n"));
    CHECK(prints("TYPE T\n    n AS INTEGER = 7\nEND TYPE\n"
                 "FUNCTION make() AS T\nEND FUNCTION\n"
                 "SUB bump(t AS T)\n    t.n += 1\nEND SUB\n"
                 "DIM r AS T\nbump r\nr = make()\nPRINT r.n: bump r: PRINT r.n",
                 " 7\n 8\n"));
    CHECK(prints(ROOM "FUNCTION at(x AS DOUBLE) AS Vec\n    RETURN TYPE(x, x * 2)\nEND FUNCTION\n"
                      "FUNCTION mk(t AS STRING) AS Room\n    DIM r AS Room = TYPE<Room>()\n"
                      "    r.title = t: r.spot = TYPE(1, 2): RETURN r\nEND FUNCTION\n"
                      "DIM v AS Vec = (1.5, 2.6), w AS Vec = (4), r AS Room = mk(\"HALL\")\n"
                      "PRINT v.x; v.y; r.title; at(4).y; TYPE<Vec>(v).x; TYPE<Vec>(7).y; w.x\n"
                      "PRINT mk(\"X\").spot.y; mk(\"Y\").title; mk(\"Z\").exits(1)",
                 " 1.5 3HALL 8 1.5 0 4\n 2Y 0\n"));
    CHECK(prints("CONST N = 3\nDIM a(1 TO N) AS STRING = {\"A\", \"B\"}\n"
                 "DIM g(1, 2) AS INTEGER = {{1, 2, 3.6}, {4}}\n"
                 "PRINT a(1); a(2); \"|\"; a(3); \"|\"; g(0, 2); g(1, 0); g(1, 2)\n"
                 "TYPE Vec\n    x AS INTEGER\n    y AS INTEGER\nEND TYPE\n"
                 "TYPE Box\n    n AS DOUBLE\n    c(1 TO 2) AS Vec = {(1, 2), (3, 4)}\n    s AS STRING\nEND TYPE\n"
                 "TYPE Pt\n    n AS DOUBLE\n    a(2) AS INTEGER\n    v AS Vec\nEND TYPE\n"
                 "DIM b AS Box, p AS Pt = (5, {7, 8}, (1, 2)), q AS Pt = TYPE<Pt>(1, {9})\n"
                 "DIM vs(1) AS Vec = {(1, 2), TYPE(3, 4)}\n"
                 "PRINT b.c(2).x; p.n; p.a(1); p.a(2); p.v.y; q.a(0); vs(1).y\n"
                 "SUB s(k AS DOUBLE)\n    DIM t(1) AS DOUBLE = {k, k * 2}\n    PRINT t(1);\nEND SUB\n"
                 "s 2: s 3",
                 "AB|| 4 4 0\n 3 5 8 0 2 9 4\n 4 6"));
    CHECK(prints(ROOM "SUB fill(r AS Room)\n    WITH r\n        .title = \"HALL\": .exits(2) = 7\n"
                      "        WITH .spot\n            .x = 3: .y = .x * 2\n        END WITH\n"
                      "    END WITH\nEND SUB\nFUNCTION f() AS Vec\n    RETURN TYPE(5, 6)\nEND FUNCTION\n"
                      "DIM m(2) AS Room\nfill m(1)\nWITH m(1)\n"
                      "    PRINT .title; .exits(2); .spot.x; .spot.y\nEND WITH\n"
                      "WITH f()\n    .x += 1: PRINT .x; .y\nEND WITH\n"
                      "FOR i AS INTEGER = 0 TO 2\n    WITH m(i)\n        IF i = 1 THEN EXIT FOR\n"
                      "        .title = \"E\"\n    END WITH\nNEXT\n"
                      "PRINT m(0).title; m(1).title; m(2).title; \"|\"",
                 "HALL 7 3 6\n 6 6\nEHALL|\n"));
    CHECK(stops(ROOM "FUNCTION f() AS Vec\nEND FUNCTION\nWITH f()\n    PRINT 1 \\ .x\nEND WITH",
                BASIC_ERR_DIVISION_BY_ZERO, 13));
    CHECK(stops(ROOM "DIM r AS Room\nWITH r\n    WITH .spot\n        PRINT 1 \\ .x\n"
                     "    END WITH\nEND WITH",
                BASIC_ERR_DIVISION_BY_ZERO, 13));
    CHECK(prints("TYPE Bag\n    items(ANY) AS STRING\n    count AS INTEGER\nEND TYPE\n"
                 "SUB add(b AS Bag, s AS STRING)\n    b.count += 1\n"
                 "    REDIM PRESERVE b.items(1 TO b.count)\n    b.items(b.count) = s\nEND SUB\n"
                 "SUB dump(list() AS STRING)\n    FOR i AS INTEGER = LBOUND(list) TO UBOUND(list)\n"
                 "        PRINT list(i);\n    NEXT\n    PRINT\nEND SUB\n"
                 "DIM b AS Bag\nPRINT UBOUND(b.items)\nadd b, \"A\": add b, \"B\": add b, \"C\"\n"
                 "dump b.items()\nDIM c AS Bag = b\nc.items(2) = \"X\"\n"
                 "dump c.items(): dump b.items()\n"
                 "WITH b\n    REDIM .items(0)\n    PRINT UBOUND(.items); LBOUND(.items)\nEND WITH",
                 "-1\nABC\nAXC\nABC\n 0 0\n"));
    CHECK(prints("TYPE Score AS INTEGER\nTYPE Pair AS Spot\nTYPE Spot\n    a AS Score = 2.6\n"
                 "    b AS DOUBLE\nEND TYPE\nDIM n AS Score = 7.4, p AS Pair = TYPE<Pair>()\n"
                 "p.a = 1.2: p.b = 1.5\nDIM s AS Spot = p\nPRINT n; p.a; p.b; s.a",
                 " 7 1 1.5 1\n"));
    CHECK(prints("TYPE AS INTEGER Score, Points\nTYPE T\n    print AS INTEGER\n    end AS INTEGER\n"
                 "    DIM len AS STRING\n    type AS Score\n    AS INTEGER next, loop\n"
                 "    DIM AS Points input(1)\nEND TYPE\nDIM r AS T\n"
                 "r.print = 1: r.end = 2: r.len = \"L\": r.type = 3.6: r.next = 4: r.input(1) = 5\n"
                 "WITH r\n    .loop = .print + .end\n    PRINT .len; .type; .next; .loop; .input(1)\n"
                 "END WITH",
                 "L 4 4 3 5\n"));
    CHECK(prints(ROOM "FOR i AS INTEGER = 1 TO 2\n    DIM r AS Room\n    PRINT r.title; \"|\";\n"
                      "    r.title = \"X\"\nNEXT",
                 "||"));

    /* The example in docs/basic.md, "Records". */
    CHECK(prints("TYPE Spot\n    x AS DOUBLE\n    y AS DOUBLE\nEND TYPE\n\nTYPE Room\n"
                 "    title AS STRING\n    exits(1 TO 4) AS INTEGER\n    spot AS Spot\nEND TYPE\n\n"
                 "DIM here AS Room, map(20) AS Room\nhere.title = \"LIGHTHOUSE\"\n"
                 "here.exits(2) = 7\nmap(1) = here\nmap(1).spot.x += 1\n"
                 "PRINT map(1).title; map(1).exits(2); map(1).spot.x; here.spot.x",
                 "LIGHTHOUSE 7 1 0\n"));

    /* Errors, also with records in a SUB's frame to give back. */
    CHECK(stops(ROOM "DIM r AS Room\nr.exits(5) = 1", BASIC_ERR_ARRAY_OUT_OF_BOUNDS, 11));
    CHECK(prints(ROOM "DIM r AS Room\nr.spot.y = 1E30\nPRINT r.spot.y", "-9223372036854775808\n"));
    CHECK(stops(ROOM "SUB s\n    DIM r AS Room\n    r.title = \"X\"\n    PRINT 1 \\ r.spot.y\nEND SUB\ns",
                BASIC_ERR_DIVISION_BY_ZERO, 13));
}

/**
 * Runs FOR loops whose variable is a record, by its TYPE's FOR, STEP and
 * NEXT operators (outputs from fbc).
 */
static void test_for_operators(void) {
    /* The example in docs/basic.md. */
    CHECK(prints("TYPE Day\n"
                 "    n AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE OPERATOR FOR ()\n"
                 "    DECLARE OPERATOR STEP ()\n"
                 "    DECLARE OPERATOR NEXT (last AS Day) AS INTEGER\n"
                 "END TYPE\n"
                 "\n"
                 "CONSTRUCTOR Day (n AS INTEGER)\n"
                 "    this.n = n\n"
                 "END CONSTRUCTOR\n"
                 "\n"
                 "OPERATOR Day.FOR ()\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR Day.STEP ()\n"
                 "    n += 7                             ' a week at a time\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR Day.NEXT (last AS Day) AS INTEGER\n"
                 "    RETURN n <= last.n                 ' go on while not past the end\n"
                 "END OPERATOR\n"
                 "\n"
                 "FOR d AS Day = 1 TO 30\n"
                 "    PRINT d.n;                         ' 1  8  15  22  29\n"
                 "NEXT",
                 " 1 8 15 22 29"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
                 "    DECLARE OPERATOR FOR ()\n"
                 "    DECLARE OPERATOR STEP ()\n"
                 "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR T.LET (n AS INTEGER)\n"
                 "    x = n\n"
                 "    PRINT \"L\"; n;\n"
                 "END OPERATOR\n"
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
                 "FOR i AS T = 1 TO 3\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT",
                 "L 1L 3L 1FN 1[ 1]SN 2[ 2]SN 3[ 3]SN 4\n"));
    CHECK(prints("TYPE T\n"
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
                 "FOR i AS T = 1 TO 5 STEP 2\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT",
                 "c 1c 5c 2FS 2NS 1[ 1]SS 2NS 3[ 3]SS 2NS 5[ 5]SS 2NS 7d 2d 5d 7\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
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
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"d\"; x;\n"
                 "END DESTRUCTOR\n"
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
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT i\n"
                 "PRINT",
                 "c 1c 2FN 1[ 1]SN 2[ 2]SN 3d 2d 3\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
                 "    DECLARE OPERATOR FOR ()\n"
                 "    DECLARE OPERATOR FOR (s AS T)\n"
                 "    DECLARE OPERATOR STEP ()\n"
                 "    DECLARE OPERATOR STEP (s AS T)\n"
                 "    DECLARE OPERATOR NEXT (e AS T) AS INTEGER\n"
                 "    DECLARE OPERATOR NEXT (e AS T, s AS T) AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR T.LET (n AS INTEGER)\n"
                 "    x = n\n"
                 "    PRINT \"L\"; n;\n"
                 "END OPERATOR\n"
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
                 "FOR i AS T = 1 TO 5 STEP 2\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT",
                 "L 1L 5L 2FS 2NS 1[ 1]SS 2NS 3[ 3]SS 2NS 5[ 5]SS 2NS 7\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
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
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"d\"; x;\n"
                 "END DESTRUCTOR\n"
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
                 "FOR i AS T = 1 TO 4\n"
                 "    IF i.x = 2 THEN CONTINUE FOR\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "    IF i.x = 3 THEN EXIT FOR\n"
                 "NEXT\n"
                 "PRINT \"/\"",
                 "c 1c 4FN 1[ 1]SN 2SN 3[ 3]d 4d 3/\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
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
                 "OPERATOR T.LET (n AS INTEGER)\n"
                 "    x = n\n"
                 "    PRINT \"L\"; n;\n"
                 "END OPERATOR\n"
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
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT i.x",
                 "c0L 1c 3FN 1[ 1]SN 2[ 2]SN 3[ 3]SN 4 4\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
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
                 "OPERATOR T.LET (n AS INTEGER)\n"
                 "    x = n\n"
                 "    PRINT \"L\"; n;\n"
                 "END OPERATOR\n"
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
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT",
                 "c 1c 2FN 1[ 1]SN 2[ 2]SN 3\n"));
    CHECK(prints("TYPE T\n"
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
                 "DIM a AS T = 1, b AS T = 3\n"
                 "FOR i AS T = a TO b\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT",
                 "c 1c 3FN 1[ 1]SN 2[ 2]SN 3[ 3]SN 4\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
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
                 "FOR i AS T = 5 TO 1 STEP -2\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT",
                 "c 5c 1c-2FS-2NS 5[ 5]SS-2NS 3[ 3]SS-2NS 1[ 1]SS-2NS-1\n"));
    CHECK(prints("TYPE T\n"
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
                 "FOR i AS T = 1 TO 2\n"
                 "    FOR j AS T = 1 TO 2 STEP 1\n"
                 "        PRINT i.x; j.x;\n"
                 "    NEXT j, i\n"
                 "PRINT",
                 "c 1c 2FN 1c 1c 2c 1FS 1NS 1 1 1SS 1NS 2 1 2SS 1NS 3SN 2c 1c 2c 1FS 1NS 1 2 1SS 1NS 2 2 2SS 1NS 3SN 3\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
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
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"d\"; x;\n"
                 "END DESTRUCTOR\n"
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
                 "SUB f ()\n"
                 "    FOR i AS T = 1 TO 2\n"
                 "        PRINT i.x;\n"
                 "        IF i.x = 2 THEN EXIT SUB\n"
                 "    NEXT\n"
                 "END SUB\n"
                 "f()\n"
                 "PRINT \"/\"",
                 "c 1c 2FN 1 1SN 2 2d 2d 2/\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
                 "    DECLARE OPERATOR FOR (s AS T)\n"
                 "    DECLARE OPERATOR STEP (s AS T)\n"
                 "    DECLARE OPERATOR NEXT (e AS T, s AS T) AS INTEGER\n"
                 "END TYPE\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"d\"; x;\n"
                 "END DESTRUCTOR\n"
                 "OPERATOR T.LET (n AS INTEGER)\n"
                 "    x = n\n"
                 "    PRINT \"L\"; n;\n"
                 "END OPERATOR\n"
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
                 "DIM a AS T, b AS T\n"
                 "a.x = 1\n"
                 "b.x = 3\n"
                 "FOR i AS T = a TO b STEP a\n"
                 "    PRINT \"[\"; i.x; \"]\";\n"
                 "NEXT\n"
                 "PRINT \"/\"",
                 "FS 1NS 1[ 1]SS 1NS 2[ 2]SS 1NS 3[ 3]SS 1NS 4d 1d 3d 4/\n"
                 "d 3d 1"));
}

/**
 * Runs records converted by their TYPE's CAST operators: to the type
 * wanted, to the other operand's, to the most precise number, and the
 * overloads chosen through them (outputs from fbc).
 */
static void test_casts(void) {
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS DOUBLE\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS DOUBLE\n"
                 "    PRINT \"[D]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "PRINT k + 1; k * 2; -k",
                 "[D] 3[D] 4[D]-2\n"));
    CHECK(prints("TYPE C\n"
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
                 "[S]go STRING\n"));
    CHECK(prints("TYPE C\n"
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
                 "END TYPE\n"
                 "SUB M.go (n AS INTEGER)\n"
                 "    PRINT \"go INTEGER\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "[I]go INTEGER\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "PRINT ABS(k); SGN(k); SQR(k * 2)\n"
                 "PRINT RND(k) < 1",
                 "[I] 2[I] 1[I] 2\n"
                 "[I]-1\n"));
    CHECK(prints("TYPE C\n"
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
                 "DIM n AS INTEGER = 5\n"
                 "n += k\n"
                 "PRINT n\n"
                 "DIM s AS STRING = \"a\"\n"
                 "s += k\n"
                 "PRINT s\n"
                 "s &= k\n"
                 "PRINT s",
                 "[I] 7\n"
                 "[S]a2\n"
                 "[S]a22\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM n AS INTEGER = 5\n"
                 "n -= k\n"
                 "PRINT n\n"
                 "n MOD= k\n"
                 "PRINT n\n"
                 "n = k\n"
                 "PRINT n",
                 "[I] 3\n"
                 "[I] 1\n"
                 "[I] 2\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "FOR i AS INTEGER = 1 TO k\n"
                 "    PRINT i;\n"
                 "NEXT\n"
                 "FOR i AS INTEGER = 1 TO 4 STEP k\n"
                 "    PRINT i;\n"
                 "NEXT\n"
                 "FOR i AS INTEGER = k TO 3\n"
                 "    PRINT i;\n"
                 "NEXT",
                 "[I] 1 2[I] 1 3[I] 2 3"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM d AS DOUBLE = k\n"
                 "PRINT d\n"
                 "DIM a(1) AS INTEGER = {k, 3}\n"
                 "PRINT a(0); a(1)",
                 "[I] 2\n"
                 "[I] 2 3\n"));
    CHECK(prints("TYPE C\n"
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
                 "PRINT k; k\n"
                 "WRITE k, 1",
                 "[S]2[S]2\n"
                 "[S]\"2\",1\n"));
    CHECK(prints("TYPE C\n"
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
                 "PRINT k = k; k < 3; \"2\" = k; \"a\" + k; k & 1",
                 "[I][I]-1[I]-1[S]-1[S]a2[S]21\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "PRINT k ^ 2; k / 4; k \\ 1; k SHL 1; -k ^ 2",
                 "[I] 4[I] 0.5[I] 2[I] 4[I]-4\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "PRINT k + k; k * k; 1 + k",
                 "[I][I] 4[I][I] 4[I] 3\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "PRINT k ANDALSO 0; k ORELSE 0; NOT k",
                 "[I] 0[I]-1[I]-3\n"));
    CHECK(prints("TYPE C\n"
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
                 "PRINT MID(k, 1); INSTR(1, k, \"2\"); LEFT(k, 1); STRING(2, k) = CHR(2) + CHR(2)",
                 "[S]2[S] 1[S]2[I]-1\n"));
    CHECK(prints("TYPE C\n"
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
                 "[I]go DOUBLE\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS STRING\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS STRING\n"
                 "    PRINT \"[S]\";\n"
                 "    RETURN \"2\"\n"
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
                 "[S]go STRING\n"));
    CHECK(prints("TYPE C\n"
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
                 "    DECLARE SUB go (n AS LONG)\n"
                 "    DECLARE SUB go (s AS STRING)\n"
                 "END TYPE\n"
                 "SUB M.go (n AS LONG)\n"
                 "    PRINT \"go LONG\"\n"
                 "END SUB\n"
                 "SUB M.go (s AS STRING)\n"
                 "    PRINT \"go STRING\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "[I]go LONG\n"));
    CHECK(prints("TYPE C\n"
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
                 "[I]go LONG\n"));
    CHECK(prints("TYPE C\n"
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
                 "END TYPE\n"
                 "SUB M.go (d AS DOUBLE)\n"
                 "    PRINT \"go DOUBLE\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "[I]go DOUBLE\n"));
    CHECK(prints("TYPE C\n"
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
                 "END TYPE\n"
                 "SUB M.go (n AS INTEGER)\n"
                 "    PRINT \"go INTEGER\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "[D]go INTEGER\n"));
    CHECK(prints("TYPE C\n"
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
                 "    DECLARE SUB go (d AS DOUBLE)\n"
                 "END TYPE\n"
                 "SUB M.go (n AS INTEGER)\n"
                 "    PRINT \"go INTEGER\"\n"
                 "END SUB\n"
                 "SUB M.go (s AS STRING)\n"
                 "    PRINT \"go STRING\"\n"
                 "END SUB\n"
                 "SUB M.go (d AS DOUBLE)\n"
                 "    PRINT \"go DOUBLE\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "[I]go DOUBLE\n"));
    CHECK(prints("TYPE C\n"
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
                 "TYPE M\n"
                 "    x AS INTEGER\n"
                 "    DECLARE SUB go (d AS DOUBLE)\n"
                 "    DECLARE SUB go (s AS STRING)\n"
                 "END TYPE\n"
                 "SUB M.go (d AS DOUBLE)\n"
                 "    PRINT \"go DOUBLE\"\n"
                 "END SUB\n"
                 "SUB M.go (s AS STRING)\n"
                 "    PRINT \"go STRING\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "[S]go STRING\n"));
    CHECK(prints("TYPE C\n"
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
                 "    DECLARE SUB go (r AS C)\n"
                 "END TYPE\n"
                 "SUB M.go (n AS INTEGER)\n"
                 "    PRINT \"go INTEGER\"\n"
                 "END SUB\n"
                 "SUB M.go (r AS C)\n"
                 "    PRINT \"go C\"\n"
                 "END SUB\n"
                 "DIM o AS M\n"
                 "o.go(k)",
                 "go C\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "SUB f (d AS DOUBLE)\n"
                 "    PRINT d\n"
                 "END SUB\n"
                 "f(k)",
                 "[I] 2\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS STRING\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS STRING\n"
                 "    PRINT \"[S]\";\n"
                 "    RETURN \"2\"\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "PRINT k & 1; k + \"b\"; k = \"2\"; STR(k); VAL(k) + 1",
                 "[S]21[S]2b[S]-1[S]2[S] 3\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS LONG\n"
                 "    DECLARE OPERATOR CAST () AS DOUBLE\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS LONG\n"
                 "    PRINT \"[L]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS DOUBLE\n"
                 "    PRINT \"[D]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "IF k THEN PRINT \"if\"\n"
                 "PRINT -k; k < k; k MOD k\n"
                 "DO WHILE k\n"
                 "    EXIT DO\n"
                 "LOOP\n"
                 "PRINT",
                 "[D]if\n"
                 "[D]-2[D][D] 0[D][D] 0\n"
                 "[D]\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS BYTE\n"
                 "    DECLARE OPERATOR CAST () AS LONGINT\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS BYTE\n"
                 "    PRINT \"[B]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS LONGINT\n"
                 "    PRINT \"[LI]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM l AS LONG = k\n"
                 "DIM h AS SHORT = k\n"
                 "DIM d AS DOUBLE = k\n"
                 "DIM b AS UBYTE = k\n"
                 "PRINT",
                 "[LI][LI][LI][B]\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS UINTEGER\n"
                 "    DECLARE OPERATOR CAST () AS DOUBLE\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS UINTEGER\n"
                 "    PRINT \"[UI]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS DOUBLE\n"
                 "    PRINT \"[D]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM l AS LONG = k\n"
                 "DIM b AS BYTE = k\n"
                 "PRINT",
                 "[UI][UI]\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS ULONG\n"
                 "    DECLARE OPERATOR CAST () AS SHORT\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS ULONG\n"
                 "    PRINT \"[UL]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS SHORT\n"
                 "    PRINT \"[S]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM n AS INTEGER = k\n"
                 "DIM u AS USHORT = k\n"
                 "DIM l AS LONGINT = k\n"
                 "PRINT",
                 "[UL][S][UL]\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS UBYTE\n"
                 "    DECLARE OPERATOR CAST () AS USHORT\n"
                 "    DECLARE OPERATOR CAST () AS ULONG\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS UBYTE\n"
                 "    PRINT \"[UB]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS USHORT\n"
                 "    PRINT \"[US]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "OPERATOR C.CAST () AS ULONG\n"
                 "    PRINT \"[UL]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM n AS INTEGER = k\n"
                 "DIM b AS BYTE = k\n"
                 "DIM d AS DOUBLE = k\n"
                 "PRINT",
                 "[UL][UB][UL]\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "DIM a(k) AS INTEGER\n"
                 "PRINT UBOUND(a); UBOUND(a, k - 1)\n"
                 "a(k) = 7\n"
                 "PRINT a(2)\n"
                 "PRINT SPACE(k) = \"  \"; STRING(k, \"x\"); HEX(10, k)",
                 "[I] 2[I] 2\n"
                 "[I] 7\n"
                 "[I]-1[I]xx[I]0A\n"));
    CHECK(prints("TYPE C\n"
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
                 "PRINT STR(k); STR(\"abc\"); LEN(STR(k))",
                 "[S]2abc[S] 1\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM SHARED k AS C\n"
                 "FUNCTION f () AS INTEGER\n"
                 "    RETURN k\n"
                 "END FUNCTION\n"
                 "FUNCTION g () AS DOUBLE\n"
                 "    g = k\n"
                 "END FUNCTION\n"
                 "PRINT f(); g()",
                 "[I] 2[I] 2\n"));
    CHECK(prints("TYPE C\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR C.CAST () AS INTEGER\n"
                 "    PRINT \"[I]\";\n"
                 "    RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM k AS C\n"
                 "OPERATOR + (a AS C, b AS C) AS INTEGER\n"
                 "    RETURN 40\n"
                 "END OPERATOR\n"
                 "PRINT k + k; k + 1",
                 " 40[I] 3\n"));
}

/**
 * Runs OPERATORs: global ones for operators, signs and functions, member
 * LET and self versions, and a += b as a = a + b without one.
 */
static void test_operators(void) {
    /* The example in docs/basic.md. */
    CHECK(prints("TYPE Vec\n"
                 "    x AS DOUBLE\n"
                 "    y AS DOUBLE\n"
                 "    DECLARE OPERATOR += (b AS Vec)\n"
                 "    DECLARE OPERATOR LET (n AS DOUBLE)\n"
                 "END TYPE\n"
                 "\n"
                 "OPERATOR + (a AS Vec, b AS Vec) AS Vec\n"
                 "    RETURN TYPE<Vec>(a.x + b.x, a.y + b.y)\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR * (a AS Vec, k AS DOUBLE) AS Vec\n"
                 "    RETURN TYPE<Vec>(a.x * k, a.y * k)\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR - (a AS Vec) AS Vec              ' the sign\n"
                 "    RETURN TYPE<Vec>(-a.x, -a.y)\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR = (a AS Vec, b AS Vec) AS INTEGER\n"
                 "    RETURN a.x = b.x ANDALSO a.y = b.y\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR ABS (a AS Vec) AS DOUBLE\n"
                 "    RETURN SQR(a.x ^ 2 + a.y ^ 2)\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR Vec.+= (b AS Vec)\n"
                 "    x += b.x\n"
                 "    y += b.y\n"
                 "END OPERATOR\n"
                 "\n"
                 "OPERATOR Vec.LET (n AS DOUBLE)\n"
                 "    x = n\n"
                 "    y = n\n"
                 "END OPERATOR\n"
                 "\n"
                 "DIM a AS Vec = TYPE<Vec>(3, 4), b AS Vec\n"
                 "b = 1                                  ' LET: b is (1, 1)\n"
                 "b += a * 2                             ' b is (7, 9)\n"
                 "PRINT ABS(a); a = b                    ' 5  0",
                 " 5 0\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (a AS V, b AS V) AS V\n"
                 "    DIM r AS V\n"
                 "    r.x = a.x + b.x\n"
                 "    OPERATOR = r\n"
                 "END OPERATOR\n"
                 "OPERATOR * (a AS V, b AS V) AS V\n"
                 "    DIM r AS V\n"
                 "    r.x = a.x * b.x\n"
                 "    RETURN r\n"
                 "END OPERATOR\n"
                 "FUNCTION mk (n AS INTEGER) AS V\n"
                 "    PRINT \"mk\"; n\n"
                 "    DIM r AS V\n"
                 "    r.x = n\n"
                 "    RETURN r\n"
                 "END FUNCTION\n"
                 "DIM s AS V = mk(1) + mk(2)\n"
                 "PRINT s.x\n"
                 "s = mk(2) + mk(3) * mk(4)\n"
                 "PRINT s.x",
                 "mk 2\n"
                 "mk 1\n"
                 " 3\n"
                 "mk 4\n"
                 "mk 3\n"
                 "mk 2\n"
                 " 14\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (a AS V, b AS INTEGER) AS V\n"
                 "    PRINT \"vi\"; b\n"
                 "    RETURN a\n"
                 "END OPERATOR\n"
                 "OPERATOR + (a AS INTEGER, b AS V) AS V\n"
                 "    PRINT \"iv\"; a\n"
                 "    RETURN b\n"
                 "END OPERATOR\n"
                 "OPERATOR + (a AS V, b AS STRING) AS STRING\n"
                 "    RETURN \"vs \" & b\n"
                 "END OPERATOR\n"
                 "DIM p AS V\n"
                 "DIM q AS V = p + 1\n"
                 "q = 2 + p\n"
                 "q = p + 2.6\n"
                 "PRINT p + \"x\"",
                 "vi 1\n"
                 "iv 2\n"
                 "vi 3\n"
                 "vs x\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR - (a AS V) AS V\n"
                 "    PRINT \"neg\"\n"
                 "    DIM r AS V\n"
                 "    r.x = -a.x\n"
                 "    RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (a AS V, b AS V) AS V\n"
                 "    PRINT \"sub\"\n"
                 "    DIM r AS V\n"
                 "    r.x = a.x - b.x\n"
                 "    RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (a AS V) AS INTEGER\n"
                 "    RETURN ABS(a.x)\n"
                 "END OPERATOR\n"
                 "OPERATOR LEN (a AS V) AS INTEGER\n"
                 "    RETURN 7\n"
                 "END OPERATOR\n"
                 "OPERATOR NOT (a AS V) AS INTEGER\n"
                 "    RETURN a.x = 0\n"
                 "END OPERATOR\n"
                 "DIM p AS V\n"
                 "p.x = 5\n"
                 "p = -p\n"
                 "PRINT p.x\n"
                 "p = p - p - -p\n"
                 "PRINT p.x\n"
                 "PRINT ABS(p); LEN(p); NOT p",
                 "neg\n"
                 "-5\n"
                 "neg\n"
                 "sub\n"
                 "sub\n"
                 "-5\n"
                 " 5 7 0\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR = (a AS V, b AS V) AS STRING\n"
                 "    RETURN \"eq\"\n"
                 "END OPERATOR\n"
                 "OPERATOR < (a AS V, b AS V) AS INTEGER\n"
                 "    RETURN a.x < b.x\n"
                 "END OPERATOR\n"
                 "DIM p AS V, q AS V\n"
                 "q.x = 1\n"
                 "PRINT p = q; LEN(p = q)\n"
                 "PRINT p < q; q < p\n"
                 "IF p < q THEN PRINT \"less\"",
                 "eq 2\n"
                 "-1 0\n"
                 "less\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR += (b AS V)\n"
                 "    DECLARE OPERATOR += (n AS INTEGER)\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
                 "    DECLARE OPERATOR LET (s AS STRING)\n"
                 "    DECLARE OPERATOR MOD= (n AS INTEGER)\n"
                 "END TYPE\n"
                 "OPERATOR V.+= (b AS V)\n"
                 "    PRINT \"+=v\"\n"
                 "    x += b.x\n"
                 "END OPERATOR\n"
                 "OPERATOR V.+= (n AS INTEGER)\n"
                 "    PRINT \"+=n\"\n"
                 "    x += n\n"
                 "END OPERATOR\n"
                 "OPERATOR V.LET (n AS INTEGER)\n"
                 "    PRINT \"LETn\"; n\n"
                 "    x = n\n"
                 "END OPERATOR\n"
                 "OPERATOR V.LET (s AS STRING)\n"
                 "    PRINT \"LETs \"; s\n"
                 "    x = VAL(s)\n"
                 "END OPERATOR\n"
                 "OPERATOR V.MOD= (n AS INTEGER)\n"
                 "    x = x MOD n\n"
                 "END OPERATOR\n"
                 "DIM p AS V, q AS V\n"
                 "q.x = 2\n"
                 "p += q\n"
                 "p += 3\n"
                 "PRINT p.x\n"
                 "p = 5\n"
                 "p = 2.6\n"
                 "p = \"7\"\n"
                 "p MOD= 4\n"
                 "PRINT p.x\n"
                 "p = q\n"
                 "PRINT p.x",
                 "+=v\n"
                 "+=n\n"
                 " 5\n"
                 "LETn 5\n"
                 "LETn 3\n"
                 "LETs 7\n"
                 " 3\n"
                 " 2\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (a AS V, b AS V) AS V\n"
                 "    PRINT \"add\"\n"
                 "    DIM r AS V\n"
                 "    r.x = a.x + b.x\n"
                 "    RETURN r\n"
                 "END OPERATOR\n"
                 "TYPE W\n"
                 "    v AS V\n"
                 "END TYPE\n"
                 "DIM p AS V, q AS V\n"
                 "q.x = 2\n"
                 "p += q\n"
                 "p += q\n"
                 "PRINT p.x\n"
                 "DIM t AS W\n"
                 "t.v += q\n"
                 "PRINT t.v.x",
                 "add\n"
                 "add\n"
                 " 4\n"
                 "add\n"
                 " 2\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (BYVAL a AS V, BYVAL b AS V) AS V\n"
                 "    a.x = 9\n"
                 "    RETURN a\n"
                 "END OPERATOR\n"
                 "OPERATOR - (a AS V, b AS V) AS V\n"
                 "    a.x = 8\n"
                 "    RETURN a\n"
                 "END OPERATOR\n"
                 "DIM p AS V, q AS V\n"
                 "q = p + p\n"
                 "PRINT p.x; q.x\n"
                 "q = p - p\n"
                 "PRINT p.x; q.x",
                 " 0 9\n"
                 " 8 8\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR LET (n AS INTEGER)\n"
                 "    DECLARE OPERATOR LET (d AS DOUBLE)\n"
                 "END TYPE\n"
                 "OPERATOR V.LET (n AS INTEGER)\n"
                 "    PRINT \"i\";\n"
                 "    IF n < 0 THEN EXIT OPERATOR\n"
                 "    x = n\n"
                 "END OPERATOR\n"
                 "OPERATOR V.LET (d AS DOUBLE)\n"
                 "    PRINT \"d\";\n"
                 "    x = d * 10\n"
                 "END OPERATOR\n"
                 "DIM p AS V\n"
                 "DIM b AS BYTE = 3\n"
                 "DIM l AS LONG = 4\n"
                 "p = b\n"
                 "p = l\n"
                 "p = -1\n"
                 "PRINT p.x\n"
                 "p = 1.5\n"
                 "PRINT p.x",
                 "iii 4\n"
                 "d 15\n"));
    CHECK(prints("TYPE V\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "DECLARE OPERATOR + (a AS V, b AS V) AS V\n"
                 "DIM p AS V\n"
                 "p.x = 4\n"
                 "p = p + p\n"
                 "PRINT p.x\n"
                 "OPERATOR + (a AS V, b AS V) AS V\n"
                 "    DIM r AS V\n"
                 "    r.x = a.x + b.x\n"
                 "    RETURN r\n"
                 "END OPERATOR",
                 " 8\n"));
}

/**
 * Tests DATA, READ and RESTORE.
 */
static void test_data(void) {
    CHECK(prints("DIM level AS STRING, speed AS DOUBLE\nRESTORE levels\nREAD level, speed\n"
                 "PRINT level; speed\nRESTORE\nREAD level\nPRINT level\nREAD level\nPRINT level\n"
                 "DATA \"FIRST\"\nlevels:\nDATA \"EASY\", -1, 2",
                 "EASY-1\nFIRST\nEASY\n"));
    CHECK(prints("DIM s AS STRING\nREAD s\nPRINT s\nDATA 12.5", "12.5\n"));
    CHECK(prints("DIM x AS DOUBLE, s AS STRING\nREAD x, x, s\nPRINT x; \"[\"; s; \"]\"\nDATA 1",
                 " 0[]\n"));
    CHECK(prints("DIM x AS DOUBLE\nREAD x\nPRINT x\nDATA \"A\"", " 0\n"));
}

/**
 * Tests DATA values as fbc keeps them, as text: constant expressions, numbers
 * written as STR writes them, READ past the last value (output taken from fbc).
 */
static void test_data_values(void) {
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 1.7\n"
                 "READ n\n"
                 "PRINT n",
                 " 1\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 1.50, -5, +3, 1e3, &HFF, 007\n"
                 "FOR i AS INTEGER = 1 TO 6\n"
                 "    READ s\n"
                 "    PRINT \"[\"; s; \"]\";\n"
                 "NEXT",
                 "[1.5][-5][3][1000][255][7]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 1e3, &HFF, 007, \"12abc\", \" 4\", \"&H10\"\n"
                 "FOR i AS INTEGER = 1 TO 6\n"
                 "    READ n\n"
                 "    PRINT n;\n"
                 "NEXT",
                 " 1000 255 7 12 4 16"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 1\n"
                 "READ n, n\n"
                 "READ s\n"
                 "PRINT n; \"[\"; s; \"]\"",
                 " 0[]\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "CONST k = 4\n"
                 "DATA 2 + 3, k, k * 2, -k\n"
                 "FOR i AS INTEGER = 1 TO 4\n"
                 "    READ s\n"
                 "    PRINT \"[\"; s; \"]\";\n"
                 "NEXT",
                 "[5][4][8][-4]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 300, -1, 2.5, 3.5, -2.5\n"
                 "READ b, u, n\n"
                 "READ l\n"
                 "READ g\n"
                 "PRINT b; u; n; l; g",
                 " 44255 2 3-2.5\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA \"1.5\", \"abc\", \"\", 1.25\n"
                 "READ d: PRINT d;: READ d: PRINT d;: READ d: PRINT d;: READ g: PRINT g",
                 " 1.5 0 0 1.25\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 123456789012, 0.1, 1/3\n"
                 "READ s: PRINT s: READ s: PRINT s: READ s: PRINT s",
                 "123456789012\n"
                 "0.1\n"
                 "0.3333333333333333\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 1.5, 2.5, 3.5, 4.5\n"
                 "READ n: PRINT n;: READ n: PRINT n;: READ b: PRINT b;: READ l: PRINT l",
                 " 1 2 3 4\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA \"x\"\n"
                 "READ s\n"
                 "READ s\n"
                 "PRINT \"[\"; s; \"]\"",
                 "[]\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA \"a\" \"b\"\n"
                 "READ s\n"
                 "PRINT s",
                 "ab\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA 9999999999\n"
                 "READ n\n"
                 "PRINT n",
                 " 9999999999\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONGINT\n"
                 "DATA -0, 1e-7, 1e20\n"
                 "READ s: PRINT s: READ s: PRINT s: READ s: PRINT s",
                 "0\n"
                 "1e-007\n"
                 "1e+020\n"));
}

/**
 * Tests READ reading DATA's text into each type as fbc's run-time library does:
 * as VALINT, VALUINT, VALLNG, VALULNG or VAL (output taken from fbc).
 */
static void test_data_conversions(void) {
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "CONST t = \"x\"\n"
                 "DATA t, \"a\" + \"b\", CHR(65), t + \"y\"\n"
                 "READ s: PRINT s: READ s: PRINT s: READ s: PRINT s: READ s: PRINT s",
                 "x\n"
                 "ab\n"
                 "A\n"
                 "xy\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA LEN(\"abc\"), ASC(\"A\"), 7 \\ 2, 2 ^ 3, SQR(16)\n"
                 "FOR i AS INTEGER = 1 TO 5: READ s: PRINT \"[\"; s; \"]\";: NEXT",
                 "[3][65][3][8][4]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA 5U, 2.5!, 1/3!, -1U, 3000000000, &HFFFFFFFFFFFFFFFF, 1e300*1e300\n"
                 "FOR i AS INTEGER = 1 TO 7: READ s: PRINT \"[\"; s; \"]\";: NEXT",
                 "[5][2.5][0.3333333333333333][-1][3000000000][-1][1.#INF]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA 1\n"
                 "lab1:\n"
                 "PRINT \"x\"\n"
                 "DATA 2\n"
                 "lab2:\n"
                 "DATA 3\n"
                 "RESTORE lab1\n"
                 "READ n: PRINT n;: READ n: PRINT n;: READ n: PRINT n",
                 "x\n"
                 " 2 3 0\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA \"9999999999\", \"-5\", \"&HFFFFFFFFF\", \"  7\", \"+8\", \"0x10\"\n"
                 "FOR i AS INTEGER = 1 TO 6: READ l: PRINT l;: NEXT: PRINT\n"
                 "RESTORE\n"
                 "FOR i AS INTEGER = 1 TO 6: READ ul: PRINT ul;: NEXT",
                 "-1-5-1 7 8 0\n"
                 "429496729542949672914294967295780"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA \"99999999999999999999\", \"-5\", \"&HFFFFFFFFFFFFFFFFF\", \"&7\", \"&o17x\", \"0x10\"\n"
                 "FOR i AS INTEGER = 1 TO 6: READ n: PRINT n;: NEXT: PRINT\n"
                 "RESTORE\n"
                 "FOR i AS INTEGER = 1 TO 6: READ ui: PRINT ui;: NEXT",
                 "-1-5-1 7 15 0\n"
                 "1844674407370955161518446744073709551611184467440737095516157150"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA \"1d2\", \"-.5e1\", \"inf\", \"nan\", \"0x10\", \" -0x10\", \"1e400\", \"&HFF\", \"1.5e\", \"e5\"\n"
                 "FOR i AS INTEGER = 1 TO 10: READ d: PRINT d;: NEXT",
                 " 100-5 1.#INF 1.#QNAN 0-16 1.#INF 255 1.5 0"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA \"300\", \"-1\", \"70000\", \"1.9\"\n"
                 "READ b, sh, sh, u: PRINT b; sh; u\n"
                 "RESTORE\n"
                 "READ u: PRINT u",
                 " 44 44641\n"
                 "44\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA -0.0, 0.1!, 1e-5, 123456789012345678, -2147483648\n"
                 "FOR i AS INTEGER = 1 TO 5: READ s: PRINT \"[\"; s; \"]\";: NEXT",
                 "[-0][0.1][1e-005][123456789012345678][-2147483648]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA 1\n"
                 "READ n, d, s, g, b\n"
                 "PRINT n; d; \"[\"; s; \"]\"; g; b",
                 " 1 0[] 0 0\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA \"	5\", \"	&H5\"\n"
                 "READ n, l: PRINT n; l",
                 " 5 0\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA NOT 0, -(3), 5 MOD 3, 1 < 2, &B101 OR 2\n"
                 "FOR i AS INTEGER = 1 TO 5: READ s: PRINT \"[\"; s; \"]\";: NEXT",
                 "[-1][-3][2][-1][7]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "CONST k AS BYTE = 5\n"
                 "CONST q AS SINGLE = 0.1\n"
                 "CONST r AS UBYTE = 200\n"
                 "DATA k, q, r, k + r\n"
                 "FOR i AS INTEGER = 1 TO 4: READ s: PRINT \"[\"; s; \"]\";: NEXT",
                 "[5][0.1][200][205]"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, b AS BYTE, u AS UBYTE, g AS SINGLE, l AS LONG, ul AS ULONG, ui AS UINTEGER, sh AS SHORT\n"
                 "DATA \"a\", 2\n"
                 "READ n: PRINT n",
                 " 0\n"));
}

/**
 * Tests VAL and the whole-number VAL functions, and more of READ, as fbc reads
 * text (output taken from fbc).
 */
/**
 * CHR as fbc: up to 32 codes, each cut to a byte, constant ones too (fbc
 * clamps those to 255, a bug not copied: the outputs here are fbc's for
 * the codes in variables). ASC is a ULONG, STRING's code is cut to a
 * byte, a CONST skipped by GOTO keeps its value, names may start with
 * "_". The outputs are fbc's.
 */
static void test_chr_codes(void) {
    CHECK(prints("DIM s AS STRING = CHR(256, 321, -1, 1E10)\n"
                 "PRINT LEN(s); ASC(s, 1); ASC(s, 4)",
                 " 400\n"));
    CHECK(prints("DIM n AS INTEGER = 300\n"
                 "DIM s AS STRING = CHR(n, -191, 65)\n"
                 "PRINT LEN(s); ASC(s, 1); ASC(s, 2); ASC(s, 3)",
                 " 3446565\n"));
    CHECK(prints("DIM n AS INTEGER = 256\n"
                 "DIM s AS STRING = CHR(n, 65.5, 66.5)\n"
                 "PRINT ASC(s, 1); ASC(s, 2); ASC(s, 3)",
                 "06666\n"));
    CHECK(prints("DIM s AS STRING = CHR(65.5, 66.5, 300.5)\n"
                 "PRINT LEFT(s, 2); ASC(s, 3)",
                 "BB44\n"));
    CHECK(prints("DIM s AS STRING = CHR(65, -0.4, 66)\n"
                 "PRINT LEN(s); ASC(s, 2); ASC(s, 3)",
                 " 3066\n"));
    CHECK(prints("DIM s AS STRING = CHR(65, 0, 66)\n"
                 "PRINT LEN(s); ASC(s, 2); ASC(s, 3)",
                 " 3066\n"));
    CHECK(prints("DIM s AS STRING = CHR(4294967361, -4294967231, 1D19)\n"
                 "PRINT LEN(s); ASC(s, 1); ASC(s, 2); ASC(s, 3)",
                 " 365650\n"));
    CHECK(prints("DIM n AS DOUBLE = 1E10\n"
                 "DIM s AS STRING = CHR(n, -n)\n"
                 "PRINT LEN(s); ASC(s, 1); ASC(s, 2)",
                 " 200\n"));
    CHECK(prints("CONST k = CHR(66, 300)\n"
                 "DATA CHR(67, 1000)\n"
                 "DIM s AS STRING\n"
                 "READ s\n"
                 "PRINT ASC(k, 2); ASC(s, 2)",
                 "44232\n"));
    CHECK(prints("DIM s AS STRING = CHR(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, "
                 "17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32)\n"
                 "PRINT LEN(s); ASC(s, 32)",
                 " 3232\n"));
    CHECK(prints("DIM s AS STRING = \"AB\"\n"
                 "PRINT ASC(\"A\"); ASC(s); ASC(s, 2); ASC(\"\"); -ASC(s); ASC(s) - 100",
                 "6565660-65-35\n"));
    CHECK(prints("DIM n AS INTEGER = -191\n"
                 "PRINT STRING(2, 300); STRING(2, -191); STRING(2, n); STRING(2, 65.5)",
                 ",,AAAABB\n"));
    CHECK(prints("GOTO a\n"
                 "CONST j = 2\n"
                 "CONST k = j * 4\n"
                 "CONST t = \"x\" + \"y\"\n"
                 "a:\n"
                 "PRINT j; k; t",
                 " 2 8xy\n"));
    CHECK(prints("DIM _x AS INTEGER = 4, __ AS INTEGER = 5, _0 AS INTEGER = 6\n"
                 "PRINT _x; __; _0",
                 " 4 5 6\n"));
    CHECK(prints("SUB _f()\n"
                 "    PRINT \"f\"\n"
                 "END SUB\n"
                 "_f()",
                 "f\n"));
}

/**
 * CINT and the other conversions, CAST and IIF, as fbc: rounding and
 * wrapping to the type, strings read as READ reads them, a record by its
 * CAST, a conversion to the same type the value itself, IIF working out
 * one value. The outputs are fbc's, but for its bugs not copied: CSIGN
 * and CAST(STRING, ...) of a string in quotes, a conversion of a call as
 * a statement (docs/freebasic-bugs.md).
 */
static void test_conversions(void) {
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CINT(2.5); CINT(3.5); CINT(-2.5); CINT(1E30)",
                 " 2 4-2-9223372036854775808\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CBYTE(200); CUBYTE(-1); CSHORT(40000); CUSHORT(-1)",
                 "-56255-2553665535\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CUINT(-1); CLNG(3000000000); CULNG(-1); CLNGINT(1E18); CULNGINT(-1)",
                 "18446744073709551615-12949672964294967295 100000000000000000018446744073709551"
                 "615\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CSNG(1 / 3); CDBL(1 / 3); CDBL(CSNG(0.1))",
                 " 0.3333333 0.3333333333333333 0.1000000014901161\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CSIGN(u - 6); CUNSG(-1); CUNSG(n - 8); CSIGN(d)",
                 "-11844674407370955161518446744073709551615 2.5\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CINT(d); CINT(n); CLNG(d * 3); CINT(s); CDBL(\"1.5\")",
                 " 2 7 8 12 1.5\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CINT<8>(200); CINT<16>(40000); CINT<32>(3000000000); CINT<64>(1E18); "
                 "CUINT<8>(-1); CUINT<32>(-1)",
                 "-56-25536-1294967296 10000000000000000002554294967295\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "CONST b = 16\n"
                 "PRINT CINT<b>(40000); CINT<8 + 8>(40000)",
                 "-25536-25536\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CAST(INTEGER, 2.5); CAST(BYTE, 300); CAST(DOUBLE, n) / 2; CAST(ULONG, "
                 "-1); CAST(SINGLE, 0.1); CAST(STRING, s)",
                 " 2 44 3.54294967295 0.112\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CBYTE(s); CUBYTE(\"-1\"); CINT(\"12abc\"); CINT(\"&HFF\"); CDBL(\"1d2\"); "
                 "CULNGINT(\"-1\")",
                 " 12255 12 255 10018446744073709551615\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CSIGN(\"300\"); CSIGN(\"-5\"); CUNSG(\"12\") + \"a\"; CSIGN(s) + \"b\"",
                 "300-512a12b\n"));
    CHECK(prints("CONST k = \"a\"\n"
                 "PRINT CAST(STRING, \"a\"); CAST(STRING, k); CSIGN(k) + \"c\"",
                 "aaac\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CINT(-0.5); CINT(0.5); CINT(1.5); CUBYTE(255.5); CBYTE(-128.5)",
                 " 0 0 20-128\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "DIM b AS BYTE = -1\n"
                 "PRINT CUNSG(b); CSIGN(CUBYTE(200)); CUNSG(CSHORT(-1))",
                 "255-5665535\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CULNGINT(1E19); CLNGINT(-1E19); CUINT(5000000000); CULNG(1E10)",
                 "10000000000000000000-922337203685477580850000000001410065408\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT CINT(d / 0); CLNG(SQR(-1)); CINT(CSNG(16777217))",
                 "-9223372036854775808-2147483648 16777216\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST() AS INTEGER\n"
                 "    DECLARE OPERATOR CAST() AS STRING\n"
                 "END TYPE\n"
                 "OPERATOR T.CAST() AS INTEGER\n"
                 "    RETURN x * 10\n"
                 "END OPERATOR\n"
                 "OPERATOR T.CAST() AS STRING\n"
                 "    RETURN \"s\" & x\n"
                 "END OPERATOR\n"
                 "DIM a AS T\n"
                 "a.x = 4\n"
                 "PRINT CINT(a); CAST(INTEGER, a); CAST(STRING, a); CAST(T, a).x",
                 " 40 40s4 4\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "TYPE Score AS INTEGER\n"
                 "PRINT CAST(Score, 2.5)",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "DIM a(CINT(2.5)) AS INTEGER = {1, 2, 3}\n"
                 "PRINT UBOUND(a)",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "SUB g(BYREF x AS INTEGER)\n"
                 "    x = 1\n"
                 "END SUB\n"
                 "g(CINT(n))\n"
                 "PRINT n; ",
                 " 1"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "SUB g(BYREF x AS LONGINT)\n"
                 "    x = 1\n"
                 "END SUB\n"
                 "g(CLNGINT(n))\n"
                 "PRINT n",
                 " 1\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "SUB g(BYREF x AS STRING)\n"
                 "    x = \"z\"\n"
                 "END SUB\n"
                 "g(CAST(STRING, s))\n"
                 "PRINT s",
                 "z\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "SUB g(BYREF x AS INTEGER)\n"
                 "    x = 1\n"
                 "END SUB\n"
                 "g(IIF(n, n, n))\n"
                 "PRINT n",
                 " 7\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "CONST k = CINT(2.5) + CDBL(1)\n"
                 "DATA CLNG(7.5), IIF(1, 2, 3), CAST(BYTE, 300)\n"
                 "READ n, d, u\n"
                 "PRINT k; n; d; u",
                 " 3 8 244\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT IIF(n > 5, \"big\", \"small\"); IIF(n < 5, 1, 2.5); IIF(0, 1, 2); IIF(0, "
                 "1, \"a\"); IIF(1, 1, \"a\")",
                 "big 2.5 2a 1\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT IIF(n, u, -1); IIF(n, d, n); LEN(IIF(n, \"ab\", \"c\")); IIF(n, \"a\", "
                 "\"b\") + \"c\"",
                 " 5 2.5 2ac\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "FUNCTION f(x AS INTEGER) AS INTEGER\n"
                 "    PRINT \"f\"; x;\n"
                 "    RETURN x\n"
                 "END FUNCTION\n"
                 "PRINT IIF(n, f(1), f(2))",
                 "f 1 1\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "TYPE T\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a AS T, b AS T\n"
                 "a.x = 1: b.x = 2\n"
                 "PRINT IIF(n, a, b).x; IIF(0, a, b).x",
                 " 1 2\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "DIM i AS INTEGER, j AS UINTEGER = 3\n"
                 "PRINT IIF(i, i, j) - 4",
                 "18446744073709551615\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "DIM i AS SINGLE = 0.1, j AS INTEGER\n"
                 "PRINT IIF(j, j, i); IIF(1 = 1, i, 2.0); IIF(1.5, 1, 2); IIF(0.0, 1, 2)",
                 " 0.1 0.1 1 2\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "PRINT -CUBYTE(200); NOT CUBYTE(1); CUBYTE(200) + CUBYTE(100); HEX(CBYTE(-1)); "
                 "HEX(CSHORT(-1))",
                 "-200-2 300FFFFFF\n"));
    CHECK(prints("DIM n AS INTEGER = 7, d AS DOUBLE = 2.5, s AS STRING = \"12\", u AS ULONG = 5\n"
                 "FOR i AS INTEGER = CINT(0.4) TO IIF(n, 2, 3)\n"
                 "    PRINT i;\n"
                 "NEXT",
                 " 0 1 2"));

    /* Assigned to, a conversion that converts nothing (or only the sign)
     * is its variable; a call's value alone is let go. */
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "CINT(n) = 5: CAST(INTEGER, n) += 1: CLNGINT(n) *= 2\n"
                 "PRINT n",
                 " 12\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "CUNSG(n) = -1: CSIGN(n) -= 1\n"
                 "PRINT n",
                 "-2\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "CINT(a(2)) = 7: CDBL(d) = 1.5: "
                 "CAST(STRING, s) = \"x\": CAST(STRING, s) &= \"y\"\n"
                 "PRINT a(2); d; s",
                 " 7 1.5xy\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "CINT<64>(n) = 4: CAST(INTEGER, CINT(n)) += 4\n"
                 "PRINT n",
                 " 8\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "IIF(1, n, d) = 5: IIF(0, n, d) += 1.5: IIF(1, s, \"a\") = \"q\"\n"
                 "PRINT n; d; s",
                 " 5 1.5q\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "TYPE T\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "CAST(T, r).x = 9\n"
                 "PRINT r.x",
                 " 9\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "l = 3\n"
                 "SWAP CINT(n), l\n"
                 "READ CLNGINT(a(1))\n"
                 "DATA 4\n"
                 "PRINT n; l; a(1)",
                 " 3 0 4\n"));
    CHECK(prints("DIM n AS INTEGER, d AS DOUBLE, s AS STRING, a(3) AS INTEGER, l AS LONGINT\n"
                 "FUNCTION f() AS INTEGER\n"
                 "    PRINT \"f\";\n"
                 "    RETURN 1\n"
                 "END FUNCTION\n"
                 "IIF(1, f(), 2): IIF(0, 2, f())\n"
                 "PRINT",
                 "ff\n"));
}

static void test_val_functions(void) {
    CHECK(prints("DIM s AS STRING\n"
                 "DATA \"a\", 2\n"
                 "READ s\n"
                 "PRINT s\n"
                 "GOTO x\n"
                 "CONST k = 5\n"
                 "x:\n"
                 "DATA k * 2\n"
                 "READ s\n"
                 "PRINT s",
                 "a\n"
                 "2\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "READ s\n"
                 "PRINT s\n"
                 "CONST k = \"ab\"\n"
                 "DATA k + \"c\"",
                 "abc\n"));
    CHECK(prints("DIM s AS STRING, n AS INTEGER\n"
                 "DATA 1, \"x\"\n"
                 "READ n, s, n, s\n"
                 "PRINT n; \"[\"; s; \"]\"\n"
                 "RESTORE\n"
                 "READ s\n"
                 "PRINT s",
                 " 0[]\n"
                 "1\n"));
    CHECK(prints("DIM d AS DOUBLE, g AS SINGLE\n"
                 "DATA 0.1, 1/3\n"
                 "READ g, d\n"
                 "PRINT g; d",
                 " 0.1 0.3333333333333333\n"));
    CHECK(prints("DIM d AS DOUBLE\n"
                 "DATA 1D2\n"
                 "READ d: PRINT d",
                 " 100\n"));
    CHECK(prints("PRINT VAL(\"-\"); VAL(\"-abc\"); VAL(\"-0\"); VAL(\".5\"); VAL(\"5.\"); VAL(\"1e\"); VAL(\"0x1p4\"); VAL(\" 0x1p4\"); VAL(\"1,5\"); VAL(\"infinity\"); VAL(\"-nan\")",
                 " 0-0-0 0.5 5 1 0 0 1 1.#INF-1.#IND\n"));
    CHECK(prints("PRINT VALINT(\"  12\"); VALINT(\"&HFFFFFFFF\"); VALUINT(\"&H0x10\"); VALUINT(\"-1\"); VALULNG(\"&HFFFFFFFFFFFFFFFF\"); VALLNG(\"-9223372036854775809\"); VALINT(\" &B101\"); VALINT(\"1e3\")",
                 " 12-116429496729518446744073709551615 9223372036854775807 5 1\n"));
    CHECK(prints("DIM u AS UINTEGER, l AS LONG\n"
                 "DATA -1, 2.9, \"4294967296\"\n"
                 "READ u, l, l\n"
                 "PRINT u; l",
                 "18446744073709551615-1\n"));
    CHECK(prints("CONST a = 5\n"
                 "CONST b = a + LEN(\"xy\")\n"
                 "CONST c = b * 2\n"
                 "PRINT c",
                 " 14\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "DATA CHR(65) + \"b\", STR(1.5) & \"!\", ASC(\"A\") + LEN(\"ab\")\n"
                 "READ s: PRINT s: READ s: PRINT s: READ s: PRINT s",
                 "Ab\n"
                 "1.5!\n"
                 "67\n"));
    CHECK(prints("PRINT VAL(\"-\"); \"|\"; VAL(\"-a\"); \"|\"; VAL(\"-x\"); \"|\"; VAL(\"-.\"); \"|\"; VAL(\"-e5\"); \"|\"; VAL(\"+abc\"); \"|\"; VAL(\"- 5\"); \"|\"; VAL(\"-  \"); \"|\"; VAL(\"-!\"); \"|\"; VAL(\"-0x\"); \"|\"; VAL(\"-inf\"); \"|\"; VAL(\"-infx\"); \"|\"; VAL(\"-in\"); \"|\"; VAL(\"-na\"); \"|\"; VAL(\"-nan(1)\"); \"|\"; VAL(\"nan(abc)x\"); \"|\"; VAL(\"-1d\"); \"|\"; VAL(\"-.e1\"); \"|\"; VAL(\".\"); \"|\"; VAL(\"-0\"); \"|\"; VAL(\"0x\"); \"|\"; VAL(\"-0x1\"); \"|\"; VAL(\"-0xg\"); \"|\"; VAL(\"1e+\"); \"|\"; VAL(\"  -a\")",
                 " 0|-0|-0|-0|-0| 0|-0|-0|-0|-0|-1.#INF|-1.#INF|-0|-0|-1.#SNAN| 1.#SNAN|-1|-0| 0|-0| 0|-1|-0| 1|-0\n"));
}

/**
 * Tests the screen, keyboard and memory statements and functions.
 */
static void test_machine(void) {
    reset();
    machine_add_line("42, HELLO");
    machine_add_line("A, B");
    execute("DIM n AS DOUBLE, s AS STRING\nINPUT \"NUMBER\"; n, s\nPRINT n * 2; s\n"
            "LINE INPUT \"NAME: \", s\nPRINT s",
            false);
    CHECK(strcmp(machine_output(), "NUMBER? 42, HELLO\n 84HELLO\nNAME: A, B\nA, B\n") == 0);

    reset();
    machine_add_key('A');
    machine_add_key(KEY_UP);
    machine_add_key(KEY_CLEAR);
    machine_add_key(KEY_CTRL('S'));
    machine_add_key(KEY_PAGE_DOWN);
    execute("PRINT INKEY; ASC(INKEY, 2); ASC(INKEY); ASC(INKEY); ASC(INKEY, 2); INKEY; \"|\"",
            false);
    CHECK(strcmp(machine_output(), "A72271981|\n") == 0);

    CHECK(prints("COLOR 14, 1: COLOR , &H123456: SixtyFour.Border 2: CLS: LOCATE 3, 5\n"
                 "PRINT CSRLIN",
                 "<FFFF55/0000AA><FFFF55/123456><B00AA00><CLS> 3\n"));
    CHECK(prints("POKE &H1000, 65: SixtyFour.Poke32(&H1004, &H12345678)\n"
                 "PRINT PEEK(&H1000); HEX(SixtyFour.Peek32(&H1004)); PEEK(&H1004)",
                 "6512345678120\n"));
    CHECK(strcmp(prompt_line("BORDER 3: POKE32 &H1004, 9: PRINT PEEK32(&H1004)"),
                 "<B00AAAA>9\n") == 0);
    CHECK(prints("SLEEP 100: PRINT TIMER > 0", "-1\n"));
    CHECK(stops("POKE 0, 1", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("POKE &H1000, 256", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(prints("LOCATE 100, 1: PRINT ERR", " 0\n"));

    /* STOP stops a program, even a loop that runs no statements. */
    reset();
    machine_add_key(KEY_STOP);
    CHECK(!execute("PRINT 1\nDO\nLOOP", false) && errors.code == BASIC_ERR_BREAK && errors.line == 2);

    /* And STOP while INPUT or LINE INPUT waits for a line. */
    reset();
    machine_add_line(NULL);
    CHECK(!execute("DIM s AS STRING\nLINE INPUT s", false) && errors.code == BASIC_ERR_BREAK
          && errors.line == 2);
    reset();
    machine_add_line("5");
    machine_add_line(NULL);
    CHECK(!execute("DIM n AS DOUBLE\nINPUT n\nINPUT n", false) && errors.code == BASIC_ERR_BREAK
          && errors.line == 3);
}

/**
 * Tests lines at READY.: variables kept from line to line, a line with an
 * error declaring nothing, CLR.
 */
static void test_prompt(void) {
    reset();
    CHECK(strcmp(prompt_line("VAR a = 5"), "") == 0);
    CHECK(strcmp(prompt_line("PRINT a * 2"), " 10\n") == 0);
    CHECK(strcmp(prompt_line("VAR a = 7: PRINT a"), " 7\n") == 0);
    CHECK(strcmp(prompt_line("VAR s = \"X\": PRINT 1 \\ LEN(\"\")"), "") == 0);
    CHECK(errors.code == BASIC_ERR_DIVISION_BY_ZERO);
    CHECK(strcmp(prompt_line("PRINT s; a"), "X 7\n") == 0);
    CHECK(strcmp(prompt_line("VAR t = 1: PRINT nope"), "") == 0);
    CHECK(errors.code == BASIC_ERR_VARIABLE_NOT_DECLARED);
    CHECK(strcmp(prompt_line("FOR i AS INTEGER = 1 TO 3: PRINT i;: NEXT"), " 1 2 3") == 0);
    CHECK(strcmp(prompt_line("CLR: PRINT \"NOT HERE\""), "") == 0);
    prompt_line("PRINT a");
    CHECK(errors.code == BASIC_ERR_VARIABLE_NOT_DECLARED);
    CHECK(strcmp(prompt_line("DIM i AS INTEGER = 1: DIM BYREF r AS INTEGER = i"), "") == 0);
    CHECK(strcmp(prompt_line("r = 5: PRINT i"), " 5\n") == 0);
    CHECK(strcmp(prompt_line("DIM BYREF r AS INTEGER = i: PRINT r"), " 5\n") == 0);
    prompt_line("DIM r AS INTEGER");
    CHECK(errors.code == BASIC_ERR_DUPLICATED_DEFINITION);
    interp_clear(&interp);
    CHECK(heap_empty());
}

/**
 * Tests reading files: OPEN, LINE INPUT #, INPUT #, EOF, LOF, FREEFILE,
 * CLOSE, and their errors.
 */
static void test_files(void) {
    CHECK(prints("DIM t AS STRING\nOPEN \"README.TXT\" FOR INPUT AS #1\nDO UNTIL EOF(1)\n"
                 "    LINE INPUT #1, t\n    PRINT \"[\"; t; \"]\"\nLOOP\nPRINT LOF(1)\nCLOSE #1",
                 "[HELLO]\n[WORLD]\n 12\n"));
    CHECK(machine_open_handles() == 0);
    CHECK(prints("DIM n AS STRING, s AS DOUBLE\nOPEN \"scores.txt\" FOR INPUT AS #2\n"
                 "DO UNTIL EOF(2)\n    INPUT #2, n, s\n    PRINT n; \"=\"; s\nLOOP\nCLOSE",
                 "ANN= 12\nBOB, JR= 7\nCY= 3\n"));
    CHECK(machine_open_handles() == 0);
    CHECK(prints("PRINT FREEFILE: OPEN \"README.TXT\" FOR INPUT AS #1: PRINT FREEFILE: CLOSE 1",
                 " 1\n 2\n"));

    /* A number that is not open is an error, as in fbc; those before it are closed. */
    CHECK(stops("OPEN \"README.TXT\" FOR INPUT AS #1\nCLOSE 1, 5", BASIC_ERR_ILLEGAL_FUNCTION_CALL,
                2));
    CHECK(machine_open_handles() == 0);

    CHECK(stops("OPEN \"NONE.TXT\" FOR INPUT AS #1", BASIC_ERR_FILE_NOT_FOUND, 1));
    CHECK(stops("OPEN \"GAMES\" FOR INPUT AS #1", BASIC_ERR_FILE_TYPE_MISMATCH, 1));
    CHECK(stops("OPEN \"README.TXT\" FOR INPUT AS #0", BASIC_ERR_BAD_FILE_NUMBER, 1));
    CHECK(stops("PRINT EOF(3)", BASIC_ERR_BAD_FILE_NUMBER, 1));
    CHECK(prints("OPEN \"README.TXT\" FOR INPUT AS #1\nPRINT #1, 5\nPRINT ERR", " 3\n"));
    CHECK(stops("OPEN \"README.TXT\" FOR INPUT AS #1\nOPEN \"SCORES.TXT\" FOR INPUT AS #1",
                BASIC_ERR_FILE_ALREADY_OPEN, 2));
    CHECK(stops("DIM t AS STRING\nOPEN \"README.TXT\" FOR INPUT AS #1\nLINE INPUT #1, t\n"
                "LINE INPUT #1, t\nLINE INPUT #1, t",
                BASIC_ERR_END_OF_FILE, 5));
}

/**
 * Whether a program stops with an error on a file made read-only first.
 *
 * @param src   the program
 * @param code  the error expected
 * @return      true if it does
 */
static bool stops_read_only(const char *src, basic_error_code_t code) {
    reset();
    drive_set_read_only("README.TXT");
    bool ran = execute(src, false);
    interp_clear(&interp);
    return !ran && errors.code == code && heap_empty();
}

/**
 * Tests writing files: OPEN FOR OUTPUT and FOR APPEND, PRINT # and WRITE #,
 * reading back what was written, and the errors.
 */
static void test_writing(void) {
    /* PRINT # writes what PRINT shows, zones and all. */
    CHECK(prints("OPEN \"OUT.TXT\" FOR OUTPUT AS #1\nPRINT #1, \"A\"; 1, -2\n"
                 "PRINT #1, \"B\";\nPRINT #1, \"C\"\nPRINT LOF(1); EOF(1)\nCLOSE #1",
                 " 20-1\n"));
    CHECK(drive_file("OUT.TXT") && strcmp(drive_file("OUT.TXT"), "A 1           -2\nBC\n") == 0);
    CHECK(machine_open_handles() == 0);

    /* WRITE # writes what INPUT # reads back. */
    CHECK(prints("DIM n AS STRING, s AS DOUBLE\nOPEN \"W.TXT\" FOR OUTPUT AS #1\n"
                 "WRITE #1, \"BOB, JR\", 120, -0.5\nWRITE #1,\nCLOSE\n"
                 "OPEN \"W.TXT\" FOR INPUT AS #1\nINPUT #1, n, s\nPRINT n; s\nCLOSE",
                 "BOB, JR 120\n"));
    CHECK(strcmp(drive_file("W.TXT"), "\"BOB, JR\",120,-0.5\n\n") == 0);
    CHECK(prints("WRITE 1, \"A\": WRITE", "1,\"A\"\n\n"));

    /* APPEND adds to the end; OUTPUT empties first; both make a new file. */
    CHECK(prints("OPEN \"README.TXT\" FOR APPEND AS #3\nPRINT LOF(3)\nPRINT #3, \"MORE\"\nCLOSE",
                 " 12\n"));
    CHECK(strcmp(drive_file("README.TXT"), "HELLO\nWORLD\nMORE\n") == 0);
    CHECK(prints("OPEN \"README.TXT\" FOR OUTPUT AS #1: CLOSE", ""));
    CHECK(strcmp(drive_file("README.TXT"), "") == 0);
    CHECK(prints("OPEN \"GAMES/NEW.TXT\" FOR APPEND AS #1: PRINT #1, 7", ""));
    CHECK(strcmp(drive_file("GAMES/NEW.TXT"), " 7\n") == 0);

    /* An error that stops the program still writes out what was printed. */
    CHECK(stops("OPEN \"E.TXT\" FOR OUTPUT AS #1\nPRINT #1, \"KEPT\"\nKILL \"NONE.TXT\"",
                BASIC_ERR_FILE_NOT_FOUND, 3));
    CHECK(strcmp(drive_file("E.TXT"), "KEPT\n") == 0);

    /* What must fail. */
    CHECK(stops("DIM t AS STRING\nOPEN \"OUT.TXT\" FOR OUTPUT AS #1\nLINE INPUT #1, t",
                BASIC_ERR_BAD_FILE_MODE, 3));
    CHECK(stops("OPEN \"A.TXT\" FOR OUTPUT AS #1\nOPEN \"A.TXT\" FOR APPEND AS #2",
                BASIC_ERR_FILE_ALREADY_OPEN, 2));
    CHECK(stops("OPEN \"README.TXT\" FOR INPUT AS #1\nOPEN \"README.TXT\" FOR OUTPUT AS #2",
                BASIC_ERR_FILE_ALREADY_OPEN, 2));
    CHECK(stops("OPEN \"GAMES\" FOR OUTPUT AS #1", BASIC_ERR_FILE_TYPE_MISMATCH, 1));
    CHECK(stops("OPEN \"LONG NAME.TXT\" FOR OUTPUT AS #1", BASIC_ERR_BAD_FILE_NAME, 1));
    CHECK(stops("OPEN \"NOPE/X.TXT\" FOR OUTPUT AS #1", BASIC_ERR_FILE_NOT_FOUND, 1));
    CHECK(stops("OPEN \"BIG.TXT\" FOR OUTPUT AS #1\nFOR i AS INTEGER = 1 TO 2000\n"
                "PRINT #1, \"0123456789\"\nNEXT",
                BASIC_ERR_DISK_FULL, 3));
    CHECK(stops_read_only("OPEN \"README.TXT\" FOR OUTPUT AS #1", BASIC_ERR_FILE_IS_READ_ONLY));
}

/* Prints a text file, line by line (there is no TYPE command): a program
 * that does it has DIM t AS STRING first. */
#define SHOW_FILE(path)                                                         \
    "OPEN \"" path "\" FOR INPUT AS #1\nDO UNTIL EOF(1)\nLINE INPUT #1, t\nPRINT t\n" \
    "LOOP\nCLOSE #1\n"

/**
 * Tests KILL, NAME, MKDIR, RMDIR and FILECOPY as statements, their errors,
 * and their function forms with ERR.
 */
static void test_manage(void) {
    /* The statements; FILECOPY and FILEEXISTS once file.bi is included. */
    CHECK(prints("#include \"file.bi\"\nDIM t AS STRING\nMKDIR \"NEW\"\n"
                 "FILECOPY \"README.TXT\", \"NEW/COPY.TXT\"\n"
                 "NAME \"NEW/COPY.TXT\", \"NEW/C.TXT\"\n" SHOW_FILE("NEW/C.TXT")
                 "KILL \"NEW/C.TXT\"\nRMDIR \"NEW\"\nPRINT FILEEXISTS(\"NEW\")",
                 "HELLO\nWORLD\n 0\n"));
    CHECK(!drive_has("NEW"));
    CHECK(prints("DIM t AS STRING\nNAME \"GAMES\", \"PLAY\"\n" SHOW_FILE("PLAY/MAZE.BAS"),
                 "DIM a(3) AS DOUBLE\nPRINT \"MAZE\"\na(5) = 1\n"));

    /* At READY. they take bare paths. */
    reset();
    CHECK(strcmp(prompt_line("FILECOPY README.TXT, SCORES.TXT: MKDIR NEW"), "") == 0);
    CHECK(strcmp(prompt_line("NAME NEW, OLD: RMDIR OLD: PRINT FILEEXISTS(\"SCORES.TXT\")"),
                 "-1\n") == 0);
    CHECK(strcmp(prompt_line("KILL SCORES.TXT: PRINT FILEEXISTS(\"SCORES.TXT\")"), " 0\n") == 0);
    CHECK(!drive_has("OLD"));

    /* The statements stop the program when they fail. */
    CHECK(stops("KILL \"NONE.TXT\"", BASIC_ERR_FILE_NOT_FOUND, 1));
    CHECK(stops("KILL \"GAMES\"", BASIC_ERR_FILE_TYPE_MISMATCH, 1));
    CHECK(stops("RMDIR \"GAMES\"", BASIC_ERR_DIRECTORY_NOT_EMPTY, 1));
    CHECK(stops("RMDIR \"README.TXT\"", BASIC_ERR_FILE_TYPE_MISMATCH, 1));
    CHECK(stops("CHDIR \"GAMES\"\nRMDIR \"/GAMES\"", BASIC_ERR_DIRECTORY_IN_USE, 2));
    CHECK(stops("CHDIR \"GAMES\"\nNAME \"/GAMES\", \"/G2\"", BASIC_ERR_DIRECTORY_IN_USE, 2));
    CHECK(stops("MKDIR \"GAMES\"", BASIC_ERR_FILE_ALREADY_EXISTS, 1));
    CHECK(stops("MKDIR \"TOOLONGNAME\"", BASIC_ERR_BAD_FILE_NAME, 1));
    CHECK(stops("NAME \"README.TXT\", \"SCORES.TXT\"", BASIC_ERR_FILE_ALREADY_EXISTS, 1));
    CHECK(stops("OPEN \"README.TXT\" FOR INPUT AS #1\nKILL \"README.TXT\"",
                BASIC_ERR_FILE_ALREADY_OPEN, 2));
    CHECK(strcmp(prompt_line("FILECOPY NONE.TXT, X.TXT"), "") == 0
          && errors.code == BASIC_ERR_FILE_NOT_FOUND);

    /* file.bi's FILECOPY is a function, as in FreeBASIC: every failure is
     * 1, and its statement goes on. */
    CHECK(prints("#include \"file.bi\"\nFILECOPY \"NONE.TXT\", \"X.TXT\"\nDIM e AS INTEGER = ERR\n"
                 "PRINT e; FILECOPY(\"README.TXT\", \"NOWHERE/X.TXT\")",
                 " 1 1\n"));
    CHECK(stops_read_only("KILL \"README.TXT\"", BASIC_ERR_FILE_IS_READ_ONLY));

    /* The functions give the error's number and set ERR instead; PRINT, as
     * every write does in FreeBASIC, sets ERR to 0. */
    CHECK(prints("DIM k AS INTEGER = KILL(\"NONE.TXT\")\nDIM e AS INTEGER = ERR\n"
                 "DIM m AS INTEGER = MKDIR(\"D\")\nPRINT k; e; m; ERR",
                 " 2 2 0 0\n"));
    CHECK(prints("PRINT ERR; KILL(\"NONE.TXT\"); ERR", " 0 2 0\n"));
    CHECK(prints("DIM r AS INTEGER = RMDIR(\"GAMES\")\n"
                 "DIM n AS INTEGER = NAME(\"README.TXT\", \"SCORES.TXT\")\nDIM e AS INTEGER = ERR\n"
                 "PRINT r; n; e",
                 " 1016 1013 1013\n"));
    CHECK(prints("#include \"file.bi\"\nDIM t AS STRING\n"
                 "IF FILECOPY(\"README.TXT\", \"R2.TXT\") = 0 THEN\n"
                 SHOW_FILE("R2.TXT") "END IF",
                 "HELLO\nWORLD\n"));
}

/**
 * Tests DATE and TIME from the clock, LOCATE as a function, and file.bi's
 * FILELEN, FILEDATETIME, FILEATTR, FILEFLUSH and FILESETEOF. The outputs
 * come from fbc, apart from the clock and the drive's own dates (the test
 * machine's clock says 5 December 2026; the drive's files changed at
 * 13:45:30 that day).
 */
static void test_clock_and_file_bi(void) {
    /* DATE is "mm-dd-yyyy", TIME "hh:mm:ss". */
    CHECK(prints("PRINT DATE; LEN(DATE)", "12-05-2026 10\n"));
    CHECK(prints("DIM d AS STRING = DATE$\nPRINT MID(d, 3, 1); MID(d, 6, 1)", "--\n"));
    CHECK(stops("DIM date AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("PRINT DATE(1)", BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));

    /* LOCATE gives where the cursor went: column + row * 256, + &H10000 if
     * the cursor showed before; in graphics modes + &H101, no cursor. */
    CHECK(prints("DIM a AS LONG = LOCATE(3, 4)\nPRINT a", " 66308\n"));
    CHECK(prints("DIM a AS LONG = LOCATE(, 7)\nPRINT a", " 65799\n"));
    CHECK(prints("DIM a AS LONG = LOCATE(1, 1, 0)\nDIM b AS LONG = LOCATE(2, 2, 1)\n"
                 "DIM c AS LONG = LOCATE()\nPRINT a; b; c",
                 " 65793 514 66050\n"));
    CHECK(prints("LOCATE 5, 6\nDIM a AS LONG = LOCATE(99, 99, 0)\nDIM b AS LONG = LOCATE()\n"
                 "LOCATE 1, 1\nPRINT a; b",
                 " 66822 1286\n"));
    CHECK(prints("SCREENRES 64, 64\nDIM a AS LONG = LOCATE(3, 4)\nDIM b AS LONG = LOCATE(,, 0)\n"
                 "SCREEN 0\nPRINT a; b",
                 "<GFX 64x64x8><MODE 1><00000F/000000><MODE 0><FFFFFF/000000> 772 772\n"));
    CHECK(stops("PRINT LOCATE(1, 2, 3, 4, 5, 6)", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));

    /* FILELEN and FILEDATETIME; a file that is not there is 0. */
    CHECK(prints("#include \"file.bi\"\nPRINT FILELEN(\"README.TXT\"); FILELEN(\"NONE.TXT\")",
                 " 12 0\n"));
    CHECK(prints("#include \"file.bi\"\nFILELEN \"NONE.TXT\"\nPRINT ERR", " 1\n"));
    CHECK(prints("#include \"file.bi\"\nDIM d AS DOUBLE = FILEDATETIME(\"README.TXT\")\n"
                 "PRINT INT(d); INT((d - INT(d)) * 86400 + 0.5); FILEDATETIME(\"NONE.TXT\")",
                 " 46361 49530 0\n"));

    /* FILEATTR: the mode, the handle, the encoding; ERR for a question
     * or a number it has no answer for. */
    CHECK(prints("#include \"file.bi\"\nOPEN \"T.TXT\" FOR OUTPUT AS #1\n"
                 "OPEN \"README.TXT\" FOR INPUT AS #2\nOPEN \"U.TXT\" FOR APPEND AS #3\n"
                 "PRINT FILEATTR(1); FILEATTR(2, 1); FILEATTR(3, ); FILEATTR(4); FILEATTR(4, 2); "
                 "FILEATTR(1, 3)",
                 " 2 1 8 32 0 0\n"));
    CHECK(prints("#include \"file.bi\"\nFILEATTR 1, 9\nDIM e AS INTEGER = ERR\nFILEATTR 300\n"
                 "DIM f AS INTEGER = ERR\nPRINT e; f",
                 " 1 1\n"));

    /* FILEFLUSH writes out what waits; a file open for reading is ERR 1. */
    CHECK(prints("#include \"file.bi\"\nOPEN \"T.TXT\" FOR OUTPUT AS #1\nPRINT #1, \"abc\"\n"
                 "PRINT FILEFLUSH(1); FILELEN(\"T.TXT\"); FILESETEOF(1); FILEFLUSH(); "
                 "FILEFLUSH(, 0)",
                 " 0 4 0 0 0\n"));
    CHECK(prints("#include \"file.bi\"\nOPEN \"README.TXT\" FOR INPUT AS #1\n"
                 "DIM a AS LONG = FILESETEOF(1)\nDIM e AS INTEGER = ERR\nPRINT a; e; FILEFLUSH(2)",
                 " 1 1 1\n"));

    /* They are names like any other without file.bi, and as fbc declares
     * them with it. */
    CHECK(prints("DIM filelen AS INTEGER = 4\nPRINT filelen", " 4\n"));
    CHECK(stops("#include \"file.bi\"\nDIM fileattr AS INTEGER", BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#include \"file.bi\"\nSUB filelen\nEND SUB", BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(stops("#include \"file.bi\"\nPRINT FILEATTR()", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
    CHECK(stops("#include \"file.bi\"\nPRINT FILEATTR(, 1)", BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
}

/**
 * Tests references, as in fbc: DIM BYREF, STATIC BYREF and VAR BYREF, in
 * their forms; what they may refer to and of which types; and that
 * changing one changes what it refers to.
 */
static void test_references(void) {
    CHECK(prints("DIM i AS INTEGER = 12\n"
                 "DIM BYREF AS INTEGER ri = i\n"
                 "ri = 78\n"
                 "PRINT i; ri\n"
                 "i = 5\n"
                 "PRINT ri",
                 " 78 78\n"
                 " 5\n"));
    CHECK(prints("DIM i AS INTEGER = 12\n"
                 "DIM BYREF ri AS INTEGER = i\n"
                 "ri += 1\n"
                 "PRINT i",
                 " 13\n"));
    CHECK(prints("DIM i AS INTEGER = 12\n"
                 "VAR BYREF ri = i\n"
                 "ri = 3\n"
                 "PRINT i",
                 " 3\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF ri AS INTEGER",
                BASIC_ERR_REFERENCE_NOT_INITIALIZED, 2));
    CHECK(stops("DIM BYREF ri AS INTEGER = 5\n"
                "PRINT ri",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(stops("DIM i AS INTEGER = 1\n"
                "DIM BYREF ri AS INTEGER = i + 1\n"
                "PRINT ri",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF ri AS LONG = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF ri AS DOUBLE = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF ri AS STRING = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(prints("DIM t AS STRING = \"ab\"\n"
                 "DIM BYREF s AS STRING = t\n"
                 "s &= \"x\"\n"
                 "PRINT t",
                 "abx\n"));
    CHECK(prints("DIM a(3) AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = a(2)\n"
                 "a(2) = 5\n"
                 "PRINT r\n"
                 "r = 7\n"
                 "PRINT a(2)",
                 " 5\n"
                 " 7\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM BYREF r AS INTEGER = v.x\n"
                 "r = 4\n"
                 "PRINT v.x",
                 " 4\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM BYREF r AS u = v\n"
                 "r.x = 3\n"
                 "PRINT v.x",
                 " 3\n"));
    CHECK(prints("TYPE b EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL SUB hi()\n"
                 "END TYPE\n"
                 "SUB b.hi()\n"
                 "  PRINT \"b\"\n"
                 "END SUB\n"
                 "TYPE d EXTENDS b\n"
                 "  DECLARE SUB hi() OVERRIDE\n"
                 "END TYPE\n"
                 "SUB d.hi()\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "DIM x AS d\n"
                 "DIM BYREF r AS b = x\n"
                 "r.hi",
                 "d\n"));
    CHECK(stops("TYPE b\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE d EXTENDS b\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS b\n"
                "DIM BYREF r AS d = x",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r(2) AS INTEGER = i",
                BASIC_ERR_ARRAY_OF_REFERENCES, 2));
    CHECK(prints("DIM SHARED i AS INTEGER = 1\n"
                 "DIM SHARED BYREF r AS INTEGER = i\n"
                 "SUB p()\n"
                 "  r = 9\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT i",
                 " 9\n"));
    CHECK(stops("DIM i AS INTEGER = 1\n"
                "DIM SHARED BYREF r AS INTEGER = i\n"
                "SUB p()\n"
                "  r = 9\n"
                "END SUB\n"
                "p\n"
                "PRINT i",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM SHARED i AS INTEGER = 1\n"
                 "SUB p()\n"
                 "  STATIC BYREF r AS INTEGER = i\n"
                 "  r += 1\n"
                 "END SUB\n"
                 "p\n"
                 "p\n"
                 "PRINT i",
                 " 3\n"));
    CHECK(stops("SUB p()\n"
                "  DIM j AS INTEGER\n"
                "  STATIC BYREF r AS INTEGER = j\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(prints("SUB p(BYREF x AS INTEGER)\n"
                 "  DIM BYREF r AS INTEGER = x\n"
                 "  r = 5\n"
                 "END SUB\n"
                 "DIM n AS INTEGER\n"
                 "p n\n"
                 "PRINT n",
                 " 5\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS CONST INTEGER = i\n"
                "r = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("DIM i AS CONST INTEGER = 1\n"
                "DIM BYREF r AS INTEGER = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(prints("DIM i AS CONST INTEGER = 1\n"
                 "DIM BYREF r AS CONST INTEGER = i\n"
                 "PRINT r",
                 " 1\n"));
    CHECK(stops("DIM i AS CONST INTEGER = 1\n"
                "VAR BYREF r = i\n"
                "r = 3",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "DIM BYREF r2 AS INTEGER = r\n"
                 "r2 = 9\n"
                 "PRINT i",
                 " 9\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM j AS INTEGER\n"
                 "DIM BYREF AS INTEGER a = i, b = j\n"
                 "a = 1\n"
                 "b = 2\n"
                 "PRINT i; j",
                 " 1 2\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF a AS INTEGER = i, b AS INTEGER = 2\n"
                 "a = 1\n"
                 "b = 3\n"
                 "PRINT i; b",
                 " 1 3\n"));
    CHECK(stops("VAR BYREF r = 5\n"
                "PRINT r",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  RETURN 3\n"
                "END FUNCTION\n"
                "DIM BYREF r AS INTEGER = f()\n"
                "PRINT r",
                BASIC_ERR_INVALID_DATA_TYPES, 4));
    CHECK(prints("DIM i AS INTEGER = 1\n"
                 "DIM j AS INTEGER = 2\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "SWAP r, j\n"
                 "PRINT i; j",
                 " 2 1\n"));
    CHECK(prints("SUB p(BYREF x AS INTEGER)\n"
                 "  x = 8\n"
                 "END SUB\n"
                 "DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "p r\n"
                 "PRINT i",
                 " 8\n"));
    CHECK(stops("TYPE t\n"
                "  BYREF x AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(stops("TYPE t\n"
                "  DIM BYREF x AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(prints("DIM a(3) AS INTEGER\n"
                 "FOR k AS INTEGER = 1 TO 3\n"
                 "  DIM BYREF r AS INTEGER = a(k)\n"
                 "  r = k * 10\n"
                 "NEXT\n"
                 "PRINT a(1); a(2); a(3)",
                 " 10 20 30\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF i AS INTEGER = i",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("DIM zs AS ZSTRING * 8 = \"hey\"\n"
                 "DIM BYREF z AS ZSTRING = zs\n"
                 "z = \"yo\"\n"
                 "PRINT zs",
                 "yo\n"));
    CHECK(stops("DIM fs AS STRING * 4 = \"ab\"\n"
                "DIM BYREF z AS STRING = fs",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM fs AS STRING * 4 = \"ab\"\n"
                "DIM BYREF z AS STRING * 4 = fs\n"
                "z = \"xyz\"\n"
                "PRINT fs; \"|\"",
                BASIC_ERR_BYREF_FIXED_STRING, 2));
    CHECK(stops("CONST k = 5\n"
                "DIM BYREF r AS INTEGER = k",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r = i",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(prints("DIM i AS INTEGER\n"
                 "VAR BYREF r = i, BYREF s = i\n"
                 "r = 1\n"
                 "PRINT s",
                 " 1\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "VAR r = i, BYREF s = i\n"
                 "s = 1\n"
                 "PRINT i; r",
                 " 1 0\n"));
    CHECK(stops("REDIM BYREF r(2) AS INTEGER",
                BASIC_ERR_ARRAY_OF_REFERENCES, 1));
    CHECK(prints("TYPE t\n"
                 "  s AS STRING\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR t()\n"
                 "  PRINT \"bye \"; s\n"
                 "END DESTRUCTOR\n"
                 "SCOPE\n"
                 "  DIM v AS t\n"
                 "  v.s = \"a\"\n"
                 "  SCOPE\n"
                 "    DIM BYREF r AS t = v\n"
                 "    r.s = \"b\"\n"
                 "  END SCOPE\n"
                 "  PRINT \"out\"\n"
                 "END SCOPE",
                 "out\n"
                 "bye b\n"));
    CHECK(stops("DIM a(2) AS INTEGER\n"
                "DIM BYREF r AS INTEGER = a",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(stops("DIM a(2) AS INTEGER\n"
                "DIM BYREF r AS INTEGER = a()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("SUB p()\n"
                "END SUB\n"
                "DIM BYREF r AS INTEGER = p",
                BASIC_ERR_SYNTAX, 3));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = (i)\n"
                 "r = 4\n"
                 "PRINT i",
                 " 4\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM BYREF r AS u = v\n"
                 "WITH r\n"
                 "  .x = 6\n"
                 "END WITH\n"
                 "PRINT v.x",
                 " 6\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "FOR r = 1 TO 3\n"
                "NEXT\n"
                "PRINT i",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 3));
    CHECK(prints("DIM s AS STRING = \"hello\"\n"
                 "DIM BYREF r AS STRING = s\n"
                 "MID(r, 1) = \"J\"\n"
                 "PRINT s",
                 "Jello\n"));
    CHECK(stops("DIM BYREF AS INTEGER r",
                BASIC_ERR_REFERENCE_NOT_INITIALIZED, 1));
    CHECK(stops("DIM SHARED BYREF AS INTEGER r = 1",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(prints("DIM i AS LONGINT\n"
                 "DIM BYREF r AS INTEGER = i",
                 ""));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS ANY = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "SUB p()\n"
                "  DIM BYREF r AS INTEGER = i\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(stops("DIM i AS BOOLEAN\n"
                "DIM BYREF r AS INTEGER = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
}

/**
 * Tests more of references, as in fbc: what a reference refers to
 * written in other ways, SHARED and STATIC ones, ZSTRING and record
 * ones, the BYREF number types; and the fbc bugs not copied (see
 * docs/freebasic-bugs.md): a starting value that names what it
 * declares, text that does not fit what a reference refers to.
 */
static void test_references_more(void) {
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = -i",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("DIM BYREF r AS STRING = \"abc\"",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER =",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = i, s AS INTEGER",
                 ""));
    CHECK(prints("DIM i AS INTEGER = 4\n"
                 "DIM BYREF r AS INTEGER = ((i))\n"
                 "PRINT r",
                 " 4\n"));
    CHECK(stops("DIM i AS INTEGER = 4\n"
                "DIM BYREF r AS INTEGER = i.x",
                BASIC_ERR_NOT_A_TYPE, 2));
    CHECK(stops("DIM i AS INTEGER = 1\n"
                "DIM BYREF r AS INTEGER = i * 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM i AS INTEGER = 1\n"
                "DIM BYREF r AS INTEGER = i = 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("VAR BYREF i = i",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("DIM SHARED a(3) AS INTEGER\n"
                 "DIM SHARED BYREF r AS INTEGER = a(2)\n"
                 "a(2) = 6\n"
                 "PRINT r",
                 " 6\n"));
    CHECK(stops("DIM SHARED a(3) AS INTEGER\n"
                "DIM SHARED n AS INTEGER = 1\n"
                "DIM SHARED BYREF r AS INTEGER = a(n)",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(stops("DIM SHARED a() AS INTEGER\n"
                "REDIM a(3)\n"
                "DIM SHARED BYREF r AS INTEGER = a(2)",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM SHARED v AS u\n"
                "DIM SHARED BYREF r AS INTEGER = v.x\n"
                "v.x = 2\n"
                "PRINT r",
                BASIC_ERR_EXPECTED_CONSTANT, 5));
    CHECK(prints("DIM SHARED s AS STRING\n"
                 "DIM SHARED BYREF r AS STRING = s\n"
                 "s = \"q\"\n"
                 "PRINT r",
                 "q\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "STATIC BYREF r AS INTEGER = i",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("SUB p()\n"
                 "  STATIC j AS INTEGER = 1\n"
                 "  STATIC BYREF r AS INTEGER = j\n"
                 "  r += 1\n"
                 "  PRINT j\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 2\n"
                 " 3\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "SUB p(BYREF x AS INTEGER)\n"
                "  STATIC BYREF r AS INTEGER = x\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "DIM BYREF z AS ZSTRING = s",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM zs AS ZSTRING * 8 = \"hey\"\n"
                "DIM BYREF z AS STRING = zs",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("DIM zs AS ZSTRING * 8 = \"hey\"\n"
                "DIM BYREF z AS ZSTRING * 8 = zs",
                BASIC_ERR_BYREF_FIXED_STRING, 2));
    CHECK(prints("DIM zs AS ZSTRING * 8 = \"hey\"\n"
                 "DIM BYREF z AS ZSTRING = zs\n"
                 "PRINT LEN(z); z",
                 " 3hey\n"));
    CHECK(prints("DIM i AS UINTEGER\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "r = -1\n"
                 "PRINT i",
                 "18446744073709551615\n"));
    CHECK(stops("DIM i AS LONG\n"
                "DIM BYREF r AS INTEGER = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(prints("DIM i AS ULONG = 5\n"
                 "DIM BYREF r AS LONG = i\n"
                 "PRINT r",
                 " 5\n"));
    CHECK(stops("DIM i AS SINGLE\n"
                "DIM BYREF r AS DOUBLE = i",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(prints("DIM i AS BYTE\n"
                 "DIM BYREF r AS BOOLEAN = i",
                 ""));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE w\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS u\n"
                "DIM BYREF r AS w = v",
                BASIC_ERR_INVALID_DATA_TYPES, 8));
    CHECK(prints("TYPE b\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE d EXTENDS b\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS d\n"
                 "DIM BYREF r AS b = x\n"
                 "r.x = 4\n"
                 "PRINT x.x",
                 " 4\n"));
    CHECK(stops("TYPE b\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "TYPE d EXTENDS b\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM x AS d\n"
                "DIM BYREF r AS b = x\n"
                "r.y = 4",
                BASIC_ERR_ELEMENT_NOT_DEFINED, 9));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB u.s()\n"
                 "  DIM BYREF me AS u = THIS\n"
                 "  me.x = 7\n"
                 "END SUB\n"
                 "DIM v AS u\n"
                 "v.s\n"
                 "PRINT v.x",
                 " 7\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "PRINT r\n"
                "DIM BYREF r AS INTEGER = i",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "DIM BYREF r AS INTEGER = i",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "DIM r AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(prints("DIM i AS INTEGER = 1\n"
                 "SCOPE\n"
                 "  DIM BYREF r AS INTEGER = i\n"
                 "  r = 2\n"
                 "END SCOPE\n"
                 "PRINT i",
                 " 2\n"));
    CHECK(prints("DIM i AS INTEGER = 1\n"
                 "IF i = 1 THEN\n"
                 "  DIM BYREF r AS INTEGER = i\n"
                 "  r = 5\n"
                 "END IF\n"
                 "PRINT i",
                 " 5\n"));
    CHECK(prints("DIM SHARED i AS INTEGER\n"
                 "DIM SHARED BYREF r AS INTEGER = i\n"
                 "DIM SHARED BYREF q AS INTEGER = r\n"
                 "q = 3\n"
                 "PRINT i",
                 " 3\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "DIM SHARED BYREF q AS INTEGER = r",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(prints("FUNCTION f(BYVAL x AS INTEGER) AS INTEGER\n"
                 "  RETURN x + 1\n"
                 "END FUNCTION\n"
                 "DIM i AS INTEGER = 2\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "PRINT f(r)",
                 " 3\n"));
    CHECK(prints("DIM i AS INTEGER = 2\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "PRINT r + r * 2; -r; STR(r)",
                 " 6-22\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF AS INTEGER r = i, BYREF q = i",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF AS CONST INTEGER r = i\n"
                 "PRINT r",
                 " 0\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM a AS INTEGER, BYREF r AS INTEGER = i\n"
                 "r = 5\n"
                 "PRINT i",
                 " 5\n"));
    CHECK(stops("DIM BYREF BYREF r AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "ERASE r",
                BASIC_ERR_EXPECTED_ARRAY, 3));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "PRINT UBOUND(r)",
                BASIC_ERR_EXPECTED_ARRAY, 3));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "REDIM r(3)",
                BASIC_ERR_DEFAULT_TYPES, 3));
    CHECK(prints("SUB p(BYREF b AS BOOLEAN)\n"
                 "END SUB\n"
                 "DIM x AS BYTE\n"
                 "p x",
                 ""));
    CHECK(prints("DIM x AS BOOLEAN\n"
                 "DIM BYREF r AS BYTE = x",
                 ""));
    CHECK(prints("DIM x AS UBYTE\n"
                 "DIM BYREF r AS BOOLEAN = x",
                 ""));
    CHECK(prints("DIM x AS BYTE = 1\n"
                 "DIM BYREF r AS BOOLEAN = x\n"
                 "PRINT r",
                 "true\n"));
    CHECK(prints("SUB p(BYREF b AS BYTE)\n"
                 "END SUB\n"
                 "DIM x AS BOOLEAN\n"
                 "p x",
                 ""));
    CHECK(stops("DIM x AS SHORT\n"
                "DIM BYREF r AS BOOLEAN = x",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("SUB p(BYREF x AS INTEGER)\n"
                "  FOR x = 1 TO 3\n"
                "  NEXT\n"
                "END SUB\n"
                "DIM n AS INTEGER\n"
                "p n\n"
                "PRINT n",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(prints("DIM zs AS ZSTRING * 4\n"
                 "zs = \"abcdefghijkl\"\n"
                 "PRINT zs",
                 "abc\n"));
    CHECK(prints("DIM zs AS ZSTRING * 8 = \"hey\"\n"
                 "VAR BYREF z = zs\n"
                 "z = \"yo\"\n"
                 "PRINT zs",
                 "yo\n"));
    CHECK(prints("DIM fs AS STRING * 4 = \"ab\"\n"
                 "VAR BYREF z = fs",
                 ""));
    CHECK(prints("SUB p()\n"
                 "  DIM s AS STRING\n"
                 "  GOTO l\n"
                 "  DIM BYREF r AS STRING = s\n"
                 "l:\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE u\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "SUB p()\n"
                 "  DIM v AS u\n"
                 "  GOTO l\n"
                 "  DIM BYREF r AS u = v\n"
                 "l:\n"
                 "END SUB",
                 ""));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "VAR BYREF r = f()",
                BASIC_ERR_INVALID_DATA_TYPES, 4));
    CHECK(prints("SUB p()\n"
                 "  STATIC a(3) AS INTEGER\n"
                 "  STATIC BYREF r AS INTEGER = a(1)\n"
                 "  r += 1\n"
                 "  PRINT a(1)\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("CONST k = 2\n"
                 "DIM SHARED a(3) AS INTEGER\n"
                 "DIM SHARED BYREF r AS INTEGER = a(k)\n"
                 "DIM SHARED BYREF q AS INTEGER = a(1 + 1)\n"
                 "r = 4\n"
                 "PRINT q",
                 " 4\n"));
    CHECK(stops("STATIC i AS INTEGER\n"
                "DIM SHARED BYREF r AS INTEGER = i\n"
                "r = 4\n"
                "PRINT i",
                BASIC_ERR_LOCAL_REFERENCED, 2));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(BYREF v AS u)\n"
                 "  DIM BYREF r AS INTEGER = v.x\n"
                 "  r = 3\n"
                 "END SUB\n"
                 "DIM w AS u\n"
                 "p w\n"
                 "PRINT w.x",
                 " 3\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "WITH v\n"
                 "  DIM BYREF r AS INTEGER = .x\n"
                 "  r = 3\n"
                 "END WITH\n"
                 "PRINT v.x",
                 " 3\n"));
    CHECK(stops("TYPE u\n"
                "  x AS CONST INTEGER\n"
                "END TYPE\n"
                "DIM v AS u\n"
                "DIM BYREF r AS INTEGER = v.x",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS CONST u = (1)\n"
                "DIM BYREF r AS INTEGER = v.x",
                BASIC_ERR_INVALID_DATA_TYPES, 5));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a(2) AS u\n"
                 "DIM BYREF r AS u = a(1)\n"
                 "r.x = 8\n"
                 "PRINT a(1).x",
                 " 8\n"));
    CHECK(prints("TYPE u\n"
                 "  x(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM BYREF r AS INTEGER = v.x(1)\n"
                 "r = 6\n"
                 "PRINT v.x(1)",
                 " 6\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS CONST INTEGER = i\n"
                "DIM BYREF q AS INTEGER = r",
                BASIC_ERR_INVALID_DATA_TYPES, 3));
    CHECK(prints("DIM i AS UINTEGER\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "i = 5\n"
                 "r = -1\n"
                 "PRINT r; i > 0",
                 "-1-1\n"));
    CHECK(prints("SUB p()\n"
                 "  DIM a() AS INTEGER\n"
                 "  REDIM a(3)\n"
                 "  DIM BYREF r AS INTEGER = a(2)\n"
                 "  r = 9\n"
                 "  PRINT a(2)\n"
                 "END SUB\n"
                 "p",
                 " 9\n"));
    CHECK(stops("TYPE t\n"
                "  BYREF x AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "VAR BYREF r AS INTEGER = i",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(stops("DIM i AS INTEGER\n"
                "DIM BYREF r AS INTEGER = i\n"
                "r.x = 1",
                BASIC_ERR_NOT_A_TYPE, 3));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER => i\n"
                 "r = 2\n"
                 "PRINT i",
                 " 2\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "PRINT LEN(r)",
                 " 8\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "DIM BYREF q AS INTEGER = i\n"
                 "q = 2\n"
                 "PRINT r",
                 " 2\n"));
    CHECK(prints("DIM i AS INTEGER = 3\n"
                 "DIM BYREF r AS INTEGER = i\n"
                 "SUB show(BYVAL n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "show r\n"
                 "r *= 2\n"
                 "show i",
                 " 3\n"
                 " 6\n"));
    CHECK(stops("DIM BYREF r AS INTEGER = r", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("DIM i AS INTEGER = i", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("SUB p()\n  DIM BYREF r AS INTEGER = r\nEND SUB", BASIC_ERR_VARIABLE_NOT_DECLARED,
                2));
    CHECK(prints("DIM zs AS ZSTRING * 4\nDIM after AS ZSTRING * 8 = \"ok\"\n"
                 "DIM BYREF z AS ZSTRING = zs\nz = \"abcdefghijkl\"\nPRINT zs; \"|\"; after",
                 "abc|ok\n"));
    CHECK(prints("DIM zs AS ZSTRING * 8 = \"hey\"\nVAR BYREF z = zs\nz = \"abcdefghijkl\"\n"
                 "PRINT zs; LEN(zs)",
                 "abcdefg 7\n"));
    CHECK(prints("DIM fs AS STRING * 4 = \"ab\"\nVAR BYREF z = fs\nz = \"xyzwv\"\n"
                 "PRINT fs; \"|\"; LEN(z)",
                 "xyzw| 4\n"));
}

/**
 * Tests that what refers into a record goes on doing so as the record
 * changes, as in fbc, which copies a record's bytes over the other's: a
 * reference or BYREF parameter to a field when the record is assigned,
 * swapped or given a FUNCTION's result or a TYPE(...).
 */
static void test_references_kept(void) {
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM w AS u\n"
                 "w.s = \"w\"\n"
                 "DIM BYREF r AS STRING = v.s\n"
                 "v = w\n"
                 "r = \"zzz\"\n"
                 "PRINT v.s; w.s",
                 "zzzw\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM SHARED v AS u\n"
                 "DIM SHARED w AS u\n"
                 "SUB p(BYREF s AS STRING)\n"
                 "  v = w\n"
                 "  s = \"zzz\"\n"
                 "END SUB\n"
                 "p v.s\n"
                 "PRINT v.s",
                 "zzz\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a(2) AS u\n"
                 "DIM w AS u\n"
                 "w.x = 1\n"
                 "DIM BYREF r AS INTEGER = a(1).x\n"
                 "a(1) = w\n"
                 "r = 5\n"
                 "PRINT a(1).x; w.x",
                 " 5 1\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM w AS u\n"
                 "w.x = 9\n"
                 "DIM BYREF r AS INTEGER = v.x\n"
                 "SWAP v, w\n"
                 "r = 5\n"
                 "PRINT v.x; w.x",
                 " 5 0\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "FUNCTION f() AS u\n"
                 "  DIM t AS u\n"
                 "  t.x = 4\n"
                 "  RETURN t\n"
                 "END FUNCTION\n"
                 "DIM v AS u\n"
                 "DIM BYREF r AS INTEGER = v.x\n"
                 "v = f()\n"
                 "r += 1\n"
                 "PRINT v.x",
                 " 5\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM BYREF r AS INTEGER = v.x\n"
                 "v = TYPE(7)\n"
                 "r += 1\n"
                 "PRINT v.x",
                 " 8\n"));
    CHECK(prints("TYPE u\n"
                 "  a(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS u\n"
                 "DIM w AS u\n"
                 "DIM BYREF r AS INTEGER = v.a(1)\n"
                 "v = w\n"
                 "r = 6\n"
                 "PRINT v.a(1)",
                 " 6\n"));
}

/**
 * Tests references into a dynamic array that REDIM, REDIM PRESERVE or
 * ERASE gives back. fbc leaves them pointing to memory given back (its
 * behaviour is undefined); here each goes on with a cell of its own,
 * shared by every reference to that element, and the heap is never
 * written once given back.
 */
static void test_references_orphaned(void) {
    CHECK(prints("DIM SHARED a() AS INTEGER\n"
                 "REDIM a(3)\n"
                 "SUB p(BYREF x AS INTEGER)\n"
                 "  REDIM a(1000)\n"
                 "  x = 5\n"
                 "  DIM s AS STRING = STRING(5000, \"z\")\n"
                 "  PRINT LEN(s); x\n"
                 "END SUB\n"
                 "p a(2)\n"
                 "PRINT \"ok\"; a(2)",
                 " 5000 5\n"
                 "ok 0\n"));
    CHECK(prints("DIM a() AS STRING\n"
                 "REDIM a(3)\n"
                 "a(2) = \"abc\"\n"
                 "DIM BYREF r AS STRING = a(2)\n"
                 "ERASE a\n"
                 "DIM t AS STRING = STRING(50, \"q\")\n"
                 "PRINT r\n"
                 "r = \"zzz\"\n"
                 "PRINT LEN(t); r",
                 "abc\n"
                 " 50zzz\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "REDIM a(3)\n"
                 "a(1) = 7\n"
                 "DIM BYREF r AS INTEGER = a(1)\n"
                 "REDIM PRESERVE a(1000)\n"
                 "r = 9\n"
                 "PRINT r; a(1)",
                 " 9 7\n"));
    CHECK(prints("TYPE t\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM a() AS t\n"
                 "REDIM a(2)\n"
                 "a(1).s = \"hi\"\n"
                 "DIM BYREF r AS STRING = a(1).s\n"
                 "REDIM a(5)\n"
                 "r = r + \"!\"\n"
                 "PRINT r; \"[\"; a(1).s; \"]\"",
                 "hi![]\n"));
    CHECK(prints("DIM SHARED a() AS STRING\n"
                 "REDIM a(2)\n"
                 "a(0) = \"x\"\n"
                 "SUB q(BYREF s AS STRING)\n"
                 "  ERASE a\n"
                 "  s = s + \"y\"\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "SUB p(BYREF s AS STRING)\n"
                 "  q s\n"
                 "  s = s + \"z\"\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "p a(0)\n"
                 "PRINT UBOUND(a)",
                 "xy\n"
                 "xyz\n"
                 "-1\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DIM a() AS INTEGER\n"
                 "again:\n"
                 "REDIM a(2)\n"
                 "a(1) = i\n"
                 "DIM BYREF r AS INTEGER = a(1)\n"
                 "i += 1\n"
                 "IF i < 3 THEN GOTO again\n"
                 "r = 42\n"
                 "PRINT r; a(1)",
                 " 42 42\n"));
    CHECK(prints("DIM SHARED a() AS INTEGER\n"
                 "REDIM a(2)\n"
                 "SUB p(BYREF x AS INTEGER)\n"
                 "  ERASE a\n"
                 "  ERROR 5\n"
                 "END SUB\n"
                 "ON ERROR GOTO h\n"
                 "p a(1)\n"
                 "PRINT \"no\"\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"caught\"; ERR\n"
                 "END",
                 "caught 0\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS t\n"
                 "DIM i AS INTEGER\n"
                 "again:\n"
                 "DIM w AS t\n"
                 "w.x = i\n"
                 "DIM BYREF r AS INTEGER = w.x\n"
                 "i += 1\n"
                 "IF i < 3 THEN GOTO again\n"
                 "r += 10\n"
                 "PRINT r; w.x",
                 " 12 12\n"));
}

/**
 * Tests ENUM ... END ENUM: elements and their values, variables of an
 * ENUM, EXPLICIT, and the errors fbc gives for them (fbc 1.10.1).
 */
static void test_enums(void) {
    CHECK(prints("ENUM Colour\n"
                 "  red\n"
                 "  green = 5\n"
                 "  blue\n"
                 "END ENUM\n"
                 "PRINT red; green; blue; Colour.blue",
                 " 0 5 6 6\n"));
    CHECK(prints("ENUM E\n"
                 "  a, b = 10, c\n"
                 "  d\n"
                 "END ENUM\n"
                 "PRINT a; b; c; d",
                 " 0 10 11 12\n"));
    CHECK(prints("ENUM E : a : b : END ENUM\n"
                 "PRINT a; b",
                 " 0 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM x AS E = b\n"
                 "PRINT x\n"
                 "x = 7\n"
                 "PRINT x\n"
                 "x = a\n"
                 "PRINT x",
                 " 1\n"
                 " 7\n"
                 " 0\n"));
    CHECK(stops("ENUM E EXPLICIT\n"
                "  a\n"
                "  b\n"
                "END ENUM\n"
                "PRINT E.b\n"
                "PRINT a",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 6));
    CHECK(prints("ENUM\n"
                 "  a = 3\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 " 3 4\n"));
    CHECK(stops("ENUM E\n"
                "END ENUM\n"
                "PRINT 1",
                BASIC_ERR_EMPTY_TYPE, 2));
    CHECK(stops("DIM n AS INTEGER = 3\n"
                "ENUM E\n"
                "  a = n\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(prints("ENUM E\n"
                 "  a = 2.5\n"
                 "  b = 3.5\n"
                 "  c = -2.5\n"
                 "  d = 1.7\n"
                 "END ENUM\n"
                 "PRINT a; b; c; d",
                 " 2 4-2 2\n"));
    CHECK(stops("ENUM E\n"
                "  a = \"x\"\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "  a\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(prints("DIM a AS INTEGER\n"
                 "ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 0\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "DIM a AS INTEGER\n"
                 "PRINT a",
                 " 0\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "ENUM F\n"
                "  a = 4\n"
                "END ENUM\n"
                "PRINT E.a; F.a\n"
                "PRINT a",
                BASIC_ERR_AMBIGUOUS_SYMBOL, 8));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM x AS E = a\n"
                 "x += 1\n"
                 "PRINT x; x + 1; x * 2.5; -x\n"
                 "PRINT a + b",
                 " 4 5 10-4\n"
                 " 7\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "  c\n"
                 "END ENUM\n"
                 "DIM x AS E\n"
                 "FOR x = a TO c\n"
                 "  PRINT x;\n"
                 "NEXT",
                 " 0 1 2"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM x AS E = b\n"
                 "SELECT CASE x\n"
                 "CASE a: PRINT \"a\"\n"
                 "CASE b: PRINT \"b\"\n"
                 "END SELECT",
                 "b\n"));
    CHECK(prints("SUB p\n"
                 "  ENUM E\n"
                 "    a = 9\n"
                 "  END ENUM\n"
                 "  PRINT a; E.a\n"
                 "END SUB\n"
                 "p",
                 " 9 9\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "SUB p(x AS E)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p b\n"
                 "p 5\n"
                 "DIM i AS INTEGER = 1\n"
                 "p i",
                 " 1\n"
                 " 5\n"
                 " 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "FUNCTION f() AS E\n"
                 "  RETURN b\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "SUB p OVERLOAD(x AS E)\n"
                 "  PRINT \"E\"\n"
                 "END SUB\n"
                 "SUB p(x AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "p a\n"
                 "p 1\n"
                 "DIM y AS E = b\n"
                 "p y",
                 "E\n"
                 "I\n"
                 "E\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "SUB p OVERLOAD(x AS LONG)\n"
                 "  PRINT \"L\"\n"
                 "END SUB\n"
                 "SUB p(x AS DOUBLE)\n"
                 "  PRINT \"D\"\n"
                 "END SUB\n"
                 "p a",
                 "L\n"));
    CHECK(prints("ENUM E\n"
                 "  a = &h7FFFFFFF\n"
                 "  b\n"
                 "  c = 9223372036854775807\n"
                 "END ENUM\n"
                 "PRINT a; b; c",
                 " 2147483647 2147483648 9223372036854775807\n"));
    CHECK(prints("CONST k = 4\n"
                 "ENUM E\n"
                 "  a = -1\n"
                 "  b\n"
                 "  c = k * 2\n"
                 "  d = c + b\n"
                 "END ENUM\n"
                 "PRINT a; b; c; d",
                 "-1 0 8 8\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  x AS E\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.x = b\n"
                 "PRINT t.x",
                 " 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM v(2) AS E\n"
                 "v(1) = b\n"
                 "PRINT v(0); v(1)",
                 " 0 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "ENUM F\n"
                 "  b = 3\n"
                 "END ENUM\n"
                 "DIM x AS E = b\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "DIM E AS INTEGER = 5\n"
                "PRINT E",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "a = 5\n"
                "PRINT a",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 4));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(stops("END ENUM\n"
                "PRINT 1",
                BASIC_ERR_ILLEGAL_END, 1));
    CHECK(prints("ENUM E\n"
                 "  print\n"
                 "END ENUM\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("ENUM print\n"
                 "  a\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 0\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 2\n"
                 "  b = a * 3\n"
                 "END ENUM\n"
                 "PRINT b",
                 " 6\n"));
    CHECK(prints("ENUM E EXPLICIT\n"
                 "  a = 2\n"
                 "  b = a * 3\n"
                 "END ENUM\n"
                 "PRINT E.b",
                 " 6\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 7\n"
                 "END ENUM\n"
                 "DIM x AS E = a\n"
                 "PRINT \"v\" & x; STR(x); LEN(STR(a))",
                 "v77 1\n"));
    CHECK(stops("SELECT CASE 1\n"
                "ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "CASE 1\n"
                "END SELECT",
                BASIC_ERR_STATEMENT_BEFORE_CASE, 2));
    CHECK(prints("DIM E AS INTEGER\n"
                 "ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 0\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "ENUM E\n"
                "  b\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("TYPE E\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "ENUM E\n"
                "  b\n"
                "END ENUM\n"
                "PRINT b",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
}

/**
 * Tests ENUMs further: elements named as keywords, ALIAS, BYREF
 * parameters of an ENUM, CAST to one, aliases, blocks, and two ENUMs
 * whose elements share a name (fbc 1.10.1).
 */
static void test_enums_names(void) {
    CHECK(stops("SUB p\n"
                "  ENUM E\n"
                "    print\n"
                "  END ENUM\n"
                "END SUB\n"
                "p",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("ENUM E\n"
                "  do\n"
                "END ENUM\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("ENUM E\n"
                "  print = 4\n"
                "  cls\n"
                "END ENUM\n"
                "PRINT E.print; E.cls; cls",
                BASIC_ERR_SYNTAX, 5));
    CHECK(prints("ENUM E ALIAS \"x\"\n"
                 "  a\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 0\n"));
    CHECK(stops("ENUM E\n"
                "  a =\n"
                "  b\n"
                "END ENUM\n"
                "PRINT b",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("ENUM E\n"
                "  a b\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("ENUM E x\n"
                "  a\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "SUB p(BYREF i AS INTEGER)\n"
                 "  i = 5\n"
                 "END SUB\n"
                 "DIM x AS E\n"
                 "p x\n"
                 "PRINT x",
                 " 5\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "SUB p(BYREF i AS E)\n"
                 "  i = 5\n"
                 "END SUB\n"
                 "DIM x AS INTEGER\n"
                 "p x\n"
                 "PRINT x",
                 " 5\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "DIM x AS E = CAST(E, 3)\n"
                 "PRINT x; CAST(E, 2.5)",
                 " 3 2\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "DIM x AS E = 2.7\n"
                 "PRINT x\n"
                 "x = 2.5\n"
                 "PRINT x",
                 " 3\n"
                 " 2\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "DIM x AS E\n"
                "x = \"5\"\n"
                "PRINT x",
                BASIC_ERR_INVALID_ASSIGNMENT, 5));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "TYPE T AS E\n"
                 "DIM x AS T = b\n"
                 "PRINT x",
                 " 1\n"));
    CHECK(stops("IF 1 THEN\n"
                "  ENUM E\n"
                "    a = 7\n"
                "  END ENUM\n"
                "  PRINT a\n"
                "END IF\n"
                "PRINT a",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(prints("DIM E AS INTEGER = 9\n"
                 "ENUM E\n"
                 "  a = 2\n"
                 "END ENUM\n"
                 "PRINT E; E.a",
                 " 9 2\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "PRINT E",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "PRINT E.a()",
                BASIC_ERR_EXPECTED_END_OF_LINE, 4));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "SUB p\n"
                 "  DIM a AS STRING = \"s\"\n"
                 "  PRINT a; E.a\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT a",
                 "s 3\n"
                 " 3\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "CONST k = E.a * 2\n"
                 "PRINT k",
                 " 6\n"));
    CHECK(stops("PRINT a\n"
                "ENUM E\n"
                "  a = 3\n"
                "END ENUM",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM SHARED g AS E = b\n"
                 "REDIM v(1) AS E\n"
                 "v(1) = b\n"
                 "SUB p\n"
                 "  STATIC s AS E\n"
                 "  s += 1\n"
                 "  PRINT g; s;\n"
                 "END SUB\n"
                 "p\n"
                 "p\n"
                 "PRINT v(1)",
                 " 1 1 1 2 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 1\n"
                 "  b = 2\n"
                 "  c = 4\n"
                 "END ENUM\n"
                 "DIM x AS E = a OR c\n"
                 "PRINT x; x AND c; NOT x; x \\ 2; x MOD 3; x SHL 2",
                 " 5 4-6 2 2 20\n"));
    CHECK(prints("ENUM E\n"
                 "  a = -9223372036854775807 - 1\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 "-9223372036854775808-9223372036854775807\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 9223372036854775807\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 " 9223372036854775807-9223372036854775808\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "SUB p(s AS STRING)\n"
                "  PRINT s\n"
                "END SUB\n"
                "p a",
                BASIC_ERR_TYPE_MISMATCH, 7));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "ENUM F\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a = b",
                 "-1\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "DIM x AS E\n"
                "PRINT x.a",
                BASIC_ERR_NOT_A_TYPE, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "ENUM E\n"
                "  T = 5\n"
                "END ENUM\n"
                "DIM r AS T\n"
                "PRINT T",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 8));
    CHECK(stops("ENUM E\n"
                "  E = 5\n"
                "END ENUM\n"
                "PRINT E",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(stops("SUB a\n"
                "END SUB\n"
                "ENUM E\n"
                "  a = 5\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_SYNTAX, 6));
    CHECK(prints("CONST a = 1\n"
                 "ENUM E\n"
                 "  a = 5\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 5\n"
                 "END ENUM\n"
                 "CONST a = 1\n"
                 "PRINT a; E.a",
                 " 1 5\n"));
    CHECK(prints("SUB E\n"
                 "END SUB\n"
                 "ENUM E\n"
                 "  a = 5\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 5\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "ENUM F\n"
                "  b\n"
                "END ENUM\n"
                "SUB p OVERLOAD(x AS E)\n"
                "  PRINT \"E\"\n"
                "END SUB\n"
                "SUB p(x AS F)\n"
                "  PRINT \"F\"\n"
                "END SUB\n"
                "p a\n"
                "p b\n"
                "p 1",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 15));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT IIF(1, a, b); IIF(0, a, 2.5)",
                 " 0 2.5\n"));
    CHECK(prints("ENUM E\n"
                 "  a = &b101\n"
                 "  b = &o17\n"
                 "  c = ASC(\"A\")\n"
                 "END ENUM\n"
                 "PRINT a; b; c",
                 " 5 15 65\n"));
}

/**
 * Tests the names an ENUM takes and lends: names declared below it, a
 * shared variable over a SUB's element, OPERATORs on an ENUM, VAR of an
 * element, values from other ENUMs, and big values (fbc 1.10.1).
 */
static void test_enums_scopes(void) {
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "CONST E = 5\n"
                "PRINT E",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "SUB E\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "FUNCTION E() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "E:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "SUB p(BYREF i AS E)\n"
                "  i = 5\n"
                "END SUB\n"
                "DIM x AS LONG\n"
                "p x\n"
                "PRINT x",
                BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "ENUM F\n"
                 "  b\n"
                 "END ENUM\n"
                 "SUB p(BYREF i AS E)\n"
                 "  i = 5\n"
                 "END SUB\n"
                 "DIM x AS F\n"
                 "p x\n"
                 "PRINT x",
                 " 5\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "OPERATOR + (x AS E, y AS E) AS E\n"
                 "  RETURN 7\n"
                 "END OPERATOR\n"
                 "PRINT a + b; a - b",
                 " 7-1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "SUB p OVERLOAD(x AS E)\n"
                 "  PRINT \"E\"\n"
                 "END SUB\n"
                 "SUB p(x AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "VAR v = a\n"
                 "p v\n"
                 "p IIF(1, a, a)\n"
                 "p CAST(E, 1)\n"
                 "p a + 0",
                 "E\n"
                 "E\n"
                 "E\n"
                 "I\n"));
    CHECK(stops("PRINT E.a\n"
                "ENUM E\n"
                "  a\n"
                "END ENUM",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "PRINT E.zz",
                BASIC_ERR_UNDEFINED_SYMBOL, 4));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  f AS E\n"
                 "END TYPE\n"
                 "SUB p OVERLOAD(x AS E)\n"
                 "  PRINT \"E\"\n"
                 "END SUB\n"
                 "SUB p(x AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "FUNCTION g() AS E\n"
                 "  RETURN a\n"
                 "END FUNCTION\n"
                 "DIM r AS T\n"
                 "p g()\n"
                 "p r.f",
                 "E\n"
                 "E\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "  c\n"
                 "END ENUM\n"
                 "DIM x AS E = b\n"
                 "SELECT CASE x\n"
                 "CASE E.a TO E.b\n"
                 "  PRINT \"ab\"\n"
                 "CASE ELSE\n"
                 "  PRINT \"else\"\n"
                 "END SELECT",
                 "ab\n"));
    CHECK(stops("ENUM E\n"
                "  a = 1\n"
                "END ENUM\n"
                "SUB s\n"
                "  ENUM E\n"
                "    a = 2\n"
                "  END ENUM\n"
                "  DIM x AS E = a\n"
                "  PRINT x; E.a\n"
                "END SUB\n"
                "s\n"
                "PRINT a; E.a",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(prints("ENUM E EXPLICIT\n"
                 "  a = 1\n"
                 "END ENUM\n"
                 "ENUM F\n"
                 "  a = 2\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 2\n"));
    CHECK(prints("DIM SHARED a AS INTEGER = 4\n"
                 "SUB s\n"
                 "  ENUM E\n"
                 "    a = 9\n"
                 "  END ENUM\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "s",
                 " 4\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 5\n"
                 "END ENUM\n"
                 "ENUM F\n"
                 "  b = a + 1\n"
                 "  c = E.a * 2\n"
                 "END ENUM\n"
                 "PRINT b; c",
                 " 6 10\n"));
    CHECK(stops("ENUM E\n"
                "  a = b\n"
                "  b\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(prints("ENUM E\n"
                 "  a$\n"
                 "END ENUM\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "FOR a = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(prints("ENUM E\n"
                 "  a = 4\n"
                 "END ENUM\n"
                 "SUB p(BYREF i AS INTEGER)\n"
                 "  i += 1\n"
                 "  PRINT i\n"
                 "END SUB\n"
                 "p a\n"
                 "PRINT a",
                 " 5\n"
                 " 4\n"));
    CHECK(prints("ENUM E ' comment\n"
                 "  a ' x\n"
                 "  REM y\n"
                 "  b = 3 ' z\n"
                 "\n"
                 "  c\n"
                 "END ENUM\n"
                 "PRINT a; b; c",
                 " 0 3 4\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM x\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(prints("ENUM E\n"
                 "  a = 1e20\n"
                 "END ENUM\n"
                 "PRINT a",
                 "-9223372036854775808\n"));
    CHECK(prints("SCOPE\n"
                 "  ENUM E\n"
                 "    a = 3\n"
                 "  END ENUM\n"
                 "  DIM x AS E = a\n"
                 "  PRINT x\n"
                 "END SCOPE",
                 " 3\n"));
    CHECK(stops("SUB p\n"
                "  ENUM E\n"
                "    a = 3\n"
                "  END ENUM\n"
                "END SUB\n"
                "SUB q\n"
                "  PRINT a\n"
                "END SUB\n"
                "q",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "SUB q\n"
                 "  DIM x AS E = E.a\n"
                 "  PRINT a; x\n"
                 "END SUB\n"
                 "q",
                 " 3 3\n"));
    CHECK(prints("ENUM E\n"
                 "  E = 5\n"
                 "END ENUM\n"
                 "PRINT E.E",
                 " 5\n"));
    CHECK(prints("ENUM E EXPLICIT\n"
                 "  a = 1\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM x AS E = E.b\n"
                 "PRINT x",
                 " 2\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 5\n"
                 "  b = -3\n"
                 "  c\n"
                 "END ENUM\n"
                 "PRINT a; b; c",
                 " 5-3-2\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 5\n"
                 "END ENUM\n"
                 "DIM a AS STRING = \"s\"\n"
                 "PRINT a; E.a",
                 "s 5\n"));
    CHECK(prints("CONST k = 2\n"
                 "ENUM E\n"
                 "  a = k\n"
                 "  b = k + a\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 " 2 4\n"));
    CHECK(prints("ENUM E\n"
                 "  a = TRUE\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 "-1 0\n"));
    CHECK(prints("ENUM E\n"
                 "  a = (1 < 2)\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 "-1 0\n"));
    CHECK(prints("ENUM EXPLICIT\n"
                 "  a = 1\n"
                 "END ENUM\n"
                 "PRINT a",
                 " 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = &hFFFFFFFFFFFFFFFF\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT a; b",
                 "-1 0\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 18446744073709551615\n"
                 "END ENUM\n"
                 "PRINT a",
                 "-1\n"));
    CHECK(stops("TYPE E AS INTEGER\n"
                "ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
}

/**
 * Tests the names an ENUM keeps to itself below it: a parameter may have
 * it, a variable, FOR counter or VAR not (fbc 1.10.1).
 */
static void test_enums_shared_names(void) {
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "SUB p(E AS INTEGER)\n"
                 "  PRINT E\n"
                 "END SUB\n"
                 "p 3",
                 " 3\n"));
    CHECK(stops("TYPE T\n"
                "  CONST c = 1\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "T:\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "SUB p\n"
                "  DIM E AS INTEGER = 4\n"
                "  PRINT E\n"
                "END SUB\n"
                "p",
                BASIC_ERR_EXPECTED_PERIOD, 5));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "FOR E AS INTEGER = 1 TO 2\n"
                "NEXT\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(stops("ENUM E\n"
                "  a = 1\n"
                "END ENUM\n"
                "VAR E = 3\n"
                "PRINT E",
                BASIC_ERR_EXPECTED_PERIOD, 4));
}

/**
 * Tests ENUMs among overloads and OPERATORs, as array parameters, in
 * bounds, lengths and defaults, and an EXPLICIT ENUM naming its own
 * elements (fbc 1.10.1).
 */
static void test_enums_overloads(void) {
    CHECK(prints("ENUM E\n"
                 "  a = 2\n"
                 "  b\n"
                 "END ENUM\n"
                 "OPERATOR - (x AS E) AS E\n"
                 "  RETURN b\n"
                 "END OPERATOR\n"
                 "OPERATOR = (x AS E, y AS E) AS INTEGER\n"
                 "  RETURN 42\n"
                 "END OPERATOR\n"
                 "PRINT -a; a = b; a <> b",
                 " 3 42-1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 2\n"
                 "END ENUM\n"
                 "OPERATOR + (x AS E, y AS INTEGER) AS INTEGER\n"
                 "  RETURN 100 + y\n"
                 "END OPERATOR\n"
                 "PRINT a + 1; 1 + a; a + 1.5",
                 " 101 3 102\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 2\n"
                 "END ENUM\n"
                 "SUB p OVERLOAD(x AS LONG)\n"
                 "  PRINT \"L\"\n"
                 "END SUB\n"
                 "SUB p(x AS LONGINT)\n"
                 "  PRINT \"LL\"\n"
                 "END SUB\n"
                 "SUB p(x AS UINTEGER)\n"
                 "  PRINT \"U\"\n"
                 "END SUB\n"
                 "p a",
                 "LL\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 300\n"
                 "END ENUM\n"
                 "SUB p(x AS BYTE)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "SUB q(x AS BOOLEAN)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p a\n"
                 "q a",
                 " 44\n"
                 "true\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "SUB p OVERLOAD(x() AS E)\n"
                 "  PRINT \"E\"\n"
                 "END SUB\n"
                 "SUB p(x() AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "DIM u(1) AS E\n"
                 "DIM v(1) AS INTEGER\n"
                 "p u()\n"
                 "p v()",
                 "E\n"
                 "I\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "SUB p(x() AS E)\n"
                 "  PRINT \"E\"\n"
                 "END SUB\n"
                 "DIM v(1) AS INTEGER\n"
                 "p v()",
                 "E\n"));
    CHECK(stops("ENUM E\n"
                "  a\n"
                "END ENUM\n"
                "DECLARE SUB p(x AS E)\n"
                "SUB p(x AS INTEGER)\n"
                "  PRINT x\n"
                "END SUB\n"
                "p 1",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "DECLARE FUNCTION f() AS E\n"
                 "FUNCTION f() AS E\n"
                 "  RETURN b\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 1\n"));
    CHECK(stops("IF 1 THEN\n"
                "  ENUM E\n"
                "    print\n"
                "  END ENUM\n"
                "END IF",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("ENUM\n"
                "  a = 1\n"
                "END ENUM\n"
                "ENUM\n"
                "  a = 2\n"
                "END ENUM\n"
                "PRINT a",
                BASIC_ERR_AMBIGUOUS_SYMBOL, 7));
    CHECK(prints("ENUM E\n"
                 "  a = 1\n"
                 "  b\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  v(E.b) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "PRINT UBOUND(r.v)",
                 " 2\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 1\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM v(b) AS INTEGER = {1, 2, 3}\n"
                 "PRINT v(2)",
                 " 3\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 1\n"
                 "END ENUM\n"
                 "CONST k AS E = 5\n"
                 "PRINT k",
                 " 5\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "DIM s AS STRING * a = \"abcdef\"\n"
                 "PRINT s",
                 "abc\n"));
    CHECK(prints("ENUM E EXPLICIT\n"
                 "  a = 1\n"
                 "  b = E.a + 1\n"
                 "END ENUM\n"
                 "PRINT E.b",
                 " 2\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "SUB p(x AS E = E.b)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "SUB p OVERLOAD(x AS E)\n"
                 "  PRINT \"E\"\n"
                 "END SUB\n"
                 "SUB p(x AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "p IIF(1 = 1, a, 1)",
                 "E\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "DIM x AS E = a\n"
                 "DIM i AS INTEGER = 9\n"
                 "SWAP x, i\n"
                 "PRINT x; i",
                 " 9 3\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "END ENUM\n"
                 "DIM x AS E\n"
                 "READ x\n"
                 "PRINT x\n"
                 "DATA 7",
                 " 7\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  x AS E = E.b\n"
                 "END TYPE\n"
                 "SUB p\n"
                 "  STATIC s AS E = E.b\n"
                 "  PRINT s;\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "p\n"
                 "PRINT r.x",
                 " 1 1\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "END ENUM\n"
                 "DIM x AS E\n"
                 "PRINT -a; LEN(x)",
                 "-3 8\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 3\n"
                 "  b\n"
                 "END ENUM\n"
                 "DIM x AS E = b\n"
                 "SELECT CASE x\n"
                 "CASE IS > a\n"
                 "  PRINT \"gt\"\n"
                 "END SELECT",
                 "gt\n"));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "  c\n"
                 "  d\n"
                 "END ENUM\n"
                 "DIM x AS E\n"
                 "FOR x = d TO a STEP -1\n"
                 "  PRINT x;\n"
                 "NEXT",
                 " 3 2 1 0"));
    CHECK(prints("ENUM Color\n"
                 "  red\n"
                 "END ENUM\n"
                 "DIM c AS Color = red\n"
                 "DIM d AS COLOR = c\n"
                 "PRINT d",
                 " 0\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 9223372036854775807\n"
                 "  b = a + 1\n"
                 "END ENUM\n"
                 "PRINT b",
                 "-9223372036854775808\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 1.5\n"
                 "  b\n"
                 "  c = 2.5\n"
                 "  d\n"
                 "END ENUM\n"
                 "PRINT a; b; c; d",
                 " 2 3 2 3\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 2\n"
                 "END ENUM\n"
                 "OPERATOR + (x AS E, y AS E) AS E\n"
                 "  RETURN 9\n"
                 "END OPERATOR\n"
                 "PRINT a + 1",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  ENUM K\n"
                 "    p = 4\n"
                 "  END ENUM\n"
                 "  PRINT p + x\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.x = 1\n"
                 "r.s",
                 " 5\n"));
    CHECK(prints("ENUM E\n"
                 "  x = 7\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  PRINT x; E.x\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.x = 1\n"
                 "r.s",
                 " 1 7\n"));
    CHECK(prints("ENUM E\n"
                 "  a = 1\n"
                 "END ENUM\n"
                 "PRINT a & a",
                 "11\n"));
}

/**
 * Type suffixes (%, &, !, # and $) after names and keywords, which fbc's
 * -lang fb reads and passes over; a declaration with one and no AS type is
 * DEFAULT TYPES OR SUFFIXES ... (outputs and errors from fbc).
 */
static void test_suffixes(void) {
    CHECK(stops("a% = 3\n"
                "PRINT a%",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("DIM a% = 3\n"
                "PRINT a%; a",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(prints("DIM a AS INTEGER = 3\n"
                 "PRINT a%",
                 " 3\n"));
    CHECK(stops("DIM x! = 1.5\n"
                "PRINT x!",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DIM x# = 1.5\n"
                "PRINT x#",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DIM x& = 7\n"
                "PRINT x&",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DIM s$ = \"hi\"\n"
                "PRINT s$; s",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(prints("CONST k% = 3\n"
                 "PRINT k%; k",
                 " 3 3\n"));
    CHECK(prints("DIM a AS STRING\n"
                 "PRINT a%",
                 "\n"));
    CHECK(prints("DIM a% AS INTEGER",
                 ""));
    CHECK(stops("FUNCTION f%(x AS INTEGER)\n"
                "  RETURN x * 2\n"
                "END FUNCTION\n"
                "PRINT f%(3); f(4)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("FUNCTION f$()\n"
                "  f$ = \"x\"\n"
                "END FUNCTION\n"
                "PRINT f$()",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("SUB p(a%)\n"
                "  PRINT a%\n"
                "END SUB\n"
                "p 5",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DIM a% = 1\n"
                "DIM a! = 2\n"
                "PRINT a%; a!",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(prints("ENUM E\n"
                 "  a%\n"
                 "END ENUM\n"
                 "PRINT a%",
                 " 0\n"));
    CHECK(stops("DIM a%(3)\n"
                "a%(1) = 5\n"
                "PRINT a%(1); a(1)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DIM a&& = 5",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("x = 3\n"
                "PRINT x",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("TYPE T\n"
                "  a% \n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(prints("DIM a AS UBYTE = 3\n"
                 "PRINT a%",
                 "3\n"));
    CHECK(prints("CONST k% AS INTEGER = 3\n"
                 "PRINT k",
                 " 3\n"));
    CHECK(prints("DIM a AS SINGLE = 2\n"
                 "PRINT a!; a#",
                 " 2 2\n"));
    CHECK(prints("DIM a AS LONG = 2\n"
                 "PRINT a&",
                 " 2\n"));
    CHECK(stops("FOR i% = 1 TO 2\n"
                "PRINT i%\n"
                "NEXT",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("DIM a AS INTEGER = 1\n"
                 "IF% a = 1 THEN% PRINT% \"y\"",
                 "y\n"));
    CHECK(stops("DIM a AS STRING = \"x\"\n"
                "DIM b AS STRING = \"y\"\n"
                "PRINT a&b",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(stops("DIM a AS STRING = \"x\"\n"
                "PRINT a& \"z\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM a AS INTEGER = 1\n"
                "PRINT a&h10",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("PRINT left%(\"abc\", 1)",
                 "a\n"));
    CHECK(prints("PRINT left$(\"abc\", 1)",
                 "a\n"));
    CHECK(prints("PRINT chr!(65)",
                 "A\n"));
    CHECK(prints("PRINT len#(\"abc\")",
                 " 3\n"));
    CHECK(prints("DIM a% AS STRING = \"q\"\n"
                 "PRINT a%",
                 "q\n"));
    CHECK(stops("SUB p%()\n"
                "END SUB",
                BASIC_ERR_INVALID_CHARACTER, 1));
    CHECK(stops("TYPE T\n"
                "  a% AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.a% = 4\n"
                 "PRINT t.a%",
                 " 4\n"));
    CHECK(prints("SUB p(a% AS INTEGER)\n"
                 "  PRINT a%\n"
                 "END SUB\n"
                 "p 5",
                 " 5\n"));
    CHECK(stops("FUNCTION f%() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "PRINT f%(); f#",
                 " 1 1\n"));
    CHECK(prints("SUB p()\n"
                 "  PRINT \"p\"\n"
                 "END SUB\n"
                 "p%\n"
                 "p!()",
                 "p\n"
                 "p\n"));
    CHECK(stops("DIM a AS INTEGER = 1\n"
                "PRINT a##",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("DIM a# AS DOUBLE = 1.5\n"
                 "PRINT a",
                 " 1.5\n"));
    CHECK(stops("DIM left% = 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DIM left% AS INTEGER = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("GOTO x%\n"
                 "x%:\n"
                 "PRINT \"l\"",
                 "l\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "FOR i% = 1 TO 2\n"
                 "NEXT i!\n"
                 "PRINT i",
                 " 3\n"));
    CHECK(prints("CONST k! = 2.5\n"
                 "PRINT k",
                 " 2.5\n"));
    CHECK(prints("ENUM E%\n"
                 "  a\n"
                 "END ENUM",
                 ""));
    CHECK(prints("TYPE T%\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("DIM a AS INTEGER% = 3\n"
                 "PRINT a",
                 " 3\n"));
    CHECK(prints("REDIM a%(3) AS INTEGER\n"
                 "a(1) = 2\n"
                 "PRINT a%(1)",
                 " 2\n"));
    CHECK(prints("VAR a% = 3\n"
                 "PRINT a",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t%.a = 4\n"
                 "PRINT t.a",
                 " 4\n"));
    CHECK(prints("DIM a AS INTEGER = 2\n"
                 "PRINT a#",
                 " 2\n"));
    CHECK(prints("DIM a AS INTEGER = 2\n"
                 "PRINT a!",
                 " 2\n"));
    CHECK(prints("DIM SHARED a% AS INTEGER = 3\n"
                 "PRINT a",
                 " 3\n"));
    CHECK(prints("DIM AS INTEGER a% = 3\n"
                 "PRINT a",
                 " 3\n"));
    CHECK(prints("DIM a AS INTEGER = 1, b AS INTEGER = 2\n"
                 "SWAP a%, b&\n"
                 "PRINT a; b",
                 " 2 1\n"));
    CHECK(prints("PRINT mid%(\"abc\", 2)",
                 "bc\n"));
    CHECK(prints("CONST s$ = \"x\"\n"
                 "PRINT s",
                 "x\n"));
    CHECK(prints("CONST s% = \"x\"\n"
                 "PRINT s",
                 "x\n"));
}

/**
 * The preprocessor's #define: macros with and without parameters, "#"
 * and "##", variadic ones, #undef, and macros made of others.
 */
static void test_pp_define(void) {
    CHECK(prints("#define N 3\n"
                 "#define TWICE(x) ((x) * 2)\n"
                 "PRINT TWICE(N + 1)",
                 " 8\n"));
    CHECK(prints("#define S(a) #a\n"
                 "#define J(a, b) a##b\n"
                 "DIM xy AS INTEGER = 4\n"
                 "PRINT S( q \"r\" ); J( x , y )",
                 "q \"r\" 4\n"));
    CHECK(prints("#define F(a, b...) b\n"
                 "#define L __LINE__\n"
                 "PRINT F(1, 2; 3); L\n"
                 "PRINT L",
                 " 2 3 3\n"
                 " 4\n"));
    CHECK(prints("#define A 1\n"
                 "#define A 1\n"
                 "#undef A\n"
                 "#ifndef A\n"
                 "PRINT \"gone\"\n"
                 "#endif",
                 "gone\n"));
    CHECK(prints("#define A B + 1\n"
                 "#define B 2\n"
                 "PRINT A",
                 " 3\n"));
    CHECK(stops("#define A 1\n"
                "#define A 2",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define PRINT 1", BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("#define A A + 1\n"
                "PRINT A",
                BASIC_ERR_RECURSIVE_DEFINE, 2));
    CHECK(stops("#define F(x) x\n"
                "PRINT F(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 2));
}

/**
 * The preprocessor's #macro, whose statements end at each line, and
 * __FUNCTION__ and __FUNCTION_NQ__, the procedure they are in.
 */
static void test_pp_macro(void) {
    CHECK(prints("#macro SHOW(a, b)\n"
                 "    PRINT a\n"
                 "    PRINT b\n"
                 "#endmacro\n"
                 "SHOW(1, \"two\")\n"
                 "PRINT __LINE__",
                 " 1\n"
                 "two\n"
                 " 6\n"));
    CHECK(stops("#macro M\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_ENDMACRO, 2));
    CHECK(stops("#endmacro", BASIC_ERR_SYNTAX, 1));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE SUB m()\n"
                 "    DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "SUB T.m()\n"
                 "    PRINT __FUNCTION__\n"
                 "END SUB\n"
                 "PROPERTY T.p AS INTEGER\n"
                 "    PRINT __FUNCTION__\n"
                 "    RETURN 1\n"
                 "END PROPERTY\n"
                 "SUB lower()\n"
                 "    PRINT __FUNCTION__; LEN(__FUNCTION__)\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.m\n"
                 "PRINT r.p\n"
                 "lower\n"
                 "PRINT __FUNCTION__",
                 "T.M\n"
                 "T.P.property.get\n"
                 " 1\n"
                 "LOWER 5\n"
                 "__FB_MAINPROC__\n"));
}

/**
 * The preprocessor's #if family: expressions as fbc works them out,
 * defined(), and the errors in them.
 */
static void test_pp_conditions(void) {
    CHECK(prints("#define V 3\n"
                 "#if V * 2 = 6 ANDALSO defined(V)\n"
                 "PRINT \"a\"\n"
                 "#elseif V\n"
                 "PRINT \"b\"\n"
                 "#else\n"
                 "PRINT \"c\"\n"
                 "#endif\n"
                 "#if -2 ^ 2 = -4 AND NOT 1 = 2 AND 7 \\ 2 = 3\n"
                 "PRINT \"d\"\n"
                 "#endif\n"
                 "#if \"abc\" = \"abc\"\n"
                 "PRINT \"e\"\n"
                 "#endif",
                 "a\n"
                 "d\n"
                 "e\n"));
    CHECK(prints("#ifdef __FB_64BIT__\n"
                 "#ifndef __FB_WIN32__\n"
                 "PRINT __FB_VERSION__; \" \"; __FB_LANG__\n"
                 "#endif\n"
                 "#endif",
                 "1.10.1 fb\n"));
    CHECK(stops("#if \"a\" = 1\n"
                "#endif",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(stops("#if 1 \\ 0\n"
                "#endif",
                BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(stops("#if\n"
                "#endif",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("#if 1 2\n"
                "#endif",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("#if f(1)\n"
                "#endif",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
}

/**
 * The preprocessor's other directives and the errors of misplaced ones.
 */
static void test_pp_directives(void) {
    CHECK(prints("#pragma once\n"
                 "#lang \"fb\"\n"
                 "#line 100\n"
                 "PRINT __LINE__\n"
                 "#assert 1 = 1\n"
                 "PRINT 2",
                 " 101\n"
                 " 2\n"));
    CHECK(stops("PRINT 1\n"
                "#endif",
                BASIC_ERR_ILLEGAL_OUTSIDE_COMPOUND, 2));
    CHECK(stops("#if 1\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_PP_ENDIF, 2));
    CHECK(stops("#if 1\n"
                "#else\n"
                "#else\n"
                "#endif",
                BASIC_ERR_SYNTAX, 3));
    CHECK(stops("#assert 1 = 2", BASIC_ERR_ASSERT_FAILED, 1));
    CHECK(stops("PRINT 1\n"
                "#error stop here",
                BASIC_ERR_USER_ERROR, 2));
    CHECK(stops("#nothing", BASIC_ERR_SYNTAX, 1));
    CHECK(stops("#lang \"qb\"", BASIC_ERR_SYNTAX, 1));
    CHECK(stops("PRINT 1: #define A", BASIC_ERR_EXPECTED_END_OF_LINE, 1));
}

/**
 * More type suffixes: on parameters (any parameter without AS is DEFAULT
 * TYPES OR SUFFIXES ...), member procedures, fields, ENUMs and statements.
 */
static void test_suffixes_more(void) {
    CHECK(stops("SUB p(a)\n"
                "END SUB",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("SUB p(a%)\n"
                "END SUB",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("SUB p(BYVAL a%)\n"
                "END SUB",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DECLARE SUB p(a%)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("SUB p(a$, b AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("SUB p(a%())\n"
                "END SUB",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("FUNCTION f(a) AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("TYPE T\n"
                "  DECLARE SUB m(a%)\n"
                "END TYPE",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m%()\n"
                "  PRINT this.a%; a!\n"
                "END SUB\n"
                "DIM t AS T\n"
                "t.a = 2\n"
                "t.m%\n"
                "WITH t\n"
                "  PRINT .a#\n"
                "END WITH",
                BASIC_ERR_INVALID_CHARACTER, 5));
    CHECK(prints("ENUM E\n"
                 "  a\n"
                 "  b\n"
                 "END ENUM\n"
                 "PRINT E.b%; E%.b",
                 " 1 1\n"));
    CHECK(stops("TYPE T\n"
                "  CONST k AS INTEGER = 4\n"
                "END TYPE\n"
                "PRINT T.k%; T!.k",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(prints("DIM a(2) AS INTEGER\n"
                 "a(1) = 3\n"
                 "PRINT UBOUND(a%); a&(1)",
                 " 2 3\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "PRINT LEN(s!); s$",
                 " 3abc\n"));
    CHECK(prints("FUNCTION f(x AS INTEGER) AS INTEGER\n"
                 "  f% = x + 1\n"
                 "END FUNCTION\n"
                 "PRINT f(1)",
                 " 2\n"));
    CHECK(prints("FUNCTION f(x AS INTEGER) AS INTEGER\n"
                 "  RETURN% x + 1\n"
                 "END FUNCTION\n"
                 "PRINT f(1)",
                 " 2\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "DO% WHILE i < 2\n"
                 "  i += 1\n"
                 "LOOP%\n"
                 "PRINT i",
                 " 2\n"));
    CHECK(prints("DIM a AS INTEGER = 5\n"
                 "SELECT CASE% a\n"
                 "CASE% 5\n"
                 "  PRINT \"five\"\n"
                 "END% SELECT%",
                 "five\n"));
    CHECK(prints("PRINT 1: END% 0",
                 " 1\n"));
    CHECK(prints("DIM a AS INTEGER = 5\n"
                 "PRINT a; :PRINT \"x\"",
                 " 5x\n"));
    CHECK(prints("DIM a AS INTEGER = 5\n"
                 "PRINT a!;a#",
                 " 5 5\n"));
    CHECK(prints("DIM a AS DOUBLE = 2\n"
                 "a# += 1\n"
                 "a! *= 2\n"
                 "PRINT a",
                 " 6\n"));
    CHECK(prints("SUB q(BYREF x AS INTEGER)\n"
                 "  x = 9\n"
                 "END SUB\n"
                 "DIM a AS INTEGER\n"
                 "q a%\n"
                 "PRINT a",
                 " 9\n"));
    CHECK(prints("DIM a AS INTEGER = 5\n"
                 "PRINT -a%",
                 "-5\n"));
    CHECK(prints("DIM a% AS INTEGER, b& AS LONG\n"
                 "PRINT a; b",
                 " 0 0\n"));
    CHECK(prints("DIM AS STRING s$, t%\n"
                 "PRINT \"[\"; s; t; \"]\"",
                 "[]\n"));
}

/**
 * ENUMs inside a TYPE: Type.Enum, Type.name, record.name, and their names
 * alone inside the TYPE and its member procedures (probes against fbc).
 */
static void test_enums_in_types(void) {
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "    q\n"
                "  END ENUM\n"
                "  x AS K\n"
                "END TYPE\n"
                "PRINT q",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 8));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "    q\n"
                "  END ENUM\n"
                "  x AS K\n"
                "END TYPE\n"
                "DIM y AS K\n"
                "PRINT y",
                BASIC_ERR_EXPECTED_IDENTIFIER, 8));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "    q\n"
                 "  END ENUM\n"
                 "  x AS K\n"
                 "END TYPE\n"
                 "DIM y AS T.K = T.q\n"
                 "PRINT y; T.K.p",
                 " 3 2\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "    q\n"
                 "  END ENUM\n"
                 "  x AS K\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  PRINT q; K.p; T.q\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.s",
                 " 3 2 3\n"));
    CHECK(stops("TYPE T\n"
                "  ENUM K EXPLICIT\n"
                "    p = 2\n"
                "    q\n"
                "  END ENUM\n"
                "  x AS K\n"
                "END TYPE\n"
                "PRINT T.K.q\n"
                "PRINT T.q",
                BASIC_ERR_UNDEFINED_SYMBOL, 9));
    CHECK(prints("TYPE T\n"
                 "  ENUM\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT T.p",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    x = 2\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS K\n"
                 "END TYPE\n"
                 "SUB s OVERLOAD(v AS T.K)\n"
                 "  PRINT \"K\"\n"
                 "END SUB\n"
                 "SUB s(v AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "s r.x\n"
                 "s T.p",
                 "K\n"
                 "K\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "    q\n"
                 "  END ENUM\n"
                 "  x AS K = q\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "PRINT r.x",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS K\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "PRINT r.p",
                 " 2\n"));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "END TYPE\n"
                "PRINT T.p",
                BASIC_ERR_EMPTY_TYPE, 5));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  x AS K\n"
                "END TYPE\n"
                "PRINT T.K",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS K\n"
                 "  DECLARE SUB s(v AS K)\n"
                 "END TYPE\n"
                 "SUB T.s(v AS K)\n"
                 "  PRINT v\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.s(T.p)",
                 " 2\n"));
    CHECK(stops("TYPE B EXTENDS OBJECT\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  x AS K\n"
                "END TYPE\n"
                "TYPE D EXTENDS B\n"
                "  y AS K\n"
                "END TYPE\n"
                "DIM d AS D\n"
                "PRINT D.p; d.p",
                BASIC_ERR_DUPLICATED_DEFINITION, 10));
    CHECK(prints("ENUM K\n"
                 "  z = 9\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS K\n"
                 "END TYPE\n"
                 "DIM g AS K = z\n"
                 "PRINT g; T.p",
                 " 9 2\n"));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  ENUM K\n"
                "    q = 2\n"
                "  END ENUM\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(stops("TYPE T\n"
                "  ENUM x\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(prints("TYPE T\n"
                 "  CONST p = 1\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT T.p",
                 " 1\n"));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT T.K.zz",
                BASIC_ERR_UNDEFINED_SYMBOL, 7));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM y AS T.K = CAST(T.K, 5)\n"
                 "PRINT y",
                 " 5\n"));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "PRINT T.zz",
                BASIC_ERR_UNDEFINED_SYMBOL, 7));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  ENUM L\n"
                 "    p = 3\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT T.p",
                 " 2\n"));
    CHECK(prints("SUB s\n"
                 "  TYPE T\n"
                 "    ENUM K\n"
                 "      p = 2\n"
                 "    END ENUM\n"
                 "    x AS K\n"
                 "  END TYPE\n"
                 "  DIM r AS T\n"
                 "  PRINT T.p; r.x\n"
                 "END SUB\n"
                 "s",
                 " 2 0\n"));
    CHECK(prints("TYPE T\n"
                 "  CONST c = 5\n"
                 "  ENUM K\n"
                 "    p = c + 1\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT T.p",
                 " 6\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION f() AS T.K\n"
                 "  RETURN T.p\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  ENUM K\n"
                 "    p = 2\n"
                 "  END ENUM\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "PRINT r.K.p",
                 " 2\n"));
    CHECK(stops("TYPE T\n"
                "  ENUM K\n"
                "    p = 2\n"
                "  END ENUM\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM T AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
}

/**
 * Tests REDIM of what it cannot size again, as in fbc: an array DIM gave
 * bounds known before the program runs (EXPECTED VAR-LEN ARRAY), a name
 * that is no array or not seen (DEFAULT TYPES) and a field that is no
 * array sized later; and an array DIM sized with bounds known only as it
 * runs, which REDIM may size again, as fbc makes it dynamic.
 */
static void test_redim_fixed(void) {
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "REDIM a(3)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("DIM a AS INTEGER\n"
                "REDIM a(3)",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(stops("CONST c = 1\n"
                "REDIM c(3)",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "REDIM a(3) AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "REDIM PRESERVE a(3)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("REDIM zz(3)",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("SUB q()\n"
                "END SUB\n"
                "REDIM q(3)",
                BASIC_ERR_DEFAULT_TYPES, 3));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "REDIM f(3)",
                BASIC_ERR_DEFAULT_TYPES, 4));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "REDIM t(3)",
                BASIC_ERR_DEFAULT_TYPES, 4));
    CHECK(stops("DIM s AS STRING\n"
                "REDIM s(3)",
                BASIC_ERR_DEFAULT_TYPES, 2));
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "SUB p()\n"
                "  REDIM a(3)\n"
                "END SUB",
                BASIC_ERR_DEFAULT_TYPES, 3));
    CHECK(stops("DIM SHARED a(1) AS INTEGER\n"
                "SUB p()\n"
                "  REDIM a(3)\n"
                "END SUB",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 3));
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "REDIM a(3), b(2)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "REDIM b(2) AS INTEGER, a(3)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("DIM a(1 TO 2) AS STRING\n"
                "REDIM a(5)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("DIM a AS INTEGER\n"
                "REDIM a(3) AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DIM a(1) AS INTEGER\n"
                "DIM b() AS INTEGER\n"
                "REDIM b(2), a(3)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 3));
    CHECK(stops("TYPE t\n"
                "  x(1) AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS t\n"
                "REDIM r.x(3)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(prints("DIM n AS INTEGER = 5\n"
                 "DIM a(n) AS INTEGER\n"
                 "REDIM a(3)\n"
                 "PRINT UBOUND(a)",
                 " 3\n"));
    CHECK(stops("TYPE t\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS t\n"
                "REDIM r.y(3)",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(stops("TYPE t\n"
                "  x(1) AS INTEGER\n"
                "END TYPE\n"
                "DIM r AS t\n"
                "REDIM r.x(3) AS INTEGER",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 5));
    CHECK(prints("DIM n AS INTEGER = 5\n"
                 "DIM a(n) AS STRING\n"
                 "a(5) = \"x\"\n"
                 "REDIM PRESERVE a(7)\n"
                 "PRINT UBOUND(a); a(5); LEN(a(7))",
                 " 7x 0\n"));
    CHECK(prints("DIM n AS INTEGER = 1\n"
                 "DIM a(n, n) AS INTEGER\n"
                 "REDIM a(2, 3)\n"
                 "PRINT UBOUND(a, 2)",
                 " 3\n"));
    CHECK(prints("DIM n AS INTEGER = 1\n"
                 "DIM a(n) AS INTEGER\n"
                 "REDIM a(2) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 2\n"));
    CHECK(stops("DIM n AS INTEGER = 1\n"
                "DIM a(n) AS INTEGER\n"
                "REDIM a(2, 2)",
                BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 3));
    CHECK(prints("DIM n AS INTEGER = 1\n"
                 "DIM a(n) AS INTEGER\n"
                 "ERASE a\n"
                 "REDIM a(4)\n"
                 "PRINT UBOUND(a)",
                 " 4\n"));
}

/**
 * Tests the CONST qualifier, as in fbc: what is declared AS CONST type
 * (variables, arrays, parameters, fields, results) may be read but not
 * changed (CANNOT MODIFY A CONSTANT, and INVALID ASSIGNMENT where it is
 * passed BYREF to what is not CONST); a DIM of one needs a starting
 * value; a CONST member procedure's THIS is CONST, and a CONST record
 * calls only CONST ones. The outputs and errors come from fbc.
 */
static void test_const_qualifier(void) {
    CHECK(prints("DIM a AS CONST INTEGER = 5\n"
                 "PRINT a",
                 " 5\n"));
    CHECK(stops("DIM a AS CONST INTEGER = 5\n"
                "a = 6",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM a AS CONST INTEGER",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("TYPE u\n"
                "  x AS CONST INTEGER\n"
                "END TYPE\n"
                "DIM v AS u\n"
                "v.x = 1",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 5));
    CHECK(prints("FUNCTION f() AS CONST INTEGER\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 1\n"));
    CHECK(stops("SUB q(BYREF a AS INTEGER)\n"
                "END SUB\n"
                "SUB p(BYREF a AS CONST INTEGER)\n"
                "  q a\n"
                "END SUB",
                BASIC_ERR_INVALID_ASSIGNMENT, 4));
    CHECK(prints("SUB q(BYVAL a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "SUB p(BYREF a AS CONST INTEGER)\n"
                 "  q a\n"
                 "END SUB\n"
                 "p 3",
                 " 3\n"));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  a += 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("SUB p(a AS CONST INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "DIM k AS INTEGER = 2\n"
                 "p k",
                 " 2\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB setx()\n"
                 "  DECLARE CONST SUB show()\n"
                 "END TYPE\n"
                 "SUB t.setx()\n"
                 "  x = 1\n"
                 "END SUB\n"
                 "CONST SUB t.show()\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "SUB p(BYREF v AS CONST t)\n"
                 "  v.show\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "p a",
                 " 0\n"));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "SUB p(BYREF v AS CONST t)\n"
                "  v.setx\n"
                "END SUB",
                BASIC_ERR_NON_CONST_METHOD, 13));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM a AS CONST t\n"
                "a.show",
                BASIC_ERR_EXPECTED_INITIALIZER, 12));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM a AS CONST t\n"
                "a.setx",
                BASIC_ERR_EXPECTED_INITIALIZER, 12));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM a AS CONST t\n"
                "a.x = 3",
                BASIC_ERR_EXPECTED_INITIALIZER, 12));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "CONST SUB t.c()\n"
                "  THIS.x = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "CONST SUB t.c()\n"
                 "  DIM y AS INTEGER = x\n"
                 "  y = 4\n"
                 "  PRINT y\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.c",
                 " 4\n"));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB c()\n"
                "END TYPE\n"
                "CONST SUB t.c()\n"
                "END SUB",
                BASIC_ERR_CONST_SELF_NOT_IN_DECLARE, 5));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST STATIC SUB c()\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE STATIC CONST SUB c()\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST CONSTRUCTOR()\n"
                "END TYPE",
                BASIC_ERR_CONST_CONSTRUCTOR, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST VIRTUAL SUB c()\n"
                "END TYPE",
                BASIC_ERR_VIRTUAL_WITHOUT_RTTI, 3));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "CONST PROPERTY t.p AS INTEGER\n"
                 "  RETURN x\n"
                 "END PROPERTY\n"
                 "DIM a AS t\n"
                 "PRINT a.p",
                 " 0\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST OPERATOR CAST() AS INTEGER\n"
                 "END TYPE\n"
                 "CONST OPERATOR t.CAST() AS INTEGER\n"
                 "  RETURN 2\n"
                 "END OPERATOR\n"
                 "DIM a AS t\n"
                 "PRINT CINT(a)",
                 " 2\n"));
    CHECK(prints("SUB p(a AS CONST STRING)\n"
                 "  PRINT LEN(a)\n"
                 "END SUB\n"
                 "p \"abc\"",
                 " 3\n"));
    CHECK(stops("SUB p(a() AS CONST INTEGER)\n"
                "  a(0) = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  SWAP a, a\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  FOR a = 1 TO 2\n"
                "  NEXT\n"
                "END SUB",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  INPUT a\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("SUB p(BYREF a AS CONST STRING)\n"
                "  MID(a, 1, 1) = \"x\"\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DECLARE SUB p(BYREF a AS CONST INTEGER)\n"
                "SUB p(BYREF a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(prints("SUB p OVERLOAD (BYREF a AS CONST INTEGER)\n"
                 "  PRINT \"c\"\n"
                 "END SUB\n"
                 "SUB p(BYREF a AS INTEGER)\n"
                 "  PRINT \"m\"\n"
                 "END SUB\n"
                 "DIM k AS INTEGER\n"
                 "p k",
                 "m\n"));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "TYPE w\n"
                "  v AS t\n"
                "END TYPE\n"
                "SUB p(BYREF z AS CONST w)\n"
                "  z.v.x = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 16));
    CHECK(prints("DIM a(2) AS CONST INTEGER = {1, 2, 3}\n"
                 "PRINT a(1)",
                 " 2\n"));
    CHECK(stops("DIM a(2) AS CONST INTEGER = {1, 2, 3}\n"
                "a(1) = 5",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM a(2) AS CONST INTEGER",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("DIM a() AS CONST INTEGER",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("DIM a(2) AS CONST INTEGER = {1, 2, 3}\n"
                "ERASE a",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "READ a\n"
                "DATA 5",
                BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(stops("DIM s AS CONST STRING = \"x\"\n"
                "LINE INPUT s",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM s AS CONST STRING = \"abc\"\n"
                "LSET s = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM s AS CONST STRING = \"abc\"\n"
                "OPEN \"f.txt\" FOR INPUT AS #1\n"
                "INPUT #1, s",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "DIM b AS INTEGER\n"
                "SWAP b, a",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("DIM s AS CONST STRING = \"x\"\n"
                "s = \"y\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM s AS CONST STRING = \"x\"\n"
                "s += \"y\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("DIM AS CONST INTEGER a = 1, b = 2\n"
                 "PRINT a + b",
                 " 3\n"));
    CHECK(stops("DIM AS CONST INTEGER a = 1, b = 2\n"
                "b = 3",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "VAR b = a\n"
                "b = 4\n"
                "PRINT b",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(prints("DIM a AS CONST INTEGER = 1\n"
                 "DIM b AS INTEGER = a\n"
                 "b = 4\n"
                 "PRINT a; b",
                 " 1 4\n"));
    CHECK(prints("DIM s AS CONST STRING * 3 = \"abc\"\n"
                 "PRINT s",
                 "abc\n"));
    CHECK(stops("DIM s AS CONST STRING * 3 = \"abc\"\n"
                "s = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a AS CONST u = (1, 2)\n"
                 "PRINT a.x; a.y",
                 " 1 2\n"));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM a AS CONST u = (1, 2)\n"
                "DIM b AS u\n"
                "a = b",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 7));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM a AS CONST u = (1, 2)\n"
                "WITH a\n"
                "  .x = 1\n"
                "END WITH",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 7));
    CHECK(stops("TYPE w\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR w()\n"
                "  x = 3\n"
                "END CONSTRUCTOR\n"
                "DIM a AS CONST w\n"
                "PRINT a.x",
                BASIC_ERR_EXPECTED_INITIALIZER, 8));
    CHECK(prints("TYPE w\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR w(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "DIM a AS CONST w = w(4)\n"
                 "PRINT a.x",
                 " 4\n"));
    CHECK(prints("STATIC a AS CONST INTEGER = 1\n"
                 "PRINT a",
                 " 1\n"));
    CHECK(stops("SUB p()\n"
                "  STATIC a AS CONST INTEGER\n"
                "END SUB",
                BASIC_ERR_EXPECTED_INITIALIZER, 2));
    CHECK(stops("DIM SHARED a AS CONST INTEGER = 1\n"
                "SUB p()\n"
                "  a = 2\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(prints("TYPE v\n"
                 "  x AS CONST INTEGER = 3\n"
                 "END TYPE\n"
                 "DIM r AS v\n"
                 "PRINT r.x",
                 " 3\n"));
    CHECK(prints("TYPE v\n"
                 "  x AS CONST INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS v\n"
                 "DIM q AS v\n"
                 "r = q\n"
                 "PRINT r.x",
                 " 0\n"));
    CHECK(prints("SUB p(a() AS CONST INTEGER)\n"
                 "  PRINT a(0)\n"
                 "END SUB\n"
                 "DIM b(1) AS INTEGER\n"
                 "b(0) = 7\n"
                 "p b()",
                 " 7\n"));
    CHECK(stops("SUB p(a() AS INTEGER)\n"
                "  PRINT a(0)\n"
                "END SUB\n"
                "DIM b(1) AS CONST INTEGER = {1, 2}\n"
                "p b()",
                BASIC_ERR_INVALID_ASSIGNMENT, 5));
    CHECK(prints("FUNCTION f() AS CONST STRING\n"
                 "  RETURN \"hi\"\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 "hi\n"));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "FUNCTION f() AS CONST u\n"
                "  DIM r AS u\n"
                "  RETURN r\n"
                "END FUNCTION\n"
                "f().x = 1",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 9));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "FUNCTION f() AS CONST t\n"
                "  DIM r AS t\n"
                "  RETURN r\n"
                "END FUNCTION\n"
                "f().setx",
                BASIC_ERR_NON_CONST_METHOD, 16));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB setx()\n"
                 "  DECLARE CONST SUB show()\n"
                 "END TYPE\n"
                 "SUB t.setx()\n"
                 "  x = 1\n"
                 "END SUB\n"
                 "CONST SUB t.show()\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "FUNCTION f() AS CONST t\n"
                 "  DIM r AS t\n"
                 "  RETURN r\n"
                 "END FUNCTION\n"
                 "f().show",
                 " 0\n"));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "END SUB\n"
                "CONST SUB t.c()\n"
                "  setx\n"
                "END SUB",
                BASIC_ERR_NON_CONST_METHOD, 9));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB d()\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "CONST SUB t.d()\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "CONST SUB t.c()\n"
                 "  d\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.c",
                 "d\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST FUNCTION f() AS INTEGER\n"
                 "END TYPE\n"
                 "CONST FUNCTION t.f() AS INTEGER\n"
                 "  RETURN x + 1\n"
                 "END FUNCTION\n"
                 "DIM a AS t\n"
                 "PRINT a.f()",
                 " 1\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "SUB t.c()\n"
                 "END SUB",
                 ""));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST DESTRUCTOR()\n"
                "END TYPE",
                BASIC_ERR_CONST_DESTRUCTOR, 3));
    CHECK(stops("CONST SUB p()\n"
                "END SUB",
                BASIC_ERR_CONST_NON_MEMBER, 1));
    CHECK(stops("DECLARE CONST SUB p()",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("CONST FUNCTION f() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_CONST_NON_MEMBER, 1));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST OPERATOR LET(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONST OPERATOR t.LET(n AS INTEGER)\n"
                 "END OPERATOR",
                 ""));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "CONST OPERATOR +(a AS t, b AS t) AS INTEGER\n"
                "  RETURN 1\n"
                "END OPERATOR",
                BASIC_ERR_CONST_NON_MEMBER, 4));
    CHECK(prints("SUB p OVERLOAD (BYREF a AS CONST INTEGER)\n"
                 "  PRINT \"c\"\n"
                 "END SUB\n"
                 "SUB p(BYREF a AS INTEGER)\n"
                 "  PRINT \"m\"\n"
                 "END SUB\n"
                 "DIM k AS CONST INTEGER = 1\n"
                 "p k\n"
                 "p 5",
                 "c\n"
                 "m\n"));
    CHECK(stops("SUB p OVERLOAD (BYVAL a AS CONST INTEGER)\n"
                "END SUB\n"
                "SUB p(BYVAL a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB f()\n"
                "  DECLARE CONST SUB f()\n"
                "END TYPE\n"
                "SUB t.f()\n"
                "  PRINT \"m\"\n"
                "END SUB\n"
                "CONST SUB t.f()\n"
                "  PRINT \"c\"\n"
                "END SUB\n"
                "DIM a AS t\n"
                "a.f\n"
                "DIM b AS CONST t = t()\n"
                "b.f",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DECLARE FUNCTION f() AS CONST INTEGER\n"
                "FUNCTION f() AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(stops("DECLARE FUNCTION f() AS INTEGER\n"
                "FUNCTION f() AS CONST INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(stops("SUB p(BYVAL a AS CONST INTEGER)\n"
                "  a = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("SUB p(a AS CONST INTEGER = 4)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p",
                 " 4\n"));
    CHECK(stops("SUB p(a AS CONST STRING)\n"
                "  a = \"x\"\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("SUB p(BYREF x AS INTEGER)\n"
                "END SUB\n"
                "DIM a AS CONST INTEGER = 5\n"
                "p a",
                BASIC_ERR_INVALID_ASSIGNMENT, 4));
    CHECK(prints("SUB p(x AS INTEGER)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "DIM a AS CONST INTEGER = 5\n"
                 "p a",
                 " 5\n"));
    CHECK(stops("SUB p(x AS STRING)\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM a AS CONST STRING = \"s\"\n"
                "p a",
                BASIC_ERR_INVALID_ASSIGNMENT, 5));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "SUB p(r AS u)\n"
                "  PRINT r.x\n"
                "END SUB\n"
                "DIM a AS CONST u = (1, 2)\n"
                "p a",
                BASIC_ERR_INVALID_ASSIGNMENT, 9));
    CHECK(prints("TYPE u\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(BYVAL r AS u)\n"
                 "  PRINT r.x\n"
                 "END SUB\n"
                 "DIM a AS CONST u = (1, 2)\n"
                 "p a",
                 " 1\n"));
    CHECK(prints("PRINT CAST(CONST INTEGER, 5)",
                 " 5\n"));
    CHECK(prints("TYPE k AS CONST INTEGER\n"
                 "DIM x AS k = 1\n"
                 "PRINT x",
                 " 1\n"));
    CHECK(stops("TYPE k AS CONST INTEGER\n"
                "DIM x AS k = 1\n"
                "x = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("DIM a AS CONST CONST INTEGER = 1\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DIM a(2) AS CONST INTEGER = {1, 2, 3}\n"
                "FOR a(1) = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(stops("FOR i AS CONST INTEGER = 1 TO 3\n"
                "  PRINT i\n"
                "NEXT",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 1));
    CHECK(stops("TYPE v\n"
                "  x AS CONST INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB v.s()\n"
                "  x = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "CONST SUB t.c()\n"
                "  WITH THIS\n"
                "    .x = 1\n"
                "  END WITH\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 7));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB setx()\n"
                "  DECLARE CONST SUB show()\n"
                "END TYPE\n"
                "SUB t.setx()\n"
                "  x = 1\n"
                "END SUB\n"
                "CONST SUB t.show()\n"
                "  PRINT x\n"
                "END SUB\n"
                "CONST SUB t.c2()\n"
                "END SUB",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 12));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "STATIC SUB t.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "CONST SUB t.c()\n"
                 "  s\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.c",
                 "s\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "CONST SUB t.c()\n"
                 "  DIM y AS t = THIS\n"
                 "  y.x = 5\n"
                 "  PRINT y.x\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.c",
                 " 5\n"));
    CHECK(prints("DIM a AS CONST INTEGER = 5\n"
                 "DIM arr(a) AS INTEGER\n"
                 "PRINT UBOUND(arr)",
                 " 5\n"));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  LINE INPUT a\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("TYPE t EXTENDS OBJECT\n"
                "  DECLARE VIRTUAL SUB f()\n"
                "END TYPE\n"
                "SUB t.f()\n"
                "END SUB\n"
                "TYPE d EXTENDS t\n"
                "  DECLARE CONST SUB f() OVERRIDE\n"
                "END TYPE\n"
                "CONST SUB d.f()\n"
                "END SUB",
                BASIC_ERR_OVERRIDE_CONST, 7));
    CHECK(stops("TYPE t EXTENDS OBJECT\n"
                "  DECLARE CONST VIRTUAL SUB f()\n"
                "END TYPE\n"
                "CONST SUB t.f()\n"
                "END SUB\n"
                "TYPE d EXTENDS t\n"
                "  DECLARE SUB f() OVERRIDE\n"
                "END TYPE\n"
                "SUB d.f()\n"
                "END SUB",
                BASIC_ERR_OVERRIDE_NOT_CONST, 7));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "CONST SUB t.c()\n"
                "  THIS = THIS\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(stops("TYPE t\n"
                "  DECLARE CONST STATIC SUB c()\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST PROPERTY p(n AS INTEGER)\n"
                "END TYPE\n"
                "CONST PROPERTY t.p(n AS INTEGER)\n"
                "  x = n\n"
                "END PROPERTY",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR t()\n"
                "END CONSTRUCTOR",
                BASIC_ERR_CONST_CONSTRUCTOR, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONST CONSTRUCTOR t()\n"
                "END CONSTRUCTOR",
                BASIC_ERR_CONST_CONSTRUCTOR, 5));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "CONST SUB t.c()\n"
                "  x += 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(stops("TYPE t\n"
                "  x(2) AS INTEGER\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "CONST SUB t.c()\n"
                "  x(1) = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(prints("DIM a AS CONST INTEGER = 2\n"
                 "DIM b AS CONST INTEGER = a * 3\n"
                 "PRINT b",
                 " 6\n"));
    CHECK(stops("DIM a AS CONST INTEGER = 2\n"
                "CONST c = a",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM a AS CONST BOOLEAN = TRUE\n"
                 "PRINT a",
                 "true\n"));
    CHECK(prints("DIM a AS CONST INTEGER = 2.7\n"
                 "PRINT a",
                 " 3\n"));
}

/**
 * Tests more of the CONST qualifier, as in fbc: properties, operators and
 * CASTs on CONST records, DECLAREs that differ by CONST, overloads chosen
 * by it, VAR of a CONST value. An operation's result is not CONST here,
 * where fbc keeps its left operand's (docs/freebasic-bugs.md). The
 * outputs and errors come from fbc.
 */
static void test_const_qualifier_more(void) {
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "END TYPE\n"
                "PROPERTY t.p AS INTEGER\n"
                "  RETURN 1\n"
                "END PROPERTY\n"
                "DIM a AS CONST t = (1, 2)\n"
                "PRINT a.p",
                BASIC_ERR_NON_CONST_METHOD, 10));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "  DECLARE PROPERTY p(n AS INTEGER)\n"
                "END TYPE\n"
                "PROPERTY t.p(n AS INTEGER)\n"
                "END PROPERTY\n"
                "DIM a AS CONST t = (1, 2)\n"
                "a.p = 1",
                BASIC_ERR_NON_CONST_METHOD, 9));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "  DECLARE OPERATOR +=(n AS INTEGER)\n"
                "END TYPE\n"
                "OPERATOR t.+=(n AS INTEGER)\n"
                "END OPERATOR\n"
                "DIM a AS CONST t = (1, 2)\n"
                "a += 1",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 9));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR t.CAST() AS INTEGER\n"
                "  RETURN 2\n"
                "END OPERATOR\n"
                "DIM a AS CONST t = (1, 2)\n"
                "PRINT CINT(a)",
                BASIC_ERR_NON_CONST_METHOD, 10));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR +(BYREF a AS t, BYREF b AS t) AS INTEGER\n"
                "  RETURN 1\n"
                "END OPERATOR\n"
                "DIM a AS CONST t = (1, 2)\n"
                "PRINT a + a",
                BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(stops("TYPE k AS CONST INTEGER\n"
                "DIM x AS k",
                BASIC_ERR_EXPECTED_INITIALIZER, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "SUB t.c()\n"
                "  x = 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST PROPERTY p AS INTEGER\n"
                 "  DECLARE PROPERTY p(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONST PROPERTY t.p AS INTEGER\n"
                 "  RETURN x\n"
                 "END PROPERTY\n"
                 "PROPERTY t.p(n AS INTEGER)\n"
                 "  x = n\n"
                 "END PROPERTY\n"
                 "DIM a AS t\n"
                 "a.p = 3\n"
                 "PRINT a.p",
                 " 3\n"));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "  DECLARE OPERATOR FOR()\n"
                "  DECLARE OPERATOR NEXT(BYREF e AS t) AS INTEGER\n"
                "  DECLARE OPERATOR STEP()\n"
                "END TYPE\n"
                "OPERATOR t.FOR()\n"
                "END OPERATOR\n"
                "OPERATOR t.NEXT(BYREF e AS t) AS INTEGER\n"
                "  RETURN 0\n"
                "END OPERATOR\n"
                "OPERATOR t.STEP()\n"
                "END OPERATOR\n"
                "DIM e AS t\n"
                "FOR i AS CONST t = e TO e\n"
                "NEXT",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 16));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "CONST SUB t.c()\n"
                 "  PRINT THIS.x\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.x = 9\n"
                 "a.c",
                 " 9\n"));
    CHECK(prints("SUB p(BYREF a AS CONST INTEGER)\n"
                 "END SUB\n"
                 "DIM k AS INTEGER = 1\n"
                 "p k\n"
                 "p 3\n"
                 "p k + 1",
                 ""));
    CHECK(prints("SUB p(BYREF a AS CONST STRING)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p \"x\" + \"y\"",
                 "xy\n"));
    CHECK(stops("DECLARE SUB p(BYREF a AS INTEGER)\n"
                "SUB p(BYREF a AS CONST INTEGER)\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DECLARE SUB p(BYVAL a AS CONST INTEGER)\n"
                "SUB p(BYVAL a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DECLARE SUB p(a AS CONST STRING)\n"
                "SUB p(a AS STRING)\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s(BYREF a AS CONST INTEGER)\n"
                "END TYPE\n"
                "SUB t.s(BYREF a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 5));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "DIM a AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "INPUT a",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("TYPE u\n"
                 "  x AS CONST INTEGER = 1\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS u\n"
                 "r.y = 3\n"
                 "PRINT r.x; r.y",
                 " 1 3\n"));
    CHECK(prints("TYPE u\n"
                 "  x AS CONST STRING\n"
                 "END TYPE\n"
                 "DIM r AS u\n"
                 "PRINT LEN(r.x)",
                 " 0\n"));
    CHECK(stops("REDIM a(2) AS CONST INTEGER",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("DIM a() AS CONST INTEGER = {1}",
                BASIC_ERR_VAR_LEN_ARRAY_INITIALIZED, 1));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "MID(a, 1) = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  a = 2\n"
                "END SUB\n"
                "SUB q(BYREF a AS CONST INTEGER)\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB s()\n"
                "END TYPE\n"
                "SUB t.s()\n"
                "END SUB\n"
                "TYPE w\n"
                "  v AS t\n"
                "  DECLARE CONST SUB c()\n"
                "END TYPE\n"
                "CONST SUB w.c()\n"
                "  v.s\n"
                "END SUB",
                BASIC_ERR_NON_CONST_METHOD, 12));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB c()\n"
                 "END TYPE\n"
                 "CONST SUB t.c()\n"
                 "  DIM z AS INTEGER\n"
                 "  z = x\n"
                 "  PRINT z\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.c",
                 " 0\n"));
    CHECK(prints("DIM a AS CONST INTEGER = 4\n"
                 "DIM b AS INTEGER\n"
                 "b += a\n"
                 "PRINT b",
                 " 4\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(BYREF v AS CONST t)\n"
                 "  WITH v\n"
                 "    PRINT .x\n"
                 "  END WITH\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "p a",
                 " 0\n"));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  DIM b AS INTEGER\n"
                "  SWAP b, a\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("DIM AS CONST INTEGER a",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(prints("DIM a AS CONST INTEGER = 1, b AS INTEGER\n"
                 "b = 2\n"
                 "PRINT a; b",
                 " 1 2\n"));
    CHECK(prints("FUNCTION f(BYREF a AS CONST INTEGER) AS INTEGER\n"
                 "  RETURN a * 2\n"
                 "END FUNCTION\n"
                 "DIM k AS INTEGER = 4\n"
                 "PRINT f(k)",
                 " 8\n"));
    CHECK(stops("SUB p(BYREF a AS CONST INTEGER)\n"
                "  a += 1\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONST SUB c()\n"
                 "  DECLARE CONST SUB c(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONST SUB t.c()\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "CONST SUB t.c(n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "a.c\n"
                 "a.c 2",
                 "a\n"
                 " 2\n"));
    CHECK(stops("FUNCTION f() AS CONST INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "SUB p(BYREF x AS INTEGER)\n"
                "END SUB\n"
                "p f()",
                BASIC_ERR_INVALID_ASSIGNMENT, 6));
    CHECK(stops("FUNCTION f() AS CONST INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "VAR b = f()\n"
                "b = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 5));
    CHECK(stops("VAR b = CAST(CONST INTEGER, 5)\n"
                "b = 2\n"
                "PRINT b",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(prints("SUB p OVERLOAD (BYREF a AS INTEGER)\n"
                 "  PRINT \"m\"\n"
                 "END SUB\n"
                 "SUB p(BYVAL a AS LONG)\n"
                 "  PRINT \"l\"\n"
                 "END SUB\n"
                 "DIM k AS CONST INTEGER = 1\n"
                 "p k",
                 "l\n"));
    CHECK(prints("SUB p OVERLOAD (BYVAL a AS INTEGER)\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB p(BYVAL a AS LONG)\n"
                 "  PRINT \"l\"\n"
                 "END SUB\n"
                 "DIM k AS CONST INTEGER = 1\n"
                 "p k",
                 "i\n"));
    CHECK(stops("SUB p OVERLOAD (BYREF a AS INTEGER)\n"
                "  PRINT \"m\"\n"
                "END SUB\n"
                "SUB p(BYREF a AS STRING)\n"
                "  PRINT \"s\"\n"
                "END SUB\n"
                "DIM k AS CONST INTEGER = 1\n"
                "p k",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 8));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(BYREF v AS CONST t)\n"
                 "  DIM w AS t = v\n"
                 "  w.x = 3\n"
                 "  PRINT w.x\n"
                 "END SUB\n"
                 "DIM a AS t\n"
                 "p a",
                 " 3\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(BYREF o AS t)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR t()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR t(BYREF o AS t)\n"
                 "END CONSTRUCTOR\n"
                 "DIM a AS CONST t = t()\n"
                 "DIM b AS t = a",
                 ""));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE OPERATOR LET(BYREF o AS t)\n"
                 "END TYPE\n"
                 "OPERATOR t.LET(BYREF o AS t)\n"
                 "END OPERATOR\n"
                 "DIM a AS CONST t = (1)\n"
                 "DIM b AS t\n"
                 "b = a",
                 ""));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a AS CONST t = (1, 2)\n"
                 "DIM b AS t\n"
                 "b = a\n"
                 "PRINT b.x",
                 " 1\n"));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "SUB p(BYREF v AS CONST t)\n"
                "  SWAP v.x, v.y\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(stops("DIM a AS CONST INTEGER = 1\n"
                "DIM s AS STRING = \"a\"\n"
                "SWAP a, s",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM a(1) AS CONST t = {(1, 2), (3, 4)}\n"
                "PRINT a(1).y\n"
                "a(0).x = 1",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 7));
    CHECK(prints("SUB p(BYREF a AS CONST INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "DIM b(1) AS CONST INTEGER = {4, 5}\n"
                 "p b(1)",
                 " 5\n"));
    CHECK(stops("SUB p(a() AS CONST INTEGER)\n"
                "  PRINT UBOUND(a)\n"
                "  ERASE a\n"
                "END SUB",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(prints("DIM a AS CONST STRING = \"x\"\n"
                 "PRINT a & \"y\"; LEN(a)",
                 "xy 1\n"));
    CHECK(prints("DIM a AS CONST INTEGER = 3\n"
                 "SELECT CASE a\n"
                 "CASE 3\n"
                 "  PRINT \"t\"\n"
                 "END SELECT",
                 "t\n"));
    CHECK(prints("SUB p(BYREF x AS INTEGER)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "DIM a AS CONST INTEGER = 1\n"
                 "DIM n AS INTEGER = 2\n"
                 "p n + a",
                 " 3\n"));
    CHECK(stops("SUB p(BYREF x AS INTEGER)\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM a AS CONST INTEGER = 1\n"
                "DIM n AS INTEGER = 2\n"
                "p (a)",
                BASIC_ERR_INVALID_ASSIGNMENT, 6));
    CHECK(stops("SUB p(BYREF x AS INTEGER)\n"
                "  PRINT x\n"
                "END SUB\n"
                "DIM a AS CONST INTEGER = 1\n"
                "DIM n AS INTEGER = 2\n"
                "p CAST(CONST INTEGER, n)",
                BASIC_ERR_INVALID_ASSIGNMENT, 6));
    CHECK(stops("DIM s AS CONST STRING = \"s\"\n"
                "VAR t = s\n"
                "t = \"x\"",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 3));
    CHECK(stops("TYPE u\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM a AS CONST u = (1)\n"
                "VAR b = a\n"
                "b.x = 2",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 6));
    CHECK(prints("DIM a AS CONST INTEGER = 1\n"
                 "DIM n AS INTEGER = 2\n"
                 "VAR b = a + n\n"
                 "b = 4\n"
                 "PRINT b",
                 " 4\n"));
    CHECK(prints("SUB p(BYREF x AS INTEGER)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "DIM a AS CONST INTEGER = 1\n"
                 "DIM n AS INTEGER = 2\n"
                 "p a + n\n"
                 "p -a",
                 " 3\n"
                 "-1\n"));
}

/**
 * Tests what may follow a procedure's name and parameters, as in fbc:
 * STATIC (its variables keep their values from call to call), ALIAS and
 * the calling conventions, which must match the DECLARE's; and the
 * starting values of STATIC variables, which must be constants. The
 * outputs come from fbc.
 */
static void test_procedure_attributes(void) {
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM n AS INTEGER\n"
                 "  n += 1\n"
                 "  PRINT n;\n"
                 "END SUB\n"
                 "p\n"
                 "p\n"
                 "p",
                 " 1 2 3"));
    CHECK(prints("FUNCTION f() AS INTEGER STATIC\n"
                 "  DIM n AS INTEGER\n"
                 "  n += 2\n"
                 "  RETURN n\n"
                 "END FUNCTION\n"
                 "PRINT f(); f()",
                 " 2 4\n"));
    CHECK(prints("SUB p(a AS INTEGER) STATIC\n"
                 "  DIM s AS STRING\n"
                 "  s &= STR(a)\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "p 1\n"
                 "p 2",
                 "1\n"
                 "12\n"));
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM a(3) AS INTEGER\n"
                 "  a(1) += 1\n"
                 "  PRINT a(1);\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 2"));
    CHECK(prints("SUB p STATIC\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("SUB p ALIAS \"q\" ()\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("DECLARE SUB p ALIAS \"q\" ()\n"
                 "SUB p ALIAS \"q\" ()\n"
                 "  PRINT 2\n"
                 "END SUB\n"
                 "p",
                 " 2\n"));
    CHECK(prints("FUNCTION f ALIAS \"g\" () AS INTEGER\n"
                 "  RETURN 3\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 3\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE OPERATOR CAST() AS INTEGER\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t.m() STATIC\n"
                 "  DIM n AS INTEGER\n"
                 "  n += 1\n"
                 "  PRINT n;\n"
                 "END SUB\n"
                 "CONSTRUCTOR t()\n"
                 "END CONSTRUCTOR\n"
                 "OPERATOR t.CAST() AS INTEGER\n"
                 "  RETURN 1\n"
                 "END OPERATOR\n"
                 "PROPERTY t.p AS INTEGER\n"
                 "  RETURN 1\n"
                 "END PROPERTY\n"
                 "DIM a AS t\n"
                 "a.m\n"
                 "a.m",
                 " 1 2"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE OPERATOR CAST() AS INTEGER\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "CONSTRUCTOR t() STATIC\n"
                 "END CONSTRUCTOR\n"
                 "SUB t.m()\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE OPERATOR CAST() AS INTEGER\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR t.CAST() AS INTEGER STATIC\n"
                 "  RETURN 1\n"
                 "END OPERATOR",
                 ""));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE OPERATOR CAST() AS INTEGER\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "PROPERTY t.p AS INTEGER STATIC\n"
                 "  RETURN 1\n"
                 "END PROPERTY",
                 ""));
    CHECK(prints("SUB p OVERLOAD () STATIC\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM a AS INTEGER = 5\n"
                 "  a += 1\n"
                 "  PRINT a;\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 6 7"));
    CHECK(prints("SUB p() STATIC\n"
                 "  STATIC a AS INTEGER\n"
                 "  a += 1\n"
                 "  PRINT a;\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 2"));
    CHECK(prints("SUB p() STATIC\n"
                 "  REDIM a(3) AS INTEGER\n"
                 "  a(1) += 1\n"
                 "  PRINT a(1);\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 2"));
    CHECK(prints("SUB p() STATIC\n"
                 "  VAR a = 1\n"
                 "  a += 1\n"
                 "  PRINT a;\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 2 3"));
    CHECK(prints("SUB p() STATIC\n"
                 "  FOR i AS INTEGER = 1 TO 2\n"
                 "    DIM k AS INTEGER\n"
                 "    k += 1\n"
                 "    PRINT k;\n"
                 "  NEXT\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 2 3 4"));
    CHECK(prints("SUB p CDECL ()\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("SUB p STDCALL ALIAS \"q\" ()\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("SUB p OVERLOAD ALIAS \"q\" ()\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("DECLARE SUB p ALIAS \"q\" ()\n"
                 "SUB p ()\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("DECLARE SUB p ()\n"
                 "SUB p ALIAS \"q\" ()\n"
                 "END SUB",
                 ""));
    CHECK(prints("FUNCTION f ALIAS \"g\" (a AS INTEGER) AS INTEGER STATIC\n"
                 "  RETURN a\n"
                 "END FUNCTION\n"
                 "PRINT f(2)",
                 " 2\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE OPERATOR CAST() AS INTEGER\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t.m ALIAS \"zz\" ()\n"
                 "END SUB",
                 ""));
    CHECK(prints("SUB p() STATIC EXPORT\n"
                 "END SUB",
                 ""));
    CHECK(prints("DECLARE SUB p  ()\n"
                 "SUB p STDCALL ()\n"
                 "END SUB",
                 ""));
    CHECK(prints("DECLARE SUB p CDECL ()\n"
                 "SUB p  ()\n"
                 "END SUB",
                 ""));
    CHECK(prints("DIM thiscall AS INTEGER",
                 ""));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR CDECL ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR t CDECL ()\n"
                 "  PRINT 1\n"
                 "END CONSTRUCTOR\n"
                 "DIM a AS t",
                 " 1\n"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE OPERATOR CAST CDECL () AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR t.CAST CDECL () AS INTEGER\n"
                 "  RETURN 3\n"
                 "END OPERATOR\n"
                 "DIM a AS t\n"
                 "PRINT CINT(a)",
                 " 3\n"));
    CHECK(prints("SUB p ALIAS \"q\"\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("SUB p STATIC\n"
                 "  DIM n AS INTEGER\n"
                 "  n+=1\n"
                 "  PRINT n;\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 2"));
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM a() AS INTEGER\n"
                 "  REDIM a(3)\n"
                 "  a(1) += 1\n"
                 "  PRINT a(1);\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 1"));
    CHECK(prints("SUB p() STATIC\n"
                 "  REDIM a(3) AS INTEGER\n"
                 "  a(1) += 1\n"
                 "  REDIM a(3)\n"
                 "  a(1) += 1\n"
                 "  PRINT a(1);\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 1"));
    CHECK(prints("SUB p(n AS INTEGER) STATIC\n"
                 "  REDIM a(n) AS INTEGER\n"
                 "  PRINT UBOUND(a);\n"
                 "END SUB\n"
                 "p 2\n"
                 "p 5",
                 " 2 2"));
    CHECK(prints("SUB p(n AS INTEGER) STATIC\n"
                 "  DIM a(n) AS INTEGER\n"
                 "  a(1) += 1\n"
                 "  PRINT UBOUND(a); a(1);\n"
                 "END SUB\n"
                 "p 2\n"
                 "p 5",
                 " 2 1 2 2"));
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM AS INTEGER x = 1, y = 2\n"
                 "  x += 1\n"
                 "  y += 1\n"
                 "  PRINT x; y;\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 2 3 3 4"));
    CHECK(prints("SUB r(n AS INTEGER) STATIC\n"
                 "  DIM d AS INTEGER\n"
                 "  d += 1\n"
                 "  IF n > 0 THEN r(n - 1)\n"
                 "  PRINT d;\n"
                 "END SUB\n"
                 "r 2",
                 " 3 3 3"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR t()\n"
                 "  PRINT \"d\";\n"
                 "END DESTRUCTOR\n"
                 "SUB p() STATIC\n"
                 "  DIM a AS t\n"
                 "  PRINT \"p\";\n"
                 "END SUB\n"
                 "p\n"
                 "p\n"
                 "PRINT \"e\";",
                 "pped"));
    CHECK(prints("TYPE t\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p() STATIC\n"
                 "  DIM a AS t = (4)\n"
                 "  a.x += 1\n"
                 "  PRINT a.x;\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 5 6"));
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM a(1) AS INTEGER = {1, 2}\n"
                 "  a(0) += 1\n"
                 "  PRINT a(0);\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 2 3"));

    /* The errors fbc gives. */
    CHECK(stops("DECLARE SUB p() STATIC\n"
                "SUB p() STATIC\n"
                "  PRINT 1\n"
                "END SUB\n"
                "p",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SUB p ALIAS q ()\n"
                "END SUB",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DECLARE SUB p ALIAS \"q\" ()\n"
                "SUB p ALIAS \"r\" ()\n"
                "END SUB",
                BASIC_ERR_ALIAS_MISMATCH, 2));
    CHECK(stops("SUB p ALIAS \"\" ()\n"
                "END SUB",
                BASIC_ERR_EMPTY_ALIAS, 1));
    CHECK(stops("DECLARE SUB p CDECL ()\n"
                "SUB p STDCALL ()\n"
                "END SUB",
                BASIC_ERR_CALLING_CONVENTION_MISMATCH, 2));
    CHECK(stops("DECLARE SUB p  ()\n"
                "SUB p CDECL ()\n"
                "END SUB",
                BASIC_ERR_CALLING_CONVENTION_MISMATCH, 2));
    CHECK(stops("DIM cdecl AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM stdcall AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM pascal AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM alias AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM export AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DECLARE SUB p ALIAS \"q\" ()\n"
                "SUB p ALIAS \"Q\" ()\n"
                "END SUB",
                BASIC_ERR_ALIAS_MISMATCH, 2));
    CHECK(stops("DECLARE SUB p CDECL ALIAS \"q\" ()\n"
                "SUB p STDCALL ALIAS \"r\" ()\n"
                "END SUB",
                BASIC_ERR_ALIAS_MISMATCH, 2));
    CHECK(stops("DECLARE FUNCTION f CDECL () AS INTEGER\n"
                "FUNCTION f STDCALL () AS LONG\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB m CDECL ()\n"
                "END TYPE\n"
                "SUB t.m STDCALL ()\n"
                "END SUB",
                BASIC_ERR_CALLING_CONVENTION_MISMATCH, 5));
    CHECK(stops("SUB p CDECL CDECL ()\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SUB p ALIAS \"a\" ALIAS \"b\" ()\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SUB p() STATIC\n"
                "  VAR s = \"a\"\n"
                "  s &= \"b\"\n"
                "  PRINT s;\n"
                "END SUB\n"
                "p\n"
                "p",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(stops("SUB p(k AS INTEGER) STATIC\n"
                "  VAR s = k\n"
                "  s += 1\n"
                "  PRINT s;\n"
                "END SUB\n"
                "p 5\n"
                "p 9",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("SUB p()\n"
                "  STATIC s AS STRING = \"a\"\n"
                "END SUB",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(stops("SUB p(k AS INTEGER)\n"
                "  STATIC a AS INTEGER = k\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("STATIC s AS STRING = \"a\"\n"
                "PRINT s",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(stops("DIM k AS INTEGER = 2\n"
                "STATIC a AS INTEGER = k\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("SUB p(k AS INTEGER) STATIC\n"
                "  DIM a AS INTEGER = k\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("SUB p() STATIC\n"
                "  DIM s AS STRING = \"x\"\n"
                "END SUB",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
}

/**
 * Tests a TYPE's FIELD = n, which packs nothing here but is checked as fbc
 * checks it. The outputs come from fbc.
 */
static void test_field_alignment(void) {
    CHECK(prints("TYPE t FIELD = 1\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 3\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 0\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 16\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = -1\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 1.5\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("CONST n = 2\n"
                 "TYPE t FIELD = n\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 1 + 1\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t EXTENDS OBJECT FIELD = 1\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE b\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE t EXTENDS b FIELD = 2\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "DIM v AS t\n"
                 "v.x = 3\n"
                 "PRINT v.x",
                 " 3\n"));
    CHECK(prints("TYPE t FIELD = 2\n"
                 "  a AS BYTE\n"
                 "  b AS LONG\n"
                 "END TYPE\n"
                 "DIM v AS t\n"
                 "v.a = 1\n"
                 "v.b = 2\n"
                 "PRINT v.a; v.b",
                 " 1 2\n"));
    CHECK(prints("TYPE t field = 1\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 65\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t FIELD = 2147483648\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE t\n"
                 "  field AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS t\n"
                 "v.field = 2\n"
                 "PRINT v.field",
                 " 2\n"));
    CHECK(prints("TYPE t FIELD = (2)\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));

    /* The errors fbc gives. */
    CHECK(stops("TYPE t FIELD = \"a\"\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("DIM n AS INTEGER = 2\n"
                "TYPE t FIELD = n\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("TYPE t FIELD =\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("TYPE t FIELD\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("TYPE t FIELD = 1 EXTENDS OBJECT\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("TYPE t FIELD = 1 AS INTEGER",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM field AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("TYPE t FIELD = 1 FIELD = 2\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
}

/**
 * Tests the errors for a block end where it ends nothing: inside a block,
 * that block's own end is expected, as fbc says. The errors come from
 * fbc.
 */
static void test_misplaced_ends(void) {
    CHECK(prints("IF 1 THEN PRINT 1: END IF",
                 " 1\n"));
    CHECK(prints("IF 1 THEN PRINT 1 ELSE PRINT 2: END IF",
                 " 1\n"));

    CHECK(stops("SUB p()\n"
                "END FUNCTION",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_FUNCTION, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "OPERATOR t.CAST() AS INTEGER\n"
                "  RETURN 1\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OPERATOR, 10));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "PROPERTY t.p AS INTEGER\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_EXPECTED_END_PROPERTY, 10));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR t()\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_CONSTRUCTOR, 9));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR t()\n"
                "END CONSTRUCTOR",
                BASIC_ERR_EXPECTED_END_DESTRUCTOR, 9));
    CHECK(stops("SUB p()\n"
                "  IF 1 THEN\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_END_IF, 3));
    CHECK(stops("SUB p()\n"
                "  FOR i AS INTEGER = 1 TO 2\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_NEXT, 3));
    CHECK(stops("IF 1 THEN\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("IF 1 THEN\n"
                "END SELECT",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("FOR i AS INTEGER = 1 TO 2\n"
                "END IF",
                BASIC_ERR_EXPECTED_NEXT, 2));
    CHECK(stops("DO\n"
                "END IF",
                BASIC_ERR_EXPECTED_LOOP, 2));
    CHECK(stops("WHILE 1\n"
                "END IF",
                BASIC_ERR_EXPECTED_WEND, 2));
    CHECK(stops("SELECT CASE 1\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_SELECT, 2));
    CHECK(stops("SCOPE\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_SCOPE, 2));
    CHECK(stops("IF 1 THEN\n"
                "END SCOPE",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("IF 1 THEN\n"
                "END WITH",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_TYPE, 3));
    CHECK(stops("SUB p()\n"
                "  SCOPE\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_END_SCOPE, 3));
    CHECK(stops("SUB p()\n"
                "  SELECT CASE 1\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_END_SELECT, 3));
    CHECK(stops("SUB p()\n"
                "END TYPE",
                BASIC_ERR_ILLEGAL_END, 2));
    CHECK(stops("SUB p()\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_FUNCTION, 2));
    CHECK(stops("SUB p()\n"
                "END SCOPE",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("SUB p()\n"
                "END SELECT",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "  DECLARE PROPERTY p AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "OPERATOR t.CAST() AS INTEGER\n"
                "  RETURN 1\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_OPERATOR, 10));
    CHECK(stops("SUB p()\n"
                "  IF 1 THEN\n"
                "  END FUNCTION",
                BASIC_ERR_EXPECTED_END_IF, 3));
    CHECK(stops("END IF",
                BASIC_ERR_END_IF_WITHOUT_IF, 1));
    CHECK(stops("END SUB",
                BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
    CHECK(stops("END FUNCTION",
                BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
    CHECK(stops("SUB p()\n"
                "  DO\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_LOOP, 3));
    CHECK(stops("SUB p()\n"
                "  WHILE 1\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_WEND, 3));
    CHECK(stops("SUB p()\n"
                "END OPERATOR",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("SUB p()\n"
                "END PROPERTY",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("SUB p()\n"
                "END CONSTRUCTOR",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("END TYPE",
                BASIC_ERR_ILLEGAL_END, 1));
    CHECK(stops("IF 1 THEN\n"
                "END TYPE",
                BASIC_ERR_ILLEGAL_END, 2));
    CHECK(stops("IF 1 THEN\n"
                "NEXT",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("FOR i AS INTEGER = 1 TO 2\n"
                "LOOP",
                BASIC_ERR_EXPECTED_NEXT, 2));
    CHECK(stops("SUB p()\n"
                "NEXT",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("SELECT CASE 1\n"
                "NEXT",
                BASIC_ERR_EXPECTED_END_SELECT, 2));
    CHECK(stops("IF 1 THEN\n"
                "CASE 1",
                BASIC_ERR_CASE_WITHOUT_SELECT, 2));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_TYPE, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "NEXT",
                BASIC_ERR_SYNTAX, 3));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "END",
                BASIC_ERR_EXPECTED_END_TYPE, 3));
    CHECK(stops("SUB p()\n"
                "  IF 1 THEN\n"
                "  ELSE\n"
                "  END SUB",
                BASIC_ERR_EXPECTED_END_IF, 4));
    CHECK(stops("SELECT CASE 1\n"
                "CASE 1\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_SELECT, 3));
    CHECK(stops("SUB p()\n"
                "WEND",
                BASIC_ERR_EXPECTED_END_SUB, 2));
    CHECK(stops("DO\n"
                "WEND",
                BASIC_ERR_EXPECTED_LOOP, 2));
    CHECK(stops("WHILE 1\n"
                "LOOP",
                BASIC_ERR_EXPECTED_WEND, 2));
    CHECK(stops("IF 1 THEN\n"
                "ELSE\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_IF, 3));
    CHECK(stops("SUB p()\n"
                "  IF 1 THEN PRINT 1 ELSE END SUB",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("IF 1 THEN\n"
                "  PRINT 1: END SUB",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("SUB p()\n"
                "ELSE",
                BASIC_ERR_ELSE_WITHOUT_IF, 2));
    CHECK(stops("END WITH",
                BASIC_ERR_END_WITH_WITHOUT_WITH, 1));
    CHECK(stops("END SCOPE",
                BASIC_ERR_END_SCOPE_WITHOUT_SCOPE, 1));
    CHECK(stops("END SELECT",
                BASIC_ERR_END_SELECT_WITHOUT_SELECT, 1));
    CHECK(stops("TYPE t\n"
                "  x AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB t.m()\n"
                "END TYPE",
                BASIC_ERR_ILLEGAL_END, 6));
    CHECK(stops("FOR i AS INTEGER = 1 TO 2: IF i = 2 THEN NEXT",
                BASIC_ERR_EXPECTED_END_IF, 1));
    CHECK(stops("DO: IF 1 THEN LOOP",
                BASIC_ERR_EXPECTED_END_IF, 1));
    CHECK(stops("SUB p()\n"
                "  IF 1 THEN END FUNCTION\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("IF 1 THEN ELSE END SELECT",
                BASIC_ERR_EXPECTED_END_IF, 1));
    CHECK(stops("SELECT CASE 1\n"
                "PRINT 1\n"
                "END SELECT",
                BASIC_ERR_STATEMENT_BEFORE_CASE, 2));
    CHECK(stops("SELECT CASE 1\n"
                "END IF",
                BASIC_ERR_EXPECTED_END_SELECT, 2));
    CHECK(stops("SELECT CASE 1\n"
                "LOOP",
                BASIC_ERR_EXPECTED_END_SELECT, 2));
    CHECK(stops("SUB p()\n"
                "  SELECT CASE 1\n"
                "  END FUNCTION",
                BASIC_ERR_EXPECTED_END_SELECT, 3));
    CHECK(stops("END CONSTRUCTOR",
                BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
    CHECK(stops("END OPERATOR",
                BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
    CHECK(stops("END PROPERTY",
                BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
    CHECK(stops("END DESTRUCTOR",
                BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
    CHECK(stops("IF 1 THEN\n"
                "END CONSTRUCTOR",
                BASIC_ERR_EXPECTED_END_IF, 2));
    CHECK(stops("IF 1 THEN CASE 1",
                BASIC_ERR_CASE_WITHOUT_SELECT, 1));
}

/**
 * Tests arguments converted to a record parameter's TYPE, among overloads
 * too: by a constructor of the TYPE that takes the value, or by a CAST of
 * the argument's TYPE, ranked as fbc ranks them. The outputs come from
 * fbc.
 */
static void test_record_conversions(void) {
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p(v AS a)\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "p 5",
                 " 5\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT \"a\"; v.x\n"
                 "END SUB\n"
                 "SUB p(s AS STRING)\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "p 5",
                 "a 5\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT \"a\"; v.x\n"
                 "END SUB\n"
                 "SUB p(d AS DOUBLE)\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "p 5",
                 "d\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "TYPE b\n"
                 "  y AS INTEGER\n"
                 "  DECLARE OPERATOR CAST() AS a\n"
                 "END TYPE\n"
                 "OPERATOR b.CAST() AS a\n"
                 "  RETURN a(y * 10)\n"
                 "END OPERATOR\n"
                 "SUB p(v AS a)\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "DIM w AS b\n"
                 "w.y = 3\n"
                 "p w",
                 " 30\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "TYPE b\n"
                 "  y AS INTEGER\n"
                 "  DECLARE OPERATOR CAST() AS a\n"
                 "END TYPE\n"
                 "OPERATOR b.CAST() AS a\n"
                 "  RETURN a(y * 10)\n"
                 "END OPERATOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT \"a\"; v.x\n"
                 "END SUB\n"
                 "SUB p(s AS STRING)\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "DIM w AS b\n"
                 "w.y = 3\n"
                 "p w",
                 "a 30\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "FUNCTION f OVERLOAD (v AS a) AS INTEGER\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "FUNCTION f(v AS INTEGER) AS INTEGER\n"
                 "  RETURN 2\n"
                 "END FUNCTION\n"
                 "PRINT f(5); f(a(1))",
                 " 2 1\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p(BYREF v AS a)\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "p 5",
                 " 5\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (BYREF v AS a)\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "SUB p(s AS STRING)\n"
                 "END SUB\n"
                 "p 5",
                 " 5\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "SUB p(s AS STRING)\n"
                 "END SUB\n"
                 "p 5.7",
                 " 6\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "SUB p(s AS STRING)\n"
                 "END SUB\n"
                 "p \"x\"",
                 ""));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT \"a\"; v.x\n"
                 "END SUB\n"
                 "SUB p(s AS STRING)\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "DIM n AS LONG = 3\n"
                 "p n",
                 "a 3\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "TYPE h\n"
                 "  DECLARE SUB m OVERLOAD (v AS a)\n"
                 "  DECLARE SUB m(s AS STRING)\n"
                 "  z AS INTEGER\n"
                 "END TYPE\n"
                 "SUB h.m(v AS a)\n"
                 "  PRINT \"a\"; v.x\n"
                 "END SUB\n"
                 "SUB h.m(s AS STRING)\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "DIM q AS h\n"
                 "q.m 4",
                 "a 4\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "OPERATOR + (l AS a, r AS a) AS a\n"
                 "  RETURN a(l.x + r.x)\n"
                 "END OPERATOR\n"
                 "DIM v AS a = 2\n"
                 "DIM w AS a = v + 5\n"
                 "PRINT w.x",
                 " 7\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "OPERATOR + (l AS a, r AS a) AS a\n"
                 "  RETURN a(l.x + r.x)\n"
                 "END OPERATOR\n"
                 "DIM w AS a = 3 + 5\n"
                 "PRINT w.x",
                 " 8\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "TYPE b\n"
                 "  y AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(v AS a)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR b(v AS a)\n"
                 "  y = v.x + 1\n"
                 "END CONSTRUCTOR\n"
                 "SUB p(w AS b)\n"
                 "  PRINT w.y\n"
                 "END SUB\n"
                 "p a(5)",
                 " 6\n"));
    CHECK(prints("TYPE a\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR a()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR a(n AS INTEGER)\n"
                 "  x = n\n"
                 "END CONSTRUCTOR\n"
                 "SUB p OVERLOAD (v AS a)\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "SUB p(v AS LONG)\n"
                 "  PRINT \"l\"\n"
                 "END SUB\n"
                 "DIM d AS DOUBLE = 2.5\n"
                 "p d",
                 "l\n"));

    /* The errors fbc gives. */
    CHECK(stops("TYPE a\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR a()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR a(n AS INTEGER)\n"
                "  x = n\n"
                "END CONSTRUCTOR\n"
                "TYPE c\n"
                "  z AS INTEGER\n"
                "  DECLARE OPERATOR CAST() AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR c.CAST() AS INTEGER\n"
                "  RETURN 7\n"
                "END OPERATOR\n"
                "SUB p OVERLOAD (v AS a)\n"
                "  PRINT \"a\"; v.x\n"
                "END SUB\n"
                "SUB p(s AS STRING)\n"
                "  PRINT \"s\"\n"
                "END SUB\n"
                "DIM w AS c\n"
                "p w",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 25));
    CHECK(stops("TYPE a\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR a()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR a(n AS INTEGER)\n"
                "  x = n\n"
                "END CONSTRUCTOR\n"
                "SUB p OVERLOAD (v AS a)\n"
                "  PRINT \"a\"\n"
                "END SUB\n"
                "SUB p(v AS a, n AS INTEGER = 0)\n"
                "  PRINT \"b\"\n"
                "END SUB\n"
                "p 5",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 17));
    CHECK(stops("TYPE a\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR a()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR a(n AS INTEGER)\n"
                "  x = n\n"
                "END CONSTRUCTOR\n"
                "TYPE d\n"
                "  q AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR d(n AS INTEGER)\n"
                "  q = n + 100\n"
                "END CONSTRUCTOR\n"
                "SUB p OVERLOAD (v AS a)\n"
                "  PRINT \"a\"\n"
                "END SUB\n"
                "SUB p(v AS d)\n"
                "  PRINT \"d\"\n"
                "END SUB\n"
                "p 5",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 24));
    CHECK(stops("TYPE a\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR a()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR a(n AS INTEGER)\n"
                "  x = n\n"
                "END CONSTRUCTOR\n"
                "TYPE b\n"
                "  y AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(v AS a)\n"
                "END TYPE\n"
                "CONSTRUCTOR b(v AS a)\n"
                "  y = v.x + 1\n"
                "END CONSTRUCTOR\n"
                "SUB p(w AS b)\n"
                "  PRINT w.y\n"
                "END SUB\n"
                "p 5",
                BASIC_ERR_TYPE_MISMATCH, 21));

    /* fbc chooses p(DOUBLE) for a string in quotes, and then says TYPE
     * MISMATCH (docs/freebasic-bugs.md). */
    CHECK(stops("SUB p OVERLOAD (v AS DOUBLE)\nEND SUB\nSUB p(v AS LONG)\nEND SUB\np \"x\"",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
}

/**
 * Tests records made on the spot of a TYPE with constructors of
 * FreeBASIC's making: a default and a copy one for a part that must be
 * made, a default one alone for a field with a starting value, none for
 * a destructor; and the errors fbc gives when too many arguments are
 * given to overloads. The outputs come from fbc.
 */
static void test_made_constructors(void) {
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t(BYVAL va AS TA)\n"
                 "  PRINT va IS TB\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 " 0\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "DIM va AS TA = vb\n"
                 "PRINT va IS TB",
                 " 0\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "DIM w AS TA\n"
                 "w = vb\n"
                 "PRINT w IS TB",
                 " 0\n"));
    CHECK(prints("TYPE TI\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TQ\n"
                 "  i AS TI\n"
                 "  c AS INTEGER\n"
                 "END TYPE\n"
                 "DIM q AS TQ = ((1, 2), 3)\n"
                 "PRINT q.i.a; q.i.b; q.c",
                 " 1 2 3\n"));
    CHECK(prints("TYPE TI\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TQ\n"
                 "  i AS TI\n"
                 "  c AS INTEGER\n"
                 "END TYPE\n"
                 "DIM q AS TQ = (1, 2)\n"
                 "PRINT q.i.a; q.i.b; q.c",
                 " 1 2 0\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T()\n"
                 "END DESTRUCTOR\n"
                 "DIM v AS T = TYPE<T>(1)",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "  DECLARE CONSTRUCTOR(a AS INTEGER, b AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(a AS INTEGER, b AS INTEGER)\n"
                 "END CONSTRUCTOR\n"
                 "DIM v AS T = TYPE<T>(1, 2)",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T()\n"
                 "  PRINT \"d\";\n"
                 "END DESTRUCTOR\n"
                 "DIM v AS T = TYPE<T>(4)\n"
                 "PRINT v.x",
                 " 4\n"
                 "d"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T()\n"
                 "END DESTRUCTOR\n"
                 "DIM v AS T = (4)\n"
                 "PRINT v.x",
                 " 4\n"));

    /* The errors fbc gives. */
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, \"a\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = (1, \"a\")\n"
                "PRINT v.x; v.s",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(BYVAL v AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(stops("TYPE TA\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB = TYPE<TB>(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 8));
    CHECK(stops("TYPE TA\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB = (1, \"a\", 2)\n"
                "PRINT vb.x; vb.s; vb.y",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 8));
    CHECK(stops("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB = TYPE<TB>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(stops("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA = (3)",
                BASIC_ERR_INVALID_DATA_TYPES, 4));
    CHECK(stops("TYPE U\n"
                "  k AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR U()\n"
                "END CONSTRUCTOR\n"
                "TYPE T\n"
                "  f AS U\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 11));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER = 5\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA = TYPE<TA>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("TYPE TA EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM va AS TA = (1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, \"a\", 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 7));
    CHECK(stops("TYPE TA\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR TA()\n"
                "END CONSTRUCTOR\n"
                "TYPE TB EXTENDS TA\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM vb AS TB = TYPE<TB>(7)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 10));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_TOO_MANY_EXPRESSIONS, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_TOO_MANY_EXPRESSIONS, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER = 5\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER = 5\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER = 5\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 5));
    CHECK(stops("TYPE U\n"
                "  k AS INTEGER = 1\n"
                "END TYPE\n"
                "TYPE T\n"
                "  f AS U\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 8));
    CHECK(stops("TYPE U\n"
                "  k AS INTEGER = 1\n"
                "END TYPE\n"
                "TYPE T\n"
                "  f AS U\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 8));
    CHECK(stops("TYPE U\n"
                "  k AS INTEGER = 1\n"
                "END TYPE\n"
                "TYPE T\n"
                "  f AS U\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 8));
    CHECK(stops("TYPE T EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 4));
    CHECK(stops("TYPE T EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 4));
    CHECK(stops("TYPE T EXTENDS OBJECT\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 4));
    CHECK(stops("TYPE T\n"
                "  s AS STRING\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER, b AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER, b AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 7));
    CHECK(stops("TYPE T\n"
                "  s AS STRING\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER, b AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER, b AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 7));
    CHECK(stops("TYPE T\n"
                "  s AS STRING\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER, b AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER, b AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2, 3, 4)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = T(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = T(1, 2)",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER = 5\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = (1, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T = (1, 2)",
                BASIC_ERR_TOO_MANY_EXPRESSIONS, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = T(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 7));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM v AS T = T(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER = 5\n"
                "  y AS INTEGER\n"
                "END TYPE\n"
                "DIM v AS T = (1, 2, 3)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T = (1, 2, 3)",
                BASIC_ERR_TOO_MANY_EXPRESSIONS, 7));
    CHECK(stops("SUB p OVERLOAD (a AS INTEGER)\n"
                "END SUB\n"
                "SUB p(a AS STRING)\n"
                "END SUB\n"
                "p 1, 2",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 5));
    CHECK(stops("SUB p OVERLOAD (a AS INTEGER)\n"
                "END SUB\n"
                "SUB p(a AS STRING)\n"
                "END SUB\n"
                "p 1, 2, 3",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 5));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = T(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 10));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "END CONSTRUCTOR\n"
                "CONSTRUCTOR T(a AS INTEGER)\n"
                "END CONSTRUCTOR\n"
                "DIM v AS T = TYPE<T>(1, 2, 3)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 10));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "END DESTRUCTOR\n"
                "DIM v AS T = TYPE<T>()",
                BASIC_ERR_EXPECTED_EXPRESSION, 7));
}

/**
 * The text of one of DIR's rows.
 *
 * @param name  the name as shown
 * @param size  the size as shown, or "<DIR>"
 * @return      the row (in a buffer the next call reuses)
 */
static const char *dir_row(const char *name, const char *size) {
    static char text[80];
    bool        directory = strcmp(size, "<DIR>") == 0;
    snprintf(text, sizeof text, "%-32s%*s%s\n", name, directory ? 19 : 13, size,
             directory ? "" : " BYTES");
    return text;
}

/**
 * Tests the drive statements and functions: DIR, TYPE, CD, DRIVE,
 * DIR(), CURDIR and FILEEXISTS.
 */
static void test_drives(void) {
    char wanted[512];
    snprintf(wanted, sizeof wanted, "<000000/FFFFFF>A \"SIXTYFOUR  \"<FFFFFF/000000> /\n%s",
             dir_row("README.TXT", "12"));
    strcat(wanted, dir_row("SCORES.TXT", "27"));
    strcat(wanted, "2 FILES, 0 DIRECTORIES, 64 MB FREE\n");
    CHECK(prints("SixtyFour.Dir \"*.TXT\"", wanted));
    CHECK(machine_open_handles() == 0);

    snprintf(wanted, sizeof wanted, "<000000/FFFFFF>A \"SIXTYFOUR  \"<FFFFFF/000000> GAMES\n%s",
             dir_row("MAZE.BAS", "41"));
    strcat(wanted, "1 FILE, 0 DIRECTORIES, 64 MB FREE\n");
    CHECK(prints("SixtyFour.Dir(\"games/\")", wanted));
    CHECK(prints("SixtyFour.Cd \"GAMES\": SixtyFour.Cd: PRINT CURDIR; \" \"; SixtyFour.Cd()\n"
                 "CHDIR \"..\": PRINT CURDIR",
                 " CURRENT DIRECTORY: /GAMES\n/GAMES /GAMES\n/\n"));
    CHECK(prints("SixtyFour.Drive: SixtyFour.Drive \"a\": PRINT SixtyFour.Drive()",
                 " CURRENT DRIVE: A \"SIXTYFOUR\"\nA\n"));

    /* In a program, DIR is FreeBASIC's function: called, nothing listed. */
    CHECK(prints("DIR \"*.TXT\": PRINT DIR(); \"|\"", "SCORES.TXT|\n"));
    CHECK(prints("DIM f AS STRING = DIR(\"*.BAS\")\nDO WHILE f <> \"\"\n    PRINT f; \" \";\n"
                 "    f = DIR()\nLOOP",
                 "GUESS.BAS UTILS.BAS BAD.BAS ERRINC.BAS BADINC.BAS LOOP.BAS OPENS.BAS WAIT.BAS FILEBI.BAS "));
    CHECK(prints("PRINT DIR(\"NOWHERE/*\") = \"\"; DIR() = \"\"", "-1-1\n"));
    CHECK(prints("#include \"file.bi\"\n"
                 "PRINT FILEEXISTS(\"README.TXT\"); FILEEXISTS(\"GAMES\"); FILEEXISTS(\"X\")",
                 "-1 0 0\n"));

    CHECK(stops("CHDIR \"NOWHERE\"", BASIC_ERR_PATH_NOT_FOUND, 1));
    CHECK(stops("SixtyFour.Cd \"README.TXT\"", BASIC_ERR_PATH_NOT_FOUND, 1));
    CHECK(stops("SixtyFour.Drive \"B\"", BASIC_ERR_DRIVE_NOT_READY, 1));
    CHECK(stops("SixtyFour.Drive \"AB\"", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(prints("DIM drive AS INTEGER = 5, cd AS STRING = \"X\": PRINT drive; cd", " 5X\n"));

    /* At READY., bare: a letter is the drive, never a variable. */
    reset();
    CHECK(strcmp(prompt_line("CD GAMES: PRINT CURDIR: CD ..: PRINT CURDIR"), "/GAMES\n/\n") == 0);
    CHECK(strcmp(prompt_line("VAR a = 5: DRIVE a: PRINT a"), " 5\n") == 0);
    CHECK(strcmp(prompt_line("DRIVE b"), "") == 0 && errors.code == BASIC_ERR_DRIVE_NOT_READY);

    /* ESC stops a listing, and the directory is closed. */
    reset();
    machine_add_key(KEY_STOP);
    CHECK(!execute("PRINT 1\nSixtyFour.Dir", false) && errors.code == BASIC_ERR_BREAK
          && errors.line == 2);
    CHECK(machine_open_handles() == 0);
}

/**
 * Tests SHOW: the tables BASIC lays out from the KERNAL's device data.
 */
static void test_show(void) {
    CHECK(prints("SixtyFour.Show \"DRIVES\"", " DRIVE  TYPE  SIZE      TABLE  LETTERS  MODEL\n"
                                " 0      NVME  64 MB     GPT    A        QEMU NVME\n"));
    CHECK(prints("SixtyFour.Show(\"pci\")", " ADDRESS  VENDOR          DEVICE  TYPE\n"
                             " 00:1F.2  8086 INTEL      2922    MASS STORAGE\n"
                             " 01:00.0  1234            0001    CLASS 12.34.56\n"
                             " 2 DEVICES\n"));
    CHECK(strcmp(prompt_line("show usb"), " PORT     SPEED  ID         TYPE            NAME\n"
                             " 1-1      HIGH   0627:0001  HID             QEMU USB Tablet\n"
                             " 1 DEVICE ON 1 CONTROLLER\n") == 0);
    CHECK(stops("DIM w AS STRING = \"MEMORY\"\nSixtyFour.Show w", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 2));
}

/**
 * Tests graphics: SCREEN, SCREENRES, PSET, LINE, POINT, COLOR in a
 * graphics mode, PALETTE, SCREENINFO, and back to text.
 */
static void test_graphics(void) {
    CHECK(prints("SCREEN 13: PSET (1, 2), 4: PRINT POINT(1, 2); POINT(0, 0); POINT(400, 0)",
                 "<GFX 320x200x8><MODE 1><00000F/000000>404294967295\n"));
    CHECK(prints("SCREENRES 20, 20: LINE (2, 2)-(5, 5), 3, BF: PRINT POINT(3, 3); POINT(6, 6)",
                 "<GFX 20x20x8><MODE 1><00000F/000000>30\n"));
    CHECK(prints("SCREENRES 20, 20: LINE (2, 2)-(5, 5), 3, B: PRINT POINT(5, 3); POINT(3, 3)",
                 "<GFX 20x20x8><MODE 1><00000F/000000>30\n"));
    CHECK(prints("SCREEN 13: PSET (0, 0), 1: LINE -(3, 0), 2: PRINT POINT(2, 0); POINT(0, 0)",
                 "<GFX 320x200x8><MODE 1><00000F/000000>22\n"));
    CHECK(prints("SCREEN 13: COLOR 5: PSET (0, 0): PRINT POINT(0, 0)",
                 "<GFX 320x200x8><MODE 1><00000F/000000><000005/000000>5\n"));
    CHECK(prints("SCREENRES 10, 10, 32: PSET (0, 0), &HFF8000: PRINT HEX(POINT(0, 0))",
                 "<GFX 10x10x32><MODE 1><FFFFFFFF/FF000000>FF8000\n"));
    CHECK(prints("COLOR 14, 1: SCREEN 13: SCREEN 0",
                 "<FFFF55/0000AA><GFX 320x200x8><MODE 1><00000F/000000><MODE 0><FFFF55/0000AA>"));
    CHECK(prints("PALETTE 1, 255, 0, 0: PALETTE 1, &H3F0000: PALETTE",
                 "<P1=FF0000><P1=0000FF><P1=010101>"));
    CHECK(prints("DIM w AS DOUBLE, h AS DOUBLE, d AS DOUBLE\nSCREENINFO w, h, d\nPRINT w; h; d\n"
                 "SCREENRES 64, 48, 16\nSCREENINFO w, , d\nPRINT w; h; d",
                 " 0 0 0\n<GFX 64x48x16><MODE 1><FFFFFF/000000> 64 0 16\n"));

    CHECK(stops("PSET (0, 0)", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("SCREEN 3", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("SCREEN 13, 24", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(prints("SCREEN 13: COLOR 261: PSET (0, 0): PRINT POINT(0, 0)",
                 "<GFX 320x200x8><MODE 1><00000F/000000><000005/000000>5\n"));
    CHECK(stops("SCREEN 13\nPSET (70000, 0)", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 2));
    CHECK(stops("PALETTE 1, 64", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
}

/**
 * Member procedures: called for a record, THIS, its fields and member
 * procedures without "THIS.", overloads; outputs as fbc gives them.
 */
static void test_member_procedures(void) {
    CHECK(prints("DIM SHARED x AS INTEGER = 100\n"
                 "TYPE T\n"
                 "    x AS INTEGER\n"
                 "    y AS INTEGER\n"
                 "    DECLARE SUB display()\n"
                 "    DECLARE FUNCTION sum(k AS INTEGER) AS INTEGER\n"
                 "    DECLARE SUB bump(by AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.display()\n"
                 "    PRINT x; THIS.y; sum(1)\n"
                 "END SUB\n"
                 "FUNCTION T.sum(k AS INTEGER) AS INTEGER\n"
                 "    DIM y AS INTEGER = 1000\n"
                 "    RETURN x + y + k\n"
                 "END FUNCTION\n"
                 "SUB T.bump(by AS INTEGER)\n"
                 "    x += by\n"
                 "    this.y = by\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.x = 1: r.y = 2\n"
                 "r.display()\n"
                 "r.bump 5\n"
                 "r.display\n"
                 "PRINT r.sum(0); TYPE<T>(7, 8).sum(1)",
                 " 1 2 1002\n"
                 " 6 5 1007\n"
                 " 1006 1008\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE SUB display()\n"
                 "    DECLARE SUB display(k AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.display()\n"
                 "    PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB T.display(k AS INTEGER)\n"
                 "    PRINT \"B\"; k\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.display: r.display 3",
                 "A\n"
                 "B 3\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE FUNCTION f() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION T.f() AS INTEGER\n"
                 "    f = 3\n"
                 "    T.f = 4\n"
                 "    FUNCTION = x + 5\n"
                 "END FUNCTION\n"
                 "FUNCTION g() AS INTEGER\n"
                 "    g = 7\n"
                 "END FUNCTION\n"
                 "DIM r AS T\n"
                 "PRINT r.f(); g()",
                 " 5 7\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE SUB display()\n"
                 "    DECLARE FUNCTION twice() AS T\n"
                 "END TYPE\n"
                 "SUB T.display()\n"
                 "    PRINT x\n"
                 "END SUB\n"
                 "FUNCTION T.twice() AS T\n"
                 "    DIM r AS T\n"
                 "    r.x = x * 2\n"
                 "    RETURN r\n"
                 "END FUNCTION\n"
                 "FUNCTION make() AS T\n"
                 "    DIM r AS T\n"
                 "    r.x = 9\n"
                 "    RETURN r\n"
                 "END FUNCTION\n"
                 "make().display()\n"
                 "DIM a(2) AS T\n"
                 "a(1).x = 4\n"
                 "a(1).display\n"
                 "a(1).twice().twice.display\n"
                 "PRINT a(1).twice().x\n"
                 "WITH a(1)\n"
                 "    .display\n"
                 "    .x = .twice().x\n"
                 "END WITH\n"
                 "a(1).display",
                 " 9\n"
                 " 4\n"
                 " 16\n"
                 " 8\n"
                 " 4\n"
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE FUNCTION f(a AS INTEGER) AS INTEGER\n"
                 "    DECLARE FUNCTION f(a AS DOUBLE) AS INTEGER\n"
                 "    DECLARE FUNCTION f(a AS STRING) AS INTEGER\n"
                 "    DECLARE SUB g(a AS BYTE)\n"
                 "    DECLARE SUB g(a AS SHORT)\n"
                 "    DECLARE SUB h(a AS INTEGER)\n"
                 "    DECLARE SUB h(a AS LONG)\n"
                 "END TYPE\n"
                 "FUNCTION T.f(a AS INTEGER) AS INTEGER\n"
                 "    RETURN 1\n"
                 "END FUNCTION\n"
                 "FUNCTION T.f(a AS DOUBLE) AS INTEGER\n"
                 "    RETURN 2\n"
                 "END FUNCTION\n"
                 "FUNCTION T.f(a AS STRING) AS INTEGER\n"
                 "    RETURN 3\n"
                 "END FUNCTION\n"
                 "SUB T.g(a AS BYTE)\n"
                 "    PRINT \"B\";\n"
                 "END SUB\n"
                 "SUB T.g(a AS SHORT)\n"
                 "    PRINT \"S\";\n"
                 "END SUB\n"
                 "SUB T.h(a AS INTEGER)\n"
                 "    PRINT \"I\";\n"
                 "END SUB\n"
                 "SUB T.h(a AS LONG)\n"
                 "    PRINT \"L\";\n"
                 "END SUB\n"
                 "DIM r AS T, d AS DOUBLE = 1, i AS INTEGER = 1, l AS LONG\n"
                 "PRINT r.f(1); r.f(1.5); r.f(\"a\"); r.f(d); r.f(i); r.f(i + d); r.f(i * 2); r.f(7 / 7); r.f(7 \\ 2)\n"
                 "r.g(d): r.g(1): r.g(i): r.g(l): r.h(d): r.h(1): r.h(i): r.h(l)\n"
                 "PRINT",
                 " 1 2 3 2 1 2 1 2 1\n"
                 "SSSSIIIL\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE SUB display()\n"
                 "    DECLARE SUB unused()\n"
                 "END TYPE\n"
                 "SUB T.display()\n"
                 "    DIM x AS INTEGER = 5\n"
                 "    PRINT x; This.x\n"
                 "    x = 6\n"
                 "    This.x = 7\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.display\n"
                 "PRINT r.x",
                 " 5 0\n"
                 " 7\n"));
    CHECK(prints("TYPE Counter\n"
                 "    n AS INTEGER\n"
                 "    DECLARE SUB add(BYREF other AS Counter)\n"
                 "    DECLARE FUNCTION get() AS INTEGER\n"
                 "END TYPE\n"
                 "SUB Counter.add(BYREF other AS Counter)\n"
                 "    n += other.get()\n"
                 "    other.n = 0\n"
                 "END SUB\n"
                 "FUNCTION Counter.get() AS INTEGER\n"
                 "    RETURN n\n"
                 "END FUNCTION\n"
                 "SUB bump(c AS Counter)\n"
                 "    c.n += 1\n"
                 "END SUB\n"
                 "DIM a AS Counter, b AS Counter\n"
                 "a.n = 1: b.n = 2\n"
                 "a.add b\n"
                 "bump a\n"
                 "PRINT a.get; b.get()",
                 " 4 0\n"));
    CHECK(prints("TYPE T\n"
                 "    print AS INTEGER\n"
                 "    len AS INTEGER\n"
                 "    DECLARE SUB go()\n"
                 "END TYPE\n"
                 "SUB T.go()\n"
                 "    print = 4\n"
                 "    len = print + 1\n"
                 "    IF len > 1 THEN\n"
                 "        this.print = len * 2\n"
                 "    END IF\n"
                 "END SUB\n"
                 "SUB other()\n"
                 "    PRINT LEN(\"abc\")\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.go\n"
                 "PRINT r.print; r.len\n"
                 "other",
                 " 10 5\n"
                 " 3\n"));
    CHECK(prints("TYPE Node\n"
                 "    v AS INTEGER\n"
                 "    DECLARE FUNCTION fact(n AS INTEGER) AS INTEGER\n"
                 "    DECLARE SUB visit()\n"
                 "END TYPE\n"
                 "SUB print_node(n AS Node)\n"
                 "    PRINT \"v=\"; n.v\n"
                 "END SUB\n"
                 "FUNCTION Node.fact(n AS INTEGER) AS INTEGER\n"
                 "    IF n <= 1 THEN RETURN 1\n"
                 "    RETURN n * fact(n - 1)\n"
                 "END FUNCTION\n"
                 "SUB Node.visit()\n"
                 "    DIM i AS INTEGER = 0\n"
                 "again:\n"
                 "    i += 1\n"
                 "    IF i < 3 THEN GOTO again\n"
                 "    v = i\n"
                 "    print_node THIS\n"
                 "END SUB\n"
                 "DIM n AS Node\n"
                 "n.visit\n"
                 "PRINT n.fact(5)",
                 "v= 3\n"
                 " 120\n"));
}

/**
 * Constructors and destructors, in the order FreeBASIC runs them (the
 * outputs are fbc's).
 */
static void test_constructors(void) {
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "    PRINT \"make\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "DIM a AS T\n"
                 "DIM b AS T = 2\n"
                 "SCOPE\n"
                 "    DIM c AS T = 3\n"
                 "    PRINT \"in scope\"\n"
                 "END SCOPE\n"
                 "PRINT \"end\"",
                 "make\n"
                 "make 2\n"
                 "make 3\n"
                 "in scope\n"
                 "gone 3\n"
                 "end\n"
                 "gone 2\n"
                 "gone 0\n"));
    CHECK(prints("TYPE P\n"
                 "    x AS INTEGER\n"
                 "    y AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (a AS INTEGER, b AS INTEGER)\n"
                 "    DECLARE CONSTRUCTOR (s AS STRING)\n"
                 "    DECLARE CONSTRUCTOR (o AS P)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR P ()\n"
                 "    PRINT \"default\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR P (a AS INTEGER, b AS INTEGER)\n"
                 "    x = a\n"
                 "    y = b\n"
                 "    PRINT \"two\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR P (s AS STRING)\n"
                 "    x = LEN(s)\n"
                 "    PRINT \"string \"; s\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR P (o AS P)\n"
                 "    x = o.x + 1\n"
                 "    y = o.y + 1\n"
                 "    PRINT \"copy\"\n"
                 "END CONSTRUCTOR\n"
                 "DIM a AS P\n"
                 "DIM b AS P = P(3, 4)\n"
                 "DIM c AS P = \"hello\"\n"
                 "DIM d AS P = b\n"
                 "PRINT a.x; a.y; b.x; b.y; c.x; d.x; d.y\n"
                 "DIM e AS P = TYPE<P>(7, 8)\n"
                 "PRINT e.x; e.y",
                 "default\n"
                 "two\n"
                 "string hello\n"
                 "copy\n"
                 " 0 0 3 4 5 4 5\n"
                 "two\n"
                 " 7 8\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "    PRINT \"make\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "DIM a AS T = 1\n"
                 "PRINT \"--\"\n"
                 "a = T(5)\n"
                 "PRINT a.x\n"
                 "PRINT T(7).x; T(8).x\n"
                 "IF T(9).x = 9 THEN PRINT \"yes\"\n"
                 "PRINT T(1).x + T(2).x\n"
                 "PRINT \"end\"",
                 "make 1\n"
                 "--\n"
                 "make 5\n"
                 "gone 5\n"
                 " 5\n"
                 "make 7\n"
                 " 7gone 7\n"
                 "make 8\n"
                 " 8\n"
                 "gone 8\n"
                 "make 9\n"
                 "gone 9\n"
                 "yes\n"
                 "make 1\n"
                 "make 2\n"
                 " 3\n"
                 "gone 2\n"
                 "gone 1\n"
                 "end\n"
                 "gone 5\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE CONSTRUCTOR (o AS T)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (o AS T)\n"
                 "    x = o.x + 100\n"
                 "    PRINT \"copy\"; o.x\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "SUB by_value (BYVAL p AS T)\n"
                 "    PRINT \"by value\"; p.x\n"
                 "END SUB\n"
                 "SUB by_ref (p AS T)\n"
                 "    PRINT \"by ref\"; p.x\n"
                 "END SUB\n"
                 "FUNCTION made (v AS INTEGER) AS T\n"
                 "    RETURN T(v)\n"
                 "END FUNCTION\n"
                 "FUNCTION copied (v AS INTEGER) AS T\n"
                 "    DIM l AS T = v\n"
                 "    RETURN l\n"
                 "END FUNCTION\n"
                 "DIM a AS T = 1\n"
                 "by_value a\n"
                 "PRINT \"--\"\n"
                 "by_ref a\n"
                 "by_ref T(2)\n"
                 "by_ref 3\n"
                 "PRINT \"--\"\n"
                 "DIM b AS T = made(4)\n"
                 "PRINT b.x\n"
                 "PRINT \"--\"\n"
                 "DIM c AS T = copied(5)\n"
                 "PRINT c.x\n"
                 "PRINT \"--\"\n"
                 "PRINT made(6).x\n"
                 "PRINT \"end\"",
                 "make 1\n"
                 "copy 1\n"
                 "by value 101\n"
                 "gone 101\n"
                 "--\n"
                 "by ref 1\n"
                 "make 2\n"
                 "by ref 2\n"
                 "gone 2\n"
                 "make 3\n"
                 "by ref 3\n"
                 "gone 3\n"
                 "--\n"
                 "make 4\n"
                 "copy 4\n"
                 "gone 4\n"
                 " 104\n"
                 "--\n"
                 "make 5\n"
                 "copy 5\n"
                 "gone 5\n"
                 "copy 105\n"
                 "gone 105\n"
                 " 205\n"
                 "--\n"
                 "make 6\n"
                 " 6\n"
                 "gone 6\n"
                 "end\n"
                 "gone 205\n"
                 "gone 104\n"
                 "gone 1\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "    PRINT \"make\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "FUNCTION f () AS T\n"
                 "    PRINT \"in f\"\n"
                 "    f = T(4)\n"
                 "    PRINT \"set\"\n"
                 "END FUNCTION\n"
                 "DIM a AS T = f()\n"
                 "PRINT a.x",
                 "make\n"
                 "in f\n"
                 "make 4\n"
                 "gone 4\n"
                 "set\n"
                 "gone 4\n"
                 " 4\n"
                 "gone 4\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "    PRINT \"make\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "DIM a(1 TO 3) AS T\n"
                 "PRINT \"--\"\n"
                 "REDIM b(1 TO 2) AS T\n"
                 "REDIM PRESERVE b(1 TO 3)\n"
                 "REDIM PRESERVE b(1 TO 1)\n"
                 "PRINT \"--\"\n"
                 "REDIM b(1 TO 2)\n"
                 "PRINT \"end\"",
                 "make\n"
                 "make\n"
                 "make\n"
                 "--\n"
                 "make\n"
                 "make\n"
                 "make\n"
                 "gone 0\n"
                 "gone 0\n"
                 "--\n"
                 "gone 0\n"
                 "make\n"
                 "make\n"
                 "end\n"
                 "gone 0\n"
                 "gone 0\n"
                 "gone 0\n"
                 "gone 0\n"
                 "gone 0\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "    PRINT \"make\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "FOR i AS INTEGER = 1 TO 3\n"
                 "    DIM l AS T = i\n"
                 "    IF i = 2 THEN EXIT FOR\n"
                 "NEXT\n"
                 "SUB s (n AS INTEGER)\n"
                 "    DIM l AS T = n\n"
                 "    IF n = 1 THEN EXIT SUB\n"
                 "    PRINT \"not left\"\n"
                 "END SUB\n"
                 "s 1\n"
                 "s 2\n"
                 "DIM k AS INTEGER = 0\n"
                 "DO WHILE k < 2\n"
                 "    DIM m AS T = k * 10\n"
                 "    k += 1\n"
                 "LOOP\n"
                 "PRINT \"end\"",
                 "make 1\n"
                 "gone 1\n"
                 "make 2\n"
                 "gone 2\n"
                 "make 1\n"
                 "gone 1\n"
                 "make 2\n"
                 "not left\n"
                 "gone 2\n"
                 "make 0\n"
                 "gone 0\n"
                 "make 10\n"
                 "gone 10\n"
                 "end\n"));
    CHECK(prints("TYPE Part\n"
                 "    n AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR Part ()\n"
                 "    STATIC count AS INTEGER\n"
                 "    count += 1\n"
                 "    n = count\n"
                 "    PRINT \"part\"; n\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR Part ()\n"
                 "    PRINT \"part gone\"; n\n"
                 "END DESTRUCTOR\n"
                 "TYPE Whole\n"
                 "    a AS Part\n"
                 "    label AS STRING = \"w\"\n"
                 "    b AS Part\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR Whole ()\n"
                 "    PRINT \"whole \"; label; a.n; b.n\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR Whole ()\n"
                 "    PRINT \"whole gone\"\n"
                 "END DESTRUCTOR\n"
                 "TYPE Plain\n"
                 "    p AS Part\n"
                 "    q AS INTEGER\n"
                 "END TYPE\n"
                 "SCOPE\n"
                 "    DIM w AS Whole\n"
                 "END SCOPE\n"
                 "PRINT \"--\"\n"
                 "SCOPE\n"
                 "    DIM p AS Plain\n"
                 "END SCOPE\n"
                 "PRINT \"end\"",
                 "part 1\n"
                 "part 2\n"
                 "whole w 1 2\n"
                 "whole gone\n"
                 "part gone 2\n"
                 "part gone 1\n"
                 "--\n"
                 "part 3\n"
                 "part gone 3\n"
                 "end\n"));
    CHECK(prints("TYPE Counter\n"
                 "    n AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR (start AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "    DECLARE SUB tell ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR Counter (start AS INTEGER)\n"
                 "    THIS.n = start\n"
                 "    IF start < 0 THEN\n"
                 "        PRINT \"negative\"\n"
                 "        EXIT CONSTRUCTOR\n"
                 "    END IF\n"
                 "    tell\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR Counter ()\n"
                 "    IF n = 0 THEN EXIT DESTRUCTOR\n"
                 "    PRINT \"bye\"; n\n"
                 "END DESTRUCTOR\n"
                 "SUB Counter.tell ()\n"
                 "    PRINT \"n is\"; n\n"
                 "END SUB\n"
                 "DIM a AS Counter = 5\n"
                 "DIM b AS Counter = -1\n"
                 "DIM c AS Counter = 0\n"
                 "a.tell",
                 "n is 5\n"
                 "negative\n"
                 "n is 0\n"
                 "n is 5\n"
                 "bye-1\n"
                 "bye 5\n"));
    CHECK(prints("FUNCTION n (v AS INTEGER) AS INTEGER\n"
                 "    PRINT \"n\"; v\n"
                 "    RETURN v\n"
                 "END FUNCTION\n"
                 "SUB three (a AS INTEGER, b AS INTEGER, c AS INTEGER)\n"
                 "    PRINT a; b; c\n"
                 "END SUB\n"
                 "three n(1), n(2), n(3)",
                 "n 3\n"
                 "n 2\n"
                 "n 1\n"
                 " 1 2 3\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "    PRINT \"make\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "TYPE U\n"
                 "    v AS T\n"
                 "    DECLARE SUB hello ()\n"
                 "END TYPE\n"
                 "SUB U.hello ()\n"
                 "    PRINT \"hello\"; v.x\n"
                 "END SUB\n"
                 "FUNCTION f () AS U\n"
                 "    DIM r AS U\n"
                 "    r.v.x = 4\n"
                 "    RETURN r\n"
                 "END FUNCTION\n"
                 "f().hello()\n"
                 "PRINT \"--\"\n"
                 "f()\n"
                 "PRINT \"end\"",
                 "make\n"
                 "make\n"
                 "gone 4\n"
                 "hello 4\n"
                 "gone 4\n"
                 "--\n"
                 "make\n"
                 "make\n"
                 "gone 4\n"
                 "gone 4\n"
                 "end\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE CONSTRUCTOR (o AS T)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (o AS T)\n"
                 "    x = o.x + 100\n"
                 "    PRINT \"copy\"; o.x\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "FUNCTION f1 (v AS INTEGER) AS T\n"
                 "    DIM l AS T = 1\n"
                 "    RETURN T(v)\n"
                 "END FUNCTION\n"
                 "FUNCTION f2 (v AS INTEGER) AS T\n"
                 "    STATIC g AS T = 50\n"
                 "    RETURN g\n"
                 "END FUNCTION\n"
                 "FUNCTION f3 (v AS INTEGER) AS T\n"
                 "    IF v > 100 THEN RETURN T(1)\n"
                 "    RETURN T(v)\n"
                 "END FUNCTION\n"
                 "FUNCTION f4 (byref p AS T) AS T\n"
                 "    RETURN p\n"
                 "END FUNCTION\n"
                 "FUNCTION f5 (v AS INTEGER) AS T\n"
                 "    DIM l AS T = v\n"
                 "    RETURN T(7)\n"
                 "END FUNCTION\n"
                 "PRINT \"-f1\"\n"
                 "DIM a AS T = f1(4)\n"
                 "PRINT \"-f2\"\n"
                 "DIM b AS T = f2(4)\n"
                 "PRINT \"-f3\"\n"
                 "DIM c AS T = f3(4)\n"
                 "PRINT \"-f4\"\n"
                 "DIM d AS T = f4(a)\n"
                 "PRINT \"-assign\"\n"
                 "a = f1(9)",
                 "-f1\n"
                 "make 1\n"
                 "make 4\n"
                 "gone 1\n"
                 "copy 4\n"
                 "gone 4\n"
                 "-f2\n"
                 "make 50\n"
                 "copy 50\n"
                 "copy 150\n"
                 "gone 150\n"
                 "-f3\n"
                 "make 4\n"
                 "copy 4\n"
                 "gone 4\n"
                 "-f4\n"
                 "copy 104\n"
                 "copy 204\n"
                 "gone 204\n"
                 "-assign\n"
                 "make 1\n"
                 "make 9\n"
                 "gone 1\n"
                 "gone 9\n"
                 "gone 304\n"
                 "gone 104\n"
                 "gone 250\n"
                 "gone 9\n"
                 "gone 50\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE CONSTRUCTOR (o AS T)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (o AS T)\n"
                 "    x = o.x + 100\n"
                 "    PRINT \"copy\"; o.x\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "FUNCTION f1 (v AS INTEGER) AS T\n"
                 "    RETURN T(v)\n"
                 "END FUNCTION\n"
                 "FUNCTION f2 (v AS INTEGER) AS T\n"
                 "    RETURN f1(v)\n"
                 "END FUNCTION\n"
                 "SUB byv (BYVAL p AS T)\n"
                 "    PRINT \"byv\"; p.x\n"
                 "END SUB\n"
                 "PRINT \"-byv f\"\n"
                 "byv f1(3)\n"
                 "PRINT \"-byv T\"\n"
                 "byv T(4)\n"
                 "PRINT \"-ret f\"\n"
                 "DIM a AS T = f2(5)\n"
                 "PRINT \"-var\"\n"
                 "VAR b = f1(6)\n"
                 "PRINT \"-var T\"\n"
                 "VAR c = T(7)",
                 "-byv f\n"
                 "make 3\n"
                 "copy 3\n"
                 "byv 103\n"
                 "gone 103\n"
                 "gone 3\n"
                 "-byv T\n"
                 "make 4\n"
                 "byv 4\n"
                 "gone 4\n"
                 "-ret f\n"
                 "make 5\n"
                 "copy 5\n"
                 "gone 5\n"
                 "copy 105\n"
                 "gone 105\n"
                 "-var\n"
                 "make 6\n"
                 "copy 6\n"
                 "gone 6\n"
                 "-var T\n"
                 "make 7\n"
                 "gone 7\n"
                 "gone 106\n"
                 "gone 205\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR (v AS INTEGER)\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T (v AS INTEGER)\n"
                 "    x = v\n"
                 "    PRINT \"make\"; v\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "FUNCTION f1 (v AS INTEGER) AS T\n"
                 "    RETURN T(v)\n"
                 "END FUNCTION\n"
                 "FUNCTION f2 (v AS INTEGER) AS T\n"
                 "    RETURN f1(v)\n"
                 "END FUNCTION\n"
                 "SUB byv (BYVAL p AS T)\n"
                 "    PRINT \"byv\"; p.x\n"
                 "END SUB\n"
                 "FUNCTION f3 (v AS INTEGER) AS T\n"
                 "    DIM l AS T = v\n"
                 "    RETURN l\n"
                 "END FUNCTION\n"
                 "PRINT \"-byv f\"\n"
                 "byv f1(3)\n"
                 "PRINT \"-ret f\"\n"
                 "DIM a AS T = f2(5)\n"
                 "PRINT \"-ret l\"\n"
                 "DIM b AS T = f3(6)",
                 "-byv f\n"
                 "make 3\n"
                 "byv 3\n"
                 "gone 3\n"
                 "gone 3\n"
                 "-ret f\n"
                 "make 5\n"
                 "gone 5\n"
                 "gone 5\n"
                 "-ret l\n"
                 "make 6\n"
                 "gone 6\n"
                 "gone 6\n"
                 "gone 6\n"
                 "gone 5\n"));
}

/**
 * Properties: getters and setters, indexed or not, inside member
 * procedures and out; the order things are worked out in, and records
 * as their values. The outputs are fbc's.
 */
static void test_properties(void) {
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE PROPERTY v () AS INTEGER\n"
                 "    DECLARE PROPERTY v (n AS INTEGER)\n"
                 "    DECLARE PROPERTY w (i AS INTEGER) AS INTEGER\n"
                 "    DECLARE PROPERTY w (i AS INTEGER, n AS INTEGER)\n"
                 "END TYPE\n"
                 "PROPERTY T.v () AS INTEGER\n"
                 "    PRINT \"get\"\n"
                 "    PROPERTY = x * 2\n"
                 "END PROPERTY\n"
                 "PROPERTY T.v (n AS INTEGER)\n"
                 "    PRINT \"set\"; n\n"
                 "    x = n\n"
                 "END PROPERTY\n"
                 "PROPERTY T.w (i AS INTEGER) AS INTEGER\n"
                 "    RETURN x + i\n"
                 "END PROPERTY\n"
                 "PROPERTY T.w (i AS INTEGER, n AS INTEGER)\n"
                 "    x = i * n\n"
                 "END PROPERTY\n"
                 "DIM a AS T\n"
                 "a.v = 3\n"
                 "PRINT a.v\n"
                 "a.w(2) = 7\n"
                 "PRINT a.w(1)\n"
                 "a.v = a.v + 1\n"
                 "PRINT a.x",
                 "set 3\n"
                 "get\n"
                 " 6\n"
                 " 15\n"
                 "get\n"
                 "set 29\n"
                 " 29\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE PROPERTY v () AS INTEGER\n"
                 "    DECLARE PROPERTY v (n AS INTEGER)\n"
                 "    DECLARE PROPERTY w (i AS INTEGER) AS INTEGER\n"
                 "    DECLARE PROPERTY w (i AS INTEGER, n AS INTEGER)\n"
                 "    DECLARE SUB report ()\n"
                 "END TYPE\n"
                 "PROPERTY T.v () AS INTEGER\n"
                 "    v = x + 100\n"
                 "    IF x > 5 THEN EXIT PROPERTY\n"
                 "    v = x\n"
                 "END PROPERTY\n"
                 "PROPERTY T.v (n AS INTEGER)\n"
                 "    IF n < 0 THEN RETURN\n"
                 "    x = n\n"
                 "END PROPERTY\n"
                 "PROPERTY T.w (i AS INTEGER) AS INTEGER\n"
                 "    RETURN THIS.v * i\n"
                 "END PROPERTY\n"
                 "PROPERTY T.w (i AS INTEGER, n AS INTEGER)\n"
                 "    v = i + n\n"
                 "END PROPERTY\n"
                 "SUB T.report ()\n"
                 "    v = 4\n"
                 "    PRINT v; w(3)\n"
                 "    w(1) = 5\n"
                 "    PRINT x; THIS.v\n"
                 "    v = -1\n"
                 "    PRINT x\n"
                 "END SUB\n"
                 "DIM a AS T\n"
                 "a.report\n"
                 "PRINT a.v",
                 " 4 12\n"
                 " 6 106\n"
                 " 6\n"
                 " 106\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE PROPERTY s (n AS INTEGER)\n"
                 "    DECLARE PROPERTY s (n AS STRING)\n"
                 "    DECLARE PROPERTY g () AS STRING\n"
                 "    DECLARE PROPERTY g (i AS INTEGER) AS STRING\n"
                 "END TYPE\n"
                 "PROPERTY T.s (n AS INTEGER)\n"
                 "    PRINT \"number\"; n\n"
                 "    x = n\n"
                 "END PROPERTY\n"
                 "PROPERTY T.s (n AS STRING)\n"
                 "    PRINT \"string \"; n\n"
                 "    x = LEN(n)\n"
                 "END PROPERTY\n"
                 "PROPERTY T.g () AS STRING\n"
                 "    RETURN \"x is\" + STR(x)\n"
                 "END PROPERTY\n"
                 "PROPERTY T.g (i AS INTEGER) AS STRING\n"
                 "    RETURN STRING(i, \"*\")\n"
                 "END PROPERTY\n"
                 "DIM a AS T\n"
                 "a.s = 12\n"
                 "a.s = \"hello\"\n"
                 "PRINT a.g; \" \"; a.g(a.x)\n"
                 "PRINT a.g() + \"!\"",
                 "number 12\n"
                 "string hello\n"
                 "x is5 *****\n"
                 "x is5!\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE PROPERTY v () AS INTEGER\n"
                 "    DECLARE PROPERTY w (i AS INTEGER) AS INTEGER\n"
                 "    DECLARE PROPERTY w (i AS INTEGER, n AS INTEGER)\n"
                 "END TYPE\n"
                 "PROPERTY T.v () AS INTEGER\n"
                 "    PRINT \"get v\"\n"
                 "    RETURN x\n"
                 "END PROPERTY\n"
                 "PROPERTY T.w (i AS INTEGER) AS INTEGER\n"
                 "    PRINT \"get w\"; i\n"
                 "    RETURN x + i\n"
                 "END PROPERTY\n"
                 "PROPERTY T.w (i AS INTEGER, n AS INTEGER)\n"
                 "    PRINT \"set w\"; i; n\n"
                 "    x = i + n\n"
                 "END PROPERTY\n"
                 "FUNCTION f (n AS INTEGER) AS INTEGER\n"
                 "    PRINT \"f\"; n\n"
                 "    RETURN n\n"
                 "END FUNCTION\n"
                 "DIM a AS T\n"
                 "a.w(f(1)) = f(2)\n"
                 "PRINT a.w(f(3)) + a.v\n"
                 "a.v\n"
                 "a.w(5)\n"
                 "PRINT \"end\"",
                 "f 2\n"
                 "f 1\n"
                 "set w 1 2\n"
                 "f 3\n"
                 "get w 3\n"
                 "get v\n"
                 " 9\n"
                 "get v\n"
                 "get w 5\n"
                 "end\n"));
    CHECK(prints("TYPE R\n"
                 "    x AS INTEGER\n"
                 "    DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "DESTRUCTOR R ()\n"
                 "    PRINT \"gone\"; x\n"
                 "END DESTRUCTOR\n"
                 "TYPE U\n"
                 "    r0 AS R\n"
                 "    DECLARE PROPERTY rr () AS R\n"
                 "    DECLARE PROPERTY rr (v AS R)\n"
                 "END TYPE\n"
                 "PROPERTY U.rr () AS R\n"
                 "    PRINT \"get\"\n"
                 "    RETURN r0\n"
                 "END PROPERTY\n"
                 "PROPERTY U.rr (v AS R)\n"
                 "    PRINT \"set\"\n"
                 "    r0 = v\n"
                 "END PROPERTY\n"
                 "DIM a AS U\n"
                 "SCOPE\n"
                 "    DIM q AS R\n"
                 "    q.x = 4\n"
                 "    a.rr = q\n"
                 "    PRINT a.rr.x\n"
                 "END SCOPE\n"
                 "PRINT \"end\"",
                 "set\n"
                 "get\n"
                 " 4\n"
                 "gone 4\n"
                 "gone 4\n"
                 "end\n"
                 "gone 4\n"));
    CHECK(prints("TYPE U\n"
                 "    x AS INTEGER\n"
                 "    DECLARE PROPERTY g () AS INTEGER\n"
                 "    DECLARE PROPERTY g (n AS INTEGER)\n"
                 "END TYPE\n"
                 "PROPERTY U.g () AS INTEGER\n"
                 "    RETURN x\n"
                 "END PROPERTY\n"
                 "PROPERTY U.g (n AS INTEGER)\n"
                 "    x = n\n"
                 "END PROPERTY\n"
                 "TYPE V\n"
                 "    u AS U\n"
                 "END TYPE\n"
                 "DIM b(2) AS U\n"
                 "DIM vv AS V\n"
                 "b(1).g = 5\n"
                 "vv.u.g = b(1).g + 1\n"
                 "WITH vv.u\n"
                 "    .g = .g * 2\n"
                 "    PRINT .g\n"
                 "END WITH\n"
                 "PRINT b(1).g; vv.u.x\n"
                 "SELECT CASE b(1).g\n"
                 "CASE 5\n"
                 "    PRINT \"five\"\n"
                 "END SELECT\n"
                 "FOR i AS INTEGER = b(1).g TO b(1).g + 1\n"
                 "    PRINT i;\n"
                 "NEXT\n"
                 "PRINT\n"
                 "IF vv.u.g > 10 THEN PRINT \"big\"",
                 " 12\n"
                 " 5 12\n"
                 "five\n"
                 " 5 6\n"
                 "big\n"));
    CHECK(prints("TYPE R\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE U\n"
                 "    x AS INTEGER\n"
                 "    DECLARE FUNCTION f () AS R\n"
                 "    DECLARE PROPERTY p () AS R\n"
                 "END TYPE\n"
                 "FUNCTION U.f () AS R\n"
                 "    DIM q AS R\n"
                 "    q.x = 3\n"
                 "    RETURN q\n"
                 "END FUNCTION\n"
                 "PROPERTY U.p () AS R\n"
                 "    PRINT \"get p\"\n"
                 "    RETURN f()\n"
                 "END PROPERTY\n"
                 "FUNCTION g () AS R\n"
                 "    DIM q AS R\n"
                 "    RETURN q\n"
                 "END FUNCTION\n"
                 "DIM a AS U\n"
                 "a.f().x = 4\n"
                 "g().x = 5\n"
                 "a.p.x = 6\n"
                 "PRINT a.f().x; g().x; a.p.x",
                 "get p\n"
                 " 3 0get p\n"
                 " 3\n"));
}

/**
 * PRIVATE members used inside their TYPE, PUBLIC ones anywhere; outputs from fbc.
 */
static void test_access(void) {
    CHECK(prints("TYPE Account\n"
                 "    DECLARE SUB deposit (amount AS DOUBLE)\n"
                 "    DECLARE FUNCTION balance () AS DOUBLE\n"
                 "PRIVATE:\n"
                 "    total AS DOUBLE\n"
                 "    DECLARE SUB note (text AS STRING)\n"
                 "END TYPE\n"
                 "\n"
                 "SUB Account.deposit (amount AS DOUBLE)\n"
                 "    total += amount\n"
                 "    note \"IN \" & amount\n"
                 "END SUB\n"
                 "\n"
                 "FUNCTION Account.balance () AS DOUBLE\n"
                 "    RETURN total\n"
                 "END FUNCTION\n"
                 "\n"
                 "SUB Account.note (text AS STRING)\n"
                 "    PRINT text\n"
                 "END SUB\n"
                 "\n"
                 "DIM a AS Account\n"
                 "a.deposit 25\n"
                 "PRINT a.balance()",
                 "IN 25\n"
                 " 25\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE SUB s()\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  x = 5: PRINT x; this.x\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.s()\n"
                 "v.y = 3: PRINT v.y",
                 " 5 5\n"
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE SUB s(v AS INTEGER)\n"
                 "  DECLARE SUB p()\n"
                 "END TYPE\n"
                 "SUB T.s(v AS INTEGER)\n"
                 "  x = v\n"
                 "END SUB\n"
                 "SUB T.p()\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "DIM v AS T, u AS T\n"
                 "v.s(4): u = v: u.p()",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE SUB s(o AS T)\n"
                 "END TYPE\n"
                 "SUB T.s(o AS T)\n"
                 "  o.x = 7: PRINT o.x\n"
                 "END SUB\n"
                 "DIM v AS T, u AS T\n"
                 "v.s(u)",
                 " 7\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER = 3\n"
                 "PUBLIC:\n"
                 "  DECLARE FUNCTION g() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION T.g() AS INTEGER\n"
                 "  RETURN x\n"
                 "END FUNCTION\n"
                 "DIM v AS T\n"
                 "PRINT v.g()",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T()\n"
                 "END DESTRUCTOR\n"
                 "SUB s(BYVAL a AS T)\n"
                 "END SUB\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER = 3\n"
                 "PUBLIC:\n"
                 "  y AS INTEGER = 4\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "PRINT v.y",
                 " 4\n"));
    CHECK(prints("PRIVATE SUB s()\n"
                 "  PRINT 1\n"
                 "END SUB\n"
                 "PUBLIC FUNCTION f() AS INTEGER\n"
                 "  RETURN 2\n"
                 "END FUNCTION\n"
                 "s()\n"
                 "PRINT f()",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE FUNCTION make() AS T\n"
                 "PRIVATE:\n"
                 "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T(a AS INTEGER)\n"
                 "  x = a\n"
                 "END CONSTRUCTOR\n"
                 "FUNCTION T.make() AS T\n"
                 "  RETURN T(9)\n"
                 "END FUNCTION\n"
                 "DIM v AS T\n"
                 "PRINT v.make().x",
                 " 9\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB a()\n"
                 "PRIVATE:\n"
                 "  DECLARE SUB b()\n"
                 "END TYPE\n"
                 "SUB T.a()\n"
                 "  b()\n"
                 "END SUB\n"
                 "SUB T.b()\n"
                 "  PRINT \"b\"\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.a()",
                 "b\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE: ' hidden\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "v.y = 1: PRINT v.y",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM SHARED v AS T\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("PRIVATE DIM x AS INTEGER\n"
                 "x = 1: PRINT x",
                 " 1\n"));
    CHECK(prints("PUBLIC CONST c = 3\n"
                 "PRINT c",
                 " 3\n"));
    CHECK(prints("PRIVATE TYPE T\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "v.x = 2: PRINT v.x",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "PRIVATE SUB T.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.s()",
                 "s\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PUBLIC OPERATOR + (a AS T, b AS T) AS INTEGER\n"
                 "  RETURN 5\n"
                 "END OPERATOR\n"
                 "DIM v AS T\n"
                 "PRINT v + v",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  PRIVATE:\n"
                 "  PRIVATE:\n"
                 "  PUBLIC: y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "v.y = 1 : PRINT v.y",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("PRIVATE FUNCTION f AS INTEGER\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "PRINT f",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T = (1)\n"
                 "PRINT v.x",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                 "PRIVATE:\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(a AS INTEGER)\n"
                 "  x = a\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T()\n"
                 "END DESTRUCTOR\n"
                 "PRINT T(4).x",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "  DECLARE OPERATOR LET (o AS T)\n"
                 "END TYPE\n"
                 "OPERATOR T.LET (o AS T)\n"
                 "END OPERATOR\n"
                 "DIM v AS T\n"
                 "DIM u AS T = v\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "v = TYPE<T>(1)\n"
                 "PRINT v.x",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  DIM o AS T = (5)\n"
                 "  PRINT o.x\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.s()",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T()\n"
                 "END DESTRUCTOR\n"
                 "SUB s(BYVAL a AS T)\n"
                 "  PRINT a.x\n"
                 "END SUB\n"
                 "SUB m(BYREF a AS T)\n"
                 "  s(a)\n"
                 "END SUB\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "  DECLARE PROPERTY p (a AS INTEGER)\n"
                 "END TYPE\n"
                 "PROPERTY T.p AS INTEGER\n"
                 "  RETURN x\n"
                 "END PROPERTY\n"
                 "PROPERTY T.p (a AS INTEGER)\n"
                 "  x = a * 2\n"
                 "END PROPERTY\n"
                 "DIM v AS T\n"
                 "v.p = 4\n"
                 "PRINT v.p",
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE FUNCTION get() AS INTEGER\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB bump()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T()\n"
                 "  bump(): bump()\n"
                 "END CONSTRUCTOR\n"
                 "SUB T.bump()\n"
                 "  x += 1\n"
                 "END SUB\n"
                 "FUNCTION T.get() AS INTEGER\n"
                 "  RETURN x\n"
                 "END FUNCTION\n"
                 "DIM v AS T\n"
                 "PRINT v.get()",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "PRIVATE:\n"
                 "  DECLARE OPERATOR CAST () AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE FUNCTION twice() AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR T.CAST () AS INTEGER\n"
                 "  RETURN x\n"
                 "END OPERATOR\n"
                 "FUNCTION T.twice() AS INTEGER\n"
                 "  RETURN this + this\n"
                 "END FUNCTION\n"
                 "DIM v AS T\n"
                 "v.x = 4\n"
                 "PRINT v.twice()",
                 " 8\n"));
    CHECK(prints("PRIVATE SUB s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "PUBLIC SUB t()\n"
                 "  PRINT \"t\"\n"
                 "END SUB\n"
                 "PRIVATE CONST c = 3\n"
                 "PUBLIC DIM x AS INTEGER = 4\n"
                 "PRIVATE TYPE R\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "PRIVATE STATIC z AS INTEGER\n"
                 "s(): t(): PRINT c; x",
                 "s\n"
                 "t\n"
                 " 3 4\n"));
}

/**
 * STATIC fields, STATIC member procedures, CONSTs and REDIM fields in a TYPE; outputs from fbc.
 */
static void test_statics(void) {
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "  DECLARE SUB bump()\n"
                 "END TYPE\n"
                 "DIM T.count AS INTEGER = 5\n"
                 "SUB T.bump()\n"
                 "  count += 1\n"
                 "  this.count += 10\n"
                 "  T.count += 100\n"
                 "END SUB\n"
                 "DIM v AS T, w AS T\n"
                 "v.bump()\n"
                 "PRINT T.count; v.count; w.count",
                 " 116 116 116\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC a(3) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.a(3) AS INTEGER\n"
                 "T.a(2) = 7\n"
                 "DIM v AS T\n"
                 "PRINT v.a(2); UBOUND(T.a)",
                 " 7 3\n"));
    CHECK(prints("TYPE A\n"
                 "  n AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR A()\n"
                 "  PRINT \"ctor\"\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR A()\n"
                 "  PRINT \"dtor\"\n"
                 "END DESTRUCTOR\n"
                 "TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC inst AS A\n"
                 "END TYPE\n"
                 "PRINT \"start\"\n"
                 "DIM T.inst AS A\n"
                 "PRINT \"after\"\n"
                 "T.inst.n = 3\n"
                 "PRINT T.inst.n",
                 "ctor\n"
                 "start\n"
                 "after\n"
                 " 3\n"
                 "dtor\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC inst AS T\n"
                 "END TYPE\n"
                 "DIM T.inst AS T\n"
                 "T.inst.x = 4\n"
                 "PRINT T.inst.x",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "END TYPE\n"
                 "DIM SHARED T.count AS INTEGER = 3\n"
                 "SUB s()\n"
                 "  PRINT T.count\n"
                 "END SUB\n"
                 "s()",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.count AS INTEGER = 3\n"
                 "SUB s()\n"
                 "  PRINT T.count\n"
                 "END SUB\n"
                 "s()",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.count AS INTEGER = 3\n"
                 "DIM v AS T, w AS T\n"
                 "v.x = 1\n"
                 "w = v\n"
                 "T.count = 9\n"
                 "PRINT w.x; w.count",
                 " 1 9\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC AS INTEGER a, b\n"
                 "END TYPE\n"
                 "DIM T.a AS INTEGER = 1\n"
                 "DIM T.b AS INTEGER = 2\n"
                 "PRINT T.a; T.b",
                 " 1 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.count AS INTEGER\n"
                 "DIM v AS T = (1, 2)\n"
                 "PRINT v.x; v.y",
                 " 1 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.count AS INTEGER = 1, y AS INTEGER = 2\n"
                 "PRINT T.count; y",
                 " 1 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC count AS INTEGER\n"
                 "END TYPE\n"
                 "T.count = 4\n"
                 "DIM T.count AS INTEGER = 1\n"
                 "PRINT T.count",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB hello(n AS INTEGER)\n"
                 "  DECLARE STATIC FUNCTION twice(n AS INTEGER) AS INTEGER\n"
                 "END TYPE\n"
                 "SUB T.hello(n AS INTEGER)\n"
                 "  PRINT \"hello\"; n\n"
                 "END SUB\n"
                 "FUNCTION T.twice(n AS INTEGER) AS INTEGER\n"
                 "  RETURN n * 2\n"
                 "END FUNCTION\n"
                 "DIM v AS T\n"
                 "T.hello(1)\n"
                 "v.hello(2)\n"
                 "T.hello 3\n"
                 "PRINT T.twice(4); v.twice(5)",
                 "hello 1\n"
                 "hello 2\n"
                 "hello 3\n"
                 " 8 10\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB hello()\n"
                 "END TYPE\n"
                 "STATIC SUB T.hello()\n"
                 "  PRINT \"hi\"\n"
                 "END SUB\n"
                 "T.hello()",
                 "hi\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC n AS INTEGER\n"
                 "  DECLARE STATIC SUB a()\n"
                 "  DECLARE STATIC SUB b()\n"
                 "END TYPE\n"
                 "DIM T.n AS INTEGER = 1\n"
                 "SUB T.a()\n"
                 "  b()\n"
                 "  n += 1\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "SUB T.b()\n"
                 "  PRINT \"b\"\n"
                 "END SUB\n"
                 "T.a()",
                 "b\n"
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s(a AS INTEGER)\n"
                 "  DECLARE SUB s(a AS STRING)\n"
                 "END TYPE\n"
                 "SUB T.s(a AS INTEGER)\n"
                 "  PRINT \"st\"\n"
                 "END SUB\n"
                 "SUB T.s(a AS STRING)\n"
                 "  PRINT \"in\"; x\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.s(1): v.s(\"a\"): T.s(2)",
                 "st\n"
                 "in 0\n"
                 "st\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC FUNCTION make(n AS INTEGER) AS T\n"
                 "END TYPE\n"
                 "FUNCTION T.make(n AS INTEGER) AS T\n"
                 "  DIM r AS T\n"
                 "  r.x = n\n"
                 "  RETURN r\n"
                 "END FUNCTION\n"
                 "DIM v AS T = T.make(6)\n"
                 "PRINT v.x; T.make(7).x",
                 " 6 7\n"));
    CHECK(prints("TYPE T\n"
                 "PRIVATE:\n"
                 "  x AS INTEGER\n"
                 "PUBLIC:\n"
                 "  DECLARE STATIC FUNCTION peek2(r AS T) AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION T.peek2(r AS T) AS INTEGER\n"
                 "  r.x = 5\n"
                 "  RETURN r.x\n"
                 "END FUNCTION\n"
                 "DIM v AS T\n"
                 "PRINT T.peek2(v)",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  DIM v AS T\n"
                 "  v.x = 3\n"
                 "  PRINT v.x\n"
                 "END SUB\n"
                 "T.s",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "WITH v\n"
                 "  .s()\n"
                 "END WITH",
                 "s\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST n = 3\n"
                 "  CONST s AS STRING = \"a\"\n"
                 "  DECLARE SUB p()\n"
                 "END TYPE\n"
                 "SUB T.p()\n"
                 "  PRINT n; s\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.p()\n"
                 "PRINT T.n; T.s; v.n",
                 " 3a\n"
                 " 3a 3\n"));
    CHECK(prints("TYPE T\n"
                 "  CONST n = 3\n"
                 "  a(n) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "PRINT UBOUND(v.a)",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  REDIM a(1 TO 3) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "PRINT UBOUND(v.a)",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST a = 1, b = a + 1\n"
                 "END TYPE\n"
                 "PRINT T.a; T.b",
                 " 1 2\n"));
    CHECK(prints("CONST g = 10\n"
                 "TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST a = g * 2\n"
                 "END TYPE\n"
                 "PRINT T.a",
                 " 20\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST a = 1\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "WITH v\n"
                 "  PRINT .a\n"
                 "END WITH",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST a = 5\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "T.s()",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER = 2\n"
                 "  STATIC k AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 7\n"
                 "SUB T.s()\n"
                 "  k += 1\n"
                 "  PRINT k\n"
                 "END SUB\n"
                 "T.s()\n"
                 "DIM v AS T\n"
                 "PRINT v.x",
                 " 8\n"
                 " 2\n"));
    CHECK(prints("CONST n = 1\n"
                 "TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST n = 2\n"
                 "  DECLARE SUB p()\n"
                 "END TYPE\n"
                 "SUB T.p()\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.p()\n"
                 "PRINT n",
                 " 2\n"
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC a() AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.a() AS INTEGER\n"
                 "REDIM T.a(4)\n"
                 "PRINT UBOUND(T.a)",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC s AS STRING\n"
                 "END TYPE\n"
                 "DIM T.s AS STRING\n"
                 "T.s = \"abc\"\n"
                 "PRINT T.s",
                 "abc\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER\n"
                 "SUB inc(BYREF n AS INTEGER)\n"
                 "  n += 1\n"
                 "END SUB\n"
                 "inc(T.k): inc(T.k)\n"
                 "PRINT T.k",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM AS INTEGER T.k = 3\n"
                 "PRINT T.k",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 2\n"
                 "SUB T.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "FUNCTION f() AS T\n"
                 "  PRINT \"f\"\n"
                 "  DIM r AS T\n"
                 "  RETURN r\n"
                 "END FUNCTION\n"
                 "PRINT f().k\n"
                 "f().s()",
                 " 2\n"
                 "s\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC a(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.a(2) AS INTEGER = {4, 5, 6}\n"
                 "PRINT T.a(1)",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s(n AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(n AS INTEGER)\n"
                 "  IF n > 0 THEN PRINT n; : T.s n - 1\n"
                 "END SUB\n"
                 "T.s 3",
                 " 3 2 1"));
    CHECK(prints("TYPE T\n"
                 "  STATIC k AS INTEGER\n"
                 "  x AS INTEGER = 1\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 4\n"
                 "DIM v AS T\n"
                 "PRINT v.x",
                 " 1\n"));
    CHECK(prints("TYPE A\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST c = 1\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "PRINT v.c + T.c",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST n = 4\n"
                 "END TYPE\n"
                 "DIM a(T.n) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC a(ANY) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.a(ANY) AS INTEGER\n"
                 "REDIM T.a(3)\n"
                 "PRINT UBOUND(T.a)",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC FUNCTION f() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION T.f() AS INTEGER\n"
                 "  PRINT \"f\"\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "T.f()",
                 "f\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "  DECLARE SUB m()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "SUB T.m()\n"
                 "  s()\n"
                 "  this.s()\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.m()",
                 "s\n"
                 "s\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC FUNCTION f() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION T.f() AS INTEGER\n"
                 "  f = 3\n"
                 "END FUNCTION\n"
                 "PRINT T.f()",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC a(5) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.a(5) AS INTEGER\n"
                 "DIM v AS T\n"
                 "PRINT UBOUND(v.a)",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 2.7\n"
                 "PRINT T.k",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC a(3) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.a(0 TO 3) AS INTEGER\n"
                 "PRINT T.a(3)",
                 " 0\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM SHARED AS INTEGER T.k, y\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC s AS STRING\n"
                 "END TYPE\n"
                 "DIM T.s AS STRING\n"
                 "SUB p()\n"
                 "  T.s += \"x\"\n"
                 "END SUB\n"
                 "p(): p()\n"
                 "PRINT T.s",
                 "xx\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  REDIM a(ANY) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "REDIM v.a(2)\n"
                 "PRINT UBOUND(v.a)",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  REDIM a(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T, w AS T\n"
                 "v.a(1) = 5\n"
                 "w = v\n"
                 "REDIM PRESERVE v.a(4)\n"
                 "PRINT UBOUND(v.a); v.a(1); w.a(1); UBOUND(w.a)",
                 " 4 5 5 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER, j AS STRING\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 1\n"
                 "DIM T.j AS STRING\n"
                 "PRINT T.k",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST k AS INTEGER = 2.6\n"
                 "END TYPE\n"
                 "PRINT T.k",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  CONST k = \"a\" + \"b\"\n"
                 "END TYPE\n"
                 "PRINT T.k",
                 "ab\n"));
    CHECK(prints("TYPE T\n"
                 "  CONST n = 3\n"
                 "  b AS INTEGER = n + 1\n"
                 "  STATIC k AS INTEGER\n"
                 "  c AS INTEGER = k\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 7\n"
                 "DIM v AS T\n"
                 "PRINT v.b; v.c",
                 " 4 7\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 3\n"
                 "DIM v AS T\n"
                 "WITH v\n"
                 "  .k += 1\n"
                 "  PRINT .k\n"
                 "END WITH",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "  DECLARE STATIC FUNCTION f() AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 3\n"
                 "FUNCTION T.f() AS INTEGER\n"
                 "  RETURN T.k * 2\n"
                 "END FUNCTION\n"
                 "SUB s()\n"
                 "  PRINT T.f(); T.k\n"
                 "END SUB\n"
                 "s()",
                 " 6 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 1\n"
                 "SUB T.s()\n"
                 "  DIM k AS INTEGER = 5\n"
                 "  PRINT k; T.k\n"
                 "END SUB\n"
                 "T.s()",
                 " 5 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 1\n"
                 "DIM k AS INTEGER = 2\n"
                 "PRINT k; T.k",
                 " 2 1\n"));
    CHECK(prints("TYPE Counter\n"
                 "    CONST limit = 3\n"
                 "    STATIC made AS INTEGER\n"
                 "    n AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR ()\n"
                 "    DECLARE STATIC FUNCTION total () AS INTEGER\n"
                 "END TYPE\n"
                 "DIM Counter.made AS INTEGER = 0\n"
                 "CONSTRUCTOR Counter ()\n"
                 "    made += 1\n"
                 "    n = made\n"
                 "END CONSTRUCTOR\n"
                 "FUNCTION Counter.total () AS INTEGER\n"
                 "    RETURN made\n"
                 "END FUNCTION\n"
                 "DIM a AS Counter, b AS Counter\n"
                 "PRINT Counter.total(); b.made; Counter.limit",
                 " 2 2 3\n"));
}

/**
 * Inheritance: base parts made and destroyed in order, VIRTUAL calls, BASE, IS, slicing, as fbc runs them.
 */
static void test_inheritance(void) {
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "vb.x = 1\n"
                 "vb.y = 2\n"
                 "PRINT vb.x; vb.y",
                 " 1 2\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "vb.x = 5\n"
                 "PRINT vb.x",
                 " 5\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  x = 1\n"
                 "  base.x = 2\n"
                 "  PRINT x; base.x; this.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.s()",
                 " 1 2 1\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB s(BYREF va AS TA)\n"
                 "  va.x += 1\n"
                 "  PRINT va.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.x = 4\n"
                 "s(vb)\n"
                 "PRINT vb.x",
                 " 5\n"
                 " 5\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB s(BYVAL va AS TA)\n"
                 "  va.x += 1\n"
                 "  PRINT va.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.x = 4\n"
                 "s(vb)\n"
                 "PRINT vb.x",
                 " 5\n"
                 " 4\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "DIM va AS TA\n"
                 "vb.x = 4\n"
                 "va = vb\n"
                 "PRINT va.x",
                 " 4\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  va.s()\n"
                 "END SUB\n"
                 "DIM va AS TA\n"
                 "DIM vb AS TB\n"
                 "t(va)\n"
                 "t(vb)",
                 "A\n"
                 "B\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s() OVERRIDE\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "  base.s()\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.s()",
                 "B\n"
                 "A\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE ABSTRACT SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  va.s()\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 "B\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "  PRINT \"A ctor\"\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TA()\n"
                 "  PRINT \"A dtor\"\n"
                 "END DESTRUCTOR\n"
                 "CONSTRUCTOR TB()\n"
                 "  PRINT \"B ctor\"\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TB()\n"
                 "  PRINT \"B dtor\"\n"
                 "END DESTRUCTOR\n"
                 "SCOPE\n"
                 "  DIM vb AS TB\n"
                 "END SCOPE",
                 "A ctor\n"
                 "B ctor\n"
                 "B dtor\n"
                 "A dtor\n"));
    CHECK(prints("TYPE TA\n"
                 "PROTECTED:\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  x = 3\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.s()",
                 " 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A.s\"; x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.x = 9\n"
                 "vb.s()",
                 "A.s 9\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "SUB TC.s()\n"
                 "  PRINT \"C\"\n"
                 "END SUB\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  va.s()\n"
                 "END SUB\n"
                 "SUB u(BYREF vb AS TB)\n"
                 "  vb.s()\n"
                 "END SUB\n"
                 "DIM vc AS TC\n"
                 "t(vc)\n"
                 "u(vc)\n"
                 "vc.s()",
                 "B\n"
                 "B\n"
                 "C\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR TA()\n"
                 "  PRINT \"dA\"\n"
                 "END DESTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR TB()\n"
                 "  PRINT \"dB\"\n"
                 "END DESTRUCTOR\n"
                 "SCOPE\n"
                 "  DIM vb AS TB\n"
                 "END SCOPE",
                 "dB\n"
                 "dA\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "  DECLARE VIRTUAL OPERATOR += (BYVAL k AS INTEGER)\n"
                 "END TYPE\n"
                 "OPERATOR TA.+= (BYVAL k AS INTEGER)\n"
                 "  x += k\n"
                 "END OPERATOR\n"
                 "DIM va AS TA\n"
                 "va += 2\n"
                 "PRINT va.x",
                 " 2\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL PROPERTY p() AS INTEGER\n"
                 "END TYPE\n"
                 "PROPERTY TA.p() AS INTEGER\n"
                 "  RETURN 1\n"
                 "END PROPERTY\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE PROPERTY p() AS INTEGER\n"
                 "END TYPE\n"
                 "PROPERTY TB.p() AS INTEGER\n"
                 "  RETURN 2\n"
                 "END PROPERTY\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  PRINT va.p\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 " 2\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  z AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t(BYREF o AS OBJECT)\n"
                 "  PRINT o IS TA; o IS TB; o IS TC\n"
                 "END SUB\n"
                 "DIM va AS TA\n"
                 "DIM vb AS TB\n"
                 "DIM vc AS TC\n"
                 "t(va)\n"
                 "t(vb)\n"
                 "t(vc)",
                 "-1 0 0\n"
                 "-1-1 0\n"
                 "-1-1-1\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  base(1, 2)\n"
                 "  PRINT x; y\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 " 1 2\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "  PRINT \"A()\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                 "  PRINT \"A(v)\"; v\n"
                 "  x = v\n"
                 "END CONSTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER = 5\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  PRINT \"B()\"; x; y\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR TB(BYVAL v AS INTEGER)\n"
                 "  base(v * 2)\n"
                 "  PRINT \"B(v)\"; x; y\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB\n"
                 "DIM vb2 AS TB = TB(4)",
                 "A()\n"
                 "B() 0 5\n"
                 "A(v) 8\n"
                 "B(v) 8 5\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TC.s()\n"
                 "  x = 3\n"
                 "  base.x = 2\n"
                 "  base.base.x = 1\n"
                 "  PRINT x; base.x; base.base.x\n"
                 "END SUB\n"
                 "DIM vc AS TC\n"
                 "vc.s()",
                 " 3 2 1\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB = TYPE<TB>(1, 2)\n"
                 "PRINT vb.x; vb.y",
                 " 1 2\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB = TYPE<TB>((1), 2)\n"
                 "PRINT vb.x; vb.y",
                 " 1 2\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION f() AS TA\n"
                 "  DIM vb AS TB\n"
                 "  vb.x = 3\n"
                 "  RETURN vb\n"
                 "END FUNCTION\n"
                 "PRINT f().x",
                 " 3\n"));
    CHECK(prints("type ta extends object\n"
                 "  x as integer\n"
                 "end type\n"
                 "dim va as ta\n"
                 "print va.x",
                 " 0\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "DIM va AS TA\n"
                 "PRINT va IS TB = 0\n"
                 "PRINT NOT va IS TB\n"
                 "PRINT -(va IS TB)\n"
                 "PRINT va IS TB AND 1",
                 "-1\n"
                 "-1\n"
                 " 0\n"
                 " 0\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL FUNCTION nm() AS STRING\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE FUNCTION nm() AS STRING\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "FUNCTION TA.nm() AS STRING\n"
                 "  RETURN \"A\"\n"
                 "END FUNCTION\n"
                 "FUNCTION TB.nm() AS STRING\n"
                 "  RETURN \"B\"\n"
                 "END FUNCTION\n"
                 "CONSTRUCTOR TA()\n"
                 "  PRINT \"cA \"; nm()\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TA()\n"
                 "  PRINT \"dA \"; nm()\n"
                 "END DESTRUCTOR\n"
                 "CONSTRUCTOR TB()\n"
                 "  PRINT \"cB \"; nm()\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TB()\n"
                 "  PRINT \"dB \"; nm()\n"
                 "END DESTRUCTOR\n"
                 "SCOPE\n"
                 "  DIM vb AS TB\n"
                 "END SCOPE",
                 "cA A\n"
                 "cB B\n"
                 "dB B\n"
                 "dA A\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR TA(BYREF o AS TA)\n"
                 "  PRINT \"copy\"; o.x\n"
                 "  x = o.x + 1\n"
                 "END CONSTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB s(BYVAL va AS TA)\n"
                 "  PRINT va.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.x = 4\n"
                 "s(vb)",
                 "copy 4\n"
                 " 5\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE OPERATOR LET(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "OPERATOR TA.LET(BYREF o AS TA)\n"
                 "  PRINT \"let\"\n"
                 "  x = o.x * 10\n"
                 "END OPERATOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM va AS TA\n"
                 "DIM vb AS TB\n"
                 "vb.x = 2\n"
                 "va = vb\n"
                 "PRINT va.x",
                 "let\n"
                 " 20\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM arr(2) AS TA\n"
                 "DIM vb AS TB\n"
                 "vb.x = 7\n"
                 "arr(1) = vb\n"
                 "PRINT arr(1).x",
                 " 7\n"));
    CHECK(prints("TYPE TA\n"
                 "PROTECTED:\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "SUB TB.s(BYREF o AS TA)\n"
                 "  o.x = 3\n"
                 "  PRINT o.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "DIM va AS TA\n"
                 "vb.s(va)",
                 " 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  k AS INTEGER\n"
                 "PROTECTED:\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB t()\n"
                 "END TYPE\n"
                 "SUB TB.t()\n"
                 "  s()\n"
                 "  base.s()\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.t()",
                 "s\n"
                 "s\n"));
    CHECK(prints("TYPE TA\n"
                 "  k AS INTEGER\n"
                 "PROTECTED:\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "  PRINT \"cA\"\n"
                 "END CONSTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB",
                 "cA\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "WITH vb\n"
                 "  .x = 1\n"
                 "  .y = 2\n"
                 "  PRINT .x + .y\n"
                 "END WITH",
                 " 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER = 7\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER = 8\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "PRINT vb.x; vb.y",
                 " 7 8\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "  CONST c = 4\n"
                 "END TYPE\n"
                 "DIM TA.k AS INTEGER = 3\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  PRINT k; c; TB.k; TB.c\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.s()\n"
                 "PRINT vb.k; TB.k",
                 " 3 4 3 4\n"
                 " 3 3\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE ABSTRACT SUB s()\n"
                 "  DECLARE ABSTRACT SUB t()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  DECLARE SUB t()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "SUB TC.t()\n"
                 "  PRINT \"t\"\n"
                 "END SUB\n"
                 "DIM vc AS TC\n"
                 "vc.s()\n"
                 "vc.t()",
                 "s\n"
                 "t\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "SUB TC.s()\n"
                 "  PRINT \"C\"\n"
                 "END SUB\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  va.s()\n"
                 "END SUB\n"
                 "DIM vc AS TC\n"
                 "t(vc)",
                 "C\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "  DECLARE SUB u()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "SUB TB.u()\n"
                 "  base.s()\n"
                 "  s()\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.u()",
                 "A\n"
                 "B\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"; x\n"
                 "END SUB\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"; x; y\n"
                 "END SUB\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  DIM other AS TA\n"
                 "  other.x = 9\n"
                 "  va = other\n"
                 "  va.s()\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.y = 5\n"
                 "t(vb)\n"
                 "vb.s()",
                 "B 9 5\n"
                 "B 9 5\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "vb.x = 2\n"
                 "PRINT vb.x",
                 " 2\n"));
    CHECK(prints("TYPE TI\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TQ\n"
                 "  i AS TI\n"
                 "  c AS INTEGER\n"
                 "END TYPE\n"
                 "DIM q AS TQ = TYPE<TQ>(1, 2, 3)\n"
                 "PRINT q.i.a; q.i.b; q.c",
                 " 1 2 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  w AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB = TYPE<TB>((1, 4), 2)\n"
                 "PRINT vb.x; vb.w; vb.y",
                 " 1 4 2\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  w AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB = TYPE<TB>(1)\n"
                 "PRINT vb.x; vb.w; vb.y",
                 " 1 0 0\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  base(5)\n"
                 "  PRINT x\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 " 5\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  IF va IS TB THEN PRINT \"TB\" ELSE PRINT \"TA\"\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)\n"
                 "DIM va AS TA\n"
                 "t(va)",
                 "TB\n"
                 "TA\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  DIM k AS INTEGER\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR",
                 ""));
    CHECK(prints("TYPE TA\n"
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
                 "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB(BYVAL v AS INTEGER)\n"
                 "  ' comment\n"
                 "  base(v + 1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB = TB(2)",
                 "A 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "  DECLARE OPERATOR += (BYVAL k AS INTEGER)\n"
                 "END TYPE\n"
                 "OPERATOR TB.+= (BYVAL k AS INTEGER)\n"
                 "  base.x += k\n"
                 "END OPERATOR\n"
                 "DIM vb AS TB\n"
                 "vb += 3\n"
                 "PRINT vb.x",
                 " 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s(BYVAL k AS INTEGER)\n"
                 "  DECLARE SUB s(BYREF t AS STRING)\n"
                 "END TYPE\n"
                 "SUB TA.s(BYVAL k AS INTEGER)\n"
                 "  PRINT \"int\"; k\n"
                 "END SUB\n"
                 "SUB TA.s(BYREF t AS STRING)\n"
                 "  PRINT \"str \"; t\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  base.s(1)\n"
                 "  base.s(\"a\")\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.s()",
                 "int 1\n"
                 "str a\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE STATIC SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TB.s()",
                 "s\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  s AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "vb.s = 3\n"
                 "PRINT vb.s",
                 " 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE FUNCTION x() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION TB.x() AS INTEGER\n"
                 "  RETURN 5\n"
                 "END FUNCTION\n"
                 "DIM vb AS TB\n"
                 "PRINT vb.x()",
                 " 5\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  DIM t AS STRING\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 "A 1\n"));
    CHECK(prints("TYPE TA\n"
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
                 "here:\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 "A 1\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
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
                 "  base()\n"
                 "  PRINT \"ok\"\n"
                 "END CONSTRUCTOR\n"
                 "DIM vc AS TC",
                 "ok\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "PROTECTED:\n"
                 "  DECLARE CONSTRUCTOR(BYVAL v AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR TA(BYVAL v AS INTEGER)\n"
                 "  PRINT \"p\"; v\n"
                 "END CONSTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 "p 1\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TX AS TA\n"
                 "TYPE TB EXTENDS TX\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "vb.x = 1\n"
                 "PRINT vb.x",
                 " 1\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR TA()\n"
                 "END DESTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE DESTRUCTOR() OVERRIDE\n"
                 "END TYPE\n"
                 "DESTRUCTOR TB()\n"
                 "  PRINT \"dB\"\n"
                 "END DESTRUCTOR\n"
                 "SCOPE\n"
                 "  DIM vb AS TB\n"
                 "END SCOPE",
                 "dB\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "  DECLARE VIRTUAL OPERATOR LET(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "OPERATOR TA.LET(BYREF o AS TA)\n"
                 "  PRINT \"letA\"\n"
                 "  x = o.x\n"
                 "END OPERATOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE OPERATOR LET(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "OPERATOR TB.LET(BYREF o AS TA)\n"
                 "  PRINT \"letB\"\n"
                 "END OPERATOR\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  DIM other AS TA\n"
                 "  va = other\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 "letB\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "  DECLARE VIRTUAL OPERATOR CAST() AS STRING\n"
                 "END TYPE\n"
                 "OPERATOR TA.CAST() AS STRING\n"
                 "  RETURN \"A\"\n"
                 "END OPERATOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE OPERATOR CAST() AS STRING\n"
                 "END TYPE\n"
                 "OPERATOR TB.CAST() AS STRING\n"
                 "  RETURN \"B\"\n"
                 "END OPERATOR\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  PRINT va\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 "B\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "  DECLARE VIRTUAL SUB s()\n"
                 "  DECLARE SUB u()\n"
                 "END TYPE\n"
                 "SUB TA.s()\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TA.u()\n"
                 "  PRINT \"u\"\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB s()\n"
                 "  DECLARE SUB w()\n"
                 "END TYPE\n"
                 "SUB TB.s()\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "SUB TB.w()\n"
                 "  u()\n"
                 "  s()\n"
                 "END SUB\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  WITH va\n"
                 "    .s()\n"
                 "  END WITH\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.w()\n"
                 "t(vb)",
                 "u\n"
                 "B\n"
                 "B\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  REM hello\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 "A 1\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TX AS TB\n"
                 "DIM va AS TA\n"
                 "PRINT va IS TX",
                 " 0\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  z AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB = (1, 2, 3)\n"
                 "PRINT vb.x; vb.y; vb.z",
                 " 1 2 3\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  z AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB = ((1, 2), 3)\n"
                 "PRINT vb.x; vb.y; vb.z",
                 " 1 2 3\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t(BYVAL va AS TA)\n"
                 "  PRINT va IS TB\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 " 0\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "DIM va AS TA = vb\n"
                 "PRINT va IS TB",
                 " 0\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vb AS TB\n"
                 "DIM w AS TA\n"
                 "w = vb\n"
                 "PRINT w IS TB",
                 " 0\n"));
    CHECK(prints("TYPE TI\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TQ\n"
                 "  i AS TI\n"
                 "  c AS INTEGER\n"
                 "END TYPE\n"
                 "DIM q AS TQ = ((1, 2), 3)\n"
                 "PRINT q.i.a; q.i.b; q.c",
                 " 1 2 3\n"));
    CHECK(prints("TYPE TI\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TQ\n"
                 "  i AS TI\n"
                 "  c AS INTEGER\n"
                 "END TYPE\n"
                 "DIM q AS TQ = (1, 2)\n"
                 "PRINT q.i.a; q.i.b; q.c",
                 " 1 2 0\n"));
    CHECK(prints("TYPE TA\n"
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
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  k AS INTEGER\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  DIM t AS TI\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 "A 1\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  k AS INTEGER\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR TI()\n"
                 "END DESTRUCTOR\n"
                 "CONSTRUCTOR TB()\n"
                 "  DIM t AS TI\n"
                 "  base(1)\n"
                 "END CONSTRUCTOR\n"
                 "DIM vb AS TB",
                 "A 1\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL FUNCTION nm() AS STRING\n"
                 "  DECLARE SUB disp()\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE FUNCTION nm() AS STRING OVERRIDE\n"
                 "  DECLARE SUB disp2()\n"
                 "END TYPE\n"
                 "FUNCTION TA.nm() AS STRING\n"
                 "  RETURN \"A\"\n"
                 "END FUNCTION\n"
                 "FUNCTION TB.nm() AS STRING\n"
                 "  RETURN \"B\"\n"
                 "END FUNCTION\n"
                 "SUB TA.disp()\n"
                 "  PRINT nm(); this.nm()\n"
                 "END SUB\n"
                 "SUB TB.disp2()\n"
                 "  PRINT nm(); this.nm(); base.nm()\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.disp()\n"
                 "vb.disp2()\n"
                 "DIM va AS TA\n"
                 "va.disp()",
                 "BB\n"
                 "BBA\n"
                 "AA\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  DECLARE SUB s(BYREF va AS TA)\n"
                 "  DECLARE SUB s(BYREF vb AS TB)\n"
                 "END TYPE\n"
                 "SUB TK.s(BYREF va AS TA)\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TK.s(BYREF vb AS TB)\n"
                 "  PRINT \"B\"\n"
                 "END SUB\n"
                 "DIM vc AS TC\n"
                 "DIM kk AS TK\n"
                 "kk.s(vc)",
                 "B\n"));
    CHECK(prints("TYPE TA\n"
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
                 "  DECLARE SUB s(BYREF va AS TA)\n"
                 "  DECLARE SUB s(BYVAL n AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB TK.s(BYREF va AS TA)\n"
                 "  PRINT \"A\"\n"
                 "END SUB\n"
                 "SUB TK.s(BYVAL n AS INTEGER)\n"
                 "  PRINT \"I\"\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "DIM kk AS TK\n"
                 "kk.s(vb)\n"
                 "kk.s(3)",
                 "A\n"
                 "I\n"));
    CHECK(prints("TYPE TF\n"
                 "  k AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TF()\n"
                 "  PRINT \"cF\";\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TF()\n"
                 "  PRINT \"dF\";\n"
                 "END DESTRUCTOR\n"
                 "TYPE TA\n"
                 "  fa AS TF\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "  PRINT \"cA\";\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TA()\n"
                 "  PRINT \"dA\";\n"
                 "END DESTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  fb AS TF\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  PRINT \"cB\";\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TB()\n"
                 "  PRINT \"dB\";\n"
                 "END DESTRUCTOR\n"
                 "TYPE TC EXTENDS TB\n"
                 "  fc AS TF\n"
                 "END TYPE\n"
                 "SCOPE\n"
                 "  DIM vc AS TC\n"
                 "  PRINT\n"
                 "END SCOPE\n"
                 "PRINT",
                 "cFcAcFcBcF\n"
                 "dFdBdFdAdF\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "  DECLARE VIRTUAL SUB who()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "  who()\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TA()\n"
                 "  who()\n"
                 "END DESTRUCTOR\n"
                 "SUB TA.who()\n"
                 "  PRINT \"A\";\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "  DECLARE SUB who() OVERRIDE\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TB()\n"
                 "  who()\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR TB()\n"
                 "  who()\n"
                 "END DESTRUCTOR\n"
                 "SUB TB.who()\n"
                 "  PRINT \"B\";\n"
                 "END SUB\n"
                 "SCOPE\n"
                 "  DIM vb AS TB\n"
                 "END SCOPE\n"
                 "PRINT",
                 "ABBA\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE SUB f()\n"
                 "END TYPE\n"
                 "SUB TA.f()\n"
                 "  PRINT \"fA\"; x\n"
                 "END SUB\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB f()\n"
                 "END TYPE\n"
                 "SUB TB.f()\n"
                 "  PRINT \"fB\"\n"
                 "END SUB\n"
                 "TYPE TC EXTENDS TB\n"
                 "  DECLARE SUB f()\n"
                 "END TYPE\n"
                 "SUB TC.f()\n"
                 "  base.f()\n"
                 "  base.base.f()\n"
                 "  base.base.x = 7\n"
                 "  base.base.f()\n"
                 "END SUB\n"
                 "DIM vc AS TC\n"
                 "vc.f()",
                 "fB\n"
                 "fA 0\n"
                 "fA 7\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  z AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  PRINT va IS TB; va IS TC; NOT va IS TB\n"
                 "END SUB\n"
                 "DIM va AS TA\n"
                 "DIM vb AS TB\n"
                 "DIM vc AS TC\n"
                 "t(va)\n"
                 "t(vb)\n"
                 "t(vc)",
                 " 0 0-1\n"
                 "-1 0 0\n"
                 "-1-1 0\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TC EXTENDS TB\n"
                 "  z AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vc AS TC = TYPE<TC>(1, 2, 3)\n"
                 "PRINT vc.x; vc.y; vc.z\n"
                 "DIM w AS TC = (((4), 5), 6)\n"
                 "PRINT w.x; w.y; w.z\n"
                 "DIM q AS TC = ((7, 8), 9)\n"
                 "PRINT q.x; q.y; q.z",
                 " 1 2 3\n"
                 " 4 5 6\n"
                 " 7 8 9\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "  DECLARE CONSTRUCTOR(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR TA()\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR TA(BYREF o AS TA)\n"
                 "  PRINT \"copy\";\n"
                 "  x = o.x + 1\n"
                 "END CONSTRUCTOR\n"
                 "TYPE TB EXTENDS TA\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB t(BYVAL va AS TA)\n"
                 "  PRINT va.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.x = 4\n"
                 "t(vb)",
                 "copy 5\n"));
    CHECK(prints("TYPE TA\n"
                 "PROTECTED:\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE SUB f(BYREF o AS TA)\n"
                 "END TYPE\n"
                 "SUB TB.f(BYREF o AS TA)\n"
                 "  o.x = 3\n"
                 "  x = 4\n"
                 "  PRINT o.x; x\n"
                 "END SUB\n"
                 "DIM va AS TA\n"
                 "DIM vb AS TB\n"
                 "vb.f(va)",
                 " 3 4\n"));
    CHECK(prints("TYPE TA\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE TB EXTENDS TA\n"
                 "  x AS STRING\n"
                 "  DECLARE SUB f()\n"
                 "END TYPE\n"
                 "SUB TB.f()\n"
                 "  x = \"s\"\n"
                 "  base.x = 9\n"
                 "  PRINT x; base.x\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "vb.f()\n"
                 "PRINT vb.x",
                 "s 9\n"
                 "s\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE ABSTRACT FUNCTION area() AS DOUBLE\n"
                 "  DECLARE SUB report()\n"
                 "END TYPE\n"
                 "SUB TA.report()\n"
                 "  PRINT area()\n"
                 "END SUB\n"
                 "TYPE TS EXTENDS TA\n"
                 "  w AS DOUBLE\n"
                 "  DECLARE FUNCTION area() AS DOUBLE OVERRIDE\n"
                 "END TYPE\n"
                 "FUNCTION TS.area() AS DOUBLE\n"
                 "  RETURN w * w\n"
                 "END FUNCTION\n"
                 "DIM sq AS TS\n"
                 "sq.w = 3\n"
                 "sq.report()",
                 " 9\n"));
    CHECK(prints("TYPE TA EXTENDS OBJECT\n"
                 "  DECLARE VIRTUAL PROPERTY v() AS INTEGER\n"
                 "END TYPE\n"
                 "PROPERTY TA.v() AS INTEGER\n"
                 "  RETURN 1\n"
                 "END PROPERTY\n"
                 "TYPE TB EXTENDS TA\n"
                 "  DECLARE PROPERTY v() AS INTEGER OVERRIDE\n"
                 "END TYPE\n"
                 "PROPERTY TB.v() AS INTEGER\n"
                 "  RETURN 2\n"
                 "END PROPERTY\n"
                 "SUB t(BYREF va AS TA)\n"
                 "  PRINT va.v\n"
                 "END SUB\n"
                 "DIM vb AS TB\n"
                 "t(vb)",
                 " 2\n"));
}

/**
 * The names of FreeBASIC's run-time procedures (LEFT, CLS, RND ...), which it declares rather than reserves, as fbc treats them.
 */
static void test_runtime_names(void) {
    CHECK(prints("FUNCTION left(BYVAL k AS INTEGER) AS INTEGER\n"
                 "  RETURN k * 2\n"
                 "END FUNCTION\n"
                 "PRINT left(4)",
                 " 8\n"));
    CHECK(prints("TYPE TR\n"
                 "  k AS INTEGER\n"
                 "  DECLARE FUNCTION left() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION TR.left() AS INTEGER\n"
                 "  RETURN 7\n"
                 "END FUNCTION\n"
                 "DIM r AS TR\n"
                 "PRINT r.left(); LEFT(\"AB\", 1)",
                 " 7A\n"));
    CHECK(prints("TYPE left\n"
                 "  k AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS left\n"
                 "PRINT v.k",
                 " 0\n"));
    CHECK(prints("TYPE TR\n"
                 "  left AS INTEGER\n"
                 "  right AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS TR\n"
                 "r.left = 1\n"
                 "r.right = 2\n"
                 "WITH r\n"
                 "  PRINT .left; .right\n"
                 "END WITH",
                 " 1 2\n"));
    CHECK(prints("PRINT left(\"HELLO\", 3)",
                 "HEL\n"));
    CHECK(prints("SUB left()\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "left()",
                 "s\n"));
    CHECK(prints("FUNCTION left(BYREF s AS STRING, BYVAL n AS INTEGER) AS STRING\n"
                 "  RETURN \"x\"\n"
                 "END FUNCTION\n"
                 "PRINT left(\"ab\", 1)",
                 "x\n"));
    CHECK(prints("FUNCTION hex(BYVAL s AS STRING) AS STRING\n"
                 "  RETURN \"h\" & s\n"
                 "END FUNCTION\n"
                 "PRINT hex(\"q\"); hex(255)",
                 "hqFF\n"));
    CHECK(prints("TYPE TR\n"
                 "  pos AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TR.s()\n"
                 "  pos = 3\n"
                 "  PRINT pos\n"
                 "END SUB\n"
                 "DIM r AS TR\n"
                 "r.s()",
                 " 3\n"));
    CHECK(prints("PRINT left$(\"abc\", 1)",
                 "a\n"));
    CHECK(prints("RANDOMIZE TIMER\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("left(\"a\", 1)",
                 ""));
    CHECK(prints("TYPE TR\n"
                 "  k AS INTEGER\n"
                 "  DECLARE SUB cls()\n"
                 "END TYPE\n"
                 "SUB TR.cls()\n"
                 "  PRINT \"m\"\n"
                 "END SUB\n"
                 "DIM r AS TR\n"
                 "r.cls()",
                 "m\n"));
    CHECK(prints("TYPE TR\n"
                 "  k AS INTEGER\n"
                 "  DECLARE SUB cls()\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB TR.cls()\n"
                 "  PRINT \"m\"\n"
                 "END SUB\n"
                 "SUB TR.s()\n"
                 "  cls\n"
                 "END SUB\n"
                 "DIM r AS TR\n"
                 "r.s()",
                 "m\n"));
}

/**
 * Output as fbc gives it: RND's numbers from RANDOMIZE's seeds and algorithms (fbc's
 * generators), numbers printed to 16 digits as fbc's %.16g, and statements around labels.
 * The outputs come from fbc.
 */
static void test_fbc_output(void) {
    CHECK(prints("PRINT 1\n"
                 "timer:\n"
                 "PRINT 2",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("rnd:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("locate:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("inkey:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("freefile:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("csrlin:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("randomize:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("time:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("fre:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("pos:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("screeninfo:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("curdir:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("d:\n"
                 "DATA 1\n"
                 "SUB f\n"
                 "    RESTORE d\n"
                 "    DIM x AS INTEGER\n"
                 "    READ x\n"
                 "    PRINT x\n"
                 "END SUB\n"
                 "f",
                 " 1\n"));
    CHECK(prints("SUB f\n"
                 "    RESTORE d\n"
                 "END SUB\n"
                 "d:\n"
                 "DATA 1",
                 ""));
    CHECK(prints("IF 1 THEN\n"
                 "PRINT 1\n"
                 "ELSE PRINT 2\n"
                 "END IF",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "DIM i AS INTEGER\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SCOPE\n"
                 "    GOTO x\n"
                 "END SCOPE\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("x:\n"
                 "DIM s AS STRING = \"a\"\n"
                 "PRINT s\n"
                 "IF LEN(s) < 3 THEN s = s + \"b\": GOTO y\n"
                 "y:\n"
                 "PRINT s",
                 "a\n"
                 "ab\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 2\n"
                 "    GOTO x\n"
                 "NEXT\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "TYPE T\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "DIM t AS INTEGER\n"
                 "CONST c = 1\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "DIM SHARED g AS INTEGER\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "STATIC v AS INTEGER\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "VAR v = 1\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("DIM a AS DOUBLE = 1125899906842624.5\n"
                 "PRINT a\n"
                 "DIM b AS DOUBLE = 1125899906842625.5\n"
                 "PRINT b\n"
                 "DIM c AS DOUBLE = 2251799813685248.5\n"
                 "PRINT c",
                 " 1125899906842625\n"
                 " 1125899906842626\n"
                 " 2251799813685249\n"));
    CHECK(prints("PRINT STR(1 / 3); \"|\"; STR(2 / 3)\n"
                 "WRITE 1 / 3, 0.1 + 0.2",
                 "0.3333333333333333|0.6666666666666666\n"
                 "0.3333333333333333,0.3\n"));
    CHECK(prints("PRINT 1 / 3; 2 / 3; 0.1 + 0.2; 1 / 7; 100 / 3",
                 " 0.3333333333333333 0.6666666666666666 0.3 0.1428571428571429 33.33333333333334\n"));
    CHECK(prints("PRINT RND; RND; RND\n"
                 "PRINT RND(0); RND(-1); RND(0)",
                 " 0.3300995409954339 0.3290384791325778 0.5324827746953815\n"
                 " 0.5324827746953815 0.7599449595436454 0.7599449595436454\n"));
    CHECK(prints("RANDOMIZE 1\n"
                 "PRINT RND; RND\n"
                 "RANDOMIZE 12345.7\n"
                 "PRINT RND\n"
                 "RANDOMIZE -5\n"
                 "PRINT RND\n"
                 "RANDOMIZE 5000000000\n"
                 "PRINT RND",
                 " 0.4741081390529871 0.5322495927102864\n"
                 " 0.04993215156719089\n"
                 " 0.696625453652814\n"
                 " 0.6926333045121282\n"));
    CHECK(prints("RANDOMIZE 1, 1\n"
                 "PRINT RND; RND\n"
                 "RANDOMIZE 1, 2\n"
                 "PRINT RND; RND; RND(0)\n"
                 "RANDOMIZE 1, 3\n"
                 "PRINT RND\n"
                 "RANDOMIZE 1, 4\n"
                 "PRINT RND; RND; RND(0); RND(-3); RND\n"
                 "RANDOMIZE 7, 0\n"
                 "PRINT RND",
                 " 0.563568115234375 0.19329833984375\n"
                 " 0.2364555252715945 0.3692706737201661 0.3692706737201661\n"
                 " 0.4741081390529871\n"
                 " 0.4256621599197388 0.8280971646308899 0.8280971646308899 0.9633256793022156 0.9124332666397095\n"
                 " 0.5273729779291898\n"));
    CHECK(prints("PRINT 4.9e-324; 1.7976931348623157e308; 2.2250738585072014e-308",
                 " 4.940656458412465e-324 1.797693134862316e+308 2.225073858507201e-308\n"));
    CHECK(prints("RANDOMIZE 9, 2\n"
                 "PRINT RND\n"
                 "RANDOMIZE 3.25, 4\n"
                 "PRINT RND; RND",
                 " 0.2395559446886182\n"
                 " 0.4054912924766541 0.508055567741394\n"));
    CHECK(prints("RANDOMIZE 2\n"
                 "PRINT RND(0.00000000001); RND(1e-50)",
                 " 0.8672791388817132 0.8672791388817132\n"));
    CHECK(prints("PRINT RND\n"
                 "RANDOMIZE 0\n"
                 "PRINT RND",
                 " 0.3300995409954339\n"
                 " 0.3300995409954339\n"));
    CHECK(prints("PRINT -5; 1 / 3",
                 "-5 0.3333333333333333\n"));
    CHECK(prints("PRINT 123456789012345; 1234567890123456",
                 " 123456789012345 1234567890123456\n"));
    CHECK(prints("PRINT 0.001; 100000; 2 ^ 0.5",
                 " 0.001 100000 1.414213562373095\n"));
    CHECK(prints("PRINT FRAC(2.75); FRAC(-2.75); ASIN(1); ACOS(0); ASIN(-0.5); ACOS(-1)",
                 " 0.75-0.75 1.570796326794897 1.570796326794897-0.5235987755982989 3.141592653589793\n"));
    CHECK(prints("PRINT INT(-2.5); FIX(-2.5); ABS(-3); SGN(-2); SQR(16); EXP(0); LOG(1); SIN(0); COS(0); ATN(1) * 4",
                 "-3-2 3-1 4 1 0 0 1 3.141592653589793\n"));
    CHECK(prints("PRINT EXP(1); LOG(10); TAN(0)",
                 " 2.718281828459045 2.302585092994046 0\n"));
}

/**
 * Names written with "$" (a$ is a, print$ is PRINT) and string literals side by side
 * ("a" "b"), as fbc runs them. The outputs come from fbc.
 */
static void test_suffixes_output(void) {
    CHECK(prints("VAR a$ = 1\n"
                 "PRINT a",
                 " 1\n"));
    CHECK(prints("DIM AS INTEGER a$\n"
                 "a = 2\n"
                 "PRINT a",
                 " 2\n"));
    CHECK(prints("DIM a$(2) AS INTEGER\n"
                 "a(1) = 4\n"
                 "PRINT a$(1)",
                 " 4\n"));
    CHECK(prints("FUNCTION g(n AS INTEGER) AS INTEGER\n"
                 "    RETURN n\n"
                 "END FUNCTION\n"
                 "PRINT g$(2)",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "r.n = 1\n"
                 "PRINT r.n$",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r$ AS T\n"
                 "r.n = 1\n"
                 "PRINT r$.n",
                 " 1\n"));
    CHECK(prints("PRINT$ \"a\"",
                 "a\n"));
    CHECK(prints("x$: PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x$\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "x$:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("DIM a AS INTEGER\n"
                 "a$ = 3\n"
                 "PRINT a",
                 " 3\n"));
    CHECK(prints("FOR$ i AS INTEGER = 1 TO 2: PRINT i: NEXT",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("PRINT \"a\"\"b\"",
                 "a\"b\n"));
    CHECK(prints("PRINT \"a\" _\n"
                 " \"b\"",
                 "ab\n"));
    CHECK(prints("SUB s\n"
                 "END SUB\n"
                 "s",
                 ""));
    CHECK(prints("DIM a$ AS INTEGER",
                 ""));
    CHECK(prints("DIM a AS STRING\n"
                 "PRINT a$",
                 "\n"));
    CHECK(prints("PRINT$ 1",
                 " 1\n"));
    CHECK(prints("DIM x AS INTEGER\n"
                 "x = timer$",
                 ""));
    CHECK(prints("DIM s AS STRING\n"
                 "s = left$(\"ab\", 1)\n"
                 "PRINT s",
                 "a\n"));
    CHECK(prints("SUB f(a$ AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("CONST a$ = 1",
                 ""));
    CHECK(prints("DIM a AS STRING\n"
                 "a$ = \"x\"",
                 ""));
    CHECK(prints("PRINT ERR",
                 " 0\n"));
    CHECK(prints("PRINT ERR()",
                 " 0\n"));
}

/**
 * SWAP of numbers (fitted to each other's types), strings, records, elements and fields.
 * The outputs come from fbc.
 */
static void test_swap(void) {
    CHECK(prints("DIM i AS INTEGER = 1, d AS DOUBLE = 2.5\n"
                 "SWAP i, d\n"
                 "PRINT i; d",
                 " 2 1\n"));
    CHECK(prints("DIM i AS INTEGER = 1, d AS DOUBLE = 2.7\n"
                 "SWAP d, i\n"
                 "PRINT i; d",
                 " 3 1\n"));
    CHECK(prints("TYPE T\n"
                 "    n AS INTEGER\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM p AS T, q AS T\n"
                 "p.n = 1: p.s = \"x\": q.n = 2\n"
                 "SWAP p.n, q.n\n"
                 "SWAP p.s, q.s\n"
                 "PRINT p.n; q.n; p.s; q.s",
                 " 2 1x\n"));
    CHECK(prints("DIM a(3) AS STRING\n"
                 "a(1) = \"x\"\n"
                 "SWAP a(1), a(3)\n"
                 "PRINT a(1); a(3)",
                 "x\n"));
    CHECK(prints("DIM x AS INTEGER = 3\n"
                 "SWAP x, x\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(prints("SUB f(BYREF a AS INTEGER, BYVAL b AS INTEGER)\n"
                 "    SWAP a, b\n"
                 "    PRINT a; b\n"
                 "END SUB\n"
                 "DIM x AS INTEGER = 5\n"
                 "f x, 7\n"
                 "PRINT x",
                 " 7 5\n"
                 " 7\n"));
    CHECK(prints("DIM x AS INTEGER = 1\n"
                 "DIM y AS INTEGER = 2\n"
                 "SWAP x, y: PRINT x; y",
                 " 2 1\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 2\n"
                 "    DIM j AS INTEGER = 9\n"
                 "    SWAP i, j\n"
                 "    PRINT i; j\n"
                 "NEXT",
                 " 9 1\n"));
    CHECK(prints("DIM x AS INTEGER = 1, y AS INTEGER = 2\n"
                 "SWAP x, y\n"
                 "PRINT x; y",
                 " 2 1\n"));
    CHECK(prints("DIM a AS STRING = \"p\", b AS STRING = \"q\"\n"
                 "SWAP a, b\n"
                 "PRINT a; b",
                 "qp\n"));
    CHECK(prints("DIM a(2) AS INTEGER\n"
                 "a(0) = 5\n"
                 "SWAP a(0), a(2)\n"
                 "PRINT a(0); a(2)",
                 " 0 5\n"));
    CHECK(prints("DIM x AS INTEGER, d AS DOUBLE\n"
                 "SWAP x, d",
                 ""));
    CHECK(prints("TYPE T\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM p AS T, q AS T\n"
                 "p.n = 1\n"
                 "SWAP p, q\n"
                 "PRINT p.n; q.n",
                 " 0 1\n"));
    CHECK(prints("DIM a(3) AS INTEGER\n"
                 "SWAP a(1), a(2)\n"
                 "PRINT a(1)",
                 " 0\n"));
}

/**
 * INPUT, LINE INPUT and READ forms fbc takes (inside IF 0, where they need no keyboard),
 * and READ into what is no variable. The outputs come from fbc.
 */
static void test_input_forms(void) {
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT \"p\"; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT \"p\", s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT; \"p\"; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT \"p\" + t; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT t, s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT s, t\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT s; t\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT a(1)\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT q.s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT \"p\"; a(1)\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT s + t\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT LEFT(s, 1)\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT; ; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    INPUT; n\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    INPUT; \"p\"; n\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    INPUT s, n\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    LINE INPUT #1; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "END TYPE\n"
                 "DIM s AS STRING, t AS STRING, n AS INTEGER, a(3) AS STRING, q AS R\n"
                 "CONST c = \"k\"\n"
                 "IF 0 THEN\n"
                 "    INPUT #1; n\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    READ f()\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    READ q\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    READ q.s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    INPUT f()\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    INPUT a(1), q.s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    INPUT g()\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT f()\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT \"p\"; q.s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT \"p\"; f()\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT q.m\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
}

/**
 * More of test_input_forms.
 */
static void test_input_forms_more(void) {
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT \"p\"; LEFT(s, 1)\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT a(1); s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT f(); s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    INPUT \"p\", a(1)\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT , s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT \"a\" \"b\"; s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT CHR(65); s\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT (s); t\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE R\n"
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
                 "    LINE INPUT (s)\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE T\n"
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
                 "    LINE INPUT a.p\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE T\n"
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
                 "    LINE INPUT a.m\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE T\n"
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
                 "    INPUT f\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE T\n"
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
                 "    READ f\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE T\n"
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
                 "    LINE INPUT \"q\"; f\n"
                 "END IF\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("SUB f(x() AS INTEGER)\n"
                 "    PRINT UBOUND(x);\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "    m(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n(2) AS INTEGER, q AS R\n"
                 "f(n())",
                 " 2"));
    CHECK(prints("SUB f(x() AS INTEGER)\n"
                 "    PRINT UBOUND(x);\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "    m(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n(2) AS INTEGER, q AS R\n"
                 "f n()",
                 " 2"));
    CHECK(prints("SUB f(x() AS INTEGER)\n"
                 "    PRINT UBOUND(x);\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "    m(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n(2) AS INTEGER, q AS R\n"
                 "PRINT LBOUND(n)",
                 " 0\n"));
    CHECK(prints("SUB f(x() AS INTEGER)\n"
                 "    PRINT UBOUND(x);\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "    m(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n(2) AS INTEGER, q AS R\n"
                 "PRINT UBOUND(q.m)",
                 " 2\n"));
    CHECK(prints("SUB f(x() AS INTEGER)\n"
                 "    PRINT UBOUND(x);\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "    m(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n(2) AS INTEGER, q AS R\n"
                 "PRINT UBOUND(n, 1)",
                 " 2\n"));
    CHECK(prints("SUB f(x() AS INTEGER)\n"
                 "    PRINT UBOUND(x);\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "    m(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n(2) AS INTEGER, q AS R\n"
                 "f(q.m())",
                 " 2"));
    CHECK(prints("TYPE R\n"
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
                 "DATA \"a\", \"b\"\n"
                 "READ f()\n"
                 "READ s\n"
                 "PRINT s",
                 "fb\n"));
    CHECK(prints("TYPE R\n"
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
                 "DATA \"z\", 2\n"
                 "READ (s)\n"
                 "READ n\n"
                 "PRINT s; n",
                 "z 2\n"));
    CHECK(prints("TYPE R\n"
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
                 "DATA \"z\", 2\n"
                 "READ LEFT(s, 1)\n"
                 "READ n\n"
                 "PRINT s; n",
                 " 2\n"));
    CHECK(prints("TYPE R\n"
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
                 "READ q.n, n\n"
                 "PRINT q.n; n",
                 " 3 2\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM s AS STRING, n AS INTEGER, q AS R\n"
                 "DATA 4, 7, 9\n"
                 "READ q\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE R\n"
                 "    s AS STRING\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM s AS STRING, n AS INTEGER, q AS R\n"
                 "DATA 4, 7, 9\n"
                 "READ q: READ n\n"
                 "PRINT n",
                 " 4\n"));
}

/**
 * INPUT and LINE INPUT at the keyboard, as fbc's run-time library has them (con_lineinp.c):
 * "? " after a ";" (for INPUT also without a prompt), the cursor left on the line by INPUT;
 * and LINE INPUT;, and what is no variable worked out (LINE INPUT before its prompt) and let go.
 */
static void test_input_typed(void) {
    reset();
    machine_add_line("abc");
    machine_add_line("xy");
    machine_add_line("5");
    execute("DIM s AS STRING, n AS INTEGER\nLINE INPUT \"p\"; s\nPRINT s\n"
            "LINE INPUT; \"q\", s\nPRINT \"|\"; s\nINPUT; n\nPRINT \"|\"; n",
            false);
    CHECK(strcmp(machine_output(), "p? abc\nabc\nqxy|xy\n? 5| 5\n") == 0);

    /* A prompt that is any string; a separator without one; strings to let go. */
    reset();
    machine_add_line("1");
    machine_add_line("2");
    machine_add_line("3");
    machine_add_line("4");
    execute("FUNCTION f() AS STRING\n    PRINT \"f\";\n    RETURN \"x\"\nEND FUNCTION\n"
            "DIM s AS STRING = \"s\", t AS STRING = \"b\"\nLINE INPUT \"a\" + t; s\n"
            "LINE INPUT , s\nLINE INPUT s + t\nLINE INPUT \"p\"; f()\nPRINT s",
            false);
    CHECK(strcmp(machine_output(), "ab? 1\n2\n3\nfp? 4\n2\n") == 0);

    /* INPUT reads the line first, then works out what it fills. */
    reset();
    machine_add_line("1, 2");
    execute("FUNCTION g() AS INTEGER\n    PRINT \"g\";\n    RETURN 0\nEND FUNCTION\n"
            "DIM n AS INTEGER\nINPUT g(), n\nPRINT n",
            false);
    CHECK(strcmp(machine_output(), "? 1, 2\ng 2\n") == 0);
}

/**
 * GOTO into blocks, as fbc runs it: the block runs from the label, skipping what starts
 * it, then goes on as usual. The outputs come from fbc.
 */
static void test_goto_into(void) {
    CHECK(prints("TYPE P\n"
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
                 "DIM vp AS P\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "STATIC s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "DIM SHARED s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "CONST s = \"a\"\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SUB f\n"
                 "    GOTO x\n"
                 "    STATIC s AS STRING\n"
                 "    x:\n"
                 "    PRINT 1\n"
                 "END SUB\n"
                 "f",
                 " 1\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "DIM s AS STRING\n"
                 "x:\n"
                 "n += 1\n"
                 "IF n < 3 THEN GOTO x\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("IF 1 THEN\n"
                 "    DIM s AS STRING\n"
                 "    GOTO x\n"
                 "END IF\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "IF 1 THEN\n"
                 "    DIM s AS STRING\n"
                 "ELSE\n"
                 "    x:\n"
                 "    PRINT 2\n"
                 "END IF",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "SCOPE\n"
                 "    x:\n"
                 "    n += 1\n"
                 "END SCOPE\n"
                 "DIM s AS STRING\n"
                 "IF n < 3 THEN GOTO x\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("IF 0 THEN\n"
                 "    x:\n"
                 "    PRINT 2\n"
                 "    END\n"
                 "END IF\n"
                 "SCOPE\n"
                 "    DIM s AS STRING\n"
                 "    GOTO x\n"
                 "END SCOPE",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "GOTO x\n"
                 "DO\n"
                 "    x:\n"
                 "    n += 1\n"
                 "    PRINT n;\n"
                 "LOOP WHILE n < 3",
                 " 1 2 3"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "GOTO x\n"
                 "DO WHILE n < 3\n"
                 "    x:\n"
                 "    n += 1\n"
                 "    PRINT n;\n"
                 "LOOP",
                 " 1 2 3"));
    CHECK(prints("DIM n AS INTEGER = 5\n"
                 "GOTO x\n"
                 "WHILE n < 3\n"
                 "    x:\n"
                 "    n += 1\n"
                 "    PRINT n;\n"
                 "WEND",
                 " 6"));
    CHECK(prints("DIM n AS INTEGER = 2\n"
                 "GOTO x\n"
                 "SELECT CASE n\n"
                 "CASE 1\n"
                 "    PRINT 1\n"
                 "CASE 2\n"
                 "    x:\n"
                 "    PRINT 2\n"
                 "CASE ELSE\n"
                 "    PRINT 3\n"
                 "END SELECT\n"
                 "PRINT 4",
                 " 2\n"
                 " 4\n"));
    CHECK(prints("DIM n AS INTEGER = 1\n"
                 "GOTO x\n"
                 "IF n = 1 THEN\n"
                 "    PRINT 1\n"
                 "ELSEIF n = 2 THEN\n"
                 "    x:\n"
                 "    PRINT 2\n"
                 "ELSE\n"
                 "    PRINT 3\n"
                 "END IF\n"
                 "PRINT 4",
                 " 2\n"
                 " 4\n"));
    CHECK(prints("DIM j AS INTEGER = 1\n"
                 "GOTO x\n"
                 "FOR j = 1 TO 3\n"
                 "    x:\n"
                 "    PRINT j;\n"
                 "NEXT",
                 " 1 2 3"));
}

/**
 * Tests the whole-number types as fbc has them: 64-bit INTEGER, wrapping, unsigned
 * printing, literals and their types (output taken from fbc).
 */
static void test_whole_types(void) {
    CHECK(prints("DIM a AS LONGINT = 9223372036854775807\n"
                 "PRINT a\n"
                 "a = a + 1\n"
                 "PRINT a\n"
                 "DIM b AS INTEGER = 9007199254740993\n"
                 "PRINT b; b + 2",
                 " 9223372036854775807\n"
                 "-9223372036854775808\n"
                 " 9007199254740993 9007199254740995\n"));
    CHECK(prints("DIM b AS BYTE = 300\n"
                 "DIM u AS UBYTE = -1\n"
                 "DIM s AS SHORT = 40000\n"
                 "DIM l AS LONG = 3000000000\n"
                 "PRINT b; u; s; l",
                 " 44255-25536-1294967296\n"));
    CHECK(prints("DIM u AS UINTEGER = 5\n"
                 "DIM v AS ULONG = 7\n"
                 "DIM w AS UBYTE = 9\n"
                 "PRINT u; v; w; \"|\"\n"
                 "PRINT u, v\n"
                 "PRINT STR(u); STR(-3)",
                 "579|\n"
                 "5             7\n"
                 "5-3\n"));
    CHECK(prints("PRINT 1 / 0; -1 / 0; 0 / 0\n"
                 "DIM d AS DOUBLE = 1 / 0\n"
                 "PRINT d * 0; STR(d)",
                 " 1.#INF-1.#INF-1.#IND\n"
                 "-1.#IND1.#INF\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "i = 2.5: PRINT i;\n"
                 "i = 3.5: PRINT i;\n"
                 "i = -2.5: PRINT i;\n"
                 "i = 2.4999: PRINT i",
                 " 2 4-2 2\n"));
    CHECK(prints("DIM a AS INTEGER = 7, b AS INTEGER = 2\n"
                 "PRINT a / b; a \\ b; a MOD b; -7 \\ 2; -7 MOD 2; 7.6 \\ 2",
                 " 3.5 3 1-3-1 4\n"));
    CHECK(prints("PRINT 2147483648; 9223372036854775807; 12345678901234567890; 18446744073709551615\n"
                 "PRINT &HFFFFFFFF; &HFFFFFFFFFFFFFFFF; -&H8000000000000000",
                 "2147483648 92233720368547758071234567890123456789018446744073709551615\n"
                 " 4294967295-1-9223372036854775808\n"));
    CHECK(prints("DIM s AS SINGLE = 1 / 3\n"
                 "PRINT s; s * 3; s + 1D-10\n"
                 "DIM t AS SINGLE = 16777217\n"
                 "PRINT t; 1.1!",
                 " 0.3333333 1 0.3333333433674408\n"
                 " 1.677722e+007 1.1\n"));
    CHECK(prints("DIM b AS BYTE = -1\n"
                 "DIM l AS LONG = -1\n"
                 "DIM i AS INTEGER = -1\n"
                 "PRINT HEX(b); \" \"; HEX(l); \" \"; HEX(i); \" \"; HEX(-1); \" \"; HEX(255.7)",
                 "FF FFFFFFFF FFFFFFFFFFFFFFFF FFFFFFFFFFFFFFFF 100\n"));
    CHECK(prints("DIM a AS INTEGER = 4611686018427387904\n"
                 "PRINT a * 2; a * 4\n"
                 "DIM b AS LONG = 2147483647\n"
                 "PRINT b + 1; b * b",
                 "-9223372036854775808 0\n"
                 " 2147483648 4611686014132420609\n"));
    CHECK(prints("DIM a AS BYTE = 100, b AS BYTE = 100\n"
                 "PRINT a + b\n"
                 "DIM c AS BYTE = a + b\n"
                 "PRINT c",
                 " 200\n"
                 "-56\n"));
    CHECK(prints("DIM d AS DOUBLE = 1e30\n"
                 "DIM i AS INTEGER = d\n"
                 "DIM l AS LONG = d\n"
                 "DIM u AS UBYTE = 256.7\n"
                 "PRINT i; l; u",
                 "-9223372036854775808-21474836481\n"));
    CHECK(prints("FOR i AS UBYTE = 250 TO 254\n"
                 "PRINT i;\n"
                 "NEXT\n"
                 "PRINT",
                 "250251252253254\n"));
    CHECK(prints("DIM u AS UINTEGER = 1\n"
                 "DIM i AS INTEGER = -1\n"
                 "PRINT u > i; u - 2",
                 " 018446744073709551615\n"));
    CHECK(prints("DIM u AS UBYTE = 5\n"
                 "PRINT NOT u; NOT 5; 1 SHL 63; 1 SHL 64; -8 SHR 1\n"
                 "DIM v AS ULONG = &HFFFFFFFF\n"
                 "PRINT v SHR 1; NOT v",
                 "-6-6-9223372036854775808 1-4\n"
                 " 2147483647-4294967296\n"));
    CHECK(prints("DIM a AS INTEGER = 3\n"
                 "PRINT a ^ 2; a = 3; -(a = 3)",
                 " 9-1 1\n"));
    CHECK(prints("DIM u AS ULONGINT = 18446744073709551615\n"
                 "PRINT u; u + 1; u \\ 2\n"
                 "DIM d AS DOUBLE = u\n"
                 "PRINT d",
                 "1844674407370955161509223372036854775807\n"
                 " 1.844674407370955e+019\n"));
    CHECK(prints("DIM u AS UBYTE = 5\n"
                 "DIM i AS INTEGER = -9007199254740993\n"
                 "PRINT ABS(i); INT(i); FIX(i); SGN(i); ABS(u); SGN(u); INT(u)",
                 " 9007199254740993-9007199254740993-9007199254740993-1 5 1 5\n"));
    CHECK(prints("PRINT ABS(-2.5); INT(-2.5); FIX(-2.5); SGN(-2.5); FRAC(-2.5)",
                 " 2.5-3-2-1-0.5\n"));
    CHECK(prints("DIM u AS UBYTE = 5\n"
                 "DIM v AS UINTEGER = 5\n"
                 "DIM l AS ULONG = 5\n"
                 "PRINT -u; -v; -l",
                 "-5-5-5\n"));
    CHECK(prints("DIM u AS UINTEGER = 5\n"
                 "PRINT 1 ANDALSO 2; 0 ORELSE 3; u AND 1; u = 5",
                 "-1-11-1\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 2.6\n"
                 "PRINT i;\n"
                 "NEXT\n"
                 "FOR j AS INTEGER = 1 TO 3 STEP 0.6\n"
                 "PRINT j;\n"
                 "NEXT",
                 " 1 2 3 1 2 3"));
    CHECK(prints("DIM a AS UINTEGER = -1.0\n"
                 "DIM b AS UINTEGER = 1e19\n"
                 "DIM c AS UINTEGER = 1e30\n"
                 "DIM d AS ULONG = -1.0\n"
                 "DIM e AS USHORT = 70000.4\n"
                 "PRINT a; \" \"; b; \" \"; c; \" \"; d; \" \"; e",
                 "18446744073709551615 10000000000000000000 0 4294967295 4464\n"));
    CHECK(prints("DIM a AS LONGINT = 9007199254740993\n"
                 "DIM d AS DOUBLE = a\n"
                 "PRINT d; a + 0.0",
                 " 9007199254740992 9007199254740992\n"));
    CHECK(prints("DIM u AS UBYTE = 200\n"
                 "DIM b AS BYTE = -5\n"
                 "PRINT \"[\" & u & \"][\" & b & \"][\" & STR(u) & \"]\"\n"
                 "DIM s AS STRING = \"x\"\n"
                 "s &= u\n"
                 "PRINT s",
                 "[200][-5][200]\n"
                 "x200\n"));
    CHECK(prints("PRINT 5U; 5L; 5UL; 5LL; 5ULL; 5%; 5&; 2.5!; 3#; 1F; 7D",
                 "5 55 55 5 5 2.5 3 1 7\n"));
    CHECK(prints("PRINT &H7FFFFFFF; &H80000000; &HFFFFFFFF + 1; &H100000000; &HFFFFFFFFFFFFFFFF; &H8000000000000000\n"
                 "PRINT &O37777777777; &B11111111111111111111111111111111",
                 " 2147483647 2147483648 4294967296 4294967296-1-9223372036854775808\n"
                 " 4294967295 4294967295\n"));
    CHECK(prints("DIM b AS UBYTE = 250\n"
                 "b += 10\n"
                 "PRINT b\n"
                 "DIM i AS INTEGER = 9223372036854775807\n"
                 "i += 1\n"
                 "PRINT i",
                 "4\n"
                 "-9223372036854775808\n"));
    CHECK(prints("DIM u AS UINTEGER = 18446744073709551615\n"
                 "SELECT CASE u\n"
                 "CASE IS > 5\n"
                 "PRINT \"big\"\n"
                 "CASE ELSE\n"
                 "PRINT \"small\"\n"
                 "END SELECT",
                 "big\n"));
    CHECK(prints("DIM a AS LONGINT = 9007199254740993\n"
                 "DIM b AS DOUBLE = 9007199254740992\n"
                 "PRINT a = b; a > b; a = 9007199254740992",
                 "-1 0 0\n"));
}

/**
 * More of test_whole_types: HEX of typed values, VAR and CONST types, FOR loops of
 * typed counters.
 */
static void test_whole_types_more(void) {
    CHECK(prints("PRINT HEX(-1.0); \" \"; HEX(255.5); \" \"; HEX(256.5); \" \"; HEX(1e30); \" \"; HEX(-2.5)\n"
                 "DIM s AS SHORT = -2\n"
                 "DIM u AS USHORT = 65535\n"
                 "DIM ul AS ULONG = 1\n"
                 "PRINT HEX(s); \" \"; HEX(u); \" \"; HEX(ul); \" \"; HEX(s, 2); \" \"; OCT(s); \" \"; BIN(s)\n"
                 "PRINT HEX(s + 0); \" \"; HEX(5, 20)",
                 "FFFFFFFFFFFFFFFF 100 100 0 FFFFFFFFFFFFFFFE\n"
                 "FFFE FFFF 1 FE 177776 1111111111111110\n"
                 "FFFFFFFFFFFFFFFE 00000000000000000005\n"));
    CHECK(prints("VAR a = 5\n"
                 "VAR b = 2147483648\n"
                 "VAR c = 1.5\n"
                 "VAR d = &HFFFFFFFF\n"
                 "a = 2.5: b = -1\n"
                 "PRINT a; b; c; d",
                 " 218446744073709551615 1.5 4294967295\n"));
    CHECK(prints("CONST k = 2147483648\n"
                 "CONST m = -5\n"
                 "PRINT k; m; k - 2147483649",
                 "2147483648-518446744073709551615\n"));
    CHECK(prints("PRINT 9223372036854775807 + 1; 4294967295 + 1; 4294967295 * 4294967295",
                 "-9223372036854775808429496729618446744065119617025\n"));
    CHECK(prints("DIM i AS LONGINT = 9007199254740993\n"
                 "PRINT i + 1; i * 1.0; i + 0.5",
                 " 9007199254740994 9007199254740992 9007199254740992\n"));
    CHECK(prints("FUNCTION f () AS UBYTE\n"
                 "    RETURN 300\n"
                 "END FUNCTION\n"
                 "FUNCTION g (BYVAL x AS BYTE) AS INTEGER\n"
                 "    RETURN x\n"
                 "END FUNCTION\n"
                 "PRINT f(); g(200)",
                 "44-56\n"));
    CHECK(prints("DIM u AS ULONG\n"
                 "PRINT u; STR(u); u + 0",
                 "00 0\n"));
    CHECK(prints("DIM u AS UINTEGER = 5\n"
                 "PRINT SGN(u); ABS(u); INT(u); FIX(-u); FRAC(u)",
                 " 155-50\n"));
    CHECK(prints("FOR i AS UBYTE = 5 TO 1 STEP -1\n"
                 "PRINT i;\n"
                 "NEXT\n"
                 "PRINT",
                 "54321\n"));
    CHECK(prints("DIM s AS INTEGER = -1\n"
                 "FOR i AS UBYTE = 5 TO 1 STEP s\n"
                 "PRINT i;\n"
                 "NEXT\n"
                 "PRINT",
                 "54321\n"));
    CHECK(prints("FOR d AS DOUBLE = 1 TO 2 STEP 0.5\n"
                 "PRINT d;\n"
                 "NEXT\n"
                 "DIM k AS INTEGER\n"
                 "FOR k = 2147483646 TO 2147483647\n"
                 "PRINT k;\n"
                 "NEXT\n"
                 "PRINT k",
                 " 1 1.5 2 2147483646 2147483647 2147483648\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "FOR b AS BYTE = 125 TO 127\n"
                 "PRINT b;\n"
                 "n += 1\n"
                 "IF n > 5 THEN EXIT FOR\n"
                 "NEXT\n"
                 "PRINT",
                 " 125 126 127-128-127-126\n"));
    CHECK(prints("DIM x AS SINGLE\n"
                 "FOR x = 0 TO 1 STEP 0.25\n"
                 "PRINT x;\n"
                 "NEXT\n"
                 "PRINT x",
                 " 0 0.25 0.5 0.75 1 1.25\n"));
}

/**
 * Tests SINGLE: 24 bits of precision, 7 digits printed (output taken from fbc).
 */
static void test_single(void) {
    CHECK(prints("DIM s AS SINGLE = 1 / 3\n"
                 "PRINT s; s * 3; s + 1D-10; s * 2; s / 7",
                 " 0.3333333 1 0.3333333433674408 0.6666667 0.04761904903820583\n"));
    CHECK(prints("DIM t AS SINGLE = 16777217\n"
                 "PRINT t; 1.1!; 1.1F; 2.5! * 2; 0.1! + 0.2!",
                 " 1.677722e+007 1.1 1.1 5 0.3\n"));
    CHECK(prints("DIM s AS SINGLE = 123456789\n"
                 "PRINT s; 0.1!; 1e20!; 1.5e-8!; STR(s)",
                 " 1.234568e+008 0.1 1e+020 1.5e-0081.234568e+008\n"));
    CHECK(prints("DIM s AS SINGLE = 2\n"
                 "PRINT SQR(s); SIN(s); EXP(s); LOG(s); ATN(s); ABS(-s); INT(s / 3); FIX(-s / 3); SGN(-s)",
                 " 1.414214 0.9092974 7.389056 0.6931472 1.107149 2 0-0-1\n"));
    CHECK(prints("DIM s AS SINGLE = 0.15\n"
                 "DIM d AS DOUBLE = s\n"
                 "PRINT s; d; s = 0.15; s = 0.15!",
                 " 0.15 0.1500000059604645 0-1\n"));
    CHECK(prints("DIM s AS SINGLE = 3.7\n"
                 "DIM i AS INTEGER = s\n"
                 "DIM b AS BYTE = s * 100\n"
                 "PRINT i; b; s \\ 1; s MOD 2",
                 " 4 114 4 0\n"));
    CHECK(prints("DIM s AS SINGLE = 1\n"
                 "DIM i AS INTEGER = 3\n"
                 "PRINT s / i; i / s; s ^ 2; i + s; s - 0.1",
                 " 0.3333333333333333 3 1 4 0.9\n"));
    CHECK(prints("VAR v = 1.5!\n"
                 "v = v / 3\n"
                 "PRINT v\n"
                 "WRITE v, 1 / 3!",
                 " 0.5\n"
                 "0.5,0.3333333333333333\n"));
    CHECK(prints("DIM s AS SINGLE\n"
                 "FOR s = 0 TO 0.5 STEP 0.1\n"
                 "PRINT s;\n"
                 "NEXT\n"
                 "PRINT s",
                 " 0 0.1 0.2 0.3 0.4 0.5 0.6\n"));
    CHECK(prints("DIM a(2) AS SINGLE\n"
                 "a(1) = 2 / 3\n"
                 "PRINT a(1); a(1) * 1.0",
                 " 0.6666667 0.6666666865348816\n"));
    CHECK(prints("FUNCTION f (x AS SINGLE) AS SINGLE\n"
                 "    RETURN x / 3\n"
                 "END FUNCTION\n"
                 "PRINT f(1); f(1) * 3",
                 " 0.3333333 1\n"));
    CHECK(prints("DIM s AS SINGLE = 1e38\n"
                 "PRINT s * 10; -s * 10; s * 10 - s * 10",
                 " 1.#INF-1.#INF-1.#IND\n"));
    CHECK(prints("DIM s AS SINGLE = 100000\n"
                 "PRINT s; s * 10; s * 100; 1234567!; 12345678!; 0.0001!; 0.00001!",
                 " 100000 1000000 1e+007 1234567 1.234568e+007 0.0001 1e-005\n"));
}

/**
 * Tests floating-point results that are no error in fbc: infinities and NaNs, as
 * Windows prints them (output taken from fbc).
 */
static void test_infinity(void) {
    CHECK(prints("PRINT SQR(-1); LOG(0); LOG(-1); EXP(1000)",
                 "-1.#IND-1.#INF 1.#QNAN 1.#INF\n"));
    CHECK(prints("PRINT 1e308 * 10; -1e308 * 10; (-8) ^ 0.5; 0 ^ -1",
                 " 1.#INF-1.#INF-1.#IND 1.#INF\n"));
    CHECK(prints("PRINT ASIN(2); ACOS(2); ATN(1 / 0); TAN(1 / 0)",
                 "-1.#IND-1.#IND 1.570796326794897-1.#IND\n"));
    CHECK(prints("DIM d AS DOUBLE = 1 / 0\n"
                 "DIM i AS INTEGER = d\n"
                 "DIM n AS DOUBLE = 0 / 0\n"
                 "DIM j AS INTEGER = n\n"
                 "PRINT i; j; INT(d); FIX(d); FRAC(d); SGN(d); ABS(-d)",
                 "-9223372036854775808-9223372036854775808 1.#INF 1.#INF-1.#IND 1 1.#INF\n"));
    CHECK(prints("DIM n AS DOUBLE = 0 / 0\n"
                 "PRINT n = n; n <> n; n < 1; n > 1; -n; STR(-n)\n"
                 "WRITE n, 1 / 0",
                 " 0-1 0 0 1.#QNAN1.#QNAN\n"
                 "-1.#IND,1.#INF\n"));
    CHECK(prints("DIM s AS SINGLE = 1 / 0\n"
                 "PRINT s; -s; s - s; STR(s)",
                 " 1.#INF-1.#INF-1.#IND1.#INF\n"));
    CHECK(prints("DIM a AS DOUBLE = 0\n"
                 "PRINT 1 / a; -1 / a; 0 / a; 1 / -a",
                 " 1.#INF-1.#INF-1.#IND-1.#INF\n"));
    CHECK(prints("PRINT VAL(\"1e400\"); VAL(\"-1e400\"); 1e400",
                 " 1.#INF-1.#INF 1.#INF\n"));
    CHECK(prints("DIM d AS DOUBLE = 1 / 0\n"
                 "PRINT HEX(d); CHR(65); SPACE(0); LEN(STR(d))",
                 "0A 6\n"));
    CHECK(prints("PRINT 10 ^ 400; 2 ^ 1024; -(2 ^ 1024)",
                 " 1.#INF 1.#INF-1.#INF\n"));
    CHECK(prints("DIM d AS DOUBLE = 1e300\n"
                 "d = d * d\n"
                 "PRINT d; d / d",
                 " 1.#INF-1.#IND\n"));
    CHECK(prints("PRINT LOG(1 / 0); EXP(1 / 0); EXP(-1 / 0); SQR(1 / 0); SIN(1 / 0); COS(1 / 0)",
                 " 1.#INF 1.#INF 0 1.#INF 1.#QNAN 1.#QNAN\n"));
}

/**
 * More of test_goto_into.
 */
static void test_goto_into_more(void) {
    CHECK(prints("DIM j AS INTEGER = 1\n"
                 "GOTO x\n"
                 "FOR j = 5 TO 1 STEP -1\n"
                 "    x:\n"
                 "    PRINT j;\n"
                 "NEXT\n"
                 "PRINT \"|\"; j",
                 " 1| 0\n"));
    CHECK(prints("TYPE P\n"
                 "    n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM vp AS P\n"
                 "vp.n = 4\n"
                 "GOTO x\n"
                 "WITH vp\n"
                 "    x:\n"
                 "    PRINT 9\n"
                 "END WITH",
                 " 9\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "DO\n"
                 "    n += 1\n"
                 "    IF n = 2 THEN GOTO x\n"
                 "LOOP\n"
                 "IF 0 THEN\n"
                 "    x:\n"
                 "    PRINT n\n"
                 "END IF",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "GOTO x\n"
                 "DO\n"
                 "    x:\n"
                 "    n += 1\n"
                 "    IF n = 3 THEN EXIT DO\n"
                 "    CONTINUE DO\n"
                 "    PRINT \"no\"\n"
                 "LOOP\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("GOTO x\n"
                 "STATIC s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "DIM SHARED s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "x:\n"
                 "PRINT 1\n"
                 "IF LEN(s) THEN GOTO x",
                 " 1\n"));
    CHECK(prints("GOTO x\n"
                 "SCOPE\n"
                 "    x:\n"
                 "    PRINT 1\n"
                 "    DIM s AS STRING\n"
                 "END SCOPE",
                 " 1\n"));
    CHECK(prints("SCOPE\n"
                 "    DIM s AS STRING\n"
                 "    GOTO x\n"
                 "END SCOPE\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SUB f\n"
                 "    DIM n AS INTEGER = 0\n"
                 "    GOTO x\n"
                 "    DO WHILE n < 3\n"
                 "        x:\n"
                 "        n += 1\n"
                 "        PRINT n;\n"
                 "    LOOP\n"
                 "END SUB\n"
                 "f",
                 " 1 2 3"));
    CHECK(prints("DIM k AS INTEGER = 2\n"
                 "GOTO x\n"
                 "SELECT CASE k\n"
                 "CASE 1\n"
                 "    PRINT 1\n"
                 "CASE 9\n"
                 "    x:\n"
                 "    PRINT 9\n"
                 "CASE ELSE\n"
                 "    PRINT 0\n"
                 "END SELECT\n"
                 "PRINT \"e\"",
                 " 9\n"
                 "e\n"));
    CHECK(prints("GOTO x\n"
                 "IF 0 THEN\n"
                 "    PRINT 1\n"
                 "ELSE\n"
                 "    x:\n"
                 "    PRINT 2\n"
                 "END IF\n"
                 "PRINT 3",
                 " 2\n"
                 " 3\n"));
    CHECK(prints("GOTO x\n"
                 "IF 1 THEN\n"
                 "    PRINT 1\n"
                 "    x:\n"
                 "    PRINT 2\n"
                 "ELSE\n"
                 "    PRINT 3\n"
                 "END IF",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "GOTO x\n"
                 "WHILE n < 3\n"
                 "    PRINT \"a\";\n"
                 "    x:\n"
                 "    n += 1\n"
                 "WEND\n"
                 "PRINT n",
                 "aa 3\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "GOTO x\n"
                 "DO\n"
                 "    n += 1\n"
                 "    IF n > 2 THEN\n"
                 "        x:\n"
                 "        PRINT n;\n"
                 "    END IF\n"
                 "LOOP UNTIL n >= 4",
                 " 0 3 4"));
}

/**
 * ON ERROR GOTO, ERROR n, ERR and ERL, ON n GOTO, and the statements that set ERR to
 * 0 (PRINT, LOCATE, REDIM ...), as fbc runs them. The outputs come from fbc.
 */
static void test_on_error(void) {
    CHECK(prints("ON ERROR GOTO h\n"
                 "PRINT 1\n"
                 "ERROR 5\n"
                 "PRINT 2\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"err\"; ERR; ERL\n"
                 "END",
                 " 1\n"
                 "err 0 3\n"));
    CHECK(prints("SUB f\n"
                 "    ON LOCAL ERROR GOTO h\n"
                 "    ERROR 3\n"
                 "    EXIT SUB\n"
                 "    h:\n"
                 "    PRINT \"local\"; ERR\n"
                 "END SUB\n"
                 "f\n"
                 "PRINT \"back\"",
                 "local 0\n"
                 "back\n"));
    CHECK(prints("SUB f\n"
                 "    ERROR 3\n"
                 "    PRINT \"f after\"\n"
                 "END SUB\n"
                 "ON ERROR GOTO h\n"
                 "f\n"
                 "PRINT \"main after\"\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"; ERR; ERL",
                 "h 0 2\n"));
    CHECK(prints("SUB f\n"
                 "    ON ERROR GOTO h\n"
                 "    ERROR 3\n"
                 "    EXIT SUB\n"
                 "    h:\n"
                 "    PRINT \"in f\"; ERR\n"
                 "END SUB\n"
                 "f\n"
                 "PRINT \"z\"",
                 "in f 0\n"
                 "z\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 5\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"; ERR\n"
                 "ON ERROR GOTO 0\n"
                 "PRINT \"again\"",
                 "h 0\n"
                 "again\n"));
    CHECK(prints("ERR = 9\n"
                 "PRINT ERR",
                 " 9\n"));
    CHECK(prints("PRINT ERL",
                 " 0\n"));
    CHECK(prints("DIM n AS INTEGER = 2\n"
                 "ON n GOTO a, b, c\n"
                 "PRINT \"none\"\n"
                 "END\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "END\n"
                 "b:\n"
                 "PRINT \"b\"\n"
                 "END\n"
                 "c:\n"
                 "PRINT \"c\"",
                 "b\n"));
    CHECK(prints("DIM n AS INTEGER = 5\n"
                 "ON n GOTO a, b\n"
                 "PRINT \"none\"\n"
                 "END\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "END\n"
                 "b:\n"
                 "PRINT \"b\"",
                 "none\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "ON n GOTO a, b\n"
                 "PRINT \"none\"\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "b:\n"
                 "PRINT \"b\"",
                 "none\n"
                 "a\n"
                 "b\n"));
    CHECK(prints("ON ERROR GOTO 0\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 5.7\n"
                 "END\n"
                 "h:\n"
                 "PRINT ERR",
                 " 6\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR -3\n"
                 "END\n"
                 "h:\n"
                 "PRINT ERR",
                 "-3\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 2\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"\n"
                 "GOTO h2\n"
                 "h2:\n"
                 "PRINT ERR; ERL",
                 "h\n"
                 " 0 2\n"));
    CHECK(prints("PRINT ERR()",
                 " 0\n"));
    CHECK(prints("ON 2.6 GOTO a, b, c\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "b:\n"
                 "PRINT \"b\"\n"
                 "c:\n"
                 "PRINT \"c\"",
                 "c\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "SCOPE\n"
                 "    DIM s AS STRING = \"x\"\n"
                 "    ERROR 1\n"
                 "END SCOPE\n"
                 "h:\n"
                 "PRINT \"h\"; ERL",
                 "h 4\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "PRINT LEFT(\"abc\", -1)\n"
                 "PRINT 2\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"; ERR",
                 "\n"
                 " 2\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 0\n"
                 "PRINT \"z\"; ERR\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"; ERR",
                 "h 0\n"));
    CHECK(prints("ERR = 5\n"
                 "PRINT 1; ERR",
                 " 1 0\n"));
}

/**
 * More of test_on_error.
 */
static void test_on_error_more(void) {
    CHECK(prints("ERR = 5\n"
                 "PRINT \"a\"; ERR",
                 "a 0\n"));
    CHECK(prints("ERR = 5\n"
                 "PRINT ERR; \"a\"; ERR",
                 " 5a 0\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM s AS STRING = \"x\" + \"y\"\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM n AS INTEGER = LEN(\"abc\")\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "LOCATE 1, 1\n"
                 "PRINT ERR",
                 " 0\n"));
    CHECK(prints("ERR = 5\n"
                 "PRINT\n"
                 "PRINT ERR",
                 "\n"
                 " 0\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM s AS STRING = STR(3)\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM s AS STRING = MID(\"abc\", 2)\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "RANDOMIZE 1\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM a() AS INTEGER\n"
                 "REDIM a(3)\n"
                 "PRINT ERR",
                 " 0\n"));
    CHECK(prints("ERR = 5\n"
                 "SLEEP 1\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM t AS DOUBLE = TIMER\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM k AS STRING = INKEY\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM v AS DOUBLE = VAL(\"3\")\n"
                 "PRINT ERR",
                 " 5\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 5\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e; ERL; ERR",
                 " 5 2 0\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM r AS INTEGER = KILL(\"nosuch.txt\")\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT r; e",
                 " 2 2\n"));
    CHECK(prints("ERR = 5\n"
                 "CLOSE\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e",
                 " 0\n"));
    CHECK(prints("PRINT ERL()",
                 " 0\n"));
    CHECK(prints("ON 1 GOTO x\n"
                 "DIM s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
}

/**
 * The rest of test_on_error.
 */
static void test_on_error_rest(void) {
    CHECK(prints("ON ERROR GOTO x\n"
                 "DIM s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SUB f\n"
                 "    ON LOCAL ERROR GOTO 0\n"
                 "END SUB\n"
                 "f\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SUB f\n"
                 "    ON LOCAL 1 GOTO a\n"
                 "    a:\n"
                 "END SUB",
                 ""));
    CHECK(prints("SUB f\n"
                 "    GOTO a\n"
                 "    a:\n"
                 "END SUB\n"
                 "ON 1 GOTO a\n"
                 "a:",
                 ""));
    CHECK(prints("GOTO x\n"
                 "IF 1 THEN\n"
                 "    x:\n"
                 "    ON ERROR GOTO 0\n"
                 "END IF\n"
                 "PRINT 2",
                 " 2\n"));
    CHECK(prints("ON 1 GOTO a, b\n"
                 "PRINT 0\n"
                 "IF 1 THEN\n"
                 "    a:\n"
                 "    PRINT \"a\"\n"
                 "END IF\n"
                 "b:\n"
                 "PRINT \"b\"",
                 "a\n"
                 "b\n"));
    CHECK(prints("ERR = 3 + 4\n"
                 "PRINT ERR",
                 " 7\n"));
    CHECK(prints("ERR = 2.5\n"
                 "PRINT ERR",
                 " 2\n"));
    CHECK(prints("ERR = -1\n"
                 "PRINT ERR",
                 "-1\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 300000\n"
                 "h:\n"
                 "PRINT ERR",
                 " 300000\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 4e9\n"
                 "h:\n"
                 "PRINT ERR",
                 "-2147483648\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 12 \\ 5\n"
                 "h:\n"
                 "PRINT ERR",
                 " 2\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 2.5\n"
                 "h:\n"
                 "PRINT ERR",
                 " 2\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 3.5\n"
                 "h:\n"
                 "PRINT ERR",
                 " 4\n"));
    CHECK(prints("ON 0.5 GOTO a, b\n"
                 "PRINT \"none\"\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "b:",
                 "none\n"
                 "a\n"));
    CHECK(prints("ON 1.5 GOTO a, b\n"
                 "PRINT \"none\"\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "b:",
                 ""));
    CHECK(prints("ON -1 GOTO a, b\n"
                 "PRINT \"none\"\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "b:",
                 "none\n"
                 "a\n"));
}

/**
 * Run-time errors an ON ERROR handler takes: out-of-bounds indexes, files, errors in
 * procedures and in ON LOCAL ERROR's handlers. The outputs come from fbc -exx, whose
 * checks find the errors this interpreter always finds.
 */
static void test_on_error_caught(void) {
    CHECK(prints("ON ERROR GOTO h\n"
                 "DIM a(3) AS INTEGER\n"
                 "DIM i AS INTEGER = 7\n"
                 "a(i) = 1\n"
                 "PRINT 2\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT \"err\"; e; ERL",
                 "err 6 4\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "OPEN \"nosuch.txt\" FOR INPUT AS #1\n"
                 "PRINT 2\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT \"err\"; e; ERL",
                 "err 2 2\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "CLOSE #3\n"
                 "PRINT \"after\"\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT \"h\"; e",
                 "h 1\n"));
    CHECK(prints("SUB f(BYVAL n AS INTEGER)\n"
                 "    DIM a(2) AS INTEGER\n"
                 "    a(n) = 1\n"
                 "    PRINT \"f\"; n\n"
                 "END SUB\n"
                 "ON ERROR GOTO h\n"
                 "f 1\n"
                 "f 5\n"
                 "PRINT \"z\"\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT \"h\"; e; ERL",
                 "f 1\n"
                 "h 6 3\n"));
    CHECK(prints("SUB f\n"
                 "    ON LOCAL ERROR GOTO lh\n"
                 "    DIM a(2) AS INTEGER\n"
                 "    DIM i AS INTEGER = 9\n"
                 "    a(i) = 1\n"
                 "    EXIT SUB\n"
                 "    lh:\n"
                 "    DIM e AS INTEGER = ERR\n"
                 "    PRINT \"local\"; e; ERL\n"
                 "END SUB\n"
                 "ON ERROR GOTO h\n"
                 "f\n"
                 "ERROR 7\n"
                 "END\n"
                 "h:\n"
                 "DIM e2 AS INTEGER = ERR\n"
                 "PRINT \"main\"; e2",
                 "local 6 5\n"
                 "main 7\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "ON ERROR GOTO h\n"
                 "FOR i AS INTEGER = 1 TO 3\n"
                 "    ERROR 50 + i\n"
                 "    nx:\n"
                 "NEXT\n"
                 "PRINT \"done\"\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e;\n"
                 "n += 1\n"
                 "IF n < 3 THEN GOTO nx\n"
                 "PRINT \"out\"",
                 " 51 52 53out\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "DIM s AS STRING = \"abc\"\n"
                 "ERROR 9\n"
                 "END\n"
                 "h:\n"
                 "PRINT s; ERL",
                 "abc 3\n"));
    CHECK(prints("FUNCTION g() AS INTEGER\n"
                 "    ERROR 33\n"
                 "    RETURN 1\n"
                 "END FUNCTION\n"
                 "ON ERROR GOTO h\n"
                 "DIM v AS INTEGER = g()\n"
                 "PRINT v\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT \"h\"; e; ERL",
                 "h 33 2\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "IF 1 THEN\n"
                 "    ERROR 3\n"
                 "END IF\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"; ERL\n"
                 "ON ERROR GOTO h2\n"
                 "ERROR 4\n"
                 "END\n"
                 "h2:\n"
                 "PRINT \"h2\"; ERL",
                 "h 3\n"
                 "h2 9\n"));
    CHECK(prints("DIM k AS INTEGER = 3\n"
                 "ON k GOTO a, b, c, d\n"
                 "PRINT \"none\"\n"
                 "a:\n"
                 "PRINT \"a\"\n"
                 "b:\n"
                 "PRINT \"b\"\n"
                 "c:\n"
                 "PRINT \"c\"\n"
                 "d:\n"
                 "PRINT \"d\"",
                 "c\n"
                 "d\n"));
    CHECK(prints("FOR k AS INTEGER = 0 TO 3\n"
                 "    ON k GOTO a, b\n"
                 "    PRINT \"n\";\n"
                 "    GOTO e\n"
                 "    a:\n"
                 "    PRINT \"a\";\n"
                 "    GOTO e\n"
                 "    b:\n"
                 "    PRINT \"b\";\n"
                 "    e:\n"
                 "NEXT\n"
                 "PRINT",
                 "nabn\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 2.5\n"
                 "END\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e",
                 " 2\n"));
    CHECK(prints("ERR = 2.5\n"
                 "DIM e AS INTEGER = ERR\n"
                 "ERR = 3.5\n"
                 "DIM f AS INTEGER = ERR\n"
                 "PRINT e; f",
                 " 2 4\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "ERROR 0\n"
                 "PRINT \"z\"\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"",
                 "h\n"));
    CHECK(prints("SUB f\n"
                 "    ON LOCAL ERROR GOTO 0\n"
                 "    PRINT \"f\"\n"
                 "END SUB\n"
                 "ON ERROR GOTO h\n"
                 "f\n"
                 "ERROR 5\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"h\"; ERL",
                 "f\n"
                 "h 7\n"));
    CHECK(prints("ON 1 GOTO a\n"
                 "DIM s AS STRING\n"
                 "a:\n"
                 "PRINT \"a\"",
                 "a\n"));
    CHECK(prints("ON ERROR GOTO x\n"
                 "DIM s AS STRING\n"
                 "x:\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "DIM a(2) AS INTEGER\n"
                 "DIM i AS INTEGER = 1\n"
                 "DIM n AS INTEGER = 0\n"
                 "again:\n"
                 "a(i) = i\n"
                 "PRINT i;\n"
                 "i += 1\n"
                 "IF i < 6 THEN GOTO again\n"
                 "END\n"
                 "h:\n"
                 "PRINT \"!\"; ERL;\n"
                 "n += 1\n"
                 "IF n > 1 THEN END\n"
                 "i = 0\n"
                 "GOTO again",
                 " 1 2! 6 0 1 2! 6"));
    CHECK(prints("ON ERROR GOTO h\n"
                 "SCOPE\n"
                 "    DIM a(1) AS INTEGER\n"
                 "    DIM i AS INTEGER = 4\n"
                 "    a(i) = 1\n"
                 "END SCOPE\n"
                 "h:\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e; ERL",
                 " 6 5\n"));
    CHECK(prints("DIM e AS INTEGER = ERL\n"
                 "PRINT e; ERL()",
                 " 0 0\n"));
    CHECK(prints("ERR = 5\n"
                 "LOCATE 1, 1\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e",
                 " 0\n"));
    CHECK(prints("ERR = 5\n"
                 "DIM a() AS INTEGER\n"
                 "REDIM a(3)\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e",
                 " 0\n"));
    CHECK(prints("ERR = 5\n"
                 "PRINT\n"
                 "DIM e AS INTEGER = ERR\n"
                 "PRINT e",
                 "\n"
                 " 0\n"));
    CHECK(prints("ERR = 5\n"
                 "PRINT ERR; ERR",
                 " 5 0\n"));
}

/**
 * BOOLEAN, TRUE and FALSE: printed as "true" and "false", -1 and 0 as
 * numbers, the operators that take them, CBOOL, READ, INPUT, files, and
 * TRUE and FALSE as names. The outputs are fbc's; INPUT from the keyboard
 * reads as fbc's run-time library does (fb_InputBool).
 */
static void test_boolean(void) {
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER, d AS DOUBLE\n"
                 "PRINT b; TRUE; FALSE; NOT TRUE; NOT b\n"
                 "PRINT \"[\"; STR(TRUE); \"|\"; \"x\" & FALSE; \"]\"\n"
                 "PRINT TRUE, FALSE, 1\n"
                 "WRITE TRUE, b, 2",
                 "falsetruefalsefalsetrue\n"
                 "[true|xfalse]\n"
                 "true          false          1\n"
                 "true,false,2\n"));
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER, d AS DOUBLE\n"
                 "b = 5: PRINT b;\n"
                 "b = 0: PRINT b;\n"
                 "b = 0.25: PRINT b;\n"
                 "b = -1: PRINT b\n"
                 "n = TRUE: d = TRUE: PRINT n; d\n"
                 "PRINT CINT(TRUE); CDBL(TRUE); CUBYTE(TRUE); CBYTE(TRUE); CULNG(TRUE); "
                 "CSIGN(TRUE); CUNSG(TRUE)\n"
                 "PRINT CBOOL(5); CBOOL(0); CBOOL(-0.5); CBOOL(1E-300); CAST(BOOLEAN, 7); "
                 "CAST(INTEGER, TRUE)",
                 "truefalsetruetrue\n"
                 "-1-1\n"
                 "-1-1255-14294967295truetrue\n"
                 "truefalsetruetruetrue-1\n"));
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER, d AS DOUBLE\n"
                 "PRINT CBOOL(\"true\"); CBOOL(\"FALSE\"); CBOOL(\"tRuE\"); CBOOL(\"abc\"); "
                 "CBOOL(\"2\"); CBOOL(\"0.0\")\n"
                 "PRINT CBOOL(\"\"); CBOOL(\" true\"); CBOOL(\"&h1\"); CBOOL(\"-0\"); "
                 "CAST(BOOLEAN, \"true\")",
                 "truefalsetruefalsetruefalse\n"
                 "falsefalsetruefalsetrue\n"));
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER, d AS DOUBLE\n"
                 "PRINT TRUE AND FALSE; TRUE OR FALSE; TRUE XOR TRUE; TRUE EQV FALSE; "
                 "TRUE IMP FALSE\n"
                 "PRINT TRUE AND 1; TRUE OR 2; 3 XOR FALSE; TRUE = -1; TRUE = 1; TRUE = TRUE; "
                 "TRUE <> FALSE\n"
                 "PRINT TRUE ANDALSO FALSE; TRUE ORELSE FALSE; 1 ANDALSO 2; TRUE ANDALSO 2; "
                 "b ORELSE 0\n"
                 "PRINT TRUE = -1.0; TRUE = 1.5; FALSE = 0.0; (1 = 1) = TRUE; "
                 "TRUE OR FALSE AND TRUE",
                 "falsetruefalsefalsefalse\n"
                 " 1-1 3-1 0truetrue\n"
                 "falsetrue-1-1 0\n"
                 "-1 0-1-1true\n"));
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER, d AS DOUBLE\n"
                 "b = TRUE\n"
                 "b AND= FALSE: PRINT b;\n"
                 "b OR= TRUE: PRINT b;\n"
                 "b XOR= 1: PRINT b\n"
                 "n = 6: n AND= TRUE: PRINT n\n"
                 "n = 7: b = n > 3: PRINT b; n > 3\n"
                 "c = b = TRUE: PRINT c",
                 "falsetruetrue\n"
                 " 6\n"
                 "true-1\n"
                 "true\n"));
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER, d AS DOUBLE\n"
                 "b = TRUE\n"
                 "IF b THEN PRINT \"y\" ELSE PRINT \"n\"\n"
                 "IF NOT b THEN PRINT \"y2\" ELSE PRINT \"n2\"\n"
                 "SELECT CASE b\n"
                 "CASE FALSE\n"
                 "    PRINT \"f\"\n"
                 "CASE -1\n"
                 "    PRINT \"m1\"\n"
                 "END SELECT\n"
                 "n = 3\n"
                 "SELECT CASE n\n"
                 "CASE TRUE\n"
                 "    PRINT 1\n"
                 "CASE ELSE\n"
                 "    PRINT 2\n"
                 "END SELECT\n"
                 "PRINT IIF(b, TRUE, 5); IIF(b, c, TRUE); IIF(FALSE, TRUE, 5); "
                 "IIF(TRUE, TRUE, 2.5)\n"
                 "ON TRUE GOTO l1\n"
                 "PRINT \"n\"\n"
                 "l1:\n"
                 "PRINT \"e\"",
                 "y\n"
                 "n2\n"
                 "m1\n"
                 " 2\n"
                 "-1false 5true\n"
                 "n\n"
                 "e\n"));
    CHECK(prints("CONST k = TRUE\n"
                 "CONST k2 AS BOOLEAN = 7\n"
                 "VAR v = FALSE\n"
                 "VAR w = 1 = 1\n"
                 "PRINT k; k2; v; w\n"
                 "DIM a(2) AS BOOLEAN = {TRUE, 0}\n"
                 "PRINT a(0); a(1); a(2)\n"
                 "TYPE T\n"
                 "    f AS BOOLEAN\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "PRINT r.f;\n"
                 "r.f = 3\n"
                 "PRINT r.f\n"
                 "DIM n AS INTEGER, y AS BYTE\n"
                 "PRINT LEN(TRUE); LEN(v); LEN(TRUE AND FALSE); LEN(1 = 1); LEN(n); LEN(y); LEN(5)",
                 "truetruefalse-1\n"
                 "truefalsefalse\n"
                 "falsetrue\n"
                 " 1 1 1 8 8 1 8\n"));
    CHECK(prints("SUB p(x AS BOOLEAN)\n"
                 "    PRINT x;\n"
                 "END SUB\n"
                 "SUB q(x AS INTEGER)\n"
                 "    PRINT x;\n"
                 "END SUB\n"
                 "SUB r(BYREF x AS BOOLEAN)\n"
                 "    x = 7\n"
                 "END SUB\n"
                 "FUNCTION f() AS BOOLEAN\n"
                 "    RETURN 5\n"
                 "END FUNCTION\n"
                 "DIM b AS BOOLEAN\n"
                 "p 5: p 0: p 1.5: q TRUE: q FALSE\n"
                 "r b\n"
                 "PRINT b; f(); f() = TRUE",
                 "truefalsetrue-1 0truetruetrue\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE SUB o(v AS INTEGER)\n"
                 "    DECLARE SUB o(v AS BOOLEAN)\n"
                 "END TYPE\n"
                 "SUB T.o(v AS INTEGER)\n"
                 "    PRINT \"int \";\n"
                 "END SUB\n"
                 "SUB T.o(v AS BOOLEAN)\n"
                 "    PRINT \"bool \";\n"
                 "END SUB\n"
                 "DIM r AS T, b AS BOOLEAN\n"
                 "r.o TRUE: r.o 1: r.o 1 = 1: r.o b: r.o 1.5: r.o NOT b: r.o b AND TRUE: "
                 "r.o b AND 1",
                 "bool int int bool int bool bool int "));
    CHECK(prints("DIM b AS BOOLEAN, c AS BOOLEAN, n AS INTEGER\n"
                 "READ b, c, n\n"
                 "PRINT b; c; n\n"
                 "READ b, c\n"
                 "PRINT b; c\n"
                 "DATA true, \"FALSE\", 5, 2, \"abc\"\n"
                 "OPEN \"bt.txt\" FOR OUTPUT AS #1\n"
                 "WRITE #1, TRUE, FALSE\n"
                 "PRINT #1, TRUE; FALSE\n"
                 "CLOSE #1\n"
                 "OPEN \"bt.txt\" FOR INPUT AS #1\n"
                 "INPUT #1, c, b\n"
                 "DIM s AS STRING\n"
                 "LINE INPUT #1, s\n"
                 "CLOSE #1\n"
                 "PRINT c; b; s\n"
                 "b = TRUE: n = 2\n"
                 "SWAP b, n\n"
                 "PRINT b; n\n"
                 "PRINT HEX(TRUE); OCT(TRUE); BIN(FALSE)",
                 "truefalse 5\n"
                 "truefalse\n"
                 "truefalsetruefalse\n"
                 "true-1\n"
                 "FF3770\n"));
    CHECK(prints("CONST TRUE = -1, FALSE = 0\n"
                 "PRINT TRUE; FALSE; NOT FALSE",
                 "-1 0-1\n"));
    CHECK(prints("DIM b AS BOOLEAN\n"
                 "PRINT b; True; fAlSe; true$\n"
                 "TYPE T\n"
                 "    true AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "r.true = 3\n"
                 "PRINT r.true",
                 "falsetruefalsetrue\n"
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE OPERATOR CAST() AS BOOLEAN\n"
                 "END TYPE\n"
                 "OPERATOR T.CAST() AS BOOLEAN\n"
                 "    RETURN x <> 0\n"
                 "END OPERATOR\n"
                 "DIM r AS T\n"
                 "r.x = 2\n"
                 "PRINT CBOOL(r)\n"
                 "IF r THEN PRINT \"y\"\n"
                 "DIM b AS BOOLEAN = r\n"
                 "DIM n AS INTEGER = r\n"
                 "PRINT b; n",
                 "true\n"
                 "y\n"
                 "true-1\n"));

    reset();
    machine_add_line("True, 0, 2.5, abc");
    execute("DIM a AS BOOLEAN, b AS BOOLEAN, c AS BOOLEAN, d AS BOOLEAN\n"
            "INPUT \"\", a, b, c, d\nPRINT a; b; c; d",
            false);
    CHECK(strcmp(machine_output(), "True, 0, 2.5, abc\ntruefalsetruefalse\n") == 0);
}

/**
 * SUBs and FUNCTIONs of one name, the first written OVERLOAD: the one that
 * fits the arguments best runs, by their count and types, SUBs and
 * FUNCTIONs mixed; OVERLOAD on member procedures, constructors and
 * operators. The outputs are fbc's.
 */
static void test_overload(void) {
    CHECK(prints("SUB p OVERLOAD (x AS INTEGER)\n"
                 "    PRINT \"i\"; x\n"
                 "END SUB\n"
                 "SUB p (x AS STRING)\n"
                 "    PRINT \"s\"; x\n"
                 "END SUB\n"
                 "p 1: p \"a\": p 2.5",
                 "i 1\n"
                 "sa\n"
                 "i 2\n"));
    CHECK(prints("SUB p OVERLOAD (x AS INTEGER)\n"
                 "    PRINT \"sub\"\n"
                 "END SUB\n"
                 "FUNCTION p (x AS STRING) AS INTEGER\n"
                 "    PRINT \"fn\"\n"
                 "    RETURN 3\n"
                 "END FUNCTION\n"
                 "p 1\n"
                 "PRINT p(\"a\")\n"
                 "p \"b\"",
                 "sub\n"
                 "fn\n"
                 " 3\n"
                 "fn\n"));
    CHECK(prints("DECLARE SUB p OVERLOAD (x AS INTEGER)\n"
                 "DECLARE SUB p (x AS DOUBLE)\n"
                 "p 1: p 1.5\n"
                 "SUB p (x AS INTEGER)\n"
                 "    PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB p (x AS DOUBLE)\n"
                 "    PRINT \"d\"\n"
                 "END SUB",
                 "i\n"
                 "d\n"));
    CHECK(prints("SUB p OVERLOAD ()\n"
                 "    PRINT \"none\"\n"
                 "END SUB\n"
                 "SUB p (x AS INTEGER)\n"
                 "    PRINT \"one\"\n"
                 "END SUB\n"
                 "SUB p (x AS INTEGER, y AS INTEGER)\n"
                 "    PRINT \"two\"\n"
                 "END SUB\n"
                 "p(): p 1: p(2): p 1, 2",
                 "none\n"
                 "one\n"
                 "one\n"
                 "two\n"));
    CHECK(prints("FUNCTION f OVERLOAD (x AS INTEGER) AS STRING\n"
                 "    RETURN \"int\"\n"
                 "END FUNCTION\n"
                 "FUNCTION f (x AS DOUBLE) AS STRING\n"
                 "    RETURN \"dbl\"\n"
                 "END FUNCTION\n"
                 "FUNCTION f (x AS STRING) AS STRING\n"
                 "    RETURN \"str\"\n"
                 "END FUNCTION\n"
                 "PRINT f(1); f(1.5); f(\"a\"); f(CBYTE(2)); f(1.5F)",
                 "intdblstrintdbl\n"));
    CHECK(prints("SUB p OVERLOAD (x AS SINGLE)\n"
                 "    PRINT \"s\";\n"
                 "END SUB\n"
                 "SUB p (x AS DOUBLE)\n"
                 "    PRINT \"d\";\n"
                 "END SUB\n"
                 "DIM i AS INTEGER, l AS LONGINT, b AS BYTE\n"
                 "p 1: p i: p l: p b: p 1.5: p 1.5F",
                 "dddsds"));
    CHECK(prints("SUB p OVERLOAD (x AS BYTE)\n"
                 "    PRINT \"b\";\n"
                 "END SUB\n"
                 "SUB p (x AS LONG)\n"
                 "    PRINT \"l\";\n"
                 "END SUB\n"
                 "SUB p (x AS ULONGINT)\n"
                 "    PRINT \"u\";\n"
                 "END SUB\n"
                 "DIM i AS INTEGER, s AS SHORT, d AS DOUBLE\n"
                 "p 1: p i: p s: p d: p 3000000000: p CUBYTE(1)",
                 "uuluub"));
    CHECK(prints("FUNCTION f OVERLOAD (x AS INTEGER) AS INTEGER\n"
                 "    f = x * 2\n"
                 "END FUNCTION\n"
                 "FUNCTION f (x AS STRING) AS STRING\n"
                 "    f = \"s\" + x\n"
                 "END FUNCTION\n"
                 "FUNCTION f () AS INTEGER\n"
                 "    RETURN 7\n"
                 "END FUNCTION\n"
                 "PRINT f(4); f(\"t\"); f; f()",
                 " 8st 7 7\n"));
    CHECK(prints("SUB p OVERLOAD (BYREF x AS INTEGER)\n"
                 "    x += 1\n"
                 "END SUB\n"
                 "SUB p (BYREF x AS SINGLE)\n"
                 "    x += 0.5\n"
                 "END SUB\n"
                 "SUB p (BYREF x AS STRING)\n"
                 "    x = \"z\"\n"
                 "END SUB\n"
                 "DIM i AS INTEGER, g AS SINGLE, s AS STRING\n"
                 "p i: p g: p s: PRINT i; g; s",
                 " 1 0.5z\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p OVERLOAD (r AS T)\n"
                 "    PRINT \"T\"; r.x\n"
                 "END SUB\n"
                 "SUB p (n AS INTEGER)\n"
                 "    PRINT \"n\"\n"
                 "END SUB\n"
                 "SUB p (a() AS INTEGER)\n"
                 "    PRINT \"arr\"; UBOUND(a)\n"
                 "END SUB\n"
                 "SUB p (b AS BOOLEAN)\n"
                 "    PRINT \"b\"\n"
                 "END SUB\n"
                 "DIM r AS T, a(3) AS INTEGER\n"
                 "r.x = 9\n"
                 "p r: p 1: p a(): p a(1): p TRUE",
                 "T 9\n"
                 "n\n"
                 "arr 3\n"
                 "n\n"
                 "b\n"));
    CHECK(prints("PRIVATE SUB p OVERLOAD (x AS STRING)\n"
                 "    PRINT \"s\"; x\n"
                 "END SUB\n"
                 "PUBLIC SUB p (x AS INTEGER)\n"
                 "    PRINT \"i\";\n"
                 "    p STR(x)\n"
                 "END SUB\n"
                 "p 12",
                 "is12\n"));
    CHECK(prints("FUNCTION left OVERLOAD (x AS INTEGER) AS INTEGER\n"
                 "    RETURN 1\n"
                 "END FUNCTION\n"
                 "FUNCTION left (x AS DOUBLE, y AS DOUBLE) AS INTEGER\n"
                 "    RETURN 2\n"
                 "END FUNCTION\n"
                 "PRINT left(5); left(1.5, 2.5); left(\"abc\", 1)",
                 " 1 2a\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR OVERLOAD ()\n"
                 "    DECLARE CONSTRUCTOR (n AS INTEGER)\n"
                 "    DECLARE PROPERTY v OVERLOAD () AS INTEGER\n"
                 "    DECLARE SUB m OVERLOAD (k AS INTEGER)\n"
                 "    DECLARE OPERATOR LET OVERLOAD (n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T OVERLOAD ()\n"
                 "    PRINT \"c0\"\n"
                 "END CONSTRUCTOR\n"
                 "CONSTRUCTOR T (n AS INTEGER)\n"
                 "    PRINT \"c1\"\n"
                 "END CONSTRUCTOR\n"
                 "PROPERTY T.v () AS INTEGER\n"
                 "    RETURN 4\n"
                 "END PROPERTY\n"
                 "SUB T.m OVERLOAD (k AS INTEGER)\n"
                 "    PRINT \"m\"; k\n"
                 "END SUB\n"
                 "OPERATOR T.LET (n AS INTEGER)\n"
                 "    x = n\n"
                 "END OPERATOR\n"
                 "OPERATOR + OVERLOAD (a AS T, b AS T) AS INTEGER\n"
                 "    RETURN a.x + b.x\n"
                 "END OPERATOR\n"
                 "DIM r AS T, q AS T = 5\n"
                 "r = 3\n"
                 "r.m 2\n"
                 "PRINT r.v; r.x; r + r",
                 "c0\n"
                 "c1\n"
                 "m 2\n"
                 " 4 3 6\n"));
}

/**
 * Assignments as fbc reads them: "=>" for "=" wherever a value is put or
 * given to start; a target in parentheses, (n) = 5, (r).x = 1, (r).show;
 * p(1) = 1 a call of p with "(1) = 1". The outputs are fbc's.
 */
static void test_assignment_forms(void) {
    CHECK(prints("DIM n AS INTEGER, s AS STRING, a(3) AS INTEGER\n"
                 "n => 5: a(1) => 2: s => \"x\"\n"
                 "n +=> 1: n MOD=> 4\n"
                 "PRINT n; a(1); s",
                 " 2 2x\n"));
    CHECK(prints("DIM AS INTEGER x => 4\n"
                 "VAR v => 1\n"
                 "CONST k AS INTEGER => 5\n"
                 "DIM b(1) AS INTEGER => {1, 2}\n"
                 "PRINT x; v; k; b(1)",
                 " 4 1 5 2\n"));
    CHECK(prints("FOR i AS INTEGER => 1 TO 2\n"
                 "    PRINT i;\n"
                 "NEXT\n"
                 "PRINT",
                 " 1 2\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "    FUNCTION => 6\n"
                 "END FUNCTION\n"
                 "ERR => 5\n"
                 "PRINT f(); ERR",
                 " 6 0\n"));
    CHECK(prints("DIM n AS INTEGER, s AS STRING, a(3) AS INTEGER\n"
                 "(n) = 5: (a(1)) = 2: ((n)) += 2: (s) = \"q\"\n"
                 "PRINT n; a(1); s",
                 " 7 2q\n"));
    CHECK(prints("TYPE T\n"
                 "    x AS INTEGER => 5\n"
                 "    DECLARE SUB show()\n"
                 "END TYPE\n"
                 "SUB T.show()\n"
                 "    PRINT \"show\"; x\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "(r).x = 1\n"
                 "PRINT (r).x\n"
                 "(r).show\n"
                 "(r).show()",
                 " 1\n"
                 "show 1\n"
                 "show 1\n"));
    CHECK(prints("FUNCTION g(x AS INTEGER) AS INTEGER\n"
                 "    PRINT \"g\"; x\n"
                 "    RETURN x\n"
                 "END FUNCTION\n"
                 "SUB p(x AS INTEGER)\n"
                 "    PRINT \"p\"; x\n"
                 "END SUB\n"
                 "g(1) = 1\n"
                 "p(1) = 1\n"
                 "p(2) = 1 AND 0\n"
                 "p (3) = 3 OR 1",
                 "g-1\n"
                 "p-1\n"
                 "p 0\n"
                 "p-1\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "    PRINT \"f\"\n"
                 "    RETURN 1\n"
                 "END FUNCTION\n"
                 "(f())",
                 "f\n"));
}

/**
 * END with an exit code, as fbc: a number, worked out (a call in it is
 * made) and then let go; what follows END is never run. A handler at
 * module level for an error in a SUB sees the module's variables, where
 * fbc's sees garbage (fbc issue #483, a bug not copied).
 */
static void test_end_code(void) {
    CHECK(prints("DECLARE SUB d()\nd()\nEND 1\nSUB d()\n    PRINT \"d\"\nEND SUB", "d\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n    PRINT \"f\";\n    RETURN 5\nEND FUNCTION\n"
                 "DIM n AS INTEGER = 4\nEND f() + n * 2: PRINT 2",
                 "f"));
    CHECK(prints("END (2)\nPRINT 1", ""));
    CHECK(prints("DECLARE SUB dowork()\nDIM marker AS INTEGER = 4711\nON ERROR GOTO handler\n"
                 "dowork()\nPRINT \"no error\"\nEND 1\nhandler:\nPRINT \"marker=\"; marker\n"
                 "END 0\nSUB dowork()\n    DIM f AS INTEGER = 7\n    ERROR 5\nEND SUB",
                 "marker= 4711\n"));
}

/**
 * What fbc's programs show only on their error output: an error no handler
 * takes ends the program with the error of its number (ERROR 5 is ILLEGAL
 * RESUME, ERROR 1000 this interpreter's DIVISION BY ZERO, one no error
 * has NUMBERED); STOP is never taken; a handler a returned call set is no
 * more; and the calls an error leaves are given up, nothing left behind.
 */
static void test_on_error_ends(void) {
    CHECK(stops("PRINT 1\nERROR 5\nPRINT 2", BASIC_ERR_ILLEGAL_RESUME, 2));
    CHECK(stops("ERROR 1000", BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(stops("ERROR 12345", BASIC_ERR_NUMBERED, 1) && errors.number == 12345);
    CHECK(stops("ERROR 0", BASIC_ERR_NUMBERED, 1) && errors.number == 0);
    CHECK(stops("ON ERROR GOTO h\nON ERROR GOTO 0\nERROR 3\nh:", BASIC_ERR_FILE_IO, 3));
    CHECK(stops("SUB f\n    ON ERROR GOTO h\n    EXIT SUB\n    h:\nEND SUB\nf\nERROR 7",
                BASIC_ERR_NULL_POINTER_ACCESS, 7));

    /* STOP stops the program, handler or not. */
    reset();
    machine_add_key(KEY_STOP);
    CHECK(!execute("ON ERROR GOTO h\nDO\nLOOP\nh:\nPRINT 1", false)
          && errors.code == BASIC_ERR_BREAK && errors.line == 2);

    /* Strings, arrays and records of the calls left are let go. */
    CHECK(prints("TYPE R\n    s AS STRING\nEND TYPE\n"
                 "SUB f(BYVAL d AS INTEGER)\n    DIM s AS STRING = \"x\" + STR(d)\n"
                 "    DIM a(3) AS STRING\n    DIM r AS R\n    r.s = s\n"
                 "    IF d = 0 THEN ERROR 9\n    f d - 1\nEND SUB\n"
                 "ON ERROR GOTO h\nf 3\nEND\nh:\nPRINT ERL",
                 " 9\n"));
}

/**
 * PRINT USING: each format with values of every kind it takes, as fbc formats them.
 */
static void test_print_using(void) {
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#\"; 0\n"
                 "PRINT USING \"#\"; 1.5\nPRINT USING \"#\"; -2.5\n"
                 "PRINT USING \"#\"; 12345\nPRINT USING \"#\"; 0.05\n"
                 "PRINT USING \"#\"; -0.04\nPRINT USING \"#\"; 1e20\n"
                 "PRINT USING \"#\"; -1e-20\nPRINT USING \"#\"; 99.95\n"
                 "PRINT USING \"#\"; CSNG(3.14159)\nPRINT USING \"#\"; CULNGINT(184467440737095516"
                 "15)\nPRINT USING \"#\"; CBYTE(-100)\nPRINT USING \"#\"; TRUE\n"
                 "PRINT USING \"#\"; 1 / z\nPRINT USING \"#\"; -1 / z\n"
                 "PRINT USING \"#\"; 0 / z",
                 "0\n2\n%-3\n%1E+4\n0\n-\n%1E+%20\n-\n%100\n"
                 "3\n%2E+%19\n%-100\n%-1\n%1\n%-1\n%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"###\"; 0\n"
                 "PRINT USING \"###\"; 1.5\nPRINT USING \"###\"; -2.5\n"
                 "PRINT USING \"###\"; 12345\nPRINT USING \"###\"; 0.05\n"
                 "PRINT USING \"###\"; -0.04\nPRINT USING \"###\"; 1e20\n"
                 "PRINT USING \"###\"; -1e-20\nPRINT USING \"###\"; 99.95\n"
                 "PRINT USING \"###\"; CSNG(3.14159)\nPRINT USING \"###\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"###\"; CBYTE(-100)\n"
                 "PRINT USING \"###\"; TRUE\nPRINT USING \"###\"; 1 / z\n"
                 "PRINT USING \"###\"; -1 / z\nPRINT USING \"###\"; 0 / z",
                 "  0\n  2\n -3\n%12345\n  0\n -0\n% 10E+%19\n"
                 " -0\n100\n  3\n% 18E+%18\n%-100\n -1\n%  1\n"
                 "% -1\n% -1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"###.##\"; 0\n"
                 "PRINT USING \"###.##\"; 1.5\nPRINT USING \"###.##\"; -2.5\n"
                 "PRINT USING \"###.##\"; 12345\nPRINT USING \"###.##\"; 0.05\n"
                 "PRINT USING \"###.##\"; -0.04\nPRINT USING \"###.##\"; 1e20\n"
                 "PRINT USING \"###.##\"; -1e-20\nPRINT USING \"###.##\"; 99.95\n"
                 "PRINT USING \"###.##\"; CSNG(3.14159)\nPRINT USING \"###.##\"; CULNGINT(18446744"
                 "073709551615)\nPRINT USING \"###.##\"; CBYTE(-100)\n"
                 "PRINT USING \"###.##\"; TRUE\nPRINT USING \"###.##\"; 1 / z\n"
                 "PRINT USING \"###.##\"; -1 / z\nPRINT USING \"###.##\"; 0 / z",
                 "  0.00\n  1.50\n -2.50\n%12345.00\n  0.05\n"
                 " -0.04\n% 10.00E+%19\n -0.00\n 99.95\n  3.14\n"
                 "% 18.45E+%18\n%-100.00\n -1.00\n%  1.$0\n"
                 "% -1.$0\n% -1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#.#\"; 0\n"
                 "PRINT USING \"#.#\"; 1.5\nPRINT USING \"#.#\"; -2.5\n"
                 "PRINT USING \"#.#\"; 12345\nPRINT USING \"#.#\"; 0.05\n"
                 "PRINT USING \"#.#\"; -0.04\nPRINT USING \"#.#\"; 1e20\n"
                 "PRINT USING \"#.#\"; -1e-20\nPRINT USING \"#.#\"; 99.95\n"
                 "PRINT USING \"#.#\"; CSNG(3.14159)\nPRINT USING \"#.#\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"#.#\"; CBYTE(-100)\n"
                 "PRINT USING \"#.#\"; TRUE\nPRINT USING \"#.#\"; 1 / z\n"
                 "PRINT USING \"#.#\"; -1 / z\nPRINT USING \"#.#\"; 0 / z",
                 "0.0\n1.5\n%-2.5\n%0.1E+5\n0.1\n-.0\n%0.1E+%21\n"
                 "-.0\n%100.0\n3.1\n%0.2E+%20\n%-100.0\n%-1.0\n"
                 "%1.$\n%-1.$\n%-1.$\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \".##\"; 0\n"
                 "PRINT USING \".##\"; 1.5\nPRINT USING \".##\"; -2.5\n"
                 "PRINT USING \".##\"; 12345\nPRINT USING \".##\"; 0.05\n"
                 "PRINT USING \".##\"; -0.04\nPRINT USING \".##\"; 1e20\n"
                 "PRINT USING \".##\"; -1e-20\nPRINT USING \".##\"; 99.95\n"
                 "PRINT USING \".##\"; CSNG(3.14159)\nPRINT USING \".##\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \".##\"; CBYTE(-100)\n"
                 "PRINT USING \".##\"; TRUE\nPRINT USING \".##\"; 1 / z\n"
                 "PRINT USING \".##\"; -1 / z\nPRINT USING \".##\"; 0 / z",
                 ".00\n%1.50\n%-2.50\n%.12E+5\n.05\n%-.04\n"
                 "%.10E+%21\n%-.00\n%99.95\n%3.14\n%.18E+%20\n"
                 "%-.10E+3\n%-1.00\n%1.$0\n%-1.$0\n%-1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##.\"; 0\n"
                 "PRINT USING \"##.\"; 1.5\nPRINT USING \"##.\"; -2.5\n"
                 "PRINT USING \"##.\"; 12345\nPRINT USING \"##.\"; 0.05\n"
                 "PRINT USING \"##.\"; -0.04\nPRINT USING \"##.\"; 1e20\n"
                 "PRINT USING \"##.\"; -1e-20\nPRINT USING \"##.\"; 99.95\n"
                 "PRINT USING \"##.\"; CSNG(3.14159)\nPRINT USING \"##.\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"##.\"; CBYTE(-100)\n"
                 "PRINT USING \"##.\"; TRUE\nPRINT USING \"##.\"; 1 / z\n"
                 "PRINT USING \"##.\"; -1 / z\nPRINT USING \"##.\"; 0 / z",
                 " 0.\n 2.\n-3.\n%12345.\n 0.\n-0.\n% 1.E+%20\n"
                 "-0.\n%100.\n 3.\n% 2.E+%19\n%-100.\n-1.\n"
                 "% 1.\n%-1.\n%-1.\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+##.#\"; 0\n"
                 "PRINT USING \"+##.#\"; 1.5\nPRINT USING \"+##.#\"; -2.5\n"
                 "PRINT USING \"+##.#\"; 12345\nPRINT USING \"+##.#\"; 0.05\n"
                 "PRINT USING \"+##.#\"; -0.04\nPRINT USING \"+##.#\"; 1e20\n"
                 "PRINT USING \"+##.#\"; -1e-20\nPRINT USING \"+##.#\"; 99.95\n"
                 "PRINT USING \"+##.#\"; CSNG(3.14159)\nPRINT USING \"+##.#\"; CULNGINT(1844674407"
                 "3709551615)\nPRINT USING \"+##.#\"; CBYTE(-100)\n"
                 "PRINT USING \"+##.#\"; TRUE\nPRINT USING \"+##.#\"; 1 / z\n"
                 "PRINT USING \"+##.#\"; -1 / z\nPRINT USING \"+##.#\"; 0 / z",
                 " +0.0\n +1.5\n -2.5\n%+12345.0\n +0.1\n -0.0\n"
                 "%+10.0E+%19\n -0.0\n%+100.0\n +3.1\n%+18.4E+%18\n"
                 "%-100.0\n -1.0\n% +1.$\n% -1.$\n% -1.$\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##.#-\"; 0\n"
                 "PRINT USING \"##.#-\"; 1.5\nPRINT USING \"##.#-\"; -2.5\n"
                 "PRINT USING \"##.#-\"; 12345\nPRINT USING \"##.#-\"; 0.05\n"
                 "PRINT USING \"##.#-\"; -0.04\nPRINT USING \"##.#-\"; 1e20\n"
                 "PRINT USING \"##.#-\"; -1e-20\nPRINT USING \"##.#-\"; 99.95\n"
                 "PRINT USING \"##.#-\"; CSNG(3.14159)\nPRINT USING \"##.#-\"; CULNGINT(1844674407"
                 "3709551615)\nPRINT USING \"##.#-\"; CBYTE(-100)\n"
                 "PRINT USING \"##.#-\"; TRUE\nPRINT USING \"##.#-\"; 1 / z\n"
                 "PRINT USING \"##.#-\"; -1 / z\nPRINT USING \"##.#-\"; 0 / z",
                 " 0.0 \n 1.5 \n 2.5-\n%12345.0 \n 0.1 \n 0.0-\n"
                 "%10.0E+%19 \n 0.0-\n%100.0 \n 3.1 \n%18.4E+%18 \n"
                 "%100.0-\n 1.0-\n% 1.$ \n% 1.$-\n% 1.$-\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##.#+\"; 0\n"
                 "PRINT USING \"##.#+\"; 1.5\nPRINT USING \"##.#+\"; -2.5\n"
                 "PRINT USING \"##.#+\"; 12345\nPRINT USING \"##.#+\"; 0.05\n"
                 "PRINT USING \"##.#+\"; -0.04\nPRINT USING \"##.#+\"; 1e20\n"
                 "PRINT USING \"##.#+\"; -1e-20\nPRINT USING \"##.#+\"; 99.95\n"
                 "PRINT USING \"##.#+\"; CSNG(3.14159)\nPRINT USING \"##.#+\"; CULNGINT(1844674407"
                 "3709551615)\nPRINT USING \"##.#+\"; CBYTE(-100)\n"
                 "PRINT USING \"##.#+\"; TRUE\nPRINT USING \"##.#+\"; 1 / z\n"
                 "PRINT USING \"##.#+\"; -1 / z\nPRINT USING \"##.#+\"; 0 / z",
                 " 0.0+\n 1.5+\n 2.5-\n%12345.0+\n 0.1+\n 0.0-\n"
                 "%10.0E+%19+\n 0.0-\n%100.0+\n 3.1+\n%18.4E+%18+\n"
                 "%100.0-\n 1.0-\n% 1.$+\n% 1.$-\n% 1.$-\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"-##\"; 0\n"
                 "PRINT USING \"-##\"; 1.5\nPRINT USING \"-##\"; -2.5\n"
                 "PRINT USING \"-##\"; 12345\nPRINT USING \"-##\"; 0.05\n"
                 "PRINT USING \"-##\"; -0.04\nPRINT USING \"-##\"; 1e20\n"
                 "PRINT USING \"-##\"; -1e-20\nPRINT USING \"-##\"; 99.95\n"
                 "PRINT USING \"-##\"; CSNG(3.14159)\nPRINT USING \"-##\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"-##\"; CBYTE(-100)\n"
                 "PRINT USING \"-##\"; TRUE\nPRINT USING \"-##\"; 1 / z\n"
                 "PRINT USING \"-##\"; -1 / z\nPRINT USING \"-##\"; 0 / z",
                 "- 0\n- 2\n--3\n-%12345\n- 0\n--0\n-% 1E+%20\n"
                 "--0\n-%100\n- 3\n-% 2E+%19\n-%-100\n--1\n"
                 "-% 1\n-%-1\n-%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"**##\"; 0\n"
                 "PRINT USING \"**##\"; 1.5\nPRINT USING \"**##\"; -2.5\n"
                 "PRINT USING \"**##\"; 12345\nPRINT USING \"**##\"; 0.05\n"
                 "PRINT USING \"**##\"; -0.04\nPRINT USING \"**##\"; 1e20\n"
                 "PRINT USING \"**##\"; -1e-20\nPRINT USING \"**##\"; 99.95\n"
                 "PRINT USING \"**##\"; CSNG(3.14159)\nPRINT USING \"**##\"; CULNGINT(184467440737"
                 "09551615)\nPRINT USING \"**##\"; CBYTE(-100)\n"
                 "PRINT USING \"**##\"; TRUE\nPRINT USING \"**##\"; 1 / z\n"
                 "PRINT USING \"**##\"; -1 / z\nPRINT USING \"**##\"; 0 / z",
                 "***0\n***2\n**-3\n%12345\n***0\n**-0\n%*100E+%18\n"
                 "**-0\n*100\n***3\n%*184E+%17\n-100\n**-1\n"
                 "%***1\n%**-1\n%**-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"**#.##\"; 0\n"
                 "PRINT USING \"**#.##\"; 1.5\nPRINT USING \"**#.##\"; -2.5\n"
                 "PRINT USING \"**#.##\"; 12345\nPRINT USING \"**#.##\"; 0.05\n"
                 "PRINT USING \"**#.##\"; -0.04\nPRINT USING \"**#.##\"; 1e20\n"
                 "PRINT USING \"**#.##\"; -1e-20\nPRINT USING \"**#.##\"; 99.95\n"
                 "PRINT USING \"**#.##\"; CSNG(3.14159)\nPRINT USING \"**#.##\"; CULNGINT(18446744"
                 "073709551615)\nPRINT USING \"**#.##\"; CBYTE(-100)\n"
                 "PRINT USING \"**#.##\"; TRUE\nPRINT USING \"**#.##\"; 1 / z\n"
                 "PRINT USING \"**#.##\"; -1 / z\nPRINT USING \"**#.##\"; 0 / z",
                 "**0.00\n**1.50\n*-2.50\n%12345.00\n**0.05\n"
                 "*-0.04\n%*10.00E+%19\n*-0.00\n*99.95\n**3.14\n"
                 "%*18.45E+%18\n%-100.00\n*-1.00\n%**1.$0\n"
                 "%*-1.$0\n%*-1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"**$##.##\"; 0\n"
                 "PRINT USING \"**$##.##\"; 1.5\nPRINT USING \"**$##.##\"; -2.5\n"
                 "PRINT USING \"**$##.##\"; 12345\nPRINT USING \"**$##.##\"; 0.05\n"
                 "PRINT USING \"**$##.##\"; -0.04\nPRINT USING \"**$##.##\"; 1e20\n"
                 "PRINT USING \"**$##.##\"; -1e-20\nPRINT USING \"**$##.##\"; 99.95\n"
                 "PRINT USING \"**$##.##\"; CSNG(3.14159)\n"
                 "PRINT USING \"**$##.##\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"**$##.##\"; CBYTE(-100)\nPRINT USING \"**$##.##\"; TRUE\n"
                 "PRINT USING \"**$##.##\"; 1 / z\nPRINT USING \"**$##.##\"; -1 / z\n"
                 "PRINT USING \"**$##.##\"; 0 / z",
                 "***$0.00\n***$1.50\n**-$2.50\n%$12345.00\n"
                 "***$0.05\n**-$0.04\n%*$100.00E+%18\n**-$0.00\n"
                 "**$99.95\n***$3.14\n%*$184.47E+%17\n-$100.00\n"
                 "**-$1.00\n%***$1.$0\n%**-$1.$0\n%**-$1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"$$###.##\"; 0\n"
                 "PRINT USING \"$$###.##\"; 1.5\nPRINT USING \"$$###.##\"; -2.5\n"
                 "PRINT USING \"$$###.##\"; 12345\nPRINT USING \"$$###.##\"; 0.05\n"
                 "PRINT USING \"$$###.##\"; -0.04\nPRINT USING \"$$###.##\"; 1e20\n"
                 "PRINT USING \"$$###.##\"; -1e-20\nPRINT USING \"$$###.##\"; 99.95\n"
                 "PRINT USING \"$$###.##\"; CSNG(3.14159)\n"
                 "PRINT USING \"$$###.##\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"$$###.##\"; CBYTE(-100)\nPRINT USING \"$$###.##\"; TRUE\n"
                 "PRINT USING \"$$###.##\"; 1 / z\nPRINT USING \"$$###.##\"; -1 / z\n"
                 "PRINT USING \"$$###.##\"; 0 / z",
                 "   $0.00\n   $1.50\n  -$2.50\n%$12345.00\n"
                 "   $0.05\n  -$0.04\n% $100.00E+%18\n  -$0.00\n"
                 "  $99.95\n   $3.14\n% $184.47E+%17\n-$100.00\n"
                 "  -$1.00\n%   $1.$0\n%  -$1.$0\n%  -$1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"$$#\"; 0\n"
                 "PRINT USING \"$$#\"; 1.5\nPRINT USING \"$$#\"; -2.5\n"
                 "PRINT USING \"$$#\"; 12345\nPRINT USING \"$$#\"; 0.05\n"
                 "PRINT USING \"$$#\"; -0.04\nPRINT USING \"$$#\"; 1e20\n"
                 "PRINT USING \"$$#\"; -1e-20\nPRINT USING \"$$#\"; 99.95\n"
                 "PRINT USING \"$$#\"; CSNG(3.14159)\nPRINT USING \"$$#\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"$$#\"; CBYTE(-100)\n"
                 "PRINT USING \"$$#\"; TRUE\nPRINT USING \"$$#\"; 1 / z\n"
                 "PRINT USING \"$$#\"; -1 / z\nPRINT USING \"$$#\"; 0 / z",
                 " $0\n $2\n-$3\n%$12345\n $0\n-$0\n% $1E+%20\n"
                 "-$0\n%$100\n $3\n% $2E+%19\n%-$100\n-$1\n"
                 "% $1\n%-$1\n%-$1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+$$##\"; 0\n"
                 "PRINT USING \"+$$##\"; 1.5\nPRINT USING \"+$$##\"; -2.5\n"
                 "PRINT USING \"+$$##\"; 12345\nPRINT USING \"+$$##\"; 0.05\n"
                 "PRINT USING \"+$$##\"; -0.04\nPRINT USING \"+$$##\"; 1e20\n"
                 "PRINT USING \"+$$##\"; -1e-20\nPRINT USING \"+$$##\"; 99.95\n"
                 "PRINT USING \"+$$##\"; CSNG(3.14159)\nPRINT USING \"+$$##\"; CULNGINT(1844674407"
                 "3709551615)\nPRINT USING \"+$$##\"; CBYTE(-100)\n"
                 "PRINT USING \"+$$##\"; TRUE\nPRINT USING \"+$$##\"; 1 / z\n"
                 "PRINT USING \"+$$##\"; -1 / z\nPRINT USING \"+$$##\"; 0 / z",
                 "  +$0\n  +$2\n  -$3\n%+$12345\n  +$0\n  -$0\n"
                 "%+$100E+%18\n  -$0\n+$100\n  +$3\n%+$184E+%17\n"
                 "-$100\n  -$1\n%  +$1\n%  -$1\n%  -$1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+**##.#\"; 0\n"
                 "PRINT USING \"+**##.#\"; 1.5\nPRINT USING \"+**##.#\"; -2.5\n"
                 "PRINT USING \"+**##.#\"; 12345\nPRINT USING \"+**##.#\"; 0.05\n"
                 "PRINT USING \"+**##.#\"; -0.04\nPRINT USING \"+**##.#\"; 1e20\n"
                 "PRINT USING \"+**##.#\"; -1e-20\nPRINT USING \"+**##.#\"; 99.95\n"
                 "PRINT USING \"+**##.#\"; CSNG(3.14159)\n"
                 "PRINT USING \"+**##.#\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"+**##.#\"; CBYTE(-100)\nPRINT USING \"+**##.#\"; TRUE\n"
                 "PRINT USING \"+**##.#\"; 1 / z\nPRINT USING \"+**##.#\"; -1 / z\n"
                 "PRINT USING \"+**##.#\"; 0 / z",
                 "***+0.0\n***+1.5\n***-2.5\n%+12345.0\n***+0.1\n"
                 "***-0.0\n%+1000.0E+%17\n***-0.0\n*+100.0\n"
                 "***+3.1\n%+1844.7E+%16\n*-100.0\n***-1.0\n"
                 "%***+1.$\n%***-1.$\n%***-1.$\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#,###.##\"; 0\n"
                 "PRINT USING \"#,###.##\"; 1.5\nPRINT USING \"#,###.##\"; -2.5\n"
                 "PRINT USING \"#,###.##\"; 12345\nPRINT USING \"#,###.##\"; 0.05\n"
                 "PRINT USING \"#,###.##\"; -0.04\nPRINT USING \"#,###.##\"; 1e20\n"
                 "PRINT USING \"#,###.##\"; -1e-20\nPRINT USING \"#,###.##\"; 99.95\n"
                 "PRINT USING \"#,###.##\"; CSNG(3.14159)\n"
                 "PRINT USING \"#,###.##\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"#,###.##\"; CBYTE(-100)\nPRINT USING \"#,###.##\"; TRUE\n"
                 "PRINT USING \"#,###.##\"; 1 / z\nPRINT USING \"#,###.##\"; -1 / z\n"
                 "PRINT USING \"#,###.##\"; 0 / z",
                 "    0.00\n    1.50\n   -2.50\n%12,345.00\n"
                 "    0.05\n   -0.04\n% 1000.00E+%17\n   -0.00\n"
                 "   99.95\n    3.14\n% 1844.67E+%16\n -100.00\n"
                 "   -1.00\n%    1.$0\n%   -1.$0\n%   -1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##,###,###\"; 0\n"
                 "PRINT USING \"##,###,###\"; 1.5\nPRINT USING \"##,###,###\"; -2.5\n"
                 "PRINT USING \"##,###,###\"; 12345\nPRINT USING \"##,###,###\"; 0.05\n"
                 "PRINT USING \"##,###,###\"; -0.04\nPRINT USING \"##,###,###\"; 1e20\n"
                 "PRINT USING \"##,###,###\"; -1e-20\nPRINT USING \"##,###,###\"; 99.95\n"
                 "PRINT USING \"##,###,###\"; CSNG(3.14159)\n"
                 "PRINT USING \"##,###,###\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"##,###,###\"; CBYTE(-100)\n"
                 "PRINT USING \"##,###,###\"; TRUE\nPRINT USING \"##,###,###\"; 1 / z\n"
                 "PRINT USING \"##,###,###\"; -1 / z\nPRINT USING \"##,###,###\"; 0 / z",
                 "         0\n         2\n        -3\n    12,345\n"
                 "         0\n        -0\n% 100000000E+%12\n"
                 "        -0\n       100\n         3\n% 184467441E+%11\n"
                 "      -100\n        -1\n%         1\n%        -1\n"
                 "%        -1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#,#\"; 0\n"
                 "PRINT USING \"#,#\"; 1.5\nPRINT USING \"#,#\"; -2.5\n"
                 "PRINT USING \"#,#\"; 12345\nPRINT USING \"#,#\"; 0.05\n"
                 "PRINT USING \"#,#\"; -0.04\nPRINT USING \"#,#\"; 1e20\n"
                 "PRINT USING \"#,#\"; -1e-20\nPRINT USING \"#,#\"; 99.95\n"
                 "PRINT USING \"#,#\"; CSNG(3.14159)\nPRINT USING \"#,#\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"#,#\"; CBYTE(-100)\n"
                 "PRINT USING \"#,#\"; TRUE\nPRINT USING \"#,#\"; 1 / z\n"
                 "PRINT USING \"#,#\"; -1 / z\nPRINT USING \"#,#\"; 0 / z",
                 "  0\n  2\n -3\n%12,345\n  0\n -0\n% 10E+%19\n"
                 " -0\n100\n  3\n% 18E+%18\n%-100\n -1\n%  1\n"
                 "% -1\n% -1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##.##^^^^\"; 0\n"
                 "PRINT USING \"##.##^^^^\"; 1.5\nPRINT USING \"##.##^^^^\"; -2.5\n"
                 "PRINT USING \"##.##^^^^\"; 12345\nPRINT USING \"##.##^^^^\"; 0.05\n"
                 "PRINT USING \"##.##^^^^\"; -0.04\nPRINT USING \"##.##^^^^\"; 1e20\n"
                 "PRINT USING \"##.##^^^^\"; -1e-20\nPRINT USING \"##.##^^^^\"; 99.95\n"
                 "PRINT USING \"##.##^^^^\"; CSNG(3.14159)\n"
                 "PRINT USING \"##.##^^^^\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"##.##^^^^\"; CBYTE(-100)\n"
                 "PRINT USING \"##.##^^^^\"; TRUE\nPRINT USING \"##.##^^^^\"; 1 / z\n"
                 "PRINT USING \"##.##^^^^\"; -1 / z\nPRINT USING \"##.##^^^^\"; 0 / z",
                 " 0.00E+00\n 1.50E+00\n-2.50E+00\n 1.23E+04\n"
                 " 5.00E-02\n-4.00E-02\n 1.00E+20\n-1.00E-20\n"
                 " 1.00E+02\n 3.14E+00\n 1.84E+19\n-1.00E+02\n"
                 "-1.00E+00\n% 1.$0E+00\n%-1.$0E+00\n%-1.$0E+00\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#.###^^^^^\"; 0\n"
                 "PRINT USING \"#.###^^^^^\"; 1.5\nPRINT USING \"#.###^^^^^\"; -2.5\n"
                 "PRINT USING \"#.###^^^^^\"; 12345\nPRINT USING \"#.###^^^^^\"; 0.05\n"
                 "PRINT USING \"#.###^^^^^\"; -0.04\nPRINT USING \"#.###^^^^^\"; 1e20\n"
                 "PRINT USING \"#.###^^^^^\"; -1e-20\nPRINT USING \"#.###^^^^^\"; 99.95\n"
                 "PRINT USING \"#.###^^^^^\"; CSNG(3.14159)\n"
                 "PRINT USING \"#.###^^^^^\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"#.###^^^^^\"; CBYTE(-100)\n"
                 "PRINT USING \"#.###^^^^^\"; TRUE\nPRINT USING \"#.###^^^^^\"; 1 / z\n"
                 "PRINT USING \"#.###^^^^^\"; -1 / z\nPRINT USING \"#.###^^^^^\"; 0 / z",
                 "0.000E+000\n0.150E+001\n-.250E+001\n0.123E+005\n"
                 "0.500E-001\n-.400E-001\n0.100E+021\n-.100E-019\n"
                 "0.100E+003\n0.314E+001\n0.184E+020\n-.100E+003\n"
                 "-.100E+001\n%0.1$0E+001\n%-.1$0E+001\n%-.1$0E+001\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##^^^\"; 0\n"
                 "PRINT USING \"##^^^\"; 1.5\nPRINT USING \"##^^^\"; -2.5\n"
                 "PRINT USING \"##^^^\"; 12345\nPRINT USING \"##^^^\"; 0.05\n"
                 "PRINT USING \"##^^^\"; -0.04\nPRINT USING \"##^^^\"; 1e20\n"
                 "PRINT USING \"##^^^\"; -1e-20\nPRINT USING \"##^^^\"; 99.95\n"
                 "PRINT USING \"##^^^\"; CSNG(3.14159)\nPRINT USING \"##^^^\"; CULNGINT(1844674407"
                 "3709551615)\nPRINT USING \"##^^^\"; CBYTE(-100)\n"
                 "PRINT USING \"##^^^\"; TRUE\nPRINT USING \"##^^^\"; 1 / z\n"
                 "PRINT USING \"##^^^\"; -1 / z\nPRINT USING \"##^^^\"; 0 / z",
                 " 0E+0\n 2E+0\n-3E+0\n 1E+4\n 5E-2\n-4E-2\n"
                 " 1E+%20\n-1E-%20\n 1E+2\n 3E+0\n 2E+%19\n"
                 "-1E+2\n-1E+0\n% 1E+0\n%-1E+0\n%-1E+0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#^^\"; 0\n"
                 "PRINT USING \"#^^\"; 1.5\nPRINT USING \"#^^\"; -2.5\n"
                 "PRINT USING \"#^^\"; 12345\nPRINT USING \"#^^\"; 0.05\n"
                 "PRINT USING \"#^^\"; -0.04\nPRINT USING \"#^^\"; 1e20\n"
                 "PRINT USING \"#^^\"; -1e-20\nPRINT USING \"#^^\"; 99.95\n"
                 "PRINT USING \"#^^\"; CSNG(3.14159)\nPRINT USING \"#^^\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"#^^\"; CBYTE(-100)\n"
                 "PRINT USING \"#^^\"; TRUE\nPRINT USING \"#^^\"; 1 / z\n"
                 "PRINT USING \"#^^\"; -1 / z\nPRINT USING \"#^^\"; 0 / z",
                 "0^^\n2^^\n%-3^^\n%1E+4^^\n0^^\n-^^\n%1E+%20^^\n"
                 "-^^\n%100^^\n3^^\n%2E+%19^^\n%-100^^\n%-1^^\n"
                 "%1^^\n%-1^^\n%-1^^\n"));
}

/**
 * More of PRINT USING's formats, and its string fields.
 */
static void test_print_using_more(void) {
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \".##^^^^\"; 0\n"
                 "PRINT USING \".##^^^^\"; 1.5\nPRINT USING \".##^^^^\"; -2.5\n"
                 "PRINT USING \".##^^^^\"; 12345\nPRINT USING \".##^^^^\"; 0.05\n"
                 "PRINT USING \".##^^^^\"; -0.04\nPRINT USING \".##^^^^\"; 1e20\n"
                 "PRINT USING \".##^^^^\"; -1e-20\nPRINT USING \".##^^^^\"; 99.95\n"
                 "PRINT USING \".##^^^^\"; CSNG(3.14159)\n"
                 "PRINT USING \".##^^^^\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \".##^^^^\"; CBYTE(-100)\nPRINT USING \".##^^^^\"; TRUE\n"
                 "PRINT USING \".##^^^^\"; 1 / z\nPRINT USING \".##^^^^\"; -1 / z\n"
                 "PRINT USING \".##^^^^\"; 0 / z",
                 ".00E+00\n.15E+01\n%-.25E+01\n.12E+05\n.50E-01\n"
                 "%-.40E-01\n.10E+21\n%-.10E-19\n.10E+03\n"
                 ".31E+01\n.18E+20\n%-.10E+03\n%-.10E+01\n"
                 "%.1$E+01\n%-.1$E+01\n%-.1$E+01\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+#.##^^^^\"; 0\n"
                 "PRINT USING \"+#.##^^^^\"; 1.5\nPRINT USING \"+#.##^^^^\"; -2.5\n"
                 "PRINT USING \"+#.##^^^^\"; 12345\nPRINT USING \"+#.##^^^^\"; 0.05\n"
                 "PRINT USING \"+#.##^^^^\"; -0.04\nPRINT USING \"+#.##^^^^\"; 1e20\n"
                 "PRINT USING \"+#.##^^^^\"; -1e-20\nPRINT USING \"+#.##^^^^\"; 99.95\n"
                 "PRINT USING \"+#.##^^^^\"; CSNG(3.14159)\n"
                 "PRINT USING \"+#.##^^^^\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"+#.##^^^^\"; CBYTE(-100)\n"
                 "PRINT USING \"+#.##^^^^\"; TRUE\nPRINT USING \"+#.##^^^^\"; 1 / z\n"
                 "PRINT USING \"+#.##^^^^\"; -1 / z\nPRINT USING \"+#.##^^^^\"; 0 / z",
                 "+0.00E+00\n+1.50E+00\n-2.50E+00\n+1.23E+04\n"
                 "+5.00E-02\n-4.00E-02\n+1.00E+20\n-1.00E-20\n"
                 "+1.00E+02\n+3.14E+00\n+1.84E+19\n-1.00E+02\n"
                 "-1.00E+00\n%+1.$0E+00\n%-1.$0E+00\n%-1.$0E+00\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##.##^^^^-\"; 0\n"
                 "PRINT USING \"##.##^^^^-\"; 1.5\nPRINT USING \"##.##^^^^-\"; -2.5\n"
                 "PRINT USING \"##.##^^^^-\"; 12345\nPRINT USING \"##.##^^^^-\"; 0.05\n"
                 "PRINT USING \"##.##^^^^-\"; -0.04\nPRINT USING \"##.##^^^^-\"; 1e20\n"
                 "PRINT USING \"##.##^^^^-\"; -1e-20\nPRINT USING \"##.##^^^^-\"; 99.95\n"
                 "PRINT USING \"##.##^^^^-\"; CSNG(3.14159)\n"
                 "PRINT USING \"##.##^^^^-\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"##.##^^^^-\"; CBYTE(-100)\n"
                 "PRINT USING \"##.##^^^^-\"; TRUE\nPRINT USING \"##.##^^^^-\"; 1 / z\n"
                 "PRINT USING \"##.##^^^^-\"; -1 / z\nPRINT USING \"##.##^^^^-\"; 0 / z",
                 " 0.00E+00 \n15.00E-01 \n25.00E-01-\n12.35E+03 \n"
                 "50.00E-03 \n40.00E-03-\n10.00E+19 \n10.00E-21-\n"
                 "99.95E+00 \n31.42E-01 \n18.45E+18 \n10.00E+01-\n"
                 "10.00E-01-\n%1$.00E-01 \n%1$.00E-01-\n%1$.00E-01-\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"x#y\"; 0\n"
                 "PRINT USING \"x#y\"; 1.5\nPRINT USING \"x#y\"; -2.5\n"
                 "PRINT USING \"x#y\"; 12345\nPRINT USING \"x#y\"; 0.05\n"
                 "PRINT USING \"x#y\"; -0.04\nPRINT USING \"x#y\"; 1e20\n"
                 "PRINT USING \"x#y\"; -1e-20\nPRINT USING \"x#y\"; 99.95\n"
                 "PRINT USING \"x#y\"; CSNG(3.14159)\nPRINT USING \"x#y\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"x#y\"; CBYTE(-100)\n"
                 "PRINT USING \"x#y\"; TRUE\nPRINT USING \"x#y\"; 1 / z\n"
                 "PRINT USING \"x#y\"; -1 / z\nPRINT USING \"x#y\"; 0 / z",
                 "x0y\nx2y\nx%-3y\nx%1E+4y\nx0y\nx-y\nx%1E+%20y\n"
                 "x-y\nx%100y\nx3y\nx%2E+%19y\nx%-100y\nx%-1y\n"
                 "x%1y\nx%-1y\nx%-1y\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"a_#b#\"; 0\n"
                 "PRINT USING \"a_#b#\"; 1.5\nPRINT USING \"a_#b#\"; -2.5\n"
                 "PRINT USING \"a_#b#\"; 12345\nPRINT USING \"a_#b#\"; 0.05\n"
                 "PRINT USING \"a_#b#\"; -0.04\nPRINT USING \"a_#b#\"; 1e20\n"
                 "PRINT USING \"a_#b#\"; -1e-20\nPRINT USING \"a_#b#\"; 99.95\n"
                 "PRINT USING \"a_#b#\"; CSNG(3.14159)\nPRINT USING \"a_#b#\"; CULNGINT(1844674407"
                 "3709551615)\nPRINT USING \"a_#b#\"; CBYTE(-100)\n"
                 "PRINT USING \"a_#b#\"; TRUE\nPRINT USING \"a_#b#\"; 1 / z\n"
                 "PRINT USING \"a_#b#\"; -1 / z\nPRINT USING \"a_#b#\"; 0 / z",
                 "a#b0\na#b2\na#b%-3\na#b%1E+4\na#b0\na#b-\n"
                 "a#b%1E+%20\na#b-\na#b%100\na#b3\na#b%2E+%19\n"
                 "a#b%-100\na#b%-1\na#b%1\na#b%-1\na#b%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##_\"; 0\n"
                 "PRINT USING \"##_\"; 1.5\nPRINT USING \"##_\"; -2.5\n"
                 "PRINT USING \"##_\"; 12345\nPRINT USING \"##_\"; 0.05\n"
                 "PRINT USING \"##_\"; -0.04\nPRINT USING \"##_\"; 1e20\n"
                 "PRINT USING \"##_\"; -1e-20\nPRINT USING \"##_\"; 99.95\n"
                 "PRINT USING \"##_\"; CSNG(3.14159)\nPRINT USING \"##_\"; CULNGINT(18446744073709"
                 "551615)\nPRINT USING \"##_\"; CBYTE(-100)\n"
                 "PRINT USING \"##_\"; TRUE\nPRINT USING \"##_\"; 1 / z\n"
                 "PRINT USING \"##_\"; -1 / z\nPRINT USING \"##_\"; 0 / z",
                 " 0_\n 2_\n-3_\n%12345_\n 0_\n-0_\n% 1E+%20_\n"
                 "-0_\n%100_\n 3_\n% 2E+%19_\n%-100_\n-1_\n"
                 "% 1_\n%-1_\n%-1_\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"q\"; 0\n"
                 "PRINT USING \"q\"; 1.5\nPRINT USING \"q\"; -2.5\n"
                 "PRINT USING \"q\"; 12345\nPRINT USING \"q\"; 0.05\n"
                 "PRINT USING \"q\"; -0.04\nPRINT USING \"q\"; 1e20\n"
                 "PRINT USING \"q\"; -1e-20\nPRINT USING \"q\"; 99.95\n"
                 "PRINT USING \"q\"; CSNG(3.14159)\nPRINT USING \"q\"; CULNGINT(184467440737095516"
                 "15)\nPRINT USING \"q\"; CBYTE(-100)\nPRINT USING \"q\"; TRUE\n"
                 "PRINT USING \"q\"; 1 / z\nPRINT USING \"q\"; -1 / z\n"
                 "PRINT USING \"q\"; 0 / z",
                 "q\nq%2\nq%-3\nq%1E+4\nq\nq%-\nq%1E+%20\n"
                 "q%-\nq%100\nq%3\nq%2E+%19\nq%-E+3\nq%-1\n"
                 "q%1\nq%-1\nq%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"\"; 0\n"
                 "PRINT USING \"\"; 1.5\nPRINT USING \"\"; -2.5\n"
                 "PRINT USING \"\"; 12345\nPRINT USING \"\"; 0.05\n"
                 "PRINT USING \"\"; -0.04\nPRINT USING \"\"; 1e20\n"
                 "PRINT USING \"\"; -1e-20\nPRINT USING \"\"; 99.95\n"
                 "PRINT USING \"\"; CSNG(3.14159)\nPRINT USING \"\"; CULNGINT(18446744073709551615"
                 ")\nPRINT USING \"\"; CBYTE(-100)\nPRINT USING \"\"; TRUE\n"
                 "PRINT USING \"\"; 1 / z\nPRINT USING \"\"; -1 / z\n"
                 "PRINT USING \"\"; 0 / z",
                 "\n%2\n%-3\n%1E+4\n\n%-\n%1E+%20\n%-\n%100\n"
                 "%3\n%2E+%19\n%-E+3\n%-1\n%1\n%-1\n%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"###.##^^^^^^\"; 0\n"
                 "PRINT USING \"###.##^^^^^^\"; 1.5\nPRINT USING \"###.##^^^^^^\"; -2.5\n"
                 "PRINT USING \"###.##^^^^^^\"; 12345\nPRINT USING \"###.##^^^^^^\"; 0.05\n"
                 "PRINT USING \"###.##^^^^^^\"; -0.04\nPRINT USING \"###.##^^^^^^\"; 1e20\n"
                 "PRINT USING \"###.##^^^^^^\"; -1e-20\nPRINT USING \"###.##^^^^^^\"; 99.95\n"
                 "PRINT USING \"###.##^^^^^^\"; CSNG(3.14159)\n"
                 "PRINT USING \"###.##^^^^^^\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"###.##^^^^^^\"; CBYTE(-100)\n"
                 "PRINT USING \"###.##^^^^^^\"; TRUE\nPRINT USING \"###.##^^^^^^\"; 1 / z\n"
                 "PRINT USING \"###.##^^^^^^\"; -1 / z\nPRINT USING \"###.##^^^^^^\"; 0 / z",
                 "  0.00E+000^\n 15.00E-001^\n-25.00E-001^\n"
                 " 12.35E+003^\n 50.00E-003^\n-40.00E-003^\n"
                 " 10.00E+019^\n-10.00E-021^\n 99.95E+000^\n"
                 " 31.42E-001^\n 18.45E+018^\n-10.00E+001^\n"
                 "-10.00E-001^\n% 1$.00E-001^\n%-1$.00E-001^\n"
                 "%-1$.00E-001^\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+.##\"; 0\n"
                 "PRINT USING \"+.##\"; 1.5\nPRINT USING \"+.##\"; -2.5\n"
                 "PRINT USING \"+.##\"; 12345\nPRINT USING \"+.##\"; 0.05\n"
                 "PRINT USING \"+.##\"; -0.04\nPRINT USING \"+.##\"; 1e20\n"
                 "PRINT USING \"+.##\"; -1e-20\nPRINT USING \"+.##\"; 99.95\n"
                 "PRINT USING \"+.##\"; CSNG(3.14159)\nPRINT USING \"+.##\"; CULNGINT(184467440737"
                 "09551615)\nPRINT USING \"+.##\"; CBYTE(-100)\n"
                 "PRINT USING \"+.##\"; TRUE\nPRINT USING \"+.##\"; 1 / z\n"
                 "PRINT USING \"+.##\"; -1 / z\nPRINT USING \"+.##\"; 0 / z",
                 "+.00\n%+1.50\n%-2.50\n%+.12E+5\n+.05\n-.04\n"
                 "%+.10E+%21\n-.00\n%+99.95\n%+3.14\n%+.18E+%20\n"
                 "%-100.00\n%-1.00\n%+1.$0\n%-1.$0\n%-1.$0\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+.#^^^^\"; 0\n"
                 "PRINT USING \"+.#^^^^\"; 1.5\nPRINT USING \"+.#^^^^\"; -2.5\n"
                 "PRINT USING \"+.#^^^^\"; 12345\nPRINT USING \"+.#^^^^\"; 0.05\n"
                 "PRINT USING \"+.#^^^^\"; -0.04\nPRINT USING \"+.#^^^^\"; 1e20\n"
                 "PRINT USING \"+.#^^^^\"; -1e-20\nPRINT USING \"+.#^^^^\"; 99.95\n"
                 "PRINT USING \"+.#^^^^\"; CSNG(3.14159)\n"
                 "PRINT USING \"+.#^^^^\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"+.#^^^^\"; CBYTE(-100)\nPRINT USING \"+.#^^^^\"; TRUE\n"
                 "PRINT USING \"+.#^^^^\"; 1 / z\nPRINT USING \"+.#^^^^\"; -1 / z\n"
                 "PRINT USING \"+.#^^^^\"; 0 / z",
                 "+.0E+00\n+.2E+01\n-.3E+01\n+.1E+05\n+.5E-01\n"
                 "-.4E-01\n+.1E+21\n-.1E-19\n+.1E+03\n+.3E+01\n"
                 "+.2E+20\n-.1E+03\n-.1E+01\n%+.1E+01\n%-.1E+01\n"
                 "%-.1E+01\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"**\"; 0\n"
                 "PRINT USING \"**\"; 1.5\nPRINT USING \"**\"; -2.5\n"
                 "PRINT USING \"**\"; 12345\nPRINT USING \"**\"; 0.05\n"
                 "PRINT USING \"**\"; -0.04\nPRINT USING \"**\"; 1e20\n"
                 "PRINT USING \"**\"; -1e-20\nPRINT USING \"**\"; 99.95\n"
                 "PRINT USING \"**\"; CSNG(3.14159)\nPRINT USING \"**\"; CULNGINT(1844674407370955"
                 "1615)\nPRINT USING \"**\"; CBYTE(-100)\n"
                 "PRINT USING \"**\"; TRUE\nPRINT USING \"**\"; 1 / z\n"
                 "PRINT USING \"**\"; -1 / z\nPRINT USING \"**\"; 0 / z",
                 "*0\n*2\n-3\n%12345\n*0\n-0\n%*1E+%20\n-0\n"
                 "%100\n*3\n%*2E+%19\n%-100\n-1\n%*1\n%-1\n"
                 "%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"$$\"; 0\n"
                 "PRINT USING \"$$\"; 1.5\nPRINT USING \"$$\"; -2.5\n"
                 "PRINT USING \"$$\"; 12345\nPRINT USING \"$$\"; 0.05\n"
                 "PRINT USING \"$$\"; -0.04\nPRINT USING \"$$\"; 1e20\n"
                 "PRINT USING \"$$\"; -1e-20\nPRINT USING \"$$\"; 99.95\n"
                 "PRINT USING \"$$\"; CSNG(3.14159)\nPRINT USING \"$$\"; CULNGINT(1844674407370955"
                 "1615)\nPRINT USING \"$$\"; CBYTE(-100)\n"
                 "PRINT USING \"$$\"; TRUE\nPRINT USING \"$$\"; 1 / z\n"
                 "PRINT USING \"$$\"; -1 / z\nPRINT USING \"$$\"; 0 / z",
                 "$0\n$2\n%-$3\n%$1E+4\n$0\n-$\n%$1E+%20\n"
                 "-$\n%$100\n$3\n%$2E+%19\n%-$100\n%-$1\n%$1\n"
                 "%-$1\n%-$1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"+\"; 0\n"
                 "PRINT USING \"+\"; 1.5\nPRINT USING \"+\"; -2.5\n"
                 "PRINT USING \"+\"; 12345\nPRINT USING \"+\"; 0.05\n"
                 "PRINT USING \"+\"; -0.04\nPRINT USING \"+\"; 1e20\n"
                 "PRINT USING \"+\"; -1e-20\nPRINT USING \"+\"; 99.95\n"
                 "PRINT USING \"+\"; CSNG(3.14159)\nPRINT USING \"+\"; CULNGINT(184467440737095516"
                 "15)\nPRINT USING \"+\"; CBYTE(-100)\nPRINT USING \"+\"; TRUE\n"
                 "PRINT USING \"+\"; 1 / z\nPRINT USING \"+\"; -1 / z\n"
                 "PRINT USING \"+\"; 0 / z",
                 "+\n+%2\n+%-3\n+%1E+4\n+\n+%-\n+%1E+%20\n"
                 "+%-\n+%100\n+%3\n+%2E+%19\n+%-E+3\n+%-1\n"
                 "+%1\n+%-1\n+%-1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"#.#^^^^+\"; 0\n"
                 "PRINT USING \"#.#^^^^+\"; 1.5\nPRINT USING \"#.#^^^^+\"; -2.5\n"
                 "PRINT USING \"#.#^^^^+\"; 12345\nPRINT USING \"#.#^^^^+\"; 0.05\n"
                 "PRINT USING \"#.#^^^^+\"; -0.04\nPRINT USING \"#.#^^^^+\"; 1e20\n"
                 "PRINT USING \"#.#^^^^+\"; -1e-20\nPRINT USING \"#.#^^^^+\"; 99.95\n"
                 "PRINT USING \"#.#^^^^+\"; CSNG(3.14159)\n"
                 "PRINT USING \"#.#^^^^+\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"#.#^^^^+\"; CBYTE(-100)\nPRINT USING \"#.#^^^^+\"; TRUE\n"
                 "PRINT USING \"#.#^^^^+\"; 1 / z\nPRINT USING \"#.#^^^^+\"; -1 / z\n"
                 "PRINT USING \"#.#^^^^+\"; 0 / z",
                 "0.0E+00+\n1.5E+00+\n2.5E+00-\n1.2E+04+\n"
                 "5.0E-02+\n4.0E-02-\n1.0E+20+\n1.0E-20-\n"
                 "1.0E+02+\n3.1E+00+\n1.8E+19+\n1.0E+02-\n"
                 "1.0E+00-\n%1.$E+00+\n%1.$E+00-\n%1.$E+00-\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \"##########################\"; 0\n"
                 "PRINT USING \"##########################\"; 1.5\n"
                 "PRINT USING \"##########################\"; -2.5\n"
                 "PRINT USING \"##########################\"; 12345\n"
                 "PRINT USING \"##########################\"; 0.05\n"
                 "PRINT USING \"##########################\"; -0.04\n"
                 "PRINT USING \"##########################\"; 1e20\n"
                 "PRINT USING \"##########################\"; -1e-20\n"
                 "PRINT USING \"##########################\"; 99.95\n"
                 "PRINT USING \"##########################\"; CSNG(3.14159)\n"
                 "PRINT USING \"##########################\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \"##########################\"; CBYTE(-100)\n"
                 "PRINT USING \"##########################\"; TRUE\n"
                 "PRINT USING \"##########################\"; 1 / z\n"
                 "PRINT USING \"##########################\"; -1 / z\n"
                 "PRINT USING \"##########################\"; 0 / z",
                 "                         0\n                         2\n"
                 "                        -3\n                     12345\n"
                 "                         0\n                        -0\n"
                 "     100000000000000000000\n                        -0\n"
                 "                       100\n                         3\n"
                 "      18446744073709551615\n                      -100\n"
                 "                        -1\n%                         1\n"
                 "%                        -1\n%                        -1\n"));
    CHECK(prints("DIM z AS DOUBLE = 0\nPRINT USING \".####################\"; 0\n"
                 "PRINT USING \".####################\"; 1.5\n"
                 "PRINT USING \".####################\"; -2.5\n"
                 "PRINT USING \".####################\"; 12345\n"
                 "PRINT USING \".####################\"; 0.05\n"
                 "PRINT USING \".####################\"; -0.04\n"
                 "PRINT USING \".####################\"; 1e20\n"
                 "PRINT USING \".####################\"; -1e-20\n"
                 "PRINT USING \".####################\"; 99.95\n"
                 "PRINT USING \".####################\"; CSNG(3.14159)\n"
                 "PRINT USING \".####################\"; CULNGINT(18446744073709551615)\n"
                 "PRINT USING \".####################\"; CBYTE(-100)\n"
                 "PRINT USING \".####################\"; TRUE\n"
                 "PRINT USING \".####################\"; 1 / z\n"
                 "PRINT USING \".####################\"; -1 / z\n"
                 "PRINT USING \".####################\"; 0 / z",
                 ".00000000000000000000\n%1.50000000000000000000\n"
                 "%-2.50000000000000000000\n%.12345000000000000000E+5\n"
                 ".05000000000000000000\n%-.04000000000000000000\n"
                 "%.10000000000000000000E+%21\n%-.00000000000000000001\n"
                 "%99.95000000000000000000\n%3.14159011840820300000\n"
                 "%.18446744073709551615E+%20\n%-.10000000000000000000E+3\n"
                 "%-1.00000000000000000000\n%1.#INF0000000000000000\n"
                 "%-1.#INF0000000000000000\n%-1.#IND0000000000000000\n"));
    CHECK(prints("PRINT USING \"&\"; \"hello\"\nPRINT USING \"&\"; \"\"\n"
                 "PRINT USING \"&\"; \"a\"",
                 "hello\n\na\n"));
    CHECK(prints("PRINT USING \"!\"; \"hello\"\nPRINT USING \"!\"; \"\"\n"
                 "PRINT USING \"!\"; \"a\"",
                 "h\n \na\n"));
    CHECK(prints("PRINT USING \"\\  \\\"; \"hello\"\nPRINT USING \"\\  \\\"; \"\"\n"
                 "PRINT USING \"\\  \\\"; \"a\"",
                 "hell\n    \na   \n"));
    CHECK(prints("PRINT USING \"\\\\\"; \"hello\"\nPRINT USING \"\\\\\"; \"\"\n"
                 "PRINT USING \"\\\\\"; \"a\"",
                 "he\n  \na \n"));
    CHECK(prints("PRINT USING \"x&y\"; \"hello\"\nPRINT USING \"x&y\"; \"\"\n"
                 "PRINT USING \"x&y\"; \"a\"",
                 "xhelloy\nxy\nxay\n"));
    CHECK(prints("PRINT USING \"_!!\"; \"hello\"\nPRINT USING \"_!!\"; \"\"\n"
                 "PRINT USING \"_!!\"; \"a\"",
                 "!h\n! \n!a\n"));
}

/**
 * PRINT # to a file: TAB, SPC, commas, WIDTH #n and USING, as fbc writes them.
 */
static void test_print_files(void) {
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"a\"; TAB(5); \"b\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a   b]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"abcdef\"; TAB(3); \"b\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[abcdef]\n[  b]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"a\"; SPC(3); \"b\"; SPC(-2); \"c\";"
                 " SPC(0); \"d\"\nCLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\n"
                 "DIM l AS STRING\nWHILE NOT EOF(1)\n  LINE INPUT #1, l\n"
                 "  PRINT \"[\"; l; \"]\"\nWEND\nCLOSE #1",
                 "[a   bcd]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"a\", \"b\",, \"c\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a             b                           c]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, TAB(0); \"x\"; TAB(-4); \"y\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[]\n[x]\n[y]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nWIDTH #1, 10: PRINT #1, \"a\", \"b\", \"c\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a]\n[b]\n[c]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nWIDTH #1, 10: PRINT #1, \"abcdefghijkl\"; TAB(5"
                 "); \"x\"\nCLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\n"
                 "DIM l AS STRING\nWHILE NOT EOF(1)\n  LINE INPUT #1, l\n"
                 "  PRINT \"[\"; l; \"]\"\nWEND\nCLOSE #1",
                 "[abcdefghijkl  x]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nWIDTH #1, 10: PRINT #1, \"abcdefghijkl\", \"x\""
                 "\nCLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\n"
                 "DIM l AS STRING\nWHILE NOT EOF(1)\n  LINE INPUT #1, l\n"
                 "  PRINT \"[\"; l; \"]\"\nWEND\nCLOSE #1",
                 "[abcdefghijkl]\n[x]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nWIDTH #1, 20: PRINT #1, \"a\"; TAB(30); \"x\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a                            x]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nWIDTH #1, 0: PRINT #1, \"a\", \"b\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a             b]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, STRING(100, \"x\"), \"y\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
                 "xxxxxxxxxxxxxxxxxxxxx            y]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, USING \"##.#|\"; 1.25; 2.5\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[ 1.3| 2.5|]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"a\";: PRINT #1, TAB(4); \"b\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a  b]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"a\",: PRINT #1, \"b\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[a             b]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, 5; -3; 2.5\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[ 5-3 2.5]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, ,\"x\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[              x]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, SPC(3); USING \"#\"; 4; 5\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[   45]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, USING \"#\"; 4;: PRINT #1, \"z\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[4z]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"ab\"; TAB(2); \"c\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[ab]\n[ c]\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nPRINT #1, \"ab\"; TAB(3); \"c\"\n"
                 "CLOSE\nOPEN \"t.txt\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "WHILE NOT EOF(1)\n  LINE INPUT #1, l\n  PRINT \"[\"; l; \"]\"\n"
                 "WEND\nCLOSE #1",
                 "[abc]\n"));
}

/**
 * Optional parameters: the value passed for an argument left out, with fbc's output.
 */
static void test_optional(void) {
    CHECK(prints("SUB p (a AS INTEGER, b AS INTEGER = 5)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p 1\n"
                 "p 1, 2\n"
                 "p(3)",
                 " 1 5\n"
                 " 1 2\n"
                 " 3 5\n"));
    CHECK(prints("SUB p (a AS INTEGER = 1, b AS INTEGER = 2, c AS INTEGER = 3)\n"
                 "  PRINT a; b; c\n"
                 "END SUB\n"
                 "p\n"
                 "p , 9\n"
                 "p ,, 7\n"
                 "p 4,\n"
                 "p(, , )\n"
                 "p()",
                 " 1 2 3\n"
                 " 1 9 3\n"
                 " 1 2 7\n"
                 " 4 2 3\n"
                 " 1 2 3\n"
                 " 1 2 3\n"));
    CHECK(prints("FUNCTION f (a AS INTEGER = 10) AS INTEGER\n"
                 "  RETURN a * 2\n"
                 "END FUNCTION\n"
                 "PRINT f(); f(1); f",
                 " 20 2 20\n"));
    CHECK(prints("SUB p (s AS STRING = \"hi\")\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "p\n"
                 "p \"yo\"",
                 "hi\n"
                 "yo\n"));
    CHECK(prints("DIM SHARED n AS INTEGER\n"
                 "FUNCTION g () AS INTEGER\n"
                 "  n += 1\n"
                 "  RETURN n\n"
                 "END FUNCTION\n"
                 "SUB p (a AS INTEGER = g())\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p\n"
                 "p\n"
                 "p 100\n"
                 "p\n"
                 "PRINT n",
                 " 1\n"
                 " 2\n"
                 " 100\n"
                 " 3\n"
                 " 3\n"));
    CHECK(prints("DIM SHARED k AS INTEGER = 3\n"
                 "SUB p (a AS INTEGER = k * 2)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p\n"
                 "k = 10\n"
                 "p",
                 " 6\n"
                 " 20\n"));
    CHECK(prints("SUB p (a AS INTEGER = 1, b AS INTEGER)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p , 2",
                 " 1 2\n"));
    CHECK(prints("SUB p (BYREF a AS INTEGER = 4)\n"
                 "  a += 1\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p\n"
                 "DIM x AS INTEGER = 1\n"
                 "p x\n"
                 "PRINT x",
                 " 5\n"
                 " 2\n"
                 " 2\n"));
    CHECK(prints("DECLARE SUB p (a AS INTEGER = 7)\n"
                 "p\n"
                 "SUB p (a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB",
                 " 7\n"));
    CHECK(prints("DECLARE SUB p (a AS INTEGER = 7)\n"
                 "p\n"
                 "SUB p (a AS INTEGER = 8)\n"
                 "  PRINT a\n"
                 "END SUB",
                 " 7\n"));
    CHECK(prints("SUB p (a AS DOUBLE = 1 / 3, b AS INTEGER = 2.7)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p",
                 " 0.3333333333333333 3\n"));
    CHECK(prints("TYPE V\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p (v AS V = (1, 2))\n"
                 "  PRINT v.x; v.y\n"
                 "END SUB\n"
                 "p",
                 " 1 2\n"));
    CHECK(prints("TYPE V\n"
                 "  x AS INTEGER\n"
                 "  y AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p (v AS V = TYPE<V>(3, 4))\n"
                 "  PRINT v.x; v.y\n"
                 "END SUB\n"
                 "p",
                 " 3 4\n"));
    CHECK(prints("SUB p OVERLOAD (a AS INTEGER, b AS INTEGER = 1)\n"
                 "  PRINT \"two\"; a; b\n"
                 "END SUB\n"
                 "SUB p (a AS STRING)\n"
                 "  PRINT \"str \"; a\n"
                 "END SUB\n"
                 "p 1\n"
                 "p \"x\"\n"
                 "p 1, 2",
                 "two 1 1\n"
                 "str x\n"
                 "two 1 2\n"));
    CHECK(prints("CONST K = 5\n"
                 "SUB p (a AS INTEGER = K)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(prints("FUNCTION f (a AS INTEGER, b AS INTEGER = 4) AS INTEGER\n"
                 "  RETURN a + b\n"
                 "END FUNCTION\n"
                 "PRINT f(1, )",
                 " 5\n"));
    CHECK(prints("SUB p (s AS STRING = STRING(3, \"a\") + \"b\")\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "p",
                 "aaab\n"));
    CHECK(prints("SUB p (a() AS INTEGER = ANY)\n"
                 "  PRINT \"ok\"\n"
                 "END SUB\n"
                 "DIM a(3) AS INTEGER\n"
                 "p a()",
                 "ok\n"));
    CHECK(prints("SUB p (BYVAL s AS STRING = \"q\")\n"
                 "  s += \"!\"\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "p",
                 "q!\n"));
    CHECK(prints("SUB p (b AS BOOLEAN = TRUE)\n"
                 "  PRINT b\n"
                 "END SUB\n"
                 "p",
                 "true\n"));
}

/**
 * Optional parameters of member procedures and constructors, overloads, and DECLAREs.
 */
static void test_optional_more(void) {
    CHECK(prints("FUNCTION f (a AS INTEGER = 1, b AS INTEGER = 2, c AS INTEGER = 3) AS INTEGER\n"
                 "  RETURN a * 100 + b * 10 + c\n"
                 "END FUNCTION\n"
                 "PRINT f(, , 9); f(5); f(, 7)",
                 " 129 523 173\n"));
    CHECK(prints("CONST S = \"abc\"\n"
                 "SUB p (x AS STRING = S)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 "abc\n"));
    CHECK(prints("DIM SHARED g AS INTEGER = 1\n"
                 "SUB p (BYREF a AS INTEGER = g)\n"
                 "  a = 50\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT g",
                 " 50\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE SUB show (a AS INTEGER = 3)\n"
                 "END TYPE\n"
                 "SUB T.show (a AS INTEGER)\n"
                 "  PRINT n + a\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.n = 1\n"
                 "r.show\n"
                 "r.show 5\n"
                 "r.show()",
                 " 4\n"
                 " 6\n"
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR (a AS INTEGER = 9)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T (a AS INTEGER)\n"
                 "  n = a\n"
                 "END CONSTRUCTOR\n"
                 "DIM r AS T\n"
                 "PRINT r.n\n"
                 "DIM u AS T = 2\n"
                 "PRINT u.n\n"
                 "DIM w AS T = T()\n"
                 "PRINT w.n",
                 " 9\n"
                 " 2\n"
                 " 9\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE OPERATOR LET (a AS INTEGER = 1)\n"
                 "END TYPE\n"
                 "OPERATOR T.LET (a AS INTEGER)\n"
                 "  n = a\n"
                 "END OPERATOR\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SUB p OVERLOAD (a AS INTEGER, b AS STRING = \"z\")\n"
                 "  PRINT \"is\"; a; b\n"
                 "END SUB\n"
                 "SUB p (a AS DOUBLE)\n"
                 "  PRINT \"d\"; a\n"
                 "END SUB\n"
                 "p 1\n"
                 "p 1.5",
                 "is 1z\n"
                 "d 1.5\n"));
    CHECK(prints("SUB p OVERLOAD (a AS INTEGER = 1, b AS INTEGER = 2)\n"
                 "  PRINT \"ii\"; a; b\n"
                 "END SUB\n"
                 "SUB p (a AS STRING, b AS STRING = \"q\")\n"
                 "  PRINT \"ss\"; a; b\n"
                 "END SUB\n"
                 "p , 5\n"
                 "p \"a\", ",
                 "ii 1 5\n"
                 "ssaq\n"));
    CHECK(prints("SUB p (a AS INTEGER = 1, b AS INTEGER = 2)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p ,",
                 " 1 2\n"));
    CHECK(prints("SUB p (a AS INTEGER = 1, b AS INTEGER = 2)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p (, 5)",
                 " 1 5\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE SUB show (a AS INTEGER = 3)\n"
                 "END TYPE\n"
                 "SUB T.show (a AS INTEGER = 4)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.show",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE STATIC SUB s (a AS INTEGER = 6)\n"
                 "END TYPE\n"
                 "SUB T.s (a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "T.s\n"
                 "T.s 1",
                 " 6\n"
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  STATIC k AS INTEGER\n"
                 "  DECLARE SUB show (a AS INTEGER = k)\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 8\n"
                 "SUB T.show (a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.show",
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE SUB show (a AS INTEGER = 3, b AS INTEGER = 4)\n"
                 "END TYPE\n"
                 "SUB T.show (a AS INTEGER, b AS INTEGER)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.show , 9\n"
                 "r.show(7, )",
                 " 3 9\n"
                 " 7 4\n"));
    CHECK(prints("TYPE T\n"
                 "  PRIVATE:\n"
                 "  STATIC k AS INTEGER\n"
                 "  PUBLIC:\n"
                 "  n AS INTEGER\n"
                 "  DECLARE SUB show (a AS INTEGER = T.k)\n"
                 "END TYPE\n"
                 "DIM T.k AS INTEGER = 2\n"
                 "SUB T.show (a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "DIM r AS T\n"
                 "r.show",
                 " 2\n"));
    CHECK(prints("SUB p (a AS INTEGER, b AS STRING = \"x\" + \"y\")\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p 1",
                 " 1xy\n"));
    CHECK(prints("LOCATE , 5\n"
                 "PRINT \"x\"",
                 "x\n"));
    CHECK(prints("SUB p (BYREF a AS STRING = \"a\" + \"b\")\n"
                 "  a += \"!\"\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 "ab!\n"
                 "ab!\n"));
    CHECK(prints("CONST K = 2\n"
                 "SUB p (a AS INTEGER = K * K + 1)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(prints("DIM SHARED arr(3) AS INTEGER\n"
                 "arr(2) = 7\n"
                 "SUB p (a AS INTEGER = arr(2))\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p",
                 " 7\n"));
}

/**
 * STRING * n and ZSTRING * n, with fbc's results.
 */
static void test_fixed_strings(void) {
    CHECK(prints("DIM s AS STRING * 5\n"
                 "s = \"abcdefgh\"\n"
                 "PRINT \"[\" & s & \"]\"; LEN(s)\n"
                 "s = \"ab\"\n"
                 "PRINT \"[\" & s & \"]\"; LEN(s); LEN(s & \"\")",
                 "[abcde] 5\n"
                 "[ab] 5 2\n"));
    CHECK(prints("DIM s AS STRING * 5 = \"ab\"\n"
                 "PRINT s = \"ab\"; s = \"ab   \"\n"
                 "PRINT s < \"abd\"; s > \"a\"",
                 "-1 0\n"
                 "-1-1\n"));
    CHECK(prints("DIM s AS STRING * 4\n"
                 "PRINT \"[\" & s & \"]\"; LEN(s); ASC(s); ASC(s, 4)",
                 "[] 400\n"));
    CHECK(prints("DIM z AS ZSTRING * 5\n"
                 "z = \"abcdefgh\"\n"
                 "PRINT \"[\" & z & \"]\"; LEN(z)\n"
                 "z = \"ab\"\n"
                 "PRINT \"[\" & z & \"]\"; LEN(z)\n"
                 "DIM y AS ZSTRING * 1\n"
                 "y = \"abc\"\n"
                 "PRINT \"[\" & y & \"]\"; LEN(y)",
                 "[abcd] 4\n"
                 "[ab] 2\n"
                 "[] 0\n"));
    CHECK(prints("DIM s AS STRING * 5\n"
                 "s = \"ab\"\n"
                 "PRINT LEN(LEFT(s, 4)); LEN(RIGHT(s, 4)); LEN(MID(s, 2)); LEN(MID(s, 2, 2))\n"
                 "PRINT LEN(UCASE(s)); LEN(LCASE(s)); LEN(TRIM(s)); LEN(LTRIM(s)); LEN(RTRIM(s))\n"
                 "PRINT INSTR(s, CHR(0)); INSTR(2, s, CHR(0)); INSTR(s, \"b\")\n"
                 "PRINT ASC(s, 3); ASC(s, 6); LEN(STR(s)); VAL(s)",
                 " 4 4 4 2\n"
                 " 5 5 2 5 2\n"
                 " 3 3 2\n"
                 "00 5 0\n"));
    CHECK(prints("DIM s AS STRING * 5\n"
                 "s = \"ab\"\n"
                 "PRINT LEN(s & \"\"); LEN(s + \"\"); LEN(STRING(2, s))\n"
                 "DIM v AS STRING = s\n"
                 "PRINT LEN(v)\n"
                 "v = s\n"
                 "PRINT LEN(v)\n"
                 "VAR w = s\n"
                 "w = w & \"!\"\n"
                 "PRINT w; LEN(w)",
                 " 2 2 2\n"
                 " 2\n"
                 " 2\n"
                 "ab! 3\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"ab\"\n"
                 "DIM c AS INTEGER = 1\n"
                 "PRINT LEN(IIF(c, s, \"x\")); LEN(IIF(c - 1, \"x\", s)); LEN(IIF(c, \"x\", s))\n"
                 "DIM z AS ZSTRING * 4 = \"ab\"\n"
                 "PRINT LEN(IIF(c, z, \"x\"))",
                 " 2 2 1\n"
                 " 2\n"));
    CHECK(prints("DIM z AS ZSTRING * 4 = \"cd\"\n"
                 "PRINT STR(z); LEN(STR(z)); LEN(UCASE(z)); LEN(LEFT(z, 4)); INSTR(z, CHR(0))",
                 "cd 2 2 2 0\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "DIM v AS STRING = \"ab\" & CHR(n) & \"cd\"\n"
                 "DIM s AS STRING * 6\n"
                 "s = v\n"
                 "PRINT LEN(s & \"\"); ASC(s, 3); ASC(s, 4); LEN(MID(s, 1))\n"
                 "DIM z AS ZSTRING * 6\n"
                 "z = v\n"
                 "PRINT LEN(z & \"\"); ASC(z, 4)",
                 " 2099 6\n"
                 " 20\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "DIM v AS STRING = \"ab\" & CHR(n) & CHR(n) & \" \"\n"
                 "PRINT LEN(RTRIM(v)); LEN(TRIM(v)); LEN(LTRIM(CHR(n) & \"a\"))",
                 " 2 2 2\n"));
    CHECK(prints("DIM s AS STRING * 5 = \"hello world\"\n"
                 "DIM z AS ZSTRING * 5 = \"hello world\"\n"
                 "PRINT \"[\" & s & \"][\" & z & \"]\"\n"
                 "DIM AS STRING * 3 a = \"abcd\", b = \"x\"\n"
                 "PRINT a; \"|\" & b & \"|\"; LEN(b)",
                 "[hello][hell]\n"
                 "abc|x| 3\n"));
    CHECK(prints("TYPE Rec\n"
                 "  label AS STRING * 4\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS Rec\n"
                 "r.label = \"abcdef\"\n"
                 "r.n = 3\n"
                 "DIM u AS Rec = r\n"
                 "PRINT \"[\" & u.label & \"]\"; LEN(u.label); u.n",
                 "[abcd] 4 3\n"));
    CHECK(prints("TYPE Rec\n"
                 "  s AS STRING * 3 = \"abcdef\"\n"
                 "  z AS ZSTRING * 3 = \"abcdef\"\n"
                 "END TYPE\n"
                 "DIM r AS Rec\n"
                 "PRINT r.s; \"|\"; r.z\n"
                 "TYPE Pair\n"
                 "  s AS STRING * 3\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM p AS Pair = (\"abcdef\", 4)\n"
                 "PRINT p.s; p.n",
                 "abc|ab\n"
                 "abc 4\n"));
    CHECK(prints("DIM a(2) AS STRING * 3\n"
                 "a(1) = \"hello\"\n"
                 "a(2) = \"x\"\n"
                 "PRINT \"[\" & a(0) & \"][\" & a(1) & \"][\" & a(2) & \"]\"\n"
                 "DIM b(1) AS STRING * 3 = {\"a\", \"bcdef\"}\n"
                 "PRINT \"[\" & b(0) & \"]\"; b(1); LEN(b(0))",
                 "[][hel][x]\n"
                 "[a]bcd 3\n"));
    CHECK(prints("DIM a() AS STRING * 2\n"
                 "REDIM a(3) AS STRING * 3\n"
                 "a(1) = \"abcdef\"\n"
                 "PRINT a(1); LEN(a(1))\n"
                 "REDIM PRESERVE a(5)\n"
                 "PRINT a(1); UBOUND(a)",
                 "ab 2\n"
                 "ab 5\n"));
    CHECK(prints("DIM a(1) AS STRING * 3\n"
                 "a(1) = \"ab\"\n"
                 "ERASE a\n"
                 "PRINT \"[\" & a(1) & \"]\"; LEN(a(1))",
                 "[] 3\n"));
    CHECK(prints("SUB p (s AS STRING)\n"
                 "  PRINT \"[\" & s & \"]\"; LEN(s)\n"
                 "  s = \"changed!\"\n"
                 "END SUB\n"
                 "DIM f AS STRING * 4\n"
                 "f = \"ab\"\n"
                 "p f\n"
                 "PRINT \"[\" & f & \"]\"\n"
                 "TYPE Rec\n"
                 "  g AS STRING * 3\n"
                 "END TYPE\n"
                 "DIM r AS Rec\n"
                 "p r.g\n"
                 "PRINT r.g\n"
                 "DIM a(1) AS STRING * 2\n"
                 "p a(1)\n"
                 "PRINT a(1)",
                 "[ab] 2\n"
                 "[chan]\n"
                 "[] 0\n"
                 "cha\n"
                 "[] 0\n"
                 "ch\n"));
    CHECK(prints("SUB p (BYVAL s AS STRING)\n"
                 "  PRINT \"[\" & s & \"]\"; LEN(s)\n"
                 "  s = \"x\"\n"
                 "END SUB\n"
                 "DIM f AS STRING * 4\n"
                 "f = \"abcdef\"\n"
                 "p f\n"
                 "PRINT f",
                 "[abcd] 4\n"
                 "abcd\n"));
    CHECK(prints("SUB p (s AS STRING)\n"
                 "  s = \"changed\"\n"
                 "END SUB\n"
                 "DIM z AS ZSTRING * 9 = \"ab\"\n"
                 "p z\n"
                 "PRINT z",
                 "ab\n"));
    CHECK(prints("TYPE Rec\n"
                 "  n AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR (BYREF x AS STRING)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR Rec (BYREF x AS STRING)\n"
                 "  x = \"changed\"\n"
                 "END CONSTRUCTOR\n"
                 "DIM f AS STRING * 4 = \"ab\"\n"
                 "DIM r AS Rec = Rec(f)\n"
                 "PRINT f",
                 "chan\n"));
    CHECK(prints("DIM s AS STRING * 3 = \"abc\"\n"
                 "DIM v AS STRING = \"longer\"\n"
                 "SWAP s, v\n"
                 "PRINT \"[\" & s & \"][\" & v & \"]\"\n"
                 "DIM a AS STRING * 5 = \"hello\"\n"
                 "DIM b AS STRING * 2 = \"xy\"\n"
                 "SWAP a, b\n"
                 "PRINT \"[\" & a & \"]\"; b; \"|\"; LEN(a & \"\"); LEN(b & \"\")\n"
                 "DIM z AS ZSTRING * 3\n"
                 "SWAP z, v\n"
                 "PRINT z; \"|\"; v; \"|\"",
                 "[lon][abc]\n"
                 "[xy]he| 2 2\n"
                 "ab||\n"));
    CHECK(prints("DIM s AS STRING * 3\n"
                 "READ s\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "DATA \"abcdef\"",
                 "[abc]\n"));
    CHECK(prints("CONST n = 3\n"
                 "DIM s AS STRING * n\n"
                 "s = \"abcdef\"\n"
                 "PRINT s; LEN(s)\n"
                 "DIM t AS STRING * 3 * 2\n"
                 "t = \"abcdefghij\"\n"
                 "PRINT t; LEN(t)\n"
                 "DIM u AS STRING * 2.7\n"
                 "u = \"abcdef\"\n"
                 "PRINT u; LEN(u)\n"
                 "DIM w AS STRING * (1 + 1) = \"xyz\"\n"
                 "PRINT w",
                 "abc 3\n"
                 "abcdef 6\n"
                 "abc 3\n"
                 "xy\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"ab\"\n"
                 "s += \"cdef\"\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "s &= \"x\"\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "SUB q\n"
                 "  STATIC t AS STRING * 3\n"
                 "  t = t & \"a\"\n"
                 "  PRINT \"[\" & t & \"]\"; LEN(t & \"\")\n"
                 "END SUB\n"
                 "q\n"
                 "q\n"
                 "q\n"
                 "q",
                 "[abcd]\n"
                 "[abcd]\n"
                 "[a] 1\n"
                 "[aa] 2\n"
                 "[aaa] 3\n"
                 "[aaa] 3\n"));
    CHECK(prints("DIM SHARED s AS STRING * 3\n"
                 "SUB p\n"
                 "  s = \"xyzw\"\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT s",
                 "xyz\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"ab\"\n"
                 "SELECT CASE s\n"
                 "CASE \"ab\": PRINT \"yes\"\n"
                 "CASE ELSE: PRINT \"no\"\n"
                 "END SELECT\n"
                 "SUB p OVERLOAD (t AS STRING)\n"
                 "  PRINT \"string\"\n"
                 "END SUB\n"
                 "SUB p (n AS INTEGER)\n"
                 "  PRINT \"int\"\n"
                 "END SUB\n"
                 "p s\n"
                 "DIM z AS ZSTRING * 3\n"
                 "p z",
                 "yes\n"
                 "string\n"
                 "string\n"));
    CHECK(prints("DIM s AS STRING * 6 = \"12\"\n"
                 "PRINT VAL(s) + 1; CINT(s) + 1; VALINT(s)\n"
                 "DIM n AS STRING * 3 = \"3\"\n"
                 "FOR i AS INTEGER = 1 TO VAL(n)\n"
                 "  PRINT i;\n"
                 "NEXT\n"
                 "PRINT",
                 " 13 13 12\n"
                 " 1 2 3\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"ab\"\n"
                 "PRINT USING \"!|\\  \\|&|\"; s; s; s",
                 "a|ab  |ab|\n"));
    CHECK(prints("TYPE Fixed AS STRING * 3\n"
                 "DIM s AS Fixed\n"
                 "s = \"abcdef\"\n"
                 "PRINT s; LEN(s)\n"
                 "TYPE Z3 AS ZSTRING * 3\n"
                 "TYPE Z3B AS Z3\n"
                 "DIM z AS Z3B\n"
                 "z = \"abc\"\n"
                 "PRINT z; LEN(z)",
                 "abc 3\n"
                 "ab 2\n"));
    CHECK(prints("PRINT CAST(ZSTRING * 3, \"abcdef\"); \"|\"\n"
                 "CONST c = \"hello\"\n"
                 "PRINT CAST(ZSTRING * 2, c); \"|\"\n"
                 "DIM z AS ZSTRING * 9 = \"hello\"\n"
                 "PRINT CAST(ZSTRING * 2, z); \"|\"; LEN(CAST(ZSTRING * 2, z))",
                 "abcdef|\n"
                 "hello|\n"
                 "hello| 5\n"));
    CHECK(prints("DIM s AS STRING * 2 = \"ab\"\n"
                 "DIM z AS ZSTRING * 9 = \"cd\"\n"
                 "WRITE s, z, 1\n"
                 "PRINT s; z; 1",
                 "\"ab\",\"cd\",1\n"
                 "abcd 1\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"ab\"\n"
                 "OPEN \"FX.TXT\" FOR OUTPUT AS #1\n"
                 "PRINT #1, s; \"|\"\n"
                 "WRITE #1, s\n"
                 "CLOSE #1\n"
                 "OPEN \"FX.TXT\" FOR INPUT AS #1\n"
                 "DIM l AS STRING\n"
                 "LINE INPUT #1, l\n"
                 "PRINT LEN(l)\n"
                 "LINE INPUT #1, l\n"
                 "PRINT LEN(l)\n"
                 "CLOSE #1",
                 " 5\n"
                 " 6\n"));
    CHECK(prints("OPEN \"FX2.TXT\" FOR OUTPUT AS #1\n"
                 "PRINT #1, \"abcdefgh\"\n"
                 "PRINT #1, \"12345,xyz\"\n"
                 "CLOSE #1\n"
                 "DIM s AS STRING * 3\n"
                 "OPEN \"FX2.TXT\" FOR INPUT AS #1\n"
                 "LINE INPUT #1, s\n"
                 "PRINT s\n"
                 "INPUT #1, s\n"
                 "PRINT s\n"
                 "INPUT #1, s\n"
                 "PRINT s\n"
                 "CLOSE #1",
                 "abc\n"
                 "123\n"
                 "xyz\n"));
    CHECK(prints("DIM SHARED AS STRING * 2 s\n"
                 "s = \"abc\"\n"
                 "PRINT s\n"
                 "DIM AS ZSTRING * 4 a, b\n"
                 "a = \"abcdef\": b = \"x\"\n"
                 "PRINT a; b",
                 "ab\n"
                 "abcx\n"));
    CHECK(prints("TYPE Rec\n"
                 "  s AS STRING * 3\n"
                 "END TYPE\n"
                 "DIM a AS Rec\n"
                 "DIM b AS Rec\n"
                 "a.s = \"ab\"\n"
                 "PRINT a.s = b.s\n"
                 "b = a\n"
                 "PRINT \"[\" & b.s & \"]\"; LEN(b.s)",
                 " 0\n"
                 "[ab] 3\n"));
}

/**
 * STRING * n and ZSTRING * n where fbc is wrong (docs/freebasic-bugs.md):
 * an array parameter of ZSTRING * n holds what is stored in it.
 */
static void test_fixed_strings_more(void) {
    CHECK(prints("SUB p (a() AS ZSTRING * 3)\n"
                 "  PRINT a(1); LEN(a(1))\n"
                 "  a(0) = \"abcdef\"\n"
                 "END SUB\n"
                 "DIM b(1) AS ZSTRING * 3\n"
                 "b(1) = \"hi\"\n"
                 "p b()\n"
                 "PRINT b(0)",
                 "hi 2\nab\n"));
    CHECK(prints("DIM n AS INTEGER = 0\n"
                 "DIM c AS STRING = CHR(n)\n"
                 "DIM s AS STRING * 6\n"
                 "s = \"ab\" & c & \"cd\"\n"
                 "PRINT LEN(s & \"\"); ASC(s, 4)",
                 " 299\n"));
    CHECK(prints("DIM s AS STRING * 3 = \"abcd\"\n"
                 "PRINT CAST(STRING, s); LEN(CAST(STRING, s))",
                 "abc 3\n"));
}

/**
 * The MID statement, REDIM SHARED and REDIM AS type, with fbc's results.
 */
static void test_mid_and_redim(void) {
    CHECK(prints("DIM s AS STRING = \"hello world\"\n"
                 "MID(s, 1) = \"J\"\n"
                 "PRINT s\n"
                 "MID(s, 7, 2) = \"WORLD\"\n"
                 "PRINT s\n"
                 "MID(s, 10) = \"xyz\"\n"
                 "PRINT s\n"
                 "MID(s, 0) = \"q\"\n"
                 "PRINT s\n"
                 "MID(s, 12) = \"q\"\n"
                 "PRINT s\n"
                 "MID(s, 11, 0) = \"q\"\n"
                 "PRINT s\n"
                 "MID(s, 11, -5) = \"QQ\"\n"
                 "PRINT s; LEN(s)",
                 "Jello world\n"
                 "Jello WOrld\n"
                 "Jello WOrxy\n"
                 "Jello WOrxy\n"
                 "Jello WOrxy\n"
                 "Jello WOrxy\n"
                 "Jello WOrxQ 11\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "MID(s, 1) = \"abc\"\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "s = \"abc\"\n"
                 "MID(s, 2) = \"\"\n"
                 "PRINT s\n"
                 "MID$(s, 2, 1) = \"X\"\n"
                 "PRINT s",
                 "[]\n"
                 "abc\n"
                 "aXc\n"));
    CHECK(prints("DIM s AS STRING * 6 = \"ab\"\n"
                 "MID(s, 4) = \"xyz\"\n"
                 "PRINT LEN(s & \"\"); ASC(s, 3); ASC(s, 4); ASC(s, 6)\n"
                 "MID(s, 3) = \"Q\"\n"
                 "PRINT s & \"|\"",
                 " 20120122\n"
                 "abQxyz|\n"));
    CHECK(prints("DIM z AS ZSTRING * 9 = \"abcdef\"\n"
                 "MID(z, 2) = \"XYZWVUTSR\"\n"
                 "PRINT z; LEN(z)",
                 "aXYZWV 6\n"));
    CHECK(prints("TYPE Rec\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM r AS Rec\n"
                 "r.s = \"abcd\"\n"
                 "MID(r.s, 2) = \"zz\"\n"
                 "PRINT r.s\n"
                 "DIM a(2) AS STRING\n"
                 "a(1) = \"1234\"\n"
                 "MID(a(1), 3, 1) = \"x\"\n"
                 "PRINT a(1)\n"
                 "DIM n AS DOUBLE = 2.6\n"
                 "MID(a(1), n) = \"Y\"\n"
                 "PRINT a(1)",
                 "azzd\n"
                 "12x4\n"
                 "12Y4\n"));
    CHECK(prints("SUB p (BYREF t AS STRING)\n"
                 "  MID(t, 1) = \"Z\"\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"abc\"\n"
                 "p s\n"
                 "PRINT s\n"
                 "DIM v AS STRING = \"abc\"\n"
                 "MID(v & \"d\", 1) = \"Q\"\n"
                 "PRINT v",
                 "Zbc\n"
                 "abc\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "MID(s, 1) => \"xy\"\n"
                 "PRINT s",
                 "xyc\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "IF 1 THEN MID(s, 1) = \"x\": PRINT s",
                 "xbc\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "PRINT MID(s, 2)\n"
                 "DIM t AS STRING = MID(s, 1, 1)\n"
                 "PRINT t",
                 "bc\n"
                 "a\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "MID(s, 1) = \"x\" & \"y\"\n"
                 "PRINT s",
                 "xyc\n"));
    CHECK(prints("DIM f AS STRING * 4 = \"ab\"\n"
                 "DIM s AS STRING = \"123456\"\n"
                 "MID(s, 2) = f\n"
                 "PRINT LEN(s); ASC(s, 2); ASC(s, 4); ASC(s, 6)",
                 " 697054\n"));
    CHECK(prints("DIM z AS ZSTRING * 6 = \"ab\"\n"
                 "DIM s AS STRING = \"123456\"\n"
                 "MID(s, 2) = z\n"
                 "PRINT s",
                 "1ab456\n"));
    CHECK(prints("TYPE I AS INTEGER\n"
                 "DIM a() AS I\n"
                 "REDIM a(2) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 2\n"));
    CHECK(prints("DIM s AS STRING = \"abcdef\"\n"
                 "DIM i AS INTEGER = 2\n"
                 "MID(s, i * 2, i) = \"XYZ\"\n"
                 "PRINT s",
                 "abcXYf\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "MID(s, 1) = CHR(0)\n"
                 "PRINT LEN(s); ASC(s)",
                 " 30\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "DIM t AS STRING = s\n"
                 "MID(s, 1) = \"X\"\n"
                 "PRINT s; t",
                 "Xbcabc\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "MID(s, 9223372036854775807) = \"X\"\n"
                 "PRINT s",
                 "abc\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "MID(s, 2, 9223372036854775807) = \"XYZ\"\n"
                 "PRINT s",
                 "aXY\n"));
    CHECK(prints("DIM b AS BOOLEAN = TRUE\n"
                 "DIM s AS STRING = \"abc\"\n"
                 "MID(s, b) = \"X\"\n"
                 "PRINT s",
                 "abc\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "DIM t AS STRING\n"
                 "MID(s, 1) = t\n"
                 "PRINT s",
                 "abc\n"));
    CHECK(prints("REDIM AS INTEGER a(3), b(2)\n"
                 "a(3) = 1\n"
                 "PRINT UBOUND(a); UBOUND(b); a(3)",
                 " 3 2 1\n"));
    CHECK(prints("REDIM SHARED a(3) AS INTEGER\n"
                 "SUB p\n"
                 "  a(1) = 5\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT a(1); UBOUND(a)",
                 " 5 3\n"));
    CHECK(prints("REDIM PRESERVE AS INTEGER a(3)\n"
                 "PRINT UBOUND(a)",
                 " 3\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "REDIM PRESERVE AS INTEGER a(3)\n"
                 "PRINT UBOUND(a)",
                 " 3\n"));
    CHECK(prints("REDIM PRESERVE SHARED a(3) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 3\n"));
    CHECK(prints("REDIM SHARED AS STRING a(2)\n"
                 "a(2) = \"x\"\n"
                 "PRINT a(2)",
                 "x\n"));
    CHECK(prints("REDIM AS STRING * 3 a(2)\n"
                 "a(2) = \"xyzw\"\n"
                 "PRINT a(2)",
                 "xyz\n"));
    CHECK(prints("TYPE T\n"
                 "  a(ANY) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "REDIM AS INTEGER r.a(3)\n"
                 "PRINT UBOUND(r.a)",
                 " 3\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "REDIM SHARED a(3) AS INTEGER",
                 ""));
}

/**
 * LSET and RSET, with fbc's results; a record's STRING field is copied
 * as a value, where fbc shares it (docs/freebasic-bugs.md).
 */
static void test_lset(void) {
    CHECK(prints("DIM s AS STRING = \"abcdef\"\n"
                 "LSET s = \"XY\"\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "RSET s = \"XY\"\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "LSET s, \"123456789\"\n"
                 "PRINT \"[\" & s & \"]\"\n"
                 "RSET s, \"987654321\"\n"
                 "PRINT \"[\" & s & \"]\"",
                 "[XY    ]\n"
                 "[    XY]\n"
                 "[123456]\n"
                 "[987654]\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "LSET s = \"abc\"\n"
                 "PRINT \"[\" & s & \"]\"; LEN(s)\n"
                 "RSET s = \"abc\"\n"
                 "PRINT \"[\" & s & \"]\"; LEN(s)",
                 "[] 0\n"
                 "[] 0\n"));
    CHECK(prints("DIM f AS STRING * 6 = \"ab\"\n"
                 "LSET f = \"XY\"\n"
                 "PRINT \"[\" & f & \"]\"; LEN(f & \"\")\n"
                 "RSET f = \"XY\"\n"
                 "PRINT \"[\" & f & \"]\"; LEN(f & \"\")\n"
                 "RSET f = \"123456789\"\n"
                 "PRINT \"[\" & f & \"]\"",
                 "[XY    ] 6\n"
                 "[    XY] 6\n"
                 "[123456]\n"));
    CHECK(prints("DIM z AS ZSTRING * 6 = \"abc\"\n"
                 "LSET z = \"X\"\n"
                 "PRINT \"[\" & z & \"]\"; LEN(z)\n"
                 "RSET z = \"Y\"\n"
                 "PRINT \"[\" & z & \"]\"; LEN(z)\n"
                 "DIM y AS ZSTRING * 6\n"
                 "RSET y = \"Y\"\n"
                 "PRINT \"[\" & y & \"]\"; LEN(y)",
                 "[X  ] 3\n"
                 "[  Y] 3\n"
                 "[] 0\n"));
    CHECK(prints("DIM s AS STRING = \"abcdef\"\n"
                 "DIM f AS STRING * 4 = \"xy\"\n"
                 "LSET s = f\n"
                 "PRINT LEN(s); ASC(s, 2); ASC(s, 3); ASC(s, 5)\n"
                 "RSET s = f\n"
                 "PRINT LEN(s); ASC(s, 1); ASC(s, 3); ASC(s, 6)",
                 " 6121032\n"
                 " 6321200\n"));
    CHECK(prints("DIM a(2) AS STRING\n"
                 "a(1) = \"hello\"\n"
                 "RSET a(1) = \"x\"\n"
                 "PRINT \"[\" & a(1) & \"]\"\n"
                 "TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "r.s = \"1234\"\n"
                 "LSET r.s = \"ab\"\n"
                 "PRINT \"[\" & r.s & \"]\"",
                 "[    x]\n"
                 "[ab  ]\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T, y AS T\n"
                 "y.a = 1: y.b = 2\n"
                 "LSET x = y\n"
                 "PRINT x.a; x.b",
                 " 1 2\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "LSET s => \"x\"\n"
                 "PRINT \"[\" & s & \"]\"",
                 "[x  ]\n"));
    CHECK(prints("FUNCTION f () AS STRING\n"
                 "  RETURN \"abc\"\n"
                 "END FUNCTION\n"
                 "LSET f() = \"x\"\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "LSET (s) = \"x\"\n"
                 "PRINT s",
                 "x  \n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "LSET s = \"x\" & \"y\"\n"
                 "PRINT \"[\" & s & \"]\"",
                 "[xy ]\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "IF 1 THEN LSET s = \"x\": PRINT \"[\" & s & \"]\"",
                 "[x  ]\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "LSET$ s = \"x\"\n"
                 "PRINT s",
                 "x  \n"));
    CHECK(prints("SUB p (BYREF t AS STRING)\n"
                 "  RSET t = \"Z\"\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"abc\"\n"
                 "p s\n"
                 "PRINT \"[\" & s & \"]\"",
                 "[  Z]\n"));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING * 3\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T, y AS T\n"
                 "y.s = \"abc\": y.n = 3\n"
                 "LSET x = y\n"
                 "PRINT x.s; x.n",
                 "abc 3\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE OPERATOR LET (BYREF o AS T)\n"
                 "END TYPE\n"
                 "OPERATOR T.LET (BYREF o AS T)\n"
                 "  PRINT \"let\"\n"
                 "  n = o.n + 100\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "y.n = 3\n"
                 "LSET x = y\n"
                 "PRINT x.n",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a(1) AS T\n"
                 "a(1).n = 4\n"
                 "LSET a(0) = a(1)\n"
                 "PRINT a(0).n",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION f () AS T\n"
                 "  DIM r AS T\n"
                 "  r.n = 7\n"
                 "  RETURN r\n"
                 "END FUNCTION\n"
                 "DIM x AS T\n"
                 "LSET x = f()",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T, y AS T\n"
                 "LSET x, y\n"
                 "PRINT x.n",
                 " 0\n"));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T, y AS T\n"
                 "y.s = \"hello\": y.n = 3\n"
                 "LSET x = y\n"
                 "y.s = \"changed\"\n"
                 "PRINT x.s; x.n\n"
                 "x.s = \"\"\n"
                 "PRINT y.s",
                 "hello 3\nchanged\n"));
}

/**
 * TYPE names, with fbc's results: a variable, CONST, SUB or label may
 * share a TYPE's name, a TYPE may be named as a CONST (TYPE true), and a
 * TYPE may stand in a block or procedure, seen only there.
 */
static void test_type_names(void) {
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS R\n"
                 "r.a = 5\n"
                 "PRINT r.a",
                 " 5\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "r = 5\n"
                 "PRINT r",
                 " 5\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "CONST r = 3\n"
                 "PRINT r",
                 " 3\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "SUB r\n"
                 "  PRINT \"sub\"\n"
                 "END SUB\n"
                 "r",
                 "sub\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION r() AS INTEGER\n"
                 "  RETURN 4\n"
                 "END FUNCTION\n"
                 "PRINT r()",
                 " 4\n"));
    CHECK(prints("DIM r AS INTEGER\n"
                 "TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS R\n"
                 "x.a = 1\n"
                 "r = 2\n"
                 "PRINT x.a; r",
                 " 1 2\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r(3) AS R\n"
                 "r(1).a = 7\n"
                 "PRINT r(1).a",
                 " 7\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE S\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS S\n"
                 "r.a = 1\n"
                 "PRINT r.a",
                 " 1\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS R\n"
                 "DIM y AS R\n"
                 "y.a = 2\n"
                 "r = y\n"
                 "PRINT r.a",
                 " 2\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(r AS R)\n"
                 "  PRINT r.a\n"
                 "END SUB\n"
                 "DIM x AS R\n"
                 "x.a = 9\n"
                 "p x",
                 " 9\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p\n"
                 "  DIM r AS R\n"
                 "  r.a = 3\n"
                 "  PRINT r.a\n"
                 "END SUB\n"
                 "p",
                 " 3\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "r: PRINT \"x\"",
                 "x\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "DIM q AS R\n"
                 "q.a = r\n"
                 "PRINT q.a",
                 " 0\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "PRINT LEN(r)",
                 " 8\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "DIM z AS r\n"
                 "z.a = 1\n"
                 "PRINT z.a",
                 " 1\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS R\n"
                 "PRINT TYPE<R>(4).a",
                 " 4\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER = 6\n"
                 "DIM x AS R = TYPE<R>(r)\n"
                 "PRINT x.a",
                 " 6\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM SHARED r AS R\n"
                 "r.a = 4\n"
                 "PRINT r.a",
                 " 4\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DECLARE SUB r\n"
                 "r\n"
                 "SUB r\n"
                 "  PRINT \"s\"\n"
                 "END SUB",
                 "s\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS R\n"
                 "WITH r\n"
                 "  .a = 3\n"
                 "  PRINT .a\n"
                 "END WITH",
                 " 3\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "FOR r AS INTEGER = 1 TO 2\n"
                 "  PRINT r\n"
                 "NEXT",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "FOR r = 1 TO 2\n"
                 "  PRINT r\n"
                 "NEXT",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("SUB show\n"
                 "  PRINT \"s\"\n"
                 "END SUB\n"
                 "show",
                 "s\n"));
    CHECK(prints("SUB border(n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "border 3",
                 " 3\n"));
    CHECK(prints("CONST load = 4\n"
                 "PRINT load",
                 " 4\n"));
    CHECK(prints("TYPE true\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS true\n"
                 "x.a = 1\n"
                 "PRINT x.a; true",
                 " 1true\n"));
    CHECK(prints("TYPE false\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT false",
                 "false\n"));
    CHECK(prints("CONST true = 1",
                 ""));
    CHECK(prints("SCOPE\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 2\n"
                 "  PRINT x.a\n"
                 "END SCOPE",
                 " 2\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 3\n"
                 "  PRINT x.a\n"
                 "END SUB\n"
                 "p",
                 " 3\n"));
    CHECK(prints("IF 1 THEN\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 4\n"
                 "  PRINT x.a\n"
                 "END IF",
                 " 4\n"));
    CHECK(prints("FOR i AS INTEGER = 1 TO 2\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = i\n"
                 "  PRINT x.a\n"
                 "NEXT",
                 " 1\n"
                 " 2\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "END SUB\n"
                 "SUB q\n"
                 "  TYPE T\n"
                 "    b AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.b = 1\n"
                 "  PRINT x.b\n"
                 "END SUB\n"
                 "q",
                 " 1\n"));
    CHECK(prints("DO\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  EXIT DO\n"
                 "LOOP\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("SELECT CASE 1\n"
                 "CASE 1\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  PRINT \"c\"\n"
                 "END SELECT",
                 "c\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x(2) AS T\n"
                 "  x(1).a = 8\n"
                 "  PRINT x(1).a\n"
                 "END SUB\n"
                 "p",
                 " 8\n"));
    CHECK(prints("SCOPE\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 1\n"
                 "  SCOPE\n"
                 "    TYPE U\n"
                 "      t AS T\n"
                 "    END TYPE\n"
                 "    DIM y AS U\n"
                 "    y.t.a = 2\n"
                 "    PRINT x.a; y.t.a\n"
                 "  END SCOPE\n"
                 "END SCOPE",
                 " 1 2\n"));
    CHECK(prints("DIM r AS INTEGER\n"
                 "TYPE R\n"
                 "  a AS INTEGER\n"
                 "  DECLARE SUB s\n"
                 "END TYPE\n"
                 "SUB R.s\n"
                 "END SUB\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("CONST r = 2\n"
                 "TYPE R\n"
                 "  a AS INTEGER\n"
                 "  DECLARE SUB s\n"
                 "END TYPE\n"
                 "SUB R.s\n"
                 "END SUB\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("SUB r\n"
                 "END SUB\n"
                 "TYPE R\n"
                 "  a AS INTEGER\n"
                 "  DECLARE SUB s\n"
                 "END TYPE\n"
                 "SUB R.s\n"
                 "END SUB\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS R\n"
                 "SUB p\n"
                 "  DIM q AS R\n"
                 "  q.a = 1\n"
                 "  PRINT q.a\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE S\n"
                 "  x AS R\n"
                 "  r AS R\n"
                 "END TYPE\n"
                 "DIM v AS S\n"
                 "v.r.a = 2\n"
                 "PRINT v.r.a",
                 " 2\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER = 3\n"
                 "SELECT CASE r\n"
                 "CASE 3\n"
                 "  PRINT \"three\"\n"
                 "END SELECT",
                 "three\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE A AS R\n"
                 "DIM a AS A\n"
                 "a.a = 5\n"
                 "PRINT a.a",
                 " 5\n"));
    CHECK(prints("TYPE R AS INTEGER\n"
                 "DIM r AS R = 4\n"
                 "PRINT r",
                 " 4\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM SHARED r AS INTEGER\n"
                 "SUB p\n"
                 "  r = 4\n"
                 "  DIM q AS R\n"
                 "  q.a = r\n"
                 "  PRINT q.a\n"
                 "END SUB\n"
                 "p",
                 " 4\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "SUB p\n"
                 "  DIM q AS R\n"
                 "  q.a = 1\n"
                 "  PRINT q.a\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r AS INTEGER\n"
                 "DIM x AS R = (5)\n"
                 "PRINT x.a",
                 " 5\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM r(2) AS INTEGER\n"
                 "r(1) = 3\n"
                 "PRINT r(1); UBOUND(r)",
                 " 3 2\n"));
    CHECK(prints("TYPE R\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION r(n AS INTEGER) AS R\n"
                 "  DIM x AS R\n"
                 "  x.a = n\n"
                 "  RETURN x\n"
                 "END FUNCTION\n"
                 "PRINT r(5).a",
                 " 5\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "    CONST c = 4\n"
                 "  END TYPE\n"
                 "  PRINT T.c\n"
                 "END SUB\n"
                 "p",
                 " 4\n"));
    CHECK(prints("TYPE B\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p\n"
                 "  TYPE T EXTENDS B\n"
                 "    c AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 1: x.c = 2\n"
                 "  PRINT x.a; x.c\n"
                 "END SUB\n"
                 "p",
                 " 1 2\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE N AS INTEGER\n"
                 "  DIM x AS N = 3\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 3\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM t AS T\n"
                 "  t.a = 9\n"
                 "  PRINT t.a\n"
                 "END SUB\n"
                 "p",
                 " 9\n"));
    CHECK(prints("SCOPE\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T = (5)\n"
                 "  PRINT x.a; TYPE<T>(6).a\n"
                 "END SCOPE",
                 " 5 6\n"));
    CHECK(prints("SCOPE\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 5\n"
                 "  PRINT x.a\n"
                 "  SCOPE\n"
                 "    DIM T AS INTEGER = 2\n"
                 "    PRINT T\n"
                 "  END SCOPE\n"
                 "END SCOPE",
                 " 5\n"
                 " 2\n"));
    CHECK(prints("SCOPE\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "    b(2) AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x(1) AS T\n"
                 "  x(1).b(2) = 7\n"
                 "  PRINT x(1).b(2)\n"
                 "END SCOPE",
                 " 7\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  x.a = 1\n"
                 "  WITH x\n"
                 "    PRINT .a\n"
                 "  END WITH\n"
                 "END SUB\n"
                 "p",
                 " 1\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T\n"
                 "  DIM y AS T\n"
                 "  x.a = 3\n"
                 "  y = x\n"
                 "  PRINT y.a\n"
                 "END SUB\n"
                 "p",
                 " 3\n"));
    CHECK(prints("SUB p\n"
                 "  TYPE T\n"
                 "    a AS INTEGER\n"
                 "    b AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM x AS T = (1, 2)\n"
                 "  PRINT x.a + x.b\n"
                 "END SUB\n"
                 "p",
                 " 3\n"));
}

/**
 * NAMESPACE ... END NAMESPACE, with fbc's results: members written
 * Space.name, reached from the namespace's own procedures alone; only
 * declarations inside; reopened, nested and dotted namespaces; and the
 * errors for names that clash with a namespace's.
 */
static void test_namespaces(void) {
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER = 5\n"
                 "  CONST c = 3\n"
                 "  SUB p()\n"
                 "    PRINT \"p\"\n"
                 "  END SUB\n"
                 "  FUNCTION f(n AS INTEGER) AS INTEGER\n"
                 "    RETURN n * 2\n"
                 "  END FUNCTION\n"
                 "END NAMESPACE\n"
                 "PRINT A.x, A.c\n"
                 "A.p\n"
                 "A.p()\n"
                 "PRINT A.f(4)",
                 " 5             3\n"
                 "p\n"
                 "p\n"
                 " 8\n"));
    CHECK(stops("NAMESPACE A\n"
                "  PRINT \"x\"\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 2));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER = 5\n"
                 "  SUB p()\n"
                 "    PRINT x\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM SHARED x AS INTEGER = 5\n"
                 "  SUB p()\n"
                 "    PRINT x\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "  ENUM E\n"
                 "    red, green\n"
                 "  END ENUM\n"
                 "END NAMESPACE\n"
                 "DIM t AS A.T\n"
                 "t.v = 3\n"
                 "DIM e AS A.E = A.green\n"
                 "PRINT t.v, e, A.E.red",
                 " 3             1             0\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER = 1\n"
                 "END NAMESPACE\n"
                 "NAMESPACE A\n"
                 "  DIM y AS INTEGER = 2\n"
                 "END NAMESPACE\n"
                 "PRINT A.x, A.y",
                 " 1             2\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  NAMESPACE B\n"
                 "    CONST c = 7\n"
                 "  END NAMESPACE\n"
                 "END NAMESPACE\n"
                 "PRINT A.B.c",
                 " 7\n"));
    CHECK(prints("NAMESPACE A.B\n"
                 "  CONST c = 7\n"
                 "END NAMESPACE\n"
                 "PRINT A.B.c",
                 " 7\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "END NAMESPACE\n"
                 "USING A\n"
                 "PRINT c",
                 " 7\n"));
    CHECK(stops("USING Nope",
                BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(stops("DIM x AS INTEGER\n"
                "USING x",
                BASIC_ERR_UNDEFINED_SYMBOL, 2));
    CHECK(prints("DIM SHARED g AS INTEGER = 4\n"
                 "NAMESPACE A\n"
                 "  SUB p()\n"
                 "    PRINT g\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 " 4\n"));
    CHECK(prints("CONST c = 1\n"
                 "NAMESPACE A\n"
                 "  CONST c = 2\n"
                 "  SUB p()\n"
                 "    PRINT c\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p\n"
                 "PRINT c",
                 " 2\n"
                 " 1\n"));
    CHECK(prints("CONST c = 1\n"
                 "NAMESPACE A\n"
                 "  CONST c = 2\n"
                 "  SUB p()\n"
                 "    PRINT c, ..c\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 " 2             1\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DECLARE SUB p()\n"
                 "END NAMESPACE\n"
                 "SUB A.p()\n"
                 "  PRINT \"ap\"\n"
                 "END SUB\n"
                 "A.p",
                 "ap\n"));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "SUB A.p()\n"
                "  PRINT \"ap\"\n"
                "END SUB",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 3));
    CHECK(stops("SUB p()\n"
                "  NAMESPACE A\n"
                "  END NAMESPACE\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(stops("IF 1 THEN\n"
                "  NAMESPACE A\n"
                "  END NAMESPACE\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("NAMESPACE\n"
                "  CONST c = 5\n"
                "END NAMESPACE\n"
                "PRINT c",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(stops("DIM A AS INTEGER\n"
                "NAMESPACE A\n"
                "END NAMESPACE",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "DIM A AS INTEGER",
                BASIC_ERR_EXPECTED_PERIOD, 3));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "PRINT A.x",
                BASIC_ERR_UNDEFINED_SYMBOL, 3));
    CHECK(stops("END NAMESPACE",
                BASIC_ERR_END_NAMESPACE_WITHOUT_NAMESPACE, 1));
    CHECK(stops("NAMESPACE A\n"
                "l:\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 2));
    CHECK(stops("NAMESPACE A\n"
                "DATA 1\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 2));
    CHECK(stops("NAMESPACE A\n"
                "DIM x AS INTEGER\n"
                "x = 5\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 3));
    /* SIXTYFOUR OS calls a procedure written below (fbc: VARIABLE NOT
     * DECLARED), in a namespace as anywhere; a missing END NAMESPACE is
     * reported where the block starts, as for every block. */
    CHECK(prints("NAMESPACE A\n"
                 "  SUB q()\n"
                 "    p\n"
                 "  END SUB\n"
                 "  SUB p()\n"
                 "    PRINT \"a\"\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.q",
                 "a\n"));
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 1",
                BASIC_ERR_EXPECTED_END_NAMESPACE, 1));
}

/**
 * What a namespace may hold, with fbc's results: variables made before
 * the program starts (their starting values constant), CONSTs, TYPEs,
 * ENUMs and procedures, a namespace's member hiding the program's, and
 * procedures defined outside, SUB Space.name, after a DECLARE inside.
 */
static void test_namespaces_members(void) {
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER = 5\n"
                 "END NAMESPACE\n"
                 "SUB q()\n"
                 "  PRINT A.x\n"
                 "END SUB\n"
                 "q",
                 " 5\n"));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  PRINT \"f\"\n"
                "  RETURN 3\n"
                "END FUNCTION\n"
                "PRINT \"start\"\n"
                "NAMESPACE A\n"
                "  DIM x AS INTEGER = f()\n"
                "END NAMESPACE\n"
                "PRINT A.x",
                BASIC_ERR_EXPECTED_CONSTANT, 7));
    CHECK(stops("GOTO s\n"
                "NAMESPACE A\n"
                "  DIM x AS INTEGER = 5\n"
                "  DIM t AS STRING = \"hi\"\n"
                "END NAMESPACE\n"
                "s:\n"
                "PRINT A.x; A.t",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 4));
    CHECK(stops("NAMESPACE A\n"
                "  DIM s AS STRING = \"hi\"\n"
                "  DIM arr(3) AS INTEGER = {1, 2, 3, 4}\n"
                "  DIM d() AS INTEGER\n"
                "END NAMESPACE\n"
                "REDIM A.d(5)\n"
                "A.arr(2) = 9\n"
                "PRINT A.s, A.arr(2), UBOUND(A.d)",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(stops("NAMESPACE A\n"
                "  DIM d() AS INTEGER\n"
                "  REDIM d(3)\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 3));
    CHECK(prints("NAMESPACE A\n"
                 "  VAR v = 5\n"
                 "END NAMESPACE\n"
                 "PRINT A.v",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  STATIC v AS INTEGER = 5\n"
                 "END NAMESPACE\n"
                 "PRINT A.v",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "END NAMESPACE\n"
                 "NAMESPACE B\n"
                 "  USING A\n"
                 "  CONST d = c + 1\n"
                 "END NAMESPACE\n"
                 "PRINT B.d",
                 " 8\n"));
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 7\n"
                "END NAMESPACE\n"
                "SUB p()\n"
                "  USING A\n"
                "  PRINT c\n"
                "END SUB\n"
                "p\n"
                "PRINT c",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 9));
    CHECK(prints("CONST c = 1\n"
                 "NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "END NAMESPACE\n"
                 "USING A\n"
                 "PRINT c",
                 " 1\n"));
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 7\n"
                "END NAMESPACE\n"
                "NAMESPACE B\n"
                "  CONST c = 8\n"
                "END NAMESPACE\n"
                "USING A, B\n"
                "PRINT c",
                BASIC_ERR_AMBIGUOUS_SYMBOL, 8));
    CHECK(stops("NAMESPACE A\n"
                "  CONST A = 7\n"
                "END NAMESPACE\n"
                "PRINT A.A",
                BASIC_ERR_EXPECTED_PERIOD, 2));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "  CONST d = A.c + 1\n"
                 "END NAMESPACE\n"
                 "PRINT A.d",
                 " 8\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "  NAMESPACE B\n"
                 "    CONST d = c + 1\n"
                 "  END NAMESPACE\n"
                 "END NAMESPACE\n"
                 "PRINT A.B.d",
                 " 8\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 1\n"
                 "  NAMESPACE A\n"
                 "    CONST c = 2\n"
                 "  END NAMESPACE\n"
                 "END NAMESPACE\n"
                 "PRINT A.c, A.A.c",
                 " 1             2\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    DECLARE SUB m()\n"
                 "  END TYPE\n"
                 "  SUB T.m()\n"
                 "    PRINT \"m\"; v\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "DIM t AS A.T\n"
                 "t.v = 4\n"
                 "t.m",
                 "m 4\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    DECLARE SUB m()\n"
                 "  END TYPE\n"
                 "END NAMESPACE\n"
                 "SUB A.T.m()\n"
                 "  PRINT \"m\"; v\n"
                 "END SUB\n"
                 "DIM t AS A.T\n"
                 "t.m",
                 "m 0\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  SUB p(a AS INTEGER, b AS INTEGER)\n"
                 "    PRINT a + b\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p 1, 2",
                 " 3\n"));
    CHECK(prints("SUB p()\n"
                 "  PRINT \"g\"\n"
                 "END SUB\n"
                 "NAMESPACE A\n"
                 "  SUB p()\n"
                 "    PRINT \"a\"\n"
                 "  END SUB\n"
                 "  SUB q()\n"
                 "    p\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.q\n"
                 "p",
                 "a\n"
                 "g\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "END NAMESPACE\n"
                 "SUB q(t AS A.T)\n"
                 "  PRINT t.v\n"
                 "END SUB\n"
                 "DIM t AS A.T\n"
                 "t.v = 6\n"
                 "q t",
                 " 6\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER\n"
                 "END NAMESPACE\n"
                 "A.x = 5\n"
                 "A.x += 1\n"
                 "PRINT A.x",
                 " 6\n"));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "PRINT A",
                BASIC_ERR_EXPECTED_PERIOD, 3));
    CHECK(prints("NAMESPACE A ALIAS \"zz\"\n"
                 "  CONST c = 1\n"
                 "END NAMESPACE\n"
                 "PRINT A.c",
                 " 1\n"));
    CHECK(stops("NAMESPACE print\n"
                "END NAMESPACE",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("NAMESPACE A : CONST c = 1 : END NAMESPACE\n"
                 "PRINT A.c",
                 " 1\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "  END TYPE\n"
                 "  CONSTRUCTOR T(n AS INTEGER)\n"
                 "    v = n\n"
                 "  END CONSTRUCTOR\n"
                 "END NAMESPACE\n"
                 "DIM t AS A.T = A.T(5)\n"
                 "PRINT t.v",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM t AS T\n"
                 "END NAMESPACE\n"
                 "WITH A.t\n"
                 "  .v = 3\n"
                 "END WITH\n"
                 "PRINT A.t.v",
                 " 3\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  SUB p()\n"
                 "    PRINT \"p\"\n"
                 "  END SUB\n"
                 "  SUB q()\n"
                 "    A.p\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.q",
                 "p\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER = 5\n"
                 "END NAMESPACE\n"
                 "USING A\n"
                 "SUB q()\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "q",
                 " 5\n"));
}

/**
 * USING, with fbc's results: a namespace's members named alone where it
 * stands and in what is inside it, a SUB's or a namespace's own only for
 * as long as it lasts; the program's names and local ones first, two
 * namespaces' of one name ambiguous.
 */
static void test_namespaces_using(void) {
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 7\n"
                "END NAMESPACE\n"
                "NAMESPACE B\n"
                "  USING A\n"
                "END NAMESPACE\n"
                "PRINT c",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 7));
    CHECK(prints("CONST c = 1\n"
                 "NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "END NAMESPACE\n"
                 "NAMESPACE B\n"
                 "  USING A\n"
                 "  CONST d = c\n"
                 "END NAMESPACE\n"
                 "PRINT B.d",
                 " 1\n"));
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 7\n"
                "END NAMESPACE\n"
                "SCOPE\n"
                "  USING A\n"
                "  PRINT c\n"
                "END SCOPE\n"
                "PRINT c",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 8));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "  DECLARE SUB p()\n"
                 "END NAMESPACE\n"
                 "SUB A.p()\n"
                 "  PRINT c\n"
                 "END SUB\n"
                 "A.p",
                 " 7\n"));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  RETURN 3\n"
                "END FUNCTION\n"
                "NAMESPACE A\n"
                "  VAR v = f()\n"
                "END NAMESPACE",
                BASIC_ERR_EXPECTED_CONSTANT, 5));
    CHECK(stops("NAMESPACE A\n"
                "  VAR v = \"x\"\n"
                "END NAMESPACE",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST c = 7\n"
                 "END NAMESPACE\n"
                 "USING A\n"
                 "SUB p()\n"
                 "  DIM c AS INTEGER = 2\n"
                 "  PRINT c\n"
                 "END SUB\n"
                 "p",
                 " 2\n"));
    CHECK(stops("USING A\n"
                "NAMESPACE A\n"
                "  CONST c = 7\n"
                "END NAMESPACE",
                BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(prints("NAMESPACE A\n"
                 "  NAMESPACE B\n"
                 "    CONST c = 7\n"
                 "  END NAMESPACE\n"
                 "END NAMESPACE\n"
                 "USING A.B\n"
                 "PRINT c",
                 " 7\n"));
    CHECK(prints("TYPE T\n"
                 "  g AS INTEGER\n"
                 "END TYPE\n"
                 "NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM t AS T\n"
                 "END NAMESPACE\n"
                 "A.t.v = 3\n"
                 "PRINT A.t.v",
                 " 3\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    STATIC s AS INTEGER\n"
                 "  END TYPE\n"
                 "  DIM T.s AS INTEGER = 4\n"
                 "END NAMESPACE\n"
                 "PRINT A.T.s",
                 " 4\n"));
    CHECK(stops("NAMESPACE A\n"
                "  ENUM E\n"
                "    red, green\n"
                "  END ENUM\n"
                "END NAMESPACE\n"
                "PRINT red",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 6));
    CHECK(stops("SUB p(s AS STRING)\n"
                "  PRINT \"g\"; s\n"
                "END SUB\n"
                "NAMESPACE A\n"
                "  SUB p(n AS INTEGER)\n"
                "    PRINT \"a\"; n\n"
                "  END SUB\n"
                "  SUB q()\n"
                "    p(\"x\")\n"
                "  END SUB\n"
                "END NAMESPACE\n"
                "A.q",
                BASIC_ERR_TYPE_MISMATCH, 9));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "  OPERATOR + (a AS T, b AS T) AS T\n"
                 "    DIM r AS T\n"
                 "    r.v = a.v + b.v\n"
                 "    RETURN r\n"
                 "  END OPERATOR\n"
                 "END NAMESPACE\n"
                 "DIM x AS A.T, y AS A.T\n"
                 "x.v = 1 : y.v = 2\n"
                 "DIM z AS A.T = x + y : PRINT z.v",
                 " 3\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  FUNCTION f() AS INTEGER\n"
                 "    RETURN 9\n"
                 "  END FUNCTION\n"
                 "END NAMESPACE\n"
                 "DIM x AS INTEGER = A.f\n"
                 "PRINT x",
                 " 9\n"));
    CHECK(stops("PRINT Q.x",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "TYPE A\n"
                "  v AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_PERIOD, 3));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "SUB A()\n"
                "END SUB",
                BASIC_ERR_EXPECTED_PERIOD, 3));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "SUB p()\n"
                "  DIM A AS INTEGER\n"
                "END SUB",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "SUB p(A AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("NAMESPACE A\n"
                "END NAMESPACE\n"
                "CONST A = 1",
                BASIC_ERR_EXPECTED_PERIOD, 3));
    CHECK(stops("TYPE A\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "NAMESPACE A\n"
                "END NAMESPACE",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("SUB A()\n"
                "END SUB\n"
                "NAMESPACE A\n"
                "END NAMESPACE",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(prints("DIM SHARED x AS INTEGER = 1\n"
                 "NAMESPACE A\n"
                 "  DIM x AS INTEGER = 2\n"
                 "  SUB p()\n"
                 "    x = 5\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p\n"
                 "PRINT x, A.x",
                 " 1             5\n"));
    CHECK(stops("NAMESPACE A\n"
                "  SUB p()\n"
                "  END SUB\n"
                "END NAMESPACE\n"
                "PRINT A.p",
                BASIC_ERR_SYNTAX, 5));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "USING T",
                BASIC_ERR_UNDEFINED_SYMBOL, 4));
    CHECK(stops("USING",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DECLARE SUB A.p()\n"
                "NAMESPACE A\n"
                "  SUB p()\n"
                "  END SUB\n"
                "END NAMESPACE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("NAMESPACE A\n"
                 "  NAMESPACE B\n"
                 "    DECLARE SUB p()\n"
                 "  END NAMESPACE\n"
                 "END NAMESPACE\n"
                 "SUB A.B.p()\n"
                 "  PRINT \"abp\"\n"
                 "END SUB\n"
                 "A.B.p",
                 "abp\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DECLARE SUB p()\n"
                 "END NAMESPACE\n"
                 "NAMESPACE A\n"
                 "  SUB p()\n"
                 "    PRINT \"p\"\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 "p\n"));
}

/**
 * More namespaces, with fbc's results: ..name and .name outside a WITH
 * for the program's own (SHARED) names, REDIM and UBOUND of a namespace's
 * array, a namespace's TYPEs with constructors, member procedures and
 * STATIC fields defined outside it, VAR, overloads, FOR and SWAP on a
 * namespace's variable, and OPERATORs of a namespace's.
 */
static void test_namespaces_more(void) {
    /* A program's own SixtyFour namespace, as fbc runs it. */
    CHECK(prints("NAMESPACE SixtyFour\n"
                 "  CONST c = 1\n"
                 "  SUB Border(n AS INTEGER)\n"
                 "    PRINT \"mine\"; n\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "PRINT SixtyFour.c\n"
                 "SixtyFour.Border 3",
                 " 1\n"
                 "mine 3\n"));
    CHECK(prints("CONST c = 1\n"
                 "NAMESPACE A\n"
                 "  CONST c = 2\n"
                 "  SUB p()\n"
                 "    PRINT c; ..c; .c\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 " 2 1 1\n"));
    CHECK(stops("TYPE R\n"
                "  c AS INTEGER\n"
                "END TYPE\n"
                "DIM c AS INTEGER = 5\n"
                "DIM r AS R\n"
                "r.c = 7\n"
                "WITH r\n"
                "  PRINT .c; ..c\n"
                "END WITH",
                BASIC_ERR_UNDEFINED_SYMBOL, 8));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM d() AS INTEGER\n"
                 "END NAMESPACE\n"
                 "REDIM A.d(5)\n"
                 "A.d(3) = 4\n"
                 "PRINT UBOUND(A.d), A.d(3)",
                 " 5             4\n"));
    CHECK(stops("NAMESPACE integer\n"
                "END NAMESPACE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 3\n"
                "END NAMESPACE\n"
                "SUB p()\n"
                "  USING A\n"
                "  PRINT c\n"
                "END SUB\n"
                "p\n"
                "PRINT c",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 9));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "  END TYPE\n"
                 "  CONSTRUCTOR T(n AS INTEGER)\n"
                 "    v = n * 2\n"
                 "  END CONSTRUCTOR\n"
                 "END NAMESPACE\n"
                 "DIM x AS A.T = A.T(4)\n"
                 "PRINT x.v",
                 " 8\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "  END TYPE\n"
                 "END NAMESPACE\n"
                 "CONSTRUCTOR A.T(n AS INTEGER)\n"
                 "  v = n + 1\n"
                 "END CONSTRUCTOR\n"
                 "DIM x AS A.T = A.T(4)\n"
                 "PRINT x.v",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST k = 10\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    DECLARE SUB show()\n"
                 "  END TYPE\n"
                 "END NAMESPACE\n"
                 "SUB A.T.show()\n"
                 "  PRINT v + k\n"
                 "END SUB\n"
                 "DIM x AS A.T\n"
                 "x.v = 1\n"
                 "x.show",
                 " 11\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "    STATIC s AS INTEGER\n"
                 "  END TYPE\n"
                 "END NAMESPACE\n"
                 "DIM A.T.s AS INTEGER = 6\n"
                 "PRINT A.T.s",
                 " 6\n"));
    CHECK(stops("NAMESPACE A\n"
                "  VAR n = 5\n"
                "  VAR s = \"x\"\n"
                "END NAMESPACE\n"
                "PRINT A.n; A.s",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 3));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM s AS STRING\n"
                 "  SUB setit()\n"
                 "    s = \"hello\"\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.setit\n"
                 "PRINT A.s",
                 "hello\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  SUB p OVERLOAD (n AS INTEGER)\n"
                 "    PRINT \"int\"; n\n"
                 "  END SUB\n"
                 "  SUB p OVERLOAD (s AS STRING)\n"
                 "    PRINT \"str \"; s\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p 3\n"
                 "A.p \"x\"\n"
                 "USING A\n"
                 "p 4",
                 "int 3\n"
                 "str x\n"
                 "int 4\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  NAMESPACE B\n"
                 "    FUNCTION f(n AS INTEGER) AS INTEGER\n"
                 "      RETURN n * 3\n"
                 "    END FUNCTION\n"
                 "  END NAMESPACE\n"
                 "END NAMESPACE\n"
                 "PRINT A.B.f(2)\n"
                 "USING A.B\n"
                 "PRINT f(3)",
                 " 6\n"
                 " 9\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  ENUM E\n"
                 "    red\n"
                 "    green\n"
                 "  END ENUM\n"
                 "END NAMESPACE\n"
                 "PRINT A.E.green; A.green\n"
                 "DIM e AS A.E = A.E.red\n"
                 "PRINT e",
                 " 1 1\n"
                 " 0\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  CONST n = 4\n"
                 "END NAMESPACE\n"
                 "DIM x(A.n) AS INTEGER\n"
                 "PRINT UBOUND(x)",
                 " 4\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM i AS INTEGER\n"
                 "END NAMESPACE\n"
                 "DIM y AS INTEGER = 9\n"
                 "FOR A.i = 1 TO 3\n"
                 "  PRINT A.i;\n"
                 "NEXT\n"
                 "PRINT\n"
                 "SWAP A.i, y\n"
                 "PRINT A.i; y",
                 " 1 2 3\n"
                 " 9 4\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  FUNCTION f() AS INTEGER\n"
                 "    RETURN 7\n"
                 "  END FUNCTION\n"
                 "END NAMESPACE\n"
                 "PRINT A.f; A.f()",
                 " 7 7\n"));
    CHECK(stops("SUB p()\n"
                "  PRINT ..q\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_SYMBOL, 2));
    CHECK(prints("DIM SHARED x AS INTEGER = 1\n"
                 "SUB p()\n"
                 "  DIM x AS INTEGER = 2\n"
                 "  PRINT x; ..x\n"
                 "END SUB\n"
                 "p",
                 " 2 1\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  FUNCTION fact(n AS INTEGER) AS INTEGER\n"
                 "    IF n <= 1 THEN RETURN 1\n"
                 "    RETURN n * fact(n - 1)\n"
                 "  END FUNCTION\n"
                 "END NAMESPACE\n"
                 "PRINT A.fact(5)",
                 " 120\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER = 3\n"
                 "  SUB p()\n"
                 "    DIM x AS INTEGER = 4\n"
                 "    PRINT x\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p\n"
                 "PRINT A.x",
                 " 4\n"
                 " 3\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "  OPERATOR + (a AS T, b AS T) AS T\n"
                 "    DIM r AS T\n"
                 "    r.v = a.v + b.v\n"
                 "    RETURN r\n"
                 "  END OPERATOR\n"
                 "END NAMESPACE\n"
                 "DIM x AS A.T, y AS A.T\n"
                 "x.v = 1 : y.v = 2\n"
                 "DIM z AS A.T = x + y\n"
                 "PRINT z.v",
                 " 3\n"));
    CHECK(prints("SUB p()\n"
                 "  PRINT \"g\"\n"
                 "END SUB\n"
                 "NAMESPACE A\n"
                 "  SUB p()\n"
                 "    PRINT \"a\"\n"
                 "    ..p\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "A.p",
                 "a\n"
                 "g\n"));
    CHECK(stops("NAMESPACE A\n"
                "  CONST c = 1\n"
                "END NAMESPACE\n"
                "NAMESPACE B\n"
                "  CONST c = 2\n"
                "END NAMESPACE\n"
                "USING A, B\n"
                "PRINT c",
                BASIC_ERR_AMBIGUOUS_SYMBOL, 8));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM x AS INTEGER\n"
                 "END NAMESPACE\n"
                 "A.x = 4\n"
                 "A.x += 1\n"
                 "PRINT A.x",
                 " 5\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM arr(2) AS INTEGER = {5, 6, 7}\n"
                 "END NAMESPACE\n"
                 "PRINT A.arr(1); UBOUND(A.arr)",
                 " 6 2\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "  SUB p(x AS T)\n"
                 "    PRINT x.v\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "DIM x AS A.T\n"
                 "x.v = 8\n"
                 "A.p x",
                 " 8\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DECLARE SUB p()\n"
                 "END NAMESPACE\n"
                 "NAMESPACE A\n"
                 "  CONST c = 5\n"
                 "END NAMESPACE\n"
                 "SUB A.p()\n"
                 "  PRINT c\n"
                 "END SUB\n"
                 "A.p",
                 " 5\n"));
    CHECK(stops("NAMESPACE A\n"
                "  NAMESPACE B\n"
                "    DIM x AS INTEGER = 1\n"
                "  END NAMESPACE\n"
                "END NAMESPACE\n"
                "PRINT A.x",
                BASIC_ERR_UNDEFINED_SYMBOL, 6));
    CHECK(stops("DIM n AS INTEGER = 3\n"
                "NAMESPACE A\n"
                "  DIM arr(n) AS INTEGER\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 3));
    CHECK(stops("PRINT .x",
                BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(stops("PRINT ..x",
                BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(stops("DIM x AS INTEGER\n"
                "PRINT .x",
                BASIC_ERR_UNDEFINED_SYMBOL, 2));
    CHECK(prints("DIM SHARED x AS INTEGER = 3\n"
                 "PRINT .x; ..x",
                 " 3 3\n"));
    CHECK(stops("SUB p()\n"
                "PRINT .q\n"
                "END SUB",
                BASIC_ERR_UNDEFINED_SYMBOL, 2));
    CHECK(prints("CONST c = 2\n"
                 "PRINT .c",
                 " 2\n"));
}

/**
 * A field of an operation's record, with fbc's results: (a + b).x and
 * (-a).x when an OPERATOR makes the record, a member procedure called on
 * it, WITH a + b; fbc's errors after an operation on numbers and for a
 * field the record does not have. ABS(r).x is a field of the record the
 * OPERATOR makes, where fbc fails (docs/freebasic-bugs.md).
 */
static void test_operator_results(void) {
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "PRINT (x + y).v",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                "PRINT (-x).v; ABS(-x).v",
                 "-1 1\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "PRINT ((x + y) + x).v",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "DIM n AS INTEGER = (x + y).v * 2\n"
                 "PRINT n",
                 " 6\n"));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR + (x AS T, y AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = x.v + y.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR - (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = -x.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR ABS (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = ABS(x.v)\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "DIM x AS T, y AS T\n"
                "x.v = 1 : y.v = 2\n"
                "PRINT (x + y).w",
                BASIC_ERR_ELEMENT_NOT_DEFINED, 21));
    CHECK(stops("DIM a AS INTEGER = 1\n"
                "PRINT (a + 1).v",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR + (x AS T, y AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = x.v + y.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR - (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = -x.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR ABS (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = ABS(x.v)\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "DIM x AS T, y AS T\n"
                "x.v = 1 : y.v = 2\n"
                "PRINT (x * y).v",
                BASIC_ERR_TYPE_MISMATCH, 21));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "WITH x + y\n"
                 "  PRINT .v\n"
                 "END WITH",
                 " 3\n"));
    CHECK(prints("TYPE U\n"
                 "  v AS INTEGER\n"
                 "  DECLARE FUNCTION twice() AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION U.twice() AS INTEGER\n"
                 "  RETURN v * 2\n"
                 "END FUNCTION\n"
                 "OPERATOR + (x AS U, y AS U) AS U\n"
                 "  DIM r AS U\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM a AS U, b AS U\n"
                 "a.v = 3 : b.v = 4\n"
                 "PRINT (a + b).twice()",
                 " 14\n"));
    CHECK(stops("PRINT LEFT(\"ab\", 1).x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR + (x AS T, y AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = x.v + y.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR - (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = -x.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR ABS (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = ABS(x.v)\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "DIM x AS T, y AS T\n"
                "x.v = 1 : y.v = 2\n"
                "PRINT (x = y).v",
                BASIC_ERR_TYPE_MISMATCH, 21));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "PRINT (-x).v",
                 "-1\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                "PRINT ABS(-x).v",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                "PRINT ABS(x).v",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "DIM z AS T = -x\n"
                 "PRINT z.v",
                 "-1\n"));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR + (x AS T, y AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = x.v + y.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR - (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = -x.v\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "OPERATOR ABS (x AS T) AS T\n"
                "  DIM r AS T\n"
                "  r.v = ABS(x.v)\n"
                "  RETURN r\n"
                "END OPERATOR\n"
                "DIM x AS T, y AS T\n"
                "x.v = 1 : y.v = 2\n"
                "PRINT (+x).v",
                BASIC_ERR_TYPE_MISMATCH, 21));
    CHECK(stops("DIM a AS INTEGER = 1\n"
                "PRINT (-a).v",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM a AS INTEGER = 1\n"
                "PRINT ABS(a).v",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = x.v + y.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR - (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = -x.v\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "OPERATOR ABS (x AS T) AS T\n"
                 "  DIM r AS T\n"
                 "  r.v = ABS(x.v)\n"
                 "  RETURN r\n"
                 "END OPERATOR\n"
                 "DIM x AS T, y AS T\n"
                 "x.v = 1 : y.v = 2\n"
                 "WITH -x\n"
                 "  PRINT .v\n"
                 "END WITH",
                 "-1\n"));
    CHECK(stops("DIM a AS INTEGER\n"
                "WITH a + 1\n"
                "END WITH",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
}

/**
 * Corners of FreeBASIC, with fbc's results: RGB and RGBA as fbc's macros
 * (with the alpha byte), a name and ":" that calls a SUB declared above,
 * UBOUND and LBOUND of a dimension that is not there, TYPE(...) taking
 * its TYPE from where its value goes, and TYPE names that are keywords.
 */
static void test_fbc_corners(void) {
    CHECK(prints("PRINT RGB(1, 2, 3)",
                 "4278256131\n"));
    CHECK(prints("PRINT HEX(RGB(255, 0, 128))",
                 "FFFF0080\n"));
    CHECK(prints("DIM c AS ULONG = RGB(10, 20, 30)\n"
                 "PRINT c AND &HFFFFFF",
                 " 660510\n"));
    CHECK(prints("DIM n AS INTEGER = RGB(1, 2, 3)\n"
                 "PRINT n",
                 " 4278256131\n"));
    CHECK(prints("DIM n AS LONG = RGB(1, 2, 3)\n"
                 "PRINT n",
                 "-16711165\n"));
    CHECK(prints("PRINT RGB(256, -1, 3.7)",
                 "4278255364\n"));
    CHECK(prints("PRINT RGB(\"a\", 2, 3)",
                 "4278190595\n"));
    CHECK(prints("PRINT LEN(RGB(1,2,3))",
                 " 4\n"));
    CHECK(prints("PRINT RGB(1, 2, 3) + 1",
                 " 4278256132\n"));
    CHECK(prints("PRINT -RGB(0, 0, 0)",
                 "-4278190080\n"));
    CHECK(prints("SUB p\n"
                 "  PRINT \"called\"\n"
                 "END SUB\n"
                 "p: p",
                 "called\n"
                 "called\n"));
    CHECK(prints("SUB p\n"
                 "  PRINT \"called\"\n"
                 "END SUB\n"
                 "p:\n"
                 "PRINT \"after\"",
                 "called\n"
                 "after\n"));
    CHECK(prints("DIM p AS INTEGER\n"
                 "p: PRINT \"lbl\"",
                 "lbl\n"));
    CHECK(prints("p: PRINT \"lbl\"\n"
                 "SUB p\n"
                 "  PRINT \"called\"\n"
                 "END SUB",
                 "lbl\n"));
    CHECK(prints("SUB p(n AS INTEGER = 4)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "p:",
                 " 4\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "  PRINT \"f\"\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "f:",
                 "f\n"));
    CHECK(prints("SUB p\n"
                 "  PRINT \"called\"\n"
                 "END SUB\n"
                 "SUB q\n"
                 "  p:\n"
                 "END SUB\n"
                 "q",
                 "called\n"));
    CHECK(prints("SUB p\n"
                 "  PRINT \"called\"\n"
                 "END SUB\n"
                 "IF 1 THEN p: PRINT \"x\"",
                 "called\n"
                 "x\n"));
    CHECK(prints("SUB p\n"
                 "  PRINT \"called\"\n"
                 "END SUB\n"
                 "   p:   \n"
                 "PRINT \"b\"",
                 "called\n"
                 "b\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "PRINT UBOUND(a, 0); LBOUND(a, 0)",
                 " 2 1\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "PRINT UBOUND(a, 3); LBOUND(a, 3)",
                 "-1 0\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "PRINT UBOUND(a, -1); LBOUND(a, -1)",
                 "-1 0\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "DIM d AS INTEGER = 0\n"
                 "PRINT UBOUND(a, d); LBOUND(a, d)",
                 " 2 1\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "DIM d AS INTEGER = 7\n"
                 "PRINT UBOUND(a, d); LBOUND(a, d)",
                 "-1 0\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "PRINT UBOUND(a, 0); LBOUND(a, 0); UBOUND(a, 1); LBOUND(a, 1)",
                 " 0 1-1 0\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "PRINT UBOUND(a); LBOUND(a)",
                 "-1 0\n"));
    CHECK(prints("DIM a(2 TO 4) AS INTEGER\n"
                 "PRINT UBOUND(a, 0); LBOUND(a, 0); UBOUND(a, 1); UBOUND(a, 2); LBOUND(a, 2)",
                 " 1 1 4-1 0\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "DIM d AS INTEGER = -3\n"
                 "PRINT UBOUND(a, d); LBOUND(a, d)",
                 "-1 0\n"));
    CHECK(prints("DIM a(1 TO 3, 5) AS INTEGER\n"
                 "PRINT UBOUND(a, 2.6)",
                 "-1\n"));
    CHECK(prints("LOCATE 100, 100\n"
                 "PRINT \"x\"",
                 "x\n"));
    CHECK(prints("LOCATE 0, 0\n"
                 "PRINT \"x\"",
                 "x\n"));
    CHECK(prints("LOCATE -1\n"
                 "PRINT \"x\"",
                 "x\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "x = TYPE(1, 2)\n"
                 "PRINT x.a; x.b",
                 " 1 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T = TYPE(1, 2)\n"
                 "PRINT x.a; x.b",
                 " 1 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(y AS T)\n"
                 "  PRINT y.a\n"
                 "END SUB\n"
                 "p TYPE(5, 6)",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION f() AS T\n"
                 "  RETURN TYPE(3, 4)\n"
                 "END FUNCTION\n"
                 "PRINT f().b",
                 " 4\n"));
    CHECK(prints("TYPE PRINT\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s(v AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(v AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE PROPERTY p(v AS INTEGER)\n"
                 "  DECLARE PROPERTY p AS INTEGER\n"
                 "END TYPE\n"
                 "PROPERTY T.p(v AS INTEGER)\n"
                 "END PROPERTY\n"
                 "PROPERTY T.p AS INTEGER\n"
                 "  RETURN 1\n"
                 "END PROPERTY",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(v AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(v AS INTEGER)\n"
                 "END CONSTRUCTOR",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s(x AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(x AS INTEGER)\n"
                 "  DIM v AS INTEGER\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE STATIC SUB s(v AS INTEGER)\n"
                 "END TYPE\n"
                 "STATIC SUB T.s(v AS INTEGER)\n"
                 "  PRINT v\n"
                 "END SUB\n"
                 "T.s 4",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s(V AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(V AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s(w AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(v AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "  FOR v AS INTEGER = 1 TO 2\n"
                 "  NEXT\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE OPERATOR LET(v AS INTEGER)\n"
                 "END TYPE\n"
                 "OPERATOR T.LET(v AS INTEGER)\n"
                 "END OPERATOR",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE FUNCTION f(v AS INTEGER) AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION T.f(v AS INTEGER) AS INTEGER\n"
                 "  RETURN v\n"
                 "END FUNCTION",
                 ""));
    CHECK(prints("TYPE B\n"
                 "  v AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE T EXTENDS B\n"
                 "  w AS INTEGER\n"
                 "  DECLARE SUB s(v AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(v AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER\n"
                 "n = TYPE(5)\n"
                 "PRINT n",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM s AS STRING\n"
                 "s = TYPE(\"a\")\n"
                 "PRINT s",
                 "a\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER = TYPE(7)\n"
                 "PRINT n",
                 " 7\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS DOUBLE = TYPE(7.5)\n"
                 "PRINT n",
                 " 7.5\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "FUNCTION f() AS INTEGER\n"
                 "  RETURN TYPE(3)\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER\n"
                 "n += TYPE(2)\n"
                 "PRINT n",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "SUB p(n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "p TYPE(4)",
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER\n"
                 "n = TYPE(1) + 1\n"
                 "PRINT n",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "x = TYPE(1)\n"
                 "PRINT x.a; x.b",
                 " 1 0\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "x = TYPE(1) \n"
                 "PRINT x.a",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS BYTE\n"
                 "n = TYPE(300)\n"
                 "PRINT n",
                 " 44\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT TYPE<T>(1, 2).b",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER\n"
                 "n = (TYPE(5))\n"
                 "PRINT n",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "x = (TYPE(1, 2))\n"
                 "PRINT x.a",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "SWAP x, x\n"
                 "x = IIF(1, TYPE(1, 2), x)",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER = 3\n"
                 "n = TYPE(n * 2)\n"
                 "PRINT n",
                 " 6\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM a(2) AS INTEGER\n"
                 "a(1) = TYPE(9)\n"
                 "PRINT a(1)",
                 " 9\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "x.a = TYPE(9)\n"
                 "PRINT x.a",
                 " 9\n"));
    CHECK(prints("PRINT CAST(INTEGER, \"x\")",
                 " 0\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS BYTE\n"
                 "n = TYPE(300) + 0\n"
                 "PRINT n",
                 " 44\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM n AS INTEGER\n"
                 "n = TYPE(2.5) * 2\n"
                 "PRINT n",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T\n"
                 "  a = 4\n"
                 "END CONSTRUCTOR\n"
                 "DIM x AS T\n"
                 "x = TYPE<T>()\n"
                 "PRINT x.a\n"
                 "x = TYPE()\n"
                 "PRINT x.a",
                 " 4\n"
                 " 4\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  STATIC c AS INTEGER\n"
                 "  DECLARE SUB s(c AS INTEGER)\n"
                 "END TYPE\n"
                 "DIM T.c AS INTEGER\n"
                 "SUB T.s(c AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  STATIC c AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "DIM T.c AS INTEGER\n"
                 "SUB T.s()\n"
                 "  DIM c AS INTEGER\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "END TYPE\n"
                 "SUB T.m()\n"
                 "END SUB\n"
                 "SUB other(m AS INTEGER)\n"
                 "  PRINT m\n"
                 "END SUB\n"
                 "other 3",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(t AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(t AS INTEGER)\n"
                 "END CONSTRUCTOR",
                 ""));
    CHECK(prints("TYPE B\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "END TYPE\n"
                 "SUB B.m()\n"
                 "END SUB\n"
                 "TYPE T EXTENDS B\n"
                 "  w AS INTEGER\n"
                 "  DECLARE SUB s(m AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.s(m AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB m()\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.m()\n"
                 "END SUB\n"
                 "SUB T.s()\n"
                 "  m: PRINT 1\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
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
                 "  DIM t AS INTEGER\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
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
                 "  DIM u AS INTEGER\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s(x AS INTEGER)\n"
                 "END TYPE\n"
                 "TYPE U\n"
                 "  w AS INTEGER\n"
                 "  DECLARE SUB q()\n"
                 "END TYPE\n"
                 "SUB U.q()\n"
                 "END SUB\n"
                 "SUB T.s(t AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE SUB s(x AS INTEGER)\n"
                 "END TYPE\n"
                 "TYPE U\n"
                 "  w AS INTEGER\n"
                 "  DECLARE SUB q()\n"
                 "END TYPE\n"
                 "SUB U.q()\n"
                 "END SUB\n"
                 "SUB T.s(u AS INTEGER)\n"
                 "END SUB",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(t AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(t AS INTEGER)\n"
                 "  DIM q AS INTEGER = t\n"
                 "END CONSTRUCTOR\n"
                 "DIM x AS T = T(4)\n"
                 "PRINT x.v",
                 " 0\n"));
    CHECK(prints("SUB f(a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "f((5))",
                 " 5\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER = 3\n"
                 "END TYPE\n"
                 "DIM x AS T = TYPE<T>()\n"
                 "PRINT x.a",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM x AS T\n"
                 "x = TYPE()\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE U\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "TYPE T\n"
                 "  u AS U\n"
                 "END TYPE\n"
                 "DIM x AS T = TYPE<T>()\n"
                 "PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("TYPE PRINT\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS PRINT\n"
                 "x.a = 3\n"
                 "PRINT x.a",
                 " 3\n"));
    CHECK(prints("TYPE LEN\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE CLS\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS CLS\n"
                 "x.a = 4\n"
                 "PRINT x.a",
                 " 4\n"));
    CHECK(prints("TYPE INPUT\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE PRINT AS INTEGER\n"
                 "DIM n AS PRINT = 3\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("TYPE MID\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE CHR\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE COLOR\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE OPEN\n"
                 "  a AS INTEGER\n"
                 "END TYPE",
                 ""));
    CHECK(prints("TYPE AS INTEGER x\n"
                 "DIM n AS x = 3\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("PRINT RGB(1, 2, 3); \"|\"; 5UL; \"|\"; CULNG(7); \"|\"",
                 "4278256131|5|7|\n"));

    /* Colours in graphics modes keep fbc's alpha byte at 32 bits. */
    CHECK(prints("SCREENRES 64, 64, 32\nPRINT POINT(1, 1)\nPSET (1, 1)\nPRINT POINT(1, 1)\nCLS\n"
                 "PRINT POINT(1, 1)",
                 "<GFX 64x64x32><MODE 1><FFFFFFFF/FF000000>4278190080\n4294967295\n<CLS>"
                 "4278190080\n"));
    CHECK(prints("SCREENRES 64, 64, 32\nPSET (1, 1), RGB(1, 2, 3)\nPSET (2, 1), &H010203\n"
                 "PRINT POINT(1, 1); POINT(2, 1); POINT(3, 1)",
                 "<GFX 64x64x32><MODE 1><FFFFFFFF/FF000000>4278256131660514278190080\n"));
    CHECK(prints("SCREENRES 64, 64, 16\nPSET (1, 1), RGB(255, 255, 255)\n"
                 "PRINT POINT(1, 1); POINT(3, 1)",
                 "<GFX 64x64x16><MODE 1><FFFFFF/000000>167772150\n"));
    CHECK(prints("SCREENRES 64, 64, 8\nPSET (1, 1), RGB(1, 2, 3)\nPSET (2, 1), 300\n"
                 "PRINT POINT(1, 1); POINT(2, 1)",
                 "<GFX 64x64x8><MODE 1><00000F/000000>344\n"));
    CHECK(prints("SCREENRES 64, 64, 32\nPSET (1, 1), -1\nPRINT POINT(1, 1)",
                 "<GFX 64x64x32><MODE 1><FFFFFFFF/FF000000>4294967295\n"));
}

/**
 * ERASE: fixed arrays cleared, others freed, as fbc does.
 */
static void test_erase(void) {
    CHECK(prints("DIM a(3) AS INTEGER\n"
                 "a(1) = 5\n"
                 "ERASE a\n"
                 "PRINT a(1); UBOUND(a)",
                 " 0 3\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "REDIM a(3)\n"
                 "a(1) = 5\n"
                 "ERASE a\n"
                 "PRINT UBOUND(a); LBOUND(a)",
                 "-1 0\n"));
    CHECK(prints("DIM s(2) AS STRING\n"
                 "s(0) = \"x\"\n"
                 "ERASE s\n"
                 "PRINT \"[\" + s(0) + \"]\"; UBOUND(s)",
                 "[] 2\n"));
    CHECK(prints("DIM a(2) AS INTEGER, b() AS DOUBLE\n"
                 "REDIM b(1)\n"
                 "a(0) = 1\n"
                 "ERASE a, b\n"
                 "PRINT a(0); UBOUND(b)",
                 " 0-1\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "REDIM a(2)\n"
                 "a(2) = 7\n"
                 "ERASE a\n"
                 "REDIM a(1 TO 3)\n"
                 "PRINT a(2); LBOUND(a); UBOUND(a)",
                 " 0 1 3\n"));
    CHECK(prints("SUB p (a() AS INTEGER)\n"
                 "  ERASE a\n"
                 "END SUB\n"
                 "DIM a() AS INTEGER\n"
                 "REDIM a(4)\n"
                 "p a()\n"
                 "PRINT UBOUND(a)",
                 "-1\n"));
    CHECK(prints("SUB p (a() AS INTEGER)\n"
                 "  ERASE a\n"
                 "END SUB\n"
                 "DIM a(4) AS INTEGER\n"
                 "a(1) = 3\n"
                 "p a()\n"
                 "PRINT UBOUND(a); a(1)",
                 " 4 0\n"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR ()\n"
                 "  DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T ()\n"
                 "  n = 5\n"
                 "  PRINT \"c\";\n"
                 "END CONSTRUCTOR\n"
                 "DESTRUCTOR T ()\n"
                 "  PRINT \"d\";\n"
                 "END DESTRUCTOR\n"
                 "DIM a(1) AS T\n"
                 "a(0).n = 1\n"
                 "ERASE a\n"
                 "PRINT\n"
                 "PRINT a(0).n",
                 "ccddcc\n"
                 " 5\n"
                 "dd"));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "  DECLARE DESTRUCTOR ()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T ()\n"
                 "  PRINT \"d\";\n"
                 "END DESTRUCTOR\n"
                 "DIM a() AS T\n"
                 "REDIM a(2)\n"
                 "ERASE a\n"
                 "PRINT\n"
                 "PRINT UBOUND(a)",
                 "ddd\n"
                 "-1\n"));
    CHECK(prints("DIM a() AS INTEGER\n"
                 "ERASE a\n"
                 "ERASE a\n"
                 "PRINT UBOUND(a)",
                 "-1\n"));
    CHECK(prints("DIM a(1, 2) AS INTEGER\n"
                 "a(1, 2) = 3\n"
                 "ERASE a\n"
                 "PRINT a(1, 2); UBOUND(a, 2)",
                 " 0 2\n"));
    CHECK(prints("DIM SHARED a() AS INTEGER\n"
                 "SUB p\n"
                 "  ERASE a\n"
                 "END SUB\n"
                 "REDIM a(3)\n"
                 "p\n"
                 "PRINT UBOUND(a)",
                 "-1\n"));
    CHECK(prints("SUB p\n"
                 "  STATIC a(2) AS INTEGER\n"
                 "  a(1) += 1\n"
                 "  PRINT a(1);\n"
                 "  ERASE a\n"
                 "END SUB\n"
                 "p\n"
                 "p",
                 " 1 1"));
    CHECK(prints("DIM a(3) AS INTEGER\n"
                 "ERASE a\n"
                 "a(3) = 2\n"
                 "PRINT a(3)",
                 " 2\n"));
    CHECK(prints("REDIM a(2) AS INTEGER\n"
                 "a(1) = 1\n"
                 "ERASE a\n"
                 "REDIM PRESERVE a(3)\n"
                 "PRINT a(1); UBOUND(a)",
                 " 0 3\n"));
    CHECK(prints("TYPE V\n"
                 "  x AS INTEGER\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM w(2) AS V\n"
                 "w(1).x = 3\n"
                 "w(1).s = \"q\"\n"
                 "ERASE w\n"
                 "PRINT w(1).x; \"[\" + w(1).s + \"]\"",
                 " 0[]\n"));
    CHECK(prints("TYPE V\n"
                 "  a(3) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM w AS V\n"
                 "w.a(1) = 4\n"
                 "ERASE w.a\n"
                 "PRINT w.a(1)",
                 " 0\n"));
    CHECK(prints("TYPE V\n"
                 "  a(2) AS INTEGER\n"
                 "END TYPE\n"
                 "DIM w(1) AS V\n"
                 "w(1).a(2) = 5\n"
                 "ERASE w(1).a\n"
                 "PRINT w(1).a(2)",
                 " 0\n"));
    CHECK(prints("DIM n AS INTEGER = 3\n"
                 "DIM a(n) AS INTEGER\n"
                 "a(1) = 4\n"
                 "ERASE a\n"
                 "PRINT UBOUND(a); LBOUND(a)",
                 "-1 0\n"));
    CHECK(prints("CONST K = 3\n"
                 "DIM a(1 TO K) AS INTEGER\n"
                 "a(2) = 4\n"
                 "ERASE a\n"
                 "PRINT UBOUND(a); LBOUND(a); a(2)",
                 " 3 1 0\n"));
    CHECK(prints("SUB p\n"
                 "  DIM n AS INTEGER = 2\n"
                 "  DIM a(n) AS STRING\n"
                 "  a(1) = \"x\"\n"
                 "  ERASE a\n"
                 "  PRINT UBOUND(a)\n"
                 "END SUB\n"
                 "p",
                 "-1\n"));
    CHECK(prints("DIM a(2) AS INTEGER\n"
                 "SUB q (b() AS INTEGER)\n"
                 "  PRINT UBOUND(b);\n"
                 "END SUB\n"
                 "ERASE a\n"
                 "q a()\n"
                 "PRINT",
                 " 2\n"));
    CHECK(prints("REDIM a(2) AS INTEGER\n"
                 "ERASE a\n"
                 "PRINT UBOUND(a, 2)",
                 "-1\n"));
}

/**
 * WIDTH as a function and a statement, and PRINT # where no file can take it.
 */
static void test_width(void) {
    CHECK(prints("PRINT WIDTH(#3)",
                 " 1\n"));
    CHECK(prints("PRINT WIDTH(#3, 5): PRINT ERR",
                 " 1\n 0\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1: PRINT WIDTH(#1): WIDTH #1, 12: PRINT WIDTH(#1):"
                 " CLOSE",
                 " 0\n 12\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1: PRINT WIDTH(#1, 7): PRINT WIDTH(#1)",
                 " 0\n 7\n"));
    CHECK(prints("PRINT WIDTH(\"LPT1:\"); WIDTH(\"lpt2:\"); WIDTH(\"PRN:\"); WIDTH(\"COM1:\"); WID"
                 "TH(\"SER:\"); WIDTH(\"XYZ\"); WIDTH(\"AB:\"); WIDTH(\"ABCD:\"); WIDTH(\"\")",
                 " 80 80 80 0 0-1-1 0-1\n"));
    CHECK(prints("PRINT WIDTH(\"xyz\", 7); WIDTH(\"XYZ\"); WIDTH(\"xyz\")",
                 " 0 7 7\n"));
    CHECK(prints("PRINT WIDTH(LPRINT 30); WIDTH(\"LPT1:\")",
                 " 0 30\n"));
    CHECK(prints("WIDTH LPRINT 40: PRINT WIDTH(\"lpt1:\")",
                 " 40\n"));
    CHECK(prints("WIDTH \"COM2:\", 9: PRINT WIDTH(\"com2:\")",
                 " 9\n"));
    CHECK(prints("PRINT WIDTH(80, 25); WIDTH(, 25); WIDTH(80)",
                 " 0 0 0\n"));
    CHECK(prints("ERR = 5: WIDTH 80: PRINT ERR",
                 " 0\n"));
    CHECK(prints("WIDTH 80, 25: PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("WIDTH , 25: PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("WIDTH \"XYZ\", 5: PRINT WIDTH(\"XYZ\")",
                 " 5\n"));
    CHECK(prints("PRINT #0, \"a\"; TAB(5); \"b\"",
                 "ab\n"));
    CHECK(prints("PRINT #7, \"a\": PRINT ERR",
                 " 1\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1: CLOSE: OPEN \"t.txt\" FOR INPUT AS #1: PRINT #1"
                 ", \"a\": PRINT ERR",
                 " 3\n"));
    CHECK(prints("PRINT #7, USING \"#\"; 5: PRINT ERR",
                 " 0\n"));
    CHECK(prints("WRITE #7, 5: PRINT ERR",
                 " 1\n"));
}

/**
 * PRINT USING among other values, its formats from variables and expressions; WRITE's empty values and trailing comma.
 */
static void test_print_using_mixed(void) {
    CHECK(prints("PRINT USING \"#\"; 1 / 0",
                 "%1\n"));
    CHECK(prints("DIM s AS STRING = \"##.##\": PRINT USING s; 1.5; 2.25",
                 " 1.50 2.25\n"));
    CHECK(prints("PRINT USING \"a\" + \"#\"; 3",
                 "a3\n"));
    CHECK(prints("PRINT \"x\"; USING \"#\"; 1;: PRINT \"y\"",
                 "x1y\n"));
    CHECK(prints("PRINT USING \"!\"; \"abc\"; \"def\"",
                 "ad\n"));
    CHECK(prints("PRINT USING \"\\ \\\"; \"abc\"",
                 "abc\n"));
    CHECK(prints("PRINT USING \"\\  \"; \"abc\"",
                 "\n"));
    CHECK(prints("PRINT USING \"& and &\"; \"a\"",
                 "a and \n"));
    CHECK(prints("PRINT USING \"#&#\"; 1; \"z\"; 2",
                 "1z2\n"));
    CHECK(prints("PRINT USING \"_#_&_!\"; 1",
                 "#&!%1\n"));
    CHECK(prints("PRINT USING \"##\"; CINT(7); CLNG(-8); CULNG(9)",
                 " 7-8 9\n"));
    CHECK(prints("PRINT USING \"#####\"; 1e5",
                 "%100000\n"));
    CHECK(prints("PRINT USING \"##.##\"; CSNG(1.005); 1.005",
                 " 1.00 1.01\n"));
    CHECK(prints("PRINT USING \"#.##^^^^\"; CSNG(1e38); 1e-300",
                 "0.10E+390.10E-%299\n"));
    CHECK(prints("ON ERROR GOTO h\nWIDTH #3, 5\nPRINT \"after\"\n"
                 "END\nh:\nPRINT \"err\"; ERR",
                 "err 0\n"));
    CHECK(prints("WRITE 1,: PRINT \"x\"",
                 "1,x\n"));
    CHECK(prints("WRITE ,1",
                 "\t1\n"));
    CHECK(prints("WRITE ,: PRINT \"x\"",
                 "\tx\n"));
    CHECK(prints("WRITE: PRINT \"x\"",
                 "\nx\n"));
    CHECK(prints("OPEN \"t.txt\" FOR OUTPUT AS #1\nWRITE #1,\n"
                 "CLOSE\nPRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("WRITE \"a\", 2.5, -1, TRUE",
                 "\"a\",2.5,-1,true\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n  PRINT \"[f]\";\n"
                 "  RETURN 2\nEND FUNCTION\nWRITE 1, f()",
                 "1,[f]2\n"));

    /* Where fbc goes wrong (docs/freebasic-bugs.md): 0 characters in & and
     * !, and more than 2048 characters of text before a field. */
    CHECK(prints("OPEN \"T.TXT\" FOR OUTPUT AS #1\n"
                 "PRINT #1, USING \"&|!|\\ \\|\"; \"a\" + CHR(0) + \"b\"; CHR(0) + \"c\"; \"d\" + "
                 "CHR(0) + \"e\"\nCLOSE\nOPEN \"T.TXT\" FOR INPUT AS #1\nDIM l AS STRING\n"
                 "LINE INPUT #1, l\nCLOSE\nFOR i AS INTEGER = 1 TO LEN(l)\n"
                 "  PRINT ASC(MID(l, i, 1));\nNEXT",
                 "97098124012410032101124"));
    CHECK(prints("OPEN \"T.TXT\" FOR OUTPUT AS #1\n"
                 "PRINT #1, USING STRING(3000, \"y\") + \"#\"; 5\nCLOSE\n"
                 "OPEN \"T.TXT\" FOR INPUT AS #1\nDIM l AS STRING\nLINE INPUT #1, l\n"
                 "PRINT LEN(l); RIGHT(l, 3)",
                 " 3001yy5\n"));
}

/**
 * PRINT on the screen: TAB, SPC and the comma's zones move the cursor as fbc's do in a
 * console of 80 by 25.
 */
static void test_print_screen(void) {
    CHECK(shows("PRINT \"a\"; TAB(5); \"b\"",
                "a   b\n", 2, 1));
    CHECK(shows("PRINT \"a\"; SPC(3); \"b\"",
                "a   b\n", 2, 1));
    CHECK(shows("PRINT \"abcdef\"; TAB(3); \"b\"",
                "abcdef\n  b\n", 3, 1));
    CHECK(shows("PRINT \"a\",,,,,,\"b\"",
                "a\nb\n", 3, 1));
    CHECK(shows("PRINT WIDTH",
                " 1638480\n", 2, 1));
    CHECK(shows("PRINT SPC(1.7); \"x\"",
                "  x\n", 2, 1));
    CHECK(shows("PRINT \"a\"; TAB(85); \"b\"",
                "a   b\n", 2, 1));
    CHECK(shows("PRINT \"a\"; SPC(170); \"b\"",
                "a\n\n           b\n", 4, 1));
    CHECK(shows("PRINT TAB(0); \"x\"; TAB(-3); \"y\"",
                "\nx\ny\n", 4, 1));
    CHECK(shows("PRINT STRING(80, \"x\"); TAB(3); \"z\"",
                "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
                "\n  z\n", 3, 1));
    CHECK(shows("PRINT STRING(80, \"x\"); SPC(3); \"z\"",
                "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
                "\n   z\n", 3, 1));
    CHECK(shows("PRINT STRING(79, \"x\"); SPC(3); \"z\"",
                "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
                "\n  z\n", 3, 1));
    CHECK(shows("PRINT STRING(70, \"x\"),\"z\"",
                "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\n"
                "z\n", 3, 1));
    CHECK(shows("LOCATE 1,1: PRINT \"xxxxxxx\": LOCATE 1,1: PRINT \"a\"; SPC(3); \"b\"; TAB(7); "
                "\"c\"",
                "axxxbxc\n", 2, 1));
    CHECK(shows("LOCATE 1,1: PRINT \"xxxxxxxxxxxxxxxxxx\": LOCATE 1,1: PRINT \"a\", \"b\"",
                "a             bxxx\n", 2, 1));
    CHECK(shows("PRINT \"a\";: PRINT POS: PRINT \"abc\"; SPC(2);: PRINT POS",
                "a 2\nabc   6\n", 3, 1));
    CHECK(shows("FOR i AS INTEGER = 1 TO 30: PRINT i: NEXT: PRINT \"a\"; TAB(3); \"b\"",
                " 8\n 9\n 10\n 11\n 12\n 13\n 14\n 15\n 16\n"
                " 17\n 18\n 19\n 20\n 21\n 22\n 23\n 24\n"
                " 25\n 26\n 27\n 28\n 29\n 30\na b\n", 25, 1));
    CHECK(shows("LOCATE 25, 75: PRINT \"ab\"; SPC(10); \"c\"",
                "\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n"
                "\n\n                                                                          ab"
                "\n      c\n", 25, 1));
    CHECK(shows("LOCATE 25, 75: PRINT \"ab\"; TAB(3); \"c\"",
                "\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n\n"
                "\n\n                                                                          ab"
                "\n  c\n", 25, 1));
    CHECK(shows("LOCATE 1, 10: PRINT \"a\", \"b\"",
                "         a    b\n", 2, 1));
    CHECK(shows("PRINT TAB(10); \"a\", \"b\"",
                "         a    b\n", 2, 1));
    CHECK(shows("PRINT SPC(10); \"a\", \"b\"",
                "          a   b\n", 2, 1));
    CHECK(shows("LOCATE 1, 75: PRINT \"a\", \"b\"",
                "                                                                          a\n"
                "b\n", 3, 1));
    CHECK(shows("PRINT \"a\"; SPC(0); \"b\"; SPC(-2); \"c\"",
                "cb\n", 2, 1));
    CHECK(shows("PRINT \"abc\"; SPC(-10); \"d\"",
                "abcd\n", 2, 1));
    CHECK(shows("PRINT \"abc\"; TAB(80); \"d\"",
                "abc                                                                            d"
                "\n", 3, 1));
    CHECK(shows("PRINT \"abc\"; TAB(81); \"d\"",
                "abc\nd\n", 3, 1));
    CHECK(shows("PRINT \"abc\"; TAB(160); \"d\"",
                "abc\nd\n", 3, 1));
    CHECK(shows("PRINT TAB(5); TAB(5); \"x\"",
                "    x\n", 2, 1));
    CHECK(shows("PRINT \"a\", TAB(20); \"b\"",
                "a                  b\n", 2, 1));
    CHECK(shows("PRINT USING \"##.##\"; 3.14159; : PRINT \"|\"",
                " 3.14|\n", 2, 1));
    CHECK(shows("PRINT \"a\"; USING \"#.#\"; 2.25; : PRINT \"|\"",
                "a2.3|\n", 2, 1));
    CHECK(shows("PRINT USING \"x # y # z\"; 5;: PRINT \"|\"",
                "x 5 y |\n", 2, 1));
    CHECK(shows("PRINT USING \"abc\";: PRINT \"|\"",
                "abc|\n", 2, 1));
    CHECK(shows("PRINT \"a\"; TAB(5);: PRINT POS",
                "a    5\n", 2, 1));
    CHECK(shows("PRINT , \"a\"",
                "              a\n", 2, 1));
    CHECK(shows("PRINT ,,: PRINT POS",
                "                             29\n", 2, 1));
    CHECK(shows("ERR = 5: PRINT TAB(3);: PRINT ERR",
                "   0\n", 2, 1));
    CHECK(shows("ERR = 5: PRINT SPC(0);: PRINT ERR",
                " 5\n", 2, 1));
    CHECK(shows("ERR = 5: PRINT SPC(-9);: PRINT ERR",
                " 0\n", 2, 1));
    CHECK(shows("ERR = 5: PRINT TAB(-9);: PRINT ERR",
                "\n 0\n", 3, 1));
    CHECK(shows("ERR = 5: PRINT \"abc\"; TAB(-9);: PRINT ERR",
                "abc\n 0\n", 3, 1));
    CHECK(shows("ERR = 5: PRINT \"abc\"; TAB(0);: PRINT ERR",
                "abc\n 0\n", 3, 1));
    CHECK(shows("ERR = 5: PRINT \"abc\"; TAB(2);: PRINT ERR",
                "abc\n  0\n", 3, 1));
    CHECK(shows("DIM n AS INTEGER = 4: PRINT \"a\"; TAB(n * 2); \"b\"; SPC(n); \"c\"",
                "a      b    c\n", 2, 1));
    CHECK(shows("PRINT USING \"\\  \\\"; \"abcdef\"; \"ab\"",
                "abcdab\n", 2, 1));
    CHECK(shows("PRINT SPC(5); USING \"##\"; 7",
                "      7\n", 2, 1));
    CHECK(shows("PRINT USING \"##\"; 7; SPC(3); 8",
                " 7    8\n", 2, 1));
    CHECK(shows("PRINT USING \"##\"; 7; TAB(10); 8",
                " 7        8\n", 2, 1));
    CHECK(shows("PRINT WIDTH(#0)",
                " 80\n", 2, 1));
    CHECK(shows("PRINT WIDTH(\"SCRN:\")",
                " 80\n", 2, 1));
}

/**
 * SUBs written name() CONSTRUCTOR or DESTRUCTOR, which run before and
 * after the program in fbc's order: by priority, the last written first
 * among equals, the destructors the other way round; after END and after
 * an error too, but none once a constructor stops the program; and fbc's
 * errors for where the attribute may not stand.
 */
static void test_module_constructors(void) {
    CHECK(prints("SUB init() CONSTRUCTOR\n"
                 "  PRINT \"init\"\n"
                 "END SUB\n"
                 "SUB done() DESTRUCTOR\n"
                 "  PRINT \"done\"\n"
                 "END SUB\n"
                 "PRINT \"main\"",
                 "init\n"
                 "main\n"
                 "done\n"));
    CHECK(prints("SUB a() CONSTRUCTOR 200\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "SUB b() CONSTRUCTOR 101\n"
                 "  PRINT \"b\"\n"
                 "END SUB\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"\n"
                 "END SUB\n"
                 "SUB d() DESTRUCTOR 200\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "SUB e() DESTRUCTOR 101\n"
                 "  PRINT \"e\"\n"
                 "END SUB\n"
                 "PRINT \"main\"",
                 "b\n"
                 "a\n"
                 "c\n"
                 "main\n"
                 "d\n"
                 "e\n"));
    CHECK(prints("SUB a() CONSTRUCTOR\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "SUB b() CONSTRUCTOR\n"
                 "  PRINT \"b\"\n"
                 "END SUB\n"
                 "SUB x() DESTRUCTOR\n"
                 "  PRINT \"x\"\n"
                 "END SUB\n"
                 "SUB y() DESTRUCTOR\n"
                 "  PRINT \"y\"\n"
                 "END SUB\n"
                 "PRINT \"main\"",
                 "b\n"
                 "a\n"
                 "main\n"
                 "x\n"
                 "y\n"));
    CHECK(stops("SUB a(n AS INTEGER) CONSTRUCTOR\n"
                "END SUB",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("FUNCTION f() AS INTEGER CONSTRUCTOR\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("SUB a() CONSTRUCTOR 50\n"
                "END SUB",
                BASIC_ERR_INVALID_PRIORITY, 1));
    CHECK(stops("SUB a() CONSTRUCTOR 65536\n"
                "END SUB",
                BASIC_ERR_INVALID_PRIORITY, 1));
    CHECK(prints("DIM SHARED n AS INTEGER = 5\n"
                 "SUB a() CONSTRUCTOR\n"
                 "  PRINT n\n"
                 "  n = 7\n"
                 "END SUB\n"
                 "PRINT n",
                 " 5\n"
                 " 7\n"));
    CHECK(prints("SUB d() DESTRUCTOR\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "PRINT \"m\"\n"
                 "END\n"
                 "PRINT \"x\"",
                 "m\n"
                 "d\n"));
    CHECK(stops("DECLARE SUB a() CONSTRUCTOR\n"
                "SUB a() CONSTRUCTOR\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("SUB a() CONSTRUCTOR\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "a",
                 "a\n"
                 "a\n"));
    CHECK(stops("SUB a() STATIC CONSTRUCTOR\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("NAMESPACE N\n"
                 "  SUB a() CONSTRUCTOR\n"
                 "    PRINT \"a\"\n"
                 "  END SUB\n"
                 "END NAMESPACE\n"
                 "PRINT \"m\"",
                 "a\n"
                 "m\n"));
    CHECK(stops("CONST p = 300\n"
                "SUB a() CONSTRUCTOR p\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("SUB a OVERLOAD () CONSTRUCTOR\n"
                 "  PRINT \"a\"\n"
                 "END SUB",
                 "a\n"));
    CHECK(prints("SUB a() CONSTRUCTOR\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "DIM n AS INTEGER = 5\n"
                 "PRINT n",
                 "a\n"
                 " 5\n"));
    CHECK(prints("SUB d() DESTRUCTOR\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "END 3",
                 "d\n"));
    CHECK(prints("SUB d1() DESTRUCTOR 200\n"
                 "  PRINT \"d1\"\n"
                 "END SUB\n"
                 "SUB d2() DESTRUCTOR\n"
                 "  PRINT \"d2\"\n"
                 "END SUB\n"
                 "SUB d3() DESTRUCTOR 101\n"
                 "  PRINT \"d3\"\n"
                 "END SUB\n"
                 "SUB d4() DESTRUCTOR\n"
                 "  PRINT \"d4\"\n"
                 "END SUB\n"
                 "SUB c1() CONSTRUCTOR\n"
                 "  PRINT \"c1\"\n"
                 "END SUB\n"
                 "SUB c2() CONSTRUCTOR 300\n"
                 "  PRINT \"c2\"\n"
                 "END SUB\n"
                 "SUB c3() CONSTRUCTOR\n"
                 "  PRINT \"c3\"\n"
                 "END SUB\n"
                 "SUB c4() CONSTRUCTOR 300\n"
                 "  PRINT \"c4\"\n"
                 "END SUB\n"
                 "PRINT \"m\"",
                 "c4\n"
                 "c2\n"
                 "c3\n"
                 "c1\n"
                 "m\n"
                 "d2\n"
                 "d4\n"
                 "d1\n"
                 "d3\n"));
    CHECK(prints("SUB a() CONSTRUCTOR STATIC\n"
                 "  PRINT \"a\"\n"
                 "END SUB",
                 "a\n"));
    CHECK(stops("SUB a() EXPORT CONSTRUCTOR\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SUB a() CONSTRUCTOR EXPORT\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("SUB a() CONSTRUCTOR DESTRUCTOR\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("SUB a() CONSTRUCTOR 65535\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "SUB b() DESTRUCTOR 101\n"
                 "  PRINT \"b\"\n"
                 "END SUB",
                 "a\n"
                 "b\n"));
    CHECK(prints("SUB a() CONSTRUCTOR &h100\n"
                 "  PRINT \"a\"\n"
                 "END SUB",
                 "a\n"));
    CHECK(stops("SUB a() CONSTRUCTOR 150.5\n"
                "  PRINT \"a\"\n"
                "END SUB",
                BASIC_ERR_INVALID_PRIORITY, 1));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE SUB m()\n"
                "END TYPE\n"
                "SUB T.m() CONSTRUCTOR\n"
                "END SUB",
                BASIC_ERR_SYNTAX, 5));
    CHECK(prints("SUB a CONSTRUCTOR\n"
                 "  PRINT \"a\"\n"
                 "END SUB",
                 "a\n"));
    CHECK(prints("DIM SHARED n AS INTEGER\n"
                 "SUB d() DESTRUCTOR\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "n = 4",
                 " 4\n"));
    CHECK(prints("SUB a() CONSTRUCTOR 150\n"
                 "  PRINT \"a\"\n"
                 "END SUB\n"
                 "SUB b() CONSTRUCTOR 150\n"
                 "  PRINT \"b\"\n"
                 "END SUB",
                 "b\n"
                 "a\n"));
    CHECK(prints("SUB d() DESTRUCTOR\n"
                 "  PRINT \"d\"\n"
                 "  END 4\n"
                 "END SUB\n"
                 "SUB e() DESTRUCTOR\n"
                 "  PRINT \"e\"\n"
                 "END SUB\n"
                 "PRINT \"m\"",
                 "m\n"
                 "d\n"));
    CHECK(prints("SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"\n"
                 "  END\n"
                 "END SUB\n"
                 "PRINT \"m\"",
                 "c\n"));
    CHECK(prints("SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"\n"
                 "  END\n"
                 "END SUB\n"
                 "SUB d() DESTRUCTOR\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "PRINT \"m\"",
                 "c\n"));
    CHECK(stops("SUB d() DESTRUCTOR\n"
                "  PRINT \"d\"\n"
                "END SUB\n"
                "DIM a(2) AS INTEGER\n"
                "DIM i AS INTEGER = 5\n"
                "PRINT \"m\"\n"
                "a(i) = 1",
                BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 7));
    CHECK(strcmp(machine_output(), "m\nd\n") == 0);
    CHECK(stops("SUB c() CONSTRUCTOR\n"
                "  DIM a(2) AS INTEGER\n"
                "  DIM i AS INTEGER = 5\n"
                "  a(i) = 1\n"
                "END SUB\n"
                "SUB d() DESTRUCTOR\n"
                "  PRINT \"d\"\n"
                "END SUB\n"
                "PRINT \"m\"",
                BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 4));
    CHECK(strcmp(machine_output(), "") == 0);
    CHECK(stops("SUB c() CONSTRUCTOR\n"
                "  PRINT \"c\"\n"
                "  ERROR 5\n"
                "END SUB\n"
                "SUB d() DESTRUCTOR\n"
                "  PRINT \"d\"\n"
                "END SUB\n"
                "PRINT \"m\"",
                BASIC_ERR_ILLEGAL_RESUME, 3));
    CHECK(strcmp(machine_output(), "c\n") == 0);
    CHECK(stops("SUB d() DESTRUCTOR\n"
                "  PRINT \"d\"\n"
                "  ERROR 5\n"
                "END SUB\n"
                "SUB e() DESTRUCTOR\n"
                "  PRINT \"e\"\n"
                "END SUB\n"
                "PRINT \"m\"",
                BASIC_ERR_ILLEGAL_RESUME, 3));
    CHECK(strcmp(machine_output(), "m\nd\n") == 0);
    CHECK(stops("SUB d() DESTRUCTOR\n"
                "  PRINT \"d\"\n"
                "END SUB\n"
                "PRINT \"m\"\n"
                "ERROR 5",
                BASIC_ERR_ILLEGAL_RESUME, 5));
    CHECK(strcmp(machine_output(), "m\nd\n") == 0);
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE STATIC SUB m()\n"
                 "END TYPE\n"
                 "SUB T.m() CONSTRUCTOR\n"
                 "  PRINT \"m\"\n"
                 "END SUB\n"
                 "SUB d() DESTRUCTOR\n"
                 "  DIM n AS INTEGER\n"
                 "  ON ERROR GOTO handler\n"
                 "  n = 1 \\ n\n"
                 "  PRINT \"x\"\n"
                 "  EXIT SUB\n"
                 "handler:\n"
                 "  PRINT \"caught\"\n"
                 "END SUB\n"
                 "PRINT \"main\"",
                 "m\nmain\ncaught\n"));
    CHECK(stops("FUNCTION f() CONSTRUCTOR\n"
                "END FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 1));
}

/**
 * EXTERN "kind" [LIB "name"] ... END EXTERN: its declarations stand as if
 * written without it; what runs may not stand in it, and it may stand only
 * where a NAMESPACE may, as fbc says.
 */
static void test_extern_blocks(void) {
    CHECK(prints("EXTERN \"C\"\n"
                 "  DECLARE SUB p()\n"
                 "END EXTERN\n"
                 "SUB p()\n"
                 "  PRINT \"p\"\n"
                 "END SUB\n"
                 "p",
                 "p\n"));
    CHECK(prints("EXTERN \"C\"\n"
                 "SUB p()\n"
                 "  PRINT \"p\"\n"
                 "END SUB\n"
                 "END EXTERN\n"
                 "p",
                 "p\n"));
    CHECK(prints("EXTERN \"C\"\n"
                 "  DIM x AS INTEGER\n"
                 "END EXTERN\n"
                 "x = 3\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(prints("EXTERN \"C++\"\n"
                 "END EXTERN\n"
                 "EXTERN \"Windows\"\n"
                 "END EXTERN\n"
                 "EXTERN \"Windows-MS\"\n"
                 "END EXTERN\n"
                 "EXTERN \"rtlib\"\n"
                 "END EXTERN\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("EXTERN \"Pascal\"\n"
                "END EXTERN",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("EXTERN \"C\"\n"
                "  PRINT 1\n"
                "END EXTERN",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("SUB q()\n"
                "  EXTERN \"C\"\n"
                "  END EXTERN\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(stops("END EXTERN",
                BASIC_ERR_END_EXTERN_WITHOUT_EXTERN, 1));
    CHECK(stops("IF 1 THEN\n"
                "  EXTERN \"C\"\n"
                "  END EXTERN\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(prints("EXTERN \"C\"\n"
                 "  EXTERN \"C\"\n"
                 "  END EXTERN\n"
                 "END EXTERN",
                 ""));
    CHECK(stops("EXTERN\n"
                "END EXTERN",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(prints("EXTERN \"C\"\n"
                 "  NAMESPACE A\n"
                 "  END NAMESPACE\n"
                 "END EXTERN",
                 ""));
    CHECK(prints("EXTERN \"C\"\n"
                 "  TYPE T\n"
                 "    v AS INTEGER\n"
                 "  END TYPE\n"
                 "END EXTERN\n"
                 "DIM t AS T\n"
                 "t.v = 2\n"
                 "PRINT t.v",
                 " 2\n"));
    CHECK(prints("EXTERN \"c\"\n"
                 "END EXTERN\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("EXTERN \"C\" x\n"
                "END EXTERN",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("EXTERN \"C\"\n"
                "END EXTERN x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("EXTERN \"C\"\n"
                "lbl:\n"
                "END EXTERN",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("EXTERN \"C\"\n"
                "DATA 1\n"
                "END EXTERN",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("EXTERN \"C\"\n"
                "DECLARE SUB p()",
                BASIC_ERR_EXPECTED_END_EXTERN, 1));
    CHECK(prints("NAMESPACE A\n"
                 "  EXTERN \"C\"\n"
                 "  END EXTERN\n"
                 "  EXTERN \"C\" LIB \"m\"\n"
                 "    DIM n AS INTEGER = 4\n"
                 "  END EXTERN\n"
                 "END NAMESPACE\n"
                 "PRINT A.n",
                 " 4\n"));
    CHECK(stops("NAMESPACE A\n"
                "  EXTERN \"C\"\n"
                "    PRINT 1\n"
                "  END EXTERN\n"
                "END NAMESPACE",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 3));
    CHECK(stops("EXTERN \"C\"\n"
                "  NAMESPACE A\n"
                "    PRINT 1\n"
                "  END NAMESPACE\n"
                "END EXTERN",
                BASIC_ERR_ILLEGAL_INSIDE_NAMESPACE, 3));
    CHECK(stops("EXTERN \"C\" LIB 5\n"
                "END EXTERN",
                BASIC_ERR_SYNTAX, 1));
}

/**
 * SHARED variables, which fbc makes before the program runs: the
 * constructors see their starting values, which must be known by then
 * (EXPECTED CONSTANT, VAR-LEN STRINGS CANNOT BE INITIALIZED), and their
 * DIM does not make them again.
 */
static void test_static_shared(void) {
    CHECK(stops("DIM SHARED s AS STRING = \"x\"\n"
                "SUB c() CONSTRUCTOR\n"
                "  PRINT \"[\" & s & \"]\"\n"
                "END SUB\n"
                "PRINT s",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(prints("DIM SHARED d AS DOUBLE = 1.5\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT d\n"
                 "END SUB",
                 " 1.5\n"));
    CHECK(prints("DIM SHARED a(2) AS INTEGER = {1, 2, 3}\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT a(1)\n"
                 "END SUB",
                 " 2\n"));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "  PRINT \"T()\"\n"
                "  v = 4\n"
                "END CONSTRUCTOR\n"
                "DIM SHARED t AS T\n"
                "SUB c() CONSTRUCTOR\n"
                "  PRINT \"c\"; t.v\n"
                "END SUB\n"
                "PRINT \"m\"; t.v",
                BASIC_ERR_DUPLICATED_DEFINITION, 9));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  PRINT \"f\"\n"
                "  RETURN 3\n"
                "END FUNCTION\n"
                "DIM SHARED n AS INTEGER = f()\n"
                "SUB c() CONSTRUCTOR\n"
                "  PRINT \"c\"; n\n"
                "END SUB\n"
                "PRINT \"m\"; n",
                BASIC_ERR_EXPECTED_CONSTANT, 5));
    CHECK(prints("TYPE U\n"
                 "  a AS INTEGER\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "DIM SHARED u AS U = (1, 2)\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT u.b\n"
                 "END SUB",
                 " 2\n"));
    CHECK(prints("DIM SHARED z AS ZSTRING * 5 = \"ab\"\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT z\n"
                 "END SUB",
                 "ab\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "again:\n"
                 "DIM SHARED n AS INTEGER = 5\n"
                 "PRINT n\n"
                 "n = 9\n"
                 "i += 1\n"
                 "IF i < 2 THEN GOTO again",
                 " 5\n"
                 " 9\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "again:\n"
                 "DIM n AS INTEGER = 5\n"
                 "PRINT n\n"
                 "n = 9\n"
                 "i += 1\n"
                 "IF i < 2 THEN GOTO again",
                 " 5\n"
                 " 5\n"));
    CHECK(stops("DIM i AS INTEGER\n"
                "again:\n"
                "DIM SHARED s AS STRING = \"a\"\n"
                "PRINT s\n"
                "s = \"b\"\n"
                "i += 1\n"
                "IF i < 2 THEN GOTO again",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 3));
    CHECK(prints("CONST k = 2\n"
                 "DIM SHARED n AS INTEGER = k * 3\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT n\n"
                 "END SUB",
                 " 6\n"));
    CHECK(prints("DIM SHARED a(2) AS INTEGER\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  a(1) = 7\n"
                 "END SUB\n"
                 "PRINT a(1)",
                 " 7\n"));
    CHECK(prints("DIM SHARED s AS STRING\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  s = \"set\"\n"
                 "END SUB\n"
                 "PRINT s",
                 "set\n"));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE CONSTRUCTOR()\n"
                "END TYPE\n"
                "CONSTRUCTOR T()\n"
                "  PRINT \"T()\"\n"
                "END CONSTRUCTOR\n"
                "DIM SHARED t AS T\n"
                "SUB c() CONSTRUCTOR\n"
                "  t.v = 8\n"
                "  PRINT \"c\"\n"
                "END SUB\n"
                "PRINT t.v",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(prints("DIM SHARED a() AS INTEGER\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  REDIM a(3)\n"
                 "  a(3) = 6\n"
                 "END SUB\n"
                 "PRINT UBOUND(a); a(3)",
                 " 3 6\n"));
    CHECK(prints("DIM SHARED s AS STRING\n"
                 "SUB d() DESTRUCTOR\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "s = \"end\"",
                 "end\n"));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "  DECLARE DESTRUCTOR()\n"
                "END TYPE\n"
                "DESTRUCTOR T()\n"
                "  PRINT \"~T\"\n"
                "END DESTRUCTOR\n"
                "DIM SHARED t AS T\n"
                "SUB d() DESTRUCTOR\n"
                "  PRINT \"d\"\n"
                "END SUB\n"
                "PRINT \"m\"",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(stops("DIM SHARED a AS INTEGER = 2\n"
                "DIM SHARED b AS INTEGER = a\n"
                "SUB c() CONSTRUCTOR\n"
                "  PRINT a; b\n"
                "END SUB",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T()\n"
                 "  PRINT \"T()\"\n"
                 "  v = 4\n"
                 "END CONSTRUCTOR\n"
                 "DIM SHARED tt AS T\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"; tt.v\n"
                 "END SUB\n"
                 "PRINT \"m\"; tt.v",
                 "T()\n"
                 "c 4\n"
                 "m 4\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR()\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T()\n"
                 "  PRINT \"T()\"\n"
                 "END CONSTRUCTOR\n"
                 "DIM SHARED tt AS T\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  tt.v = 8\n"
                 "  PRINT \"c\"\n"
                 "END SUB\n"
                 "PRINT tt.v",
                 "T()\n"
                 "c\n"
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE DESTRUCTOR()\n"
                 "END TYPE\n"
                 "DESTRUCTOR T()\n"
                 "  PRINT \"~T\"\n"
                 "END DESTRUCTOR\n"
                 "DIM SHARED tt AS T\n"
                 "SUB d() DESTRUCTOR\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "PRINT \"m\"",
                 "m\n"
                 "d\n"
                 "~T\n"));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "  PRINT \"f\"\n"
                 "  RETURN 3\n"
                 "END FUNCTION\n"
                 "DIM n AS INTEGER = f()\n"
                 "PRINT n",
                 "f\n"
                 " 3\n"));
    CHECK(prints("DIM s AS STRING = \"x\"\n"
                 "PRINT s",
                 "x\n"));
    CHECK(stops("DIM SHARED s AS STRING = \"\"",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(prints("STATIC n AS INTEGER = 4\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"\n"
                 "END SUB\n"
                 "PRINT n",
                 "c\n"
                 " 4\n"));
    CHECK(stops("IF 1 THEN\n"
                "  DIM SHARED n AS INTEGER = 2\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("TYPE U\n"
                "  s AS STRING\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "DIM SHARED u AS U = (\"a\", 2)\n"
                "PRINT u.s; u.n",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(prints("TYPE U\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM SHARED u AS U\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  u.s = \"q\"\n"
                 "END SUB\n"
                 "PRINT u.s",
                 "q\n"));
    CHECK(prints("CONST k = \"hey\"\n"
                 "DIM SHARED z AS ZSTRING * 8 = k\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT z\n"
                 "END SUB",
                 "hey\n"));
    CHECK(prints("DIM SHARED b AS BOOLEAN = TRUE\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT b\n"
                 "END SUB",
                 "true\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = ABS(-3)\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT n\n"
                 "END SUB",
                 " 3\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = LEN(\"abc\")\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  v AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(n AS INTEGER)\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(n AS INTEGER)\n"
                 "  PRINT \"T\"; n\n"
                 "  v = n\n"
                 "END CONSTRUCTOR\n"
                 "DIM SHARED tt AS T = T(5)\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"; tt.v\n"
                 "END SUB\n"
                 "PRINT \"m\"; tt.v",
                 "T 5\n"
                 "c 5\n"
                 "m 5\n"));
    CHECK(prints("DIM SHARED a(1) AS STRING\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  a(1) = \"w\"\n"
                 "END SUB\n"
                 "PRINT a(1)",
                 "w\n"));
    CHECK(prints("DIM i AS INTEGER\n"
                 "again:\n"
                 "DIM SHARED a(1) AS INTEGER\n"
                 "PRINT a(1)\n"
                 "a(1) = 9\n"
                 "i += 1\n"
                 "IF i < 2 THEN GOTO again",
                 " 0\n"
                 " 9\n"));
    CHECK(prints("REDIM SHARED a(2) AS INTEGER\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT \"c\"; UBOUND(a)\n"
                 "END SUB\n"
                 "PRINT UBOUND(a)",
                 "c-1\n"
                 " 2\n"));
    CHECK(stops("DIM SHARED a(1) AS STRING = {\"a\", \"b\"}",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  RETURN 3\n"
                "END FUNCTION\n"
                "NAMESPACE A\n"
                "  DIM n AS INTEGER = f()\n"
                "END NAMESPACE",
                BASIC_ERR_EXPECTED_CONSTANT, 5));
    CHECK(stops("NAMESPACE A\n"
                "  DIM s AS STRING = \"x\"\n"
                "END NAMESPACE",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(stops("NAMESPACE A\n"
                "  DIM a AS INTEGER = 2\n"
                "  DIM b AS INTEGER = a\n"
                "END NAMESPACE",
                BASIC_ERR_EXPECTED_PERIOD, 2));
    CHECK(stops("DIM SHARED n AS INTEGER = 2\n"
                "DIM SHARED m AS INTEGER = n",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("DIM n AS INTEGER = 2\n"
                "DIM SHARED m AS INTEGER = n",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM SHARED a() AS INTEGER\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  REDIM a(2)\n"
                 "  a(2) = 5\n"
                 "END SUB\n"
                 "DIM SHARED b() AS INTEGER\n"
                 "PRINT UBOUND(a); a(2)",
                 " 2 5\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = 1 + 2 * 3\n"
                 "PRINT n",
                 " 7\n"));
    CHECK(prints("DIM SHARED d AS DOUBLE = SIN(0)\n"
                 "PRINT d",
                 " 0\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = CINT(2.6)\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = -LEN(\"ab\")\n"
                 "PRINT n",
                 "-2\n"));
    CHECK(prints("ENUM E\n"
                 "  x = 4\n"
                 "END ENUM\n"
                 "DIM SHARED n AS INTEGER = x\n"
                 "PRINT n",
                 " 4\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = IIF(1, 2, 3)\n"
                 "PRINT n",
                 " 2\n"));
    CHECK(stops("DIM SHARED n AS INTEGER\n"
                "n = 3\n"
                "SCOPE\n"
                "  DIM SHARED m AS INTEGER = 4\n"
                "END SCOPE\n"
                "PRINT n; m",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 4));
    CHECK(stops("SUB p()\n"
                "  DIM SHARED n AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(stops("TYPE U\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "DIM SHARED u AS U = (\"\")\n"
                "PRINT LEN(u.s)",
                BASIC_ERR_INVALID_DATA_TYPES, 4));
    CHECK(prints("DIM SHARED s AS STRING\n"
                 "PRINT LEN(s)",
                 " 0\n"));
    CHECK(stops("DIM SHARED n AS INTEGER = 2, m AS INTEGER = n",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("DIM SHARED AS INTEGER x = 3, y = x",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("DIM n AS INTEGER = 3\n"
                 "DIM SHARED a(n) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 3\n"));
    CHECK(prints("DIM SHARED a(3) AS INTEGER\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT UBOUND(a)\n"
                 "END SUB",
                 " 3\n"));
    CHECK(prints("DIM SHARED x AS INTEGER = 4\n"
                 "DIM SHARED BYREF r AS INTEGER = x\n"
                 "SUB c() CONSTRUCTOR\n"
                 "  PRINT r\n"
                 "END SUB",
                 " 4\n"));
    CHECK(prints("CONST c = IIF(1, 2, 3)\n"
                 "PRINT c",
                 " 2\n"));
    CHECK(prints("STATIC n AS INTEGER = ABS(-3)\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(prints("SUB p() STATIC\n"
                 "  DIM n AS INTEGER = LEN(\"ab\")\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "p",
                 " 2\n"));
    CHECK(prints("DIM SHARED n AS INTEGER = IIF(0, 2, 3)\n"
                 "PRINT n",
                 " 3\n"));
    CHECK(stops("DIM x AS INTEGER = 1\n"
                "DIM SHARED n AS INTEGER = IIF(x, 2, 3)",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM SHARED n AS INTEGER = ASC(\"A\")\n"
                 "PRINT n",
                 " 65\n"));
    CHECK(prints("DATA IIF(1, 5, 6)\n"
                 "DIM n AS INTEGER\n"
                 "READ n\n"
                 "PRINT n",
                 " 5\n"));
}

/**
 * A character of a string, s[i], a UBYTE, as in fbc: read and written in
 * a STRING, STRING * n or ZSTRING * n, a field or an element, with +=,
 * SWAP, READ and BYREF; fbc's errors after what holds no string; the NUL
 * that ends a string may be read and written; where fbc reads or writes
 * memory past it, OUT OF BOUNDS ARRAY ACCESS.
 */
static void test_string_index(void) {
    CHECK(stops("DIM a AS INTEGER\n"
                "PRINT a[1]",
                BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "PRINT s[1]",
                 "98\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "s[0] = 65\n"
                 "PRINT s; s[2]",
                 "Abc99\n"));
    CHECK(prints("DIM s AS STRING = \"hello\"\n"
                 "FOR i AS INTEGER = 0 TO LEN(s) - 1\n"
                 "  PRINT s[i];\n"
                 "NEXT",
                 "104101108108111"));
    CHECK(stops("PRINT \"abc\"[1]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("FUNCTION f() AS STRING\n"
                "  RETURN \"xyz\"\n"
                "END FUNCTION\n"
                "PRINT f()[0]",
                BASIC_ERR_SYNTAX, 4));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.s = \"ab\"\n"
                 "PRINT t.s[1]\n"
                 "t.s[1] = 67\n"
                 "PRINT t.s",
                 "98\n"
                 "aC\n"));
    CHECK(prints("DIM a(2) AS STRING\n"
                 "a(1) = \"pq\"\n"
                 "PRINT a(1)[1]",
                 "113\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"abcd\"\n"
                 "s[3] = 90\n"
                 "PRINT s; s[0]",
                 "abcZ97\n"));
    CHECK(prints("DIM s AS STRING = CHR(200)\n"
                 "PRINT s[0] + 100; -s[0]",
                 " 300-200\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[0][0]",
                BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(stops("CONST c = \"abc\"\n"
                "PRINT c[1]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[\"a\"]",
                BASIC_ERR_INVALID_ARRAY_INDEX, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[]",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT (s + \"c\")[2]",
                BASIC_ERR_SYNTAX, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "s[0] = \"x\"",
                BASIC_ERR_INVALID_ASSIGNMENT, 2));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "s[0] += 1\n"
                 "PRINT s",
                 "bb\n"));
    CHECK(stops("DIM a(2) AS INTEGER\n"
                "PRINT a(1)[0]",
                BASIC_ERR_EXPECTED_POINTER, 2));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "s[0] = 321\n"
                 "PRINT s[0]",
                 "65\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "DIM n AS INTEGER = 70\n"
                 "SWAP s[0], n\n"
                 "PRINT s; n",
                 "Fb 97\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "PRINT s[2]",
                 "0\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "PRINT IIF(1, s, \"cd\")[1]",
                 "98\n"));
    CHECK(prints("SUB p(BYREF n AS UBYTE)\n"
                 "  n = 66\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"aa\"\n"
                 "p s[1]\n"
                 "PRINT s",
                 "aB\n"));
    CHECK(prints("DIM z AS ZSTRING * 4 = \"abc\"\n"
                 "PRINT z[1]\n"
                 "z[0] = 81\n"
                 "PRINT z",
                 "98\n"
                 "Qbc\n"));
    CHECK(stops("SUB p()\n"
                "END SUB\n"
                "p[0]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(stops("PRINT q[0]",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("TYPE T\n"
                "  v AS INTEGER\n"
                "END TYPE\n"
                "DIM t AS T\n"
                "PRINT t[0]",
                BASIC_ERR_EXPECTED_POINTER, 5));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[0].x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("DIM s AS STRING = \"abcd\"\n"
                 "PRINT s[1.6]; s[1.5]; s[2.5]",
                 "999999\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "READ s[0]\n"
                 "PRINT s\n"
                 "DATA 70",
                 "Fb\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "FOR s[0] = 65 TO 66\n"
                "NEXT",
                BASIC_ERR_EXPECTED_SCALAR_COUNTER, 2));
    CHECK(stops("SUB p(BYREF n AS INTEGER)\n"
                "  n = 66\n"
                "END SUB\n"
                "DIM s AS STRING = \"aa\"\n"
                "p s[1]\n"
                "PRINT s",
                BASIC_ERR_TYPE_MISMATCH, 5));
    CHECK(prints("SUB p(n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "p s[1]",
                 " 98\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "VAR v = s[0]\n"
                 "v = 300\n"
                 "PRINT v",
                 "44\n"));
    CHECK(prints("SUB p OVERLOAD (n AS UBYTE)\n"
                 "  PRINT \"ubyte\"\n"
                 "END SUB\n"
                 "SUB p OVERLOAD (n AS INTEGER)\n"
                 "  PRINT \"integer\"\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "p s[0]",
                 "ubyte\n"));
    CHECK(prints("SUB p(BYVAL t AS STRING)\n"
                 "  t[0] = 90\n"
                 "  PRINT t\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "p s\n"
                 "PRINT s",
                 "Zb\n"
                 "ab\n"));
    CHECK(prints("SUB p(t AS STRING)\n"
                 "  t[0] = 90\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "p s\n"
                 "PRINT s",
                 "Zb\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "DIM t AS STRING = s\n"
                 "t[0] = 90\n"
                 "PRINT s; t",
                 "abZb\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "IF s[0] = ASC(\"a\") THEN PRINT \"yes\"",
                 "yes\n"));
    CHECK(prints("FUNCTION k() AS INTEGER\n"
                 "  PRINT \"k\";\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "s[k()] += 1\n"
                 "PRINT s",
                 "kac\n"));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.s = \"xy\"\n"
                 "WITH t\n"
                 "  PRINT .s[1]\n"
                 "END WITH",
                 "121\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "CONST c = s[0]",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM SHARED s AS STRING\n"
                 "s = \"ab\"\n"
                 "SUB p()\n"
                 "  s[1] = 81\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT s",
                 "aQ\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "DIM t AS STRING\n"
                "t = s[0]",
                BASIC_ERR_INVALID_ASSIGNMENT, 3));
    CHECK(prints("DIM s AS STRING = \"a\"\n"
                 "PRINT s[1]",
                 "0\n"));
    CHECK(stops("DIM a(2) AS STRING\n"
                "PRINT a[0]",
                BASIC_ERR_ARRAY_INDEX_EXPECTED, 2));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "PRINT s [1]",
                 "98\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "s[0]",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(stops("PRINT IIF(1, 2, 3)[0]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "DIM a(s[0] - 96) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 1\n"));
    CHECK(prints("NAMESPACE A\n"
                 "  DIM s AS STRING\n"
                 "END NAMESPACE\n"
                 "A.s = \"hi\"\n"
                 "PRINT A.s[1]",
                 "105\n"));
    CHECK(stops("TYPE T\n"
                "  s AS STRING\n"
                "END TYPE\n"
                "FUNCTION f() AS T\n"
                "  DIM r AS T\n"
                "  r.s = \"qr\"\n"
                "  RETURN r\n"
                "END FUNCTION\n"
                "PRINT f().s[1]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 9));
    CHECK(stops("TYPE T\n"
                "  x AS STRING\n"
                "  DECLARE PROPERTY p() AS STRING\n"
                "END TYPE\n"
                "PROPERTY T.p() AS STRING\n"
                "  RETURN x\n"
                "END PROPERTY\n"
                "DIM t AS T\n"
                "t.x = \"mn\"\n"
                "PRINT t.p[1]",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(stops("TYPE U\n"
                "  x AS INTEGER\n"
                "  DECLARE PROPERTY p() AS STRING\n"
                "END TYPE\n"
                "PROPERTY U.p() AS STRING\n"
                "  RETURN \"mn\"\n"
                "END PROPERTY\n"
                "DIM u1 AS U\n"
                "PRINT u1.p[1]",
                BASIC_ERR_SYNTAX, 9));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[1",
                BASIC_ERR_SYNTAX, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[1, 2]",
                BASIC_ERR_SYNTAX, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT LEFT(s, 2)[0]",
                BASIC_ERR_SYNTAX, 2));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "PRINT (s)[0]",
                 "97\n"));
    CHECK(stops("DIM n AS INTEGER = 1\n"
                "PRINT IIF(n, 2, 3)[0]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM s AS CONST STRING = \"ab\"\n"
                "s[0] = 65",
                BASIC_ERR_CANNOT_MODIFY_CONSTANT, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "s[0] 5",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "s[0].x = 1",
                BASIC_ERR_EXPECTED_EQUAL, 2));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "DIM t AS STRING = \"cd\"\n"
                 "SWAP s[0], t[1]\n"
                 "PRINT s; t",
                 "dbca\n"));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "r.s = \"xy\"\n"
                 "WITH r\n"
                 "  .s[0] = 65\n"
                 "END WITH\n"
                 "PRINT r.s",
                 "Ay\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "s[0] = s[1]\n"
                 "PRINT s",
                 "bb\n"));
    CHECK(prints("DIM s AS STRING * 4 = \"ab\"\n"
                 "PRINT s[3]; s[2]",
                 "00\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT MID(s, 1, 1)[0]",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "r.s = \"ab\"\n"
                 "READ r.s[1]\n"
                 "PRINT r.s\n"
                 "DATA 90",
                 "aZ\n"));
    CHECK(prints("DIM a(1) AS STRING\n"
                 "a(1) = \"pq\"\n"
                 "a(1)[0] = 65\n"
                 "PRINT a(1)",
                 "Aq\n"));
    CHECK(prints("SUB p(BYREF n AS UBYTE)\n"
                 "  n += 1\n"
                 "END SUB\n"
                 "TYPE T\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "r.s = \"ab\"\n"
                 "p r.s[0]\n"
                 "PRINT r.s",
                 "bb\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "s[0] = 65.5\n"
                 "s[1] = 66.5\n"
                 "PRINT s",
                 "BB\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "s[0] = -191\n"
                 "PRINT s",
                 "Ab\n"));
    CHECK(prints("DIM s AS STRING = CHR(255)\n"
                 "PRINT s[0] * 2; s[0] \\ 2",
                 " 510 127\n"));
    CHECK(prints("SUB p(BYVAL n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "p s[0]",
                 " 97\n"));
    CHECK(stops("SUB p(BYREF n AS INTEGER)\n"
                "END SUB\n"
                "DIM s AS STRING = \"ab\"\n"
                "p (s[0])",
                BASIC_ERR_TYPE_MISMATCH, 4));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "IF s[0] = 97 AND s[1] = 98 THEN PRINT \"ok\"",
                 "ok\n"));
    CHECK(prints("DIM a() AS STRING\n"
                 "REDIM a(2)\n"
                 "a(2) = \"zz\"\n"
                 "PRINT a(2)[1]",
                 "122\n"));
    CHECK(stops("FUNCTION f() AS STRING\n"
                "  f = \"ab\"\n"
                "  PRINT f[0]\n"
                "END FUNCTION\n"
                "PRINT f()",
                BASIC_ERR_SYNTAX, 3));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "s[2] = 67\n"
                 "DIM t AS STRING = s\n"
                 "PRINT s; LEN(s); s[2]; t[2]",
                 "ab 2670\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT s[3]",
                BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 2));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "s[-1] = 65",
                BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 2));
    CHECK(stops("DIM s AS STRING * 4 = \"ab\"\n"
                "s[5] = 65",
                BASIC_ERR_OUT_OF_BOUNDS_ARRAY_ACCESS, 2));
    CHECK(prints("DIM s AS STRING\n"
                 "s[0] = 65\n"
                 "PRINT s[0]; LEN(s)",
                 "0 0\n"));
    CHECK(prints("DIM z AS ZSTRING * 6 = \"ab\"\n"
                 "z[3] = 68\n"
                 "PRINT z; LEN(z)\n"
                 "z[2] = 67\n"
                 "PRINT z; LEN(z); z[5]",
                 "ab 2\nabCD 40\n"));
    CHECK(prints("SUB p(BYREF n AS UBYTE, BYREF m AS BYTE)\n"
                 "  n += 1\n"
                 "  m = 90\n"
                 "END SUB\n"
                 "DIM s AS STRING = \"ab\"\n"
                 "DIM t AS STRING = s\n"
                 "p s[0], s[1]\n"
                 "PRINT s; t; s[1]",
                 "bZab90\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "DIM i AS INTEGER\n"
                 "FOR i = 0 TO 2\n"
                 "  s[i] -= 32\n"
                 "NEXT\n"
                 "PRINT s",
                 "ABC\n"));
    CHECK(stops("DIM s AS STRING = \"ab\"\n"
                "PRINT LEFT(s, 2)[0]",
                BASIC_ERR_SYNTAX, 2));
}

/**
 * STOP and SYSTEM end the program as END does, with an optional code.
 */
static void test_stop_system(void) {
    CHECK(prints("PRINT 1\n"
                 "STOP\n"
                 "PRINT 2",
                 " 1\n"));
    CHECK(prints("PRINT 1\n"
                 "SYSTEM\n"
                 "PRINT 2",
                 " 1\n"));
    CHECK(prints("PRINT 1\n"
                 "STOP 3\n"
                 "PRINT 2",
                 " 1\n"));
    CHECK(prints("PRINT 1\n"
                 "SYSTEM(4)\n"
                 "PRINT 2",
                 " 1\n"));
    CHECK(prints("PRINT 1\n"
                 "STOP()\n"
                 "PRINT 2",
                 " 1\n"));
    CHECK(stops("DIM stop AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM x AS INTEGER = SYSTEM",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("STOP \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(stops("STOP 1, 2",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("SUB p\n"
                 "  PRINT 5\n"
                 "  SYSTEM\n"
                 "END SUB\n"
                 "p\n"
                 "PRINT 6",
                 " 5\n"));
    CHECK(stops("TYPE T\n"
                "  DECLARE DESTRUCTOR\n"
                "END TYPE\n"
                "DESTRUCTOR T\n"
                "  PRINT \"d\"\n"
                "END DESTRUCTOR\n"
                "DIM SHARED g AS T\n"
                "SCOPE\n"
                "  DIM t AS T\n"
                "  STOP\n"
                "END SCOPE",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(prints("SUB fin DESTRUCTOR\n"
                 "  PRINT \"fin\"\n"
                 "END SUB\n"
                 "STOP",
                 "fin\n"));
    CHECK(prints("STOP 2.7\n"
                 "PRINT 1",
                 ""));
    CHECK(stops("SUB stop\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("PRINT SYSTEM()",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("VAR SHARED a = 5\n"
                 "SUB p\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(prints("STATIC SHARED b AS INTEGER = 6\n"
                 "SUB p\n"
                 "  PRINT b\n"
                 "END SUB\n"
                 "p",
                 " 6\n"));
    CHECK(prints("STATIC SHARED c(2) AS INTEGER\n"
                 "c(1) = 3\n"
                 "SUB p\n"
                 "  PRINT c(1)\n"
                 "END SUB\n"
                 "p",
                 " 3\n"));
    CHECK(stops("SUB p\n"
                "  VAR SHARED a = 5\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(stops("SUB p\n"
                "  STATIC SHARED a AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(stops("VAR SHARED s = \"hi\"\n"
                "SUB p\n"
                "  PRINT s; LEN(s)\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(stops("DIM n AS INTEGER = 3\n"
                "VAR SHARED a = n\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("VAR SHARED a = 1, b = \"x\"\n"
                "SUB p\n"
                "  PRINT a; b\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(stops("VAR SHARED BYREF r = 5",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(stops("STATIC SHARED x AS INTEGER, y AS STRING = \"q\"\n"
                "SUB p\n"
                "  PRINT x; y\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(stops("SCOPE\n"
                "  VAR SHARED a = 5\n"
                "END SCOPE",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("IF 1 THEN\n"
                "  STATIC SHARED a AS INTEGER\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(prints("STATIC SHARED AS INTEGER k = 4, m\n"
                 "SUB p\n"
                 "  PRINT k; m\n"
                 "END SUB\n"
                 "p",
                 " 4 0\n"));
    CHECK(stops("VAR SHARED a\n",
                BASIC_ERR_EXPECTED_EQUAL, 1));
    CHECK(stops("DIM n AS INTEGER = 3\n"
                "STATIC SHARED a AS INTEGER = n\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("STATIC SHARED a() AS INTEGER\n"
                 "REDIM a(3)\n"
                 "a(3) = 9\n"
                 "SUB p\n"
                 "  PRINT UBOUND(a); a(3)\n"
                 "END SUB\n"
                 "p",
                 " 3 9\n"));
    CHECK(prints("NAMESPACE N\n"
                 "  STATIC SHARED a AS INTEGER = 2\n"
                 "  VAR SHARED b = 3\n"
                 "END NAMESPACE\n"
                 "PRINT N.a; N.b",
                 " 2 3\n"));
    CHECK(stops("FOR i AS INTEGER = 1 TO 2\n"
                "  VAR SHARED z = i\n"
                "  PRINT z\n"
                "NEXT",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(stops("STATIC SHARED BYREF r AS INTEGER = 5",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
}

/**
 * VAR SHARED and STATIC SHARED: the program's variables, seen in its procedures.
 */
static void test_var_static_shared(void) {
    CHECK(stops("DIM SHARED s AS STRING = \"hi\"\n"
                "PRINT s",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 1));
    CHECK(stops("DIM n AS INTEGER = 3\n"
                "DIM SHARED a AS INTEGER = n\n"
                "PRINT a",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM SHARED g AS INTEGER = 4\n"
                 "VAR SHARED BYREF r = g\n"
                 "r = 7\n"
                 "PRINT g",
                 " 7\n"));
    CHECK(prints("DIM SHARED g AS INTEGER = 4\n"
                 "STATIC SHARED BYREF r AS INTEGER = g\n"
                 "r = 8\n"
                 "PRINT g",
                 " 8\n"));
    CHECK(stops("TYPE T\n"
                "  x AS INTEGER\n"
                "END TYPE\n"
                "VAR SHARED t = T(5)\n"
                "SUB p\n"
                "  PRINT t.x\n"
                "END SUB\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(stops("SUB p\n"
                "  PRINT a\n"
                "END SUB\n"
                "p\n"
                "VAR SHARED a = 5\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(stops("SUB p\n"
                "  PRINT b\n"
                "END SUB\n"
                "p\n"
                "STATIC SHARED b AS INTEGER = 6\n"
                "p",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(prints("STATIC SHARED s AS STRING\n"
                 "s = \"z\"\n"
                 "SUB p\n"
                 "  PRINT s\n"
                 "END SUB\n"
                 "p",
                 "z\n"));
    CHECK(stops("STATIC SHARED a AS INTEGER\n"
                "STATIC SHARED a AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("VAR SHARED a = 1\n"
                "DIM a AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("STATIC a AS INTEGER = 2\n"
                "SUB p\n"
                "  PRINT a\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(prints("VAR SHARED d = 2.5\n"
                 "VAR SHARED k = 3\n"
                 "VAR SHARED u = 3UL\n"
                 "SUB p\n"
                 "  PRINT d; k; u\n"
                 "END SUB\n"
                 "p",
                 " 2.5 33\n"));
    CHECK(prints("VAR SHARED a = 1 + 2 * 3\n"
                 "SUB p\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "p",
                 " 7\n"));
    CHECK(prints("CONST c = 4\n"
                 "VAR SHARED a = c\n"
                 "STATIC SHARED b AS DOUBLE = c / 3\n"
                 "SUB p\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "p",
                 " 4 1.333333333333333\n"));
    CHECK(prints("STATIC SHARED z AS ZSTRING * 4 = \"ab\"\n"
                 "SUB p\n"
                 "  PRINT z\n"
                 "END SUB\n"
                 "p",
                 "ab\n"));
    CHECK(prints("VAR SHARED a = 1 : a = 2 : PRINT a",
                 " 2\n"));
    CHECK(stops("DIM SHARED s AS STRING * 3 = \"ab\"\n"
                "VAR SHARED t = s\n"
                "PRINT t",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(stops("STATIC SHARED x AS INTEGER, x AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("VAR SHARED x = 1, x = 2",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("STATIC SHARED SHARED x AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("STATIC SHARED",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("VAR SHARED",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DIM SHARED STATIC x AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "DIM SHARED x AS INTEGER = 5\n"
                 "SUB p\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "DIM SHARED x AS INTEGER\n"
                 "x = 3\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "DIM SHARED x AS LONG",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "DIM x AS INTEGER",
                 ""));
    CHECK(prints("EXTERN x AS INTEGER, y AS STRING\n"
                 "DIM SHARED x AS INTEGER = 1, y AS STRING\n"
                 "y = \"q\"\n"
                 "PRINT x; y",
                 " 1q\n"));
    CHECK(prints("EXTERN AS INTEGER x, y\n"
                 "DIM SHARED AS INTEGER x = 2, y = 3\n"
                 "PRINT x; y",
                 " 2 3\n"));
    CHECK(prints("EXTERN a(3) AS INTEGER\n"
                 "DIM SHARED a(3) AS INTEGER\n"
                 "a(2) = 4\n"
                 "PRINT a(2)",
                 " 4\n"));
    CHECK(stops("EXTERN x AS INTEGER ALIAS \"xx\"\n"
                "DIM SHARED x AS INTEGER = 6\n"
                "PRINT x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SUB p\n"
                "  EXTERN x AS INTEGER\n"
                "END SUB",
                BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(stops("EXTERN x AS INTEGER = 5",
                BASIC_ERR_EXTERN_INITIALIZED, 1));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "EXTERN x AS INTEGER\n"
                 "DIM SHARED x AS INTEGER\n"
                 "PRINT x",
                 " 0\n"));
    CHECK(stops("DIM SHARED x AS INTEGER\n"
                "EXTERN x AS INTEGER\n"
                "PRINT x",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("IF 1 THEN\n"
                "  EXTERN x AS INTEGER\n"
                "END IF",
                BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "VAR SHARED x = 5\n"
                 "PRINT x",
                 " 5\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "STATIC SHARED x AS INTEGER = 7\n"
                 "PRINT x",
                 " 7\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "SUB p\n"
                 "  x = 9\n"
                 "END SUB\n"
                 "DIM SHARED x AS INTEGER\n"
                 "p\n"
                 "PRINT x",
                 " 9\n"));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "DIM SHARED x(2) AS INTEGER",
                BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 2));
    CHECK(prints("EXTERN a() AS INTEGER\n"
                 "DIM SHARED a() AS INTEGER\n"
                 "REDIM a(2)\n"
                 "PRINT UBOUND(a)",
                 " 2\n"));
    CHECK(stops("EXTERN x\n"
                "PRINT 1",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("EXTERN SHARED x AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("EXTERN BYREF x AS INTEGER",
                 ""));
    CHECK(prints("TYPE T\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "EXTERN t AS T\n"
                 "DIM SHARED t AS T\n"
                 "t.n = 2\n"
                 "PRINT t.n",
                 " 2\n"));
    CHECK(prints("NAMESPACE N\n"
                 "  EXTERN x AS INTEGER\n"
                 "  DIM x AS INTEGER = 3\n"
                 "END NAMESPACE\n"
                 "PRINT N.x",
                 " 3\n"));
    CHECK(prints("EXTERN x AS CONST INTEGER\n"
                 "DIM SHARED x AS CONST INTEGER = 4\n"
                 "PRINT x",
                 " 4\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "DIM SHARED x AS INTEGER\n"
                 "PRINT x\n"
                 "DIM SHARED y AS INTEGER",
                 " 0\n"));
}

/**
 * EXTERN name AS type: a variable declared here, defined by a DIM of the program.
 */
static void test_extern_variables(void) {
    CHECK(stops("EXTERN x AS INTEGER\n"
                "DIM SHARED BYREF x AS INTEGER = x",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("EXTERN s AS STRING * 4\n"
                "DIM SHARED s AS STRING * 5",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("EXTERN a() AS INTEGER\n"
                "DIM SHARED a(3) AS INTEGER",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("EXTERN a(3) AS INTEGER\n"
                "DIM SHARED a() AS INTEGER",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(stops("EXTERN a(3) AS INTEGER\n"
                "DIM SHARED a(4) AS INTEGER",
                BASIC_ERR_EXTERN_BOUNDS_MISMATCH, 2));
    CHECK(stops("EXTERN a(3) AS INTEGER\n"
                "DIM SHARED a(3, 2) AS INTEGER",
                BASIC_ERR_WRONG_NUMBER_OF_DIMENSIONS, 2));
    CHECK(prints("EXTERN a(3) AS INTEGER\n"
                 "DIM SHARED a(0 TO 3) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 3\n"));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "DIM SHARED x AS STRING",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("TYPE T\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "TYPE U\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "EXTERN t AS T\n"
                "DIM SHARED t AS U",
                BASIC_ERR_TYPE_MISMATCH, 8));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "DIM SHARED x AS CONST INTEGER = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "EXTERN x AS LONG",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "SCOPE\n"
                 "  DIM x AS INTEGER = 4\n"
                 "  PRINT x\n"
                 "END SCOPE\n"
                 "PRINT 1",
                 " 4\n"
                 " 1\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "SUB p\n"
                 "  DIM x AS INTEGER = 4\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 4\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "DIM x AS INTEGER = 5\n"
                 "SUB p\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "STATIC x AS INTEGER = 5\n"
                 "SUB p\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(prints("EXTERN x AS INTEGER\n"
                 "VAR x = 5\n"
                 "SUB p\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p",
                 " 5\n"));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "REDIM x(2) AS INTEGER",
                BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 2));
    CHECK(prints("EXTERN a() AS INTEGER\n"
                 "REDIM a(2) AS INTEGER\n"
                 "SUB p\n"
                 "  PRINT UBOUND(a)\n"
                 "END SUB\n"
                 "p",
                 " 2\n"));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "CONST x = 5",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "SUB x\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("EXTERN x AS INTEGER\n"
                "DIM n AS INTEGER = 2\n"
                "DIM x AS INTEGER = n\n"
                "SUB p\n"
                "  PRINT x\n"
                "END SUB\n"
                "p",
                BASIC_ERR_EXPECTED_CONSTANT, 3));
    CHECK(stops("EXTERN s AS STRING\n"
                "DIM s AS STRING = \"ab\"\n"
                "PRINT s",
                BASIC_ERR_VAR_LEN_STRING_INITIALIZED, 2));
    CHECK(stops("EXTERN x AS INTEGER ALIAS \"xx\"\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("EXTERN x ALIAS \"xx\" AS INTEGER\n"
                 "DIM SHARED x AS INTEGER = 3\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(prints("EXTERN AS INTEGER x ALIAS \"q\", y\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("EXTERN a(2) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 2\n"));
    CHECK(prints("EXTERN x AS INTEGER, x AS INTEGER\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("DIM x AS INTEGER\n"
                "EXTERN x AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("PRINT SIZEOF(INTEGER); SIZEOF(LONG); SIZEOF(SHORT); SIZEOF(BYTE); SIZEOF(BOOLEAN); SIZEOF(SINGLE); SIZEOF(DOUBLE); SIZEOF(LONGINT); SIZEOF(UBYTE); SIZEOF(ULONGINT); SIZEOF(UINTEGER)",
                 " 8 4 2 1 1 4 8 8 1 8 8\n"));
    CHECK(prints("PRINT SIZEOF(STRING); SIZEOF(STRING * 5); SIZEOF(ZSTRING * 5)",
                 " 24 6 5\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "DIM f AS STRING * 5\n"
                 "DIM z AS ZSTRING * 5\n"
                 "PRINT SIZEOF(s); SIZEOF(f); SIZEOF(z)",
                 " 24 6 5\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "DIM b AS BYTE\n"
                 "DIM d AS DOUBLE\n"
                 "PRINT SIZEOF(n); SIZEOF(b); SIZEOF(d); SIZEOF(n + b); SIZEOF(b + b); SIZEOF(d * 2)",
                 " 8 1 8 8 8 8\n"));
    CHECK(prints("PRINT SIZEOF(1); SIZEOF(1.5); SIZEOF(\"abc\"); SIZEOF(1 = 1); SIZEOF(3000000000)",
                 " 8 8 4 8 8\n"));
    CHECK(prints("DIM a(5) AS INTEGER\n"
                 "PRINT SIZEOF(a)",
                 " 8\n"));
    CHECK(prints("DIM a(5) AS INTEGER\n"
                 "PRINT SIZEOF(a(1))",
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "  c AS SHORT\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 24\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b AS LONG\n"
                 "  c AS BYTE\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "PRINT SIZEOF(T); SIZEOF(t); SIZEOF(t.b)",
                 " 12 12 4\n"));
    CHECK(prints("TYPE T FIELD = 1\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 9\n"));
    CHECK(prints("TYPE T FIELD = 2\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "  c AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 12\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  s AS STRING\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 32\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  s AS STRING * 5\n"
                 "  z AS ZSTRING * 3\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 10\n"));
    CHECK(prints("TYPE T\n"
                 "  a(3) AS SHORT\n"
                 "  b AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 10\n"));
    CHECK(prints("TYPE I\n"
                 "  a AS BYTE\n"
                 "  d AS DOUBLE\n"
                 "END TYPE\n"
                 "TYPE T\n"
                 "  b AS BYTE\n"
                 "  i AS I\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(I); SIZEOF(T)",
                 " 16 24\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  d(ANY) AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 80\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  d(ANY, ANY) AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 104\n"));
    CHECK(prints("TYPE B EXTENDS OBJECT\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "TYPE D EXTENDS B\n"
                 "  c AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(B); SIZEOF(D); SIZEOF(OBJECT)",
                 " 16 24 8\n"));
    CHECK(prints("TYPE B\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "TYPE D EXTENDS B\n"
                 "  c AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(B); SIZEOF(D)",
                 " 1 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  DECLARE SUB m\n"
                 "  STATIC s AS INTEGER\n"
                 "END TYPE\n"
                 "SUB T.m\n"
                 "END SUB\n"
                 "PRINT SIZEOF(T)",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BOOLEAN\n"
                 "  b AS SINGLE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T); LEN(T)",
                 " 8 8\n"));
    CHECK(stops("ENUM E\n"
                "  A\n"
                "END ENUM\n"
                "DIM e AS E\n"
                "PRINT SIZEOF(E); SIZEOF(e); SIZEOF(A)",
                BASIC_ERR_EXPECTED_PERIOD, 4));
    CHECK(prints("PRINT LEN(INTEGER); LEN(STRING); LEN(BYTE)",
                 " 8 24 1\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "DIM b AS SHORT\n"
                 "PRINT LEN(n); LEN(b); LEN(1.5); LEN(7)",
                 " 8 2 8 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "PRINT LEN(t); LEN(T)",
                 " 8 8\n"));
    CHECK(stops("PRINT SIZEOF(nope)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("PRINT SIZEOF()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT SIZEOF(INTEGER, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(stops("DIM SIZEOF AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("PRINT SIZEOF INTEGER",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(prints("PRINT SIZEOF(CONST INTEGER)",
                 " 8\n"));
    CHECK(prints("CONST n = SIZEOF(INTEGER) * 2\n"
                 "DIM a(n) AS BYTE\n"
                 "PRINT UBOUND(a)",
                 " 16\n"));
    CHECK(stops("SUB p\n"
                "END SUB\n"
                "PRINT SIZEOF(p)",
                BASIC_ERR_SYNTAX, 3));
    CHECK(prints("FUNCTION f AS SHORT\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "PRINT SIZEOF(f())",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "PRINT SIZEOF(n = 1); SIZEOF(LEFT(\"ab\", 1)); SIZEOF(CINT(2.5)); SIZEOF(CBYTE(1))",
                 " 8 24 8 1\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T.x)",
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  y AS BYTE\n"
                 "END TYPE\n"
                 "DIM a(3) AS T\n"
                 "PRINT SIZEOF(a(0)); SIZEOF(a(0).y)",
                 " 16 1\n"));
    CHECK(prints("DIM SHARED k AS LONG\n"
                 "SUB p\n"
                 "  PRINT SIZEOF(k)\n"
                 "END SUB\n"
                 "p",
                 " 4\n"));
    CHECK(prints("PRINT SIZEOF(OBJECT); SIZEOF(ANY)",
                 " 8 0\n"));
    CHECK(prints("DIM x AS INTEGER = SIZEOF(INTEGER)\n"
                 "PRINT x\n"
                 "PRINT SIZEOF(SIZEOF(BYTE))",
                 " 8\n"
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE A AS T\n"
                 "PRINT SIZEOF(A)",
                 " 16\n"));
    CHECK(prints("TYPE T\n"
                 "  DECLARE CONSTRUCTOR\n"
                 "  a AS SHORT\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T\n"
                 "END CONSTRUCTOR\n"
                 "PRINT SIZEOF(T); SIZEOF(T())",
                 " 2 2\n"));
    CHECK(stops("TYPE T\n"
                "  a AS SHORT\n"
                "  DECLARE VIRTUAL SUB m\n"
                "END TYPE\n"
                "SUB T.m\n"
                "END SUB\n"
                "PRINT SIZEOF(T)",
                BASIC_ERR_VIRTUAL_WITHOUT_RTTI, 3));
    CHECK(prints("TYPE T FIELD = 4\n"
                 "  a AS BYTE\n"
                 "  b AS DOUBLE\n"
                 "  c AS SHORT\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 16\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS SHORT\n"
                 "  b AS BYTE\n"
                 "END TYPE\n"
                 "TYPE U FIELD = 1\n"
                 "  x AS BYTE\n"
                 "  t AS T\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(U)",
                 " 5\n"));
}

/**
 * SIZEOF and LEN of a type: sizes in bytes, as fbc gives them on a 64-bit machine.
 */
static void test_sizeof(void) {
    CHECK(prints("PRINT SIZEOF(INTEGER) - 9; LEN(INTEGER) - 9",
                 "-1-1\n"));
    CHECK(prints("VAR v = SIZEOF(BYTE)\n"
                 "PRINT v - 2",
                 "-1\n"));
    CHECK(prints("DIM b AS BOOLEAN\n"
                 "PRINT SIZEOF(b)",
                 " 1\n"));
    CHECK(prints("DIM a() AS SHORT\n"
                 "REDIM a(5)\n"
                 "PRINT SIZEOF(a); LEN(a)",
                 " 2 2\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "  y AS BYTE\n"
                 "END TYPE\n"
                 "DIM a(3) AS T\n"
                 "PRINT SIZEOF(a); SIZEOF(T) * 4",
                 " 16 64\n"));
    CHECK(prints("TYPE T\n"
                 "  s(2) AS STRING * 3\n"
                 "  b AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 13\n"));
    CHECK(prints("TYPE I\n"
                 "  a AS SHORT\n"
                 "END TYPE\n"
                 "TYPE T\n"
                 "  b AS BYTE\n"
                 "  i(2) AS I\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 8\n"));
    CHECK(prints("DIM s AS STRING = \"abc\"\n"
                 "PRINT SIZEOF(s[0]); LEN(s[0])",
                 " 1 1\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "PRINT SIZEOF(IIF(n, 1, 2)); SIZEOF(IIF(n, \"a\", \"bc\"))",
                 " 8 24\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b AS LONG\n"
                 "END TYPE\n"
                 "SUB p(BYREF r AS T, n AS SHORT, BYREF m AS LONG)\n"
                 "  PRINT SIZEOF(r); SIZEOF(n); SIZEOF(m)\n"
                 "END SUB\n"
                 "DIM t AS T\n"
                 "p t, 1, 2",
                 " 8 2 4\n"));
    CHECK(stops("PRINT LEN(nope)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("SUB p\n"
                "END SUB\n"
                "PRINT LEN(p)",
                BASIC_ERR_SYNTAX, 3));
    CHECK(prints("NAMESPACE N\n"
                 "  TYPE T\n"
                 "    a AS DOUBLE\n"
                 "    b AS BYTE\n"
                 "  END TYPE\n"
                 "END NAMESPACE\n"
                 "PRINT SIZEOF(N.T)",
                 " 16\n"));
    CHECK(prints("CONST k = 7\n"
                 "PRINT SIZEOF(STRING * k); SIZEOF(ZSTRING * k)",
                 " 8 7\n"));
    CHECK(prints("ENUM Colour\n"
                 "  Red\n"
                 "END ENUM\n"
                 "DIM c AS Colour\n"
                 "PRINT SIZEOF(Colour); SIZEOF(c); SIZEOF(Red); LEN(Colour)",
                 " 8 8 8 8\n"));
    CHECK(stops("TYPE T\n"
                "  a AS SHORT\n"
                "  DECLARE SUB m\n"
                "END TYPE\n"
                "SUB T.m\n"
                "  PRINT SIZEOF(THIS); SIZEOF(a)\n"
                "END SUB\n"
                "DIM t AS T\n"
                "t.m",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(prints("TYPE T\n"
                 "  a AS SHORT\n"
                 "  b AS BYTE\n"
                 "END TYPE\n"
                 "FUNCTION f AS T\n"
                 "  PRINT \"called\"\n"
                 "  RETURN TYPE<T>(1, 2)\n"
                 "END FUNCTION\n"
                 "PRINT SIZEOF(f())",
                 " 4\n"));
    CHECK(prints("PRINT SIZEOF(ZSTRING)",
                 " 1\n"));
    CHECK(prints("FUNCTION f AS INTEGER\n"
                 "  PRINT \"called\"\n"
                 "  RETURN 1\n"
                 "END FUNCTION\n"
                 "PRINT SIZEOF(f()); LEN(f())",
                 " 8 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b AS LONG\n"
                 "END TYPE\n"
                 "DIM t AS BYTE\n"
                 "PRINT SIZEOF(t)",
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b AS LONG\n"
                 "END TYPE\n"
                 "SUB p\n"
                 "  DIM t AS BYTE\n"
                 "  PRINT SIZEOF(t); SIZEOF(T)\n"
                 "END SUB\n"
                 "p",
                 " 8 8\n"));
    CHECK(stops("DIM integer AS BYTE",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("PRINT SIZEOF(\"\"); LEN(\"\"); SIZEOF(\"abcdef\")",
                 " 1 0 7\n"));
    CHECK(prints("DIM n AS LONG\n"
                 "PRINT SIZEOF(-n); SIZEOF(NOT n); SIZEOF(n \\ 2); SIZEOF(n / 2); SIZEOF(n SHL 1)",
                 " 8 8 8 8 8\n"));
    CHECK(prints("DIM b AS UBYTE\n"
                 "PRINT SIZEOF(-b); SIZEOF(b AND b); SIZEOF(CSHORT(b) + CSHORT(b)); SIZEOF(CLNGINT(1) + 1)",
                 " 8 8 8 8\n"));
    CHECK(prints("DIM s AS SINGLE\n"
                 "PRINT SIZEOF(s + 1); SIZEOF(s * s); SIZEOF(s + 1.5); SIZEOF(-s)",
                 " 4 4 8 4\n"));
    CHECK(prints("DIM s AS STRING * 3\n"
                 "DIM z AS ZSTRING * 4\n"
                 "PRINT SIZEOF(s + \"a\"); SIZEOF(z + z); LEN(s); LEN(z)",
                 " 24 24 3 0\n"));
    CHECK(stops("TYPE T\n"
                "  a AS BYTE\n"
                "END TYPE\n"
                "DIM t AS T\n"
                "PRINT SIZEOF(t.a + 1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 5));
    CHECK(prints("PRINT SIZEOF(1) = 8; SIZEOF(1) + 0.5",
                 "-1 8.5\n"));
    CHECK(prints("DIM a(2, 3) AS LONG\n"
                 "PRINT SIZEOF(a); LEN(a)",
                 " 4 4\n"));
    CHECK(prints("PRINT SIZEOF(TRUE); SIZEOF(CBOOL(1)); LEN(TRUE)",
                 " 1 1 1\n"));
    CHECK(stops("PRINT SIZEOF(1UL); SIZEOF(1US); SIZEOF(1LL); SIZEOF(1!); SIZEOF(1#); SIZEOF(&HFF)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(prints("DIM d AS DOUBLE\n"
                 "PRINT SIZEOF(CSNG(d)); SIZEOF(CUBYTE(d)); SIZEOF(CUSHORT(d)); SIZEOF(CULNG(d)); SIZEOF(CBOOL(d)); SIZEOF(CAST(SHORT, d))",
                 " 4 1 2 4 1 2\n"));
    CHECK(stops("TYPE T\n"
                "  a AS BYTE\n"
                "  b AS SHORT\n"
                "END TYPE\n"
                "PRINT SIZEOF(TYPE<T>(1, 2)); SIZEOF(T(1, 2))",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(prints("PRINT SIZEOF(CHR(65)); SIZEOF(STR(1)); SIZEOF(LEN(\"a\")); SIZEOF(ASC(\"a\")); SIZEOF(TIMER); SIZEOF(RND)",
                 " 2 2 8 8 8 8\n"));
    CHECK(prints("PRINT SIZEOF(INSTR(\"a\", \"a\")); SIZEOF(VAL(\"1\")); SIZEOF(VALINT(\"1\")); SIZEOF(ABS(1)); SIZEOF(SGN(1.5)); SIZEOF(INT(1.5)); SIZEOF(FIX(2.5))",
                 " 8 8 4 8 8 8 8\n"));
    CHECK(stops("PRINT SIZEOF(SQR(4)); SIZEOF(SIN(1)); SIZEOF(LBOUND(a)); SIZEOF(CSRLIN); SIZEOF(POS); SIZEOF(EOF(1)); SIZEOF(FREEFILE); SIZEOF(ERR)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("DIM a(2) AS BYTE\n"
                 "PRINT SIZEOF(LBOUND(a)); SIZEOF(UBOUND(a))",
                 " 8 8\n"));
    CHECK(prints("PRINT SIZEOF(PEEK(0)); SIZEOF(INKEY); SIZEOF(TIME); SIZEOF(DATE)",
                 " 1 24 24 24\n"));
    CHECK(prints("DIM s AS SINGLE\n"
                 "PRINT SIZEOF(ABS(s)); SIZEOF(INT(s)); SIZEOF(SGN(s)); SIZEOF(FIX(s)); SIZEOF(FRAC(s)); SIZEOF(SQR(s))",
                 " 4 4 4 4 4 4\n"));
    CHECK(prints("DIM b AS BYTE\n"
                 "PRINT SIZEOF(ABS(b)); SIZEOF(SGN(b)); SIZEOF(INT(b)); SIZEOF(b MOD 2); SIZEOF(b ^ 2)",
                 " 8 4 8 8 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "OPERATOR + (x AS T, y AS T) AS SHORT\n"
                 "  RETURN 1\n"
                 "END OPERATOR\n"
                 "DIM t AS T\n"
                 "PRINT SIZEOF(t + t)",
                 " 2\n"));
    CHECK(prints("DIM n AS INTEGER\n"
                 "PRINT SIZEOF(n > 1); SIZEOF(n ANDALSO 1); SIZEOF(\"a\" < \"b\")",
                 " 8 8 8\n"));
    CHECK(prints("DIM SHARED d AS DOUBLE\n"
                 "PRINT SIZEOF(d) * 2; LEN(d) \\ 3",
                 " 16 2\n"));
    CHECK(prints("DIM b AS BOOLEAN\n"
                 "PRINT SIZEOF(b AND b); SIZEOF(NOT b); SIZEOF(b = b)",
                 " 1 1 1\n"));
}

/**
 * SIZEOF of records: fields laid out as fbc does, with FIELD = n.
 */
static void test_sizeof_records(void) {
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE OPERATOR CAST AS STRING\n"
                "END TYPE\n"
                "OPERATOR T.CAST AS STRING\n"
                "  RETURN \"hello\"\n"
                "END OPERATOR\n"
                "DIM t AS T\n"
                "PRINT LEN(t); SIZEOF(t)",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(stops("TYPE T\n"
                "  a AS SHORT\n"
                "  DECLARE OPERATOR CAST AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR T.CAST AS INTEGER\n"
                "  RETURN 5\n"
                "END OPERATOR\n"
                "DIM t AS T\n"
                "PRINT LEN(t)",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(prints("TYPE T\n"
                 "  a AS SHORT\n"
                 "END TYPE\n"
                 "OPERATOR LEN (x AS T) AS INTEGER\n"
                 "  RETURN 42\n"
                 "END OPERATOR\n"
                 "DIM t AS T\n"
                 "PRINT LEN(t); SIZEOF(t)",
                 " 2 2\n"));
    CHECK(prints("TYPE T\n"
                 "  s AS STRING * 5\n"
                 "  z AS ZSTRING * 4\n"
                 "  v AS STRING\n"
                 "END TYPE\n"
                 "PRINT LEN(T.s); LEN(T.z); LEN(T.v); SIZEOF(T.s); SIZEOF(T.z)",
                 " 6 4 24 6 4\n"));
    CHECK(prints("PRINT LEN(STRING * 5); LEN(ZSTRING * 5); LEN(ZSTRING); SIZEOF(ZSTRING); LEN(STRING)",
                 " 6 5 1 1 24\n"));
    CHECK(prints("PRINT SIZEOF(\"a\" + \"b\"); LEN(\"a\" + \"b\")",
                 " 3 2\n"));
    CHECK(prints("CONST s = \"abc\"\n"
                 "PRINT SIZEOF(s); LEN(s)",
                 " 4 3\n"));
    CHECK(prints("PRINT SIZEOF(LCASE(\"AB\")); SIZEOF(CHR(65, 66)); SIZEOF(STR(12)); SIZEOF(STRING(3, \"a\")); SIZEOF(SPACE(2)); SIZEOF(MID(\"abc\", 2))",
                 " 24 3 3 24 24 24\n"));
    CHECK(prints("PRINT SIZEOF(ANY)",
                 " 0\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS DOUBLE\n"
                 "END TYPE\n"
                 "DIM t AS STRING = \"xy\"\n"
                 "PRINT LEN(t); SIZEOF(t)",
                 " 8 8\n"));
    CHECK(prints("TYPE T FIELD = 3\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE U FIELD = 8\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE V FIELD = 16\n"
                 "  a AS BYTE\n"
                 "  b AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T); SIZEOF(U); SIZEOF(V)",
                 " 10 16 16\n"));
    CHECK(stops("TYPE B\n"
                "  a AS BYTE\n"
                "  d AS DOUBLE\n"
                "END TYPE\n"
                "TYPE D FIELD = 1 EXTENDS B\n"
                "  c AS BYTE\n"
                "END TYPE\n"
                "PRINT SIZEOF(D)",
                BASIC_ERR_SYNTAX, 5));
    CHECK(prints("TYPE B FIELD = 1\n"
                 "  a AS BYTE\n"
                 "  d AS DOUBLE\n"
                 "END TYPE\n"
                 "TYPE D EXTENDS B\n"
                 "  c AS SHORT\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(B); SIZEOF(D)",
                 " 9 16\n"));
    CHECK(prints("TYPE I\n"
                 "  a AS BYTE\n"
                 "  b AS SHORT\n"
                 "END TYPE\n"
                 "TYPE T\n"
                 "  c AS BYTE\n"
                 "  i(2) AS I\n"
                 "  d(ANY) AS I\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 88\n"));
    CHECK(prints("ENUM K\n"
                 "  A\n"
                 "END ENUM\n"
                 "TYPE T\n"
                 "  b AS BYTE\n"
                 "  k AS K\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 16\n"));
    CHECK(prints("DIM n AS SHORT\n"
                 "DIM BYREF r AS SHORT = n\n"
                 "PRINT SIZEOF(r); LEN(r)",
                 " 2 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a(1 TO 3, 2) AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 9\n"));
    CHECK(prints("TYPE T\n"
                 "  b AS BOOLEAN\n"
                 "  c AS BOOLEAN\n"
                 "  s AS SINGLE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 8\n"));
    CHECK(prints("TYPE B EXTENDS OBJECT\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "TYPE D EXTENDS B\n"
                 "  c AS DOUBLE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(D)",
                 " 24\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T) + LEN(T); SIZEOF(T) * 1.5",
                 " 2 1.5\n"));
    CHECK(prints("DIM a(3) AS STRING * 4\n"
                 "DIM z(3) AS ZSTRING * 4\n"
                 "PRINT SIZEOF(a); LEN(a); SIZEOF(z); SIZEOF(a(1)); LEN(a(1))",
                 " 5 5 4 5 4\n"));
    CHECK(prints("PRINT SIZEOF(\"a\" & 1); SIZEOF(\"ab\" + CHR(65))",
                 " 3 4\n"));
    CHECK(prints("DIM SHARED d AS DOUBLE\n"
                 "CONST k = SIZEOF(d)\n"
                 "PRINT k",
                 " 8\n"));
    CHECK(prints("PRINT SIZEOF(CONST STRING); SIZEOF(CONST STRING * 3)",
                 " 24 4\n"));
    CHECK(prints("PRINT SIZEOF(OBJECT)",
                 " 8\n"));
    CHECK(prints("PRINT SIZEOF ( INTEGER ) ; LEN ( SHORT )",
                 " 8 2\n"));
    CHECK(stops("PRINT SIZEOF(STRING < 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(prints("DIM s AS STRING\n"
                 "PRINT SIZEOF(s + s); LEN(s + s)",
                 " 24 0\n"));
    CHECK(stops("PRINT LEN(INTEGER, 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(stops("PRINT LEN()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT LEN INTEGER",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(stops("PRINT SIZEOF(-INTEGER)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT SIZEOF(1 + )",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
}

/**
 * Odds and ends of the gaps: types of SGN, ASC and VALINT, statements alone, LEN of records.
 */
static void test_open_gaps_misc(void) {
    CHECK(prints("DIM b AS BYTE\n"
                 "DIM n AS INTEGER\n"
                 "DIM l AS LONG\n"
                 "DIM s AS SHORT\n"
                 "DIM u AS UBYTE\n"
                 "DIM q AS ULONGINT\n"
                 "DIM k AS LONGINT\n"
                 "PRINT SIZEOF(SGN(b)); SIZEOF(SGN(n)); SIZEOF(SGN(l)); SIZEOF(SGN(s)); SIZEOF(SGN(u)); SIZEOF(SGN(q)); SIZEOF(SGN(k)); SIZEOF(SGN(1))",
                 " 4 4 4 4 4 4 4 8\n"));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "PRINT SIZEOF(ASC(s)); SIZEOF(ASC(s, 2)); SIZEOF(VALINT(s)); SIZEOF(VALUINT(s)); SIZEOF(ASC(\"a\")); SIZEOF(VALINT(\"1\"))",
                 " 4 4 4 4 8 4\n"));
    CHECK(prints("SUB p OVERLOAD (x AS LONG)\n"
                 "  PRINT \"long\"\n"
                 "END SUB\n"
                 "SUB p OVERLOAD (x AS INTEGER)\n"
                 "  PRINT \"integer\"\n"
                 "END SUB\n"
                 "DIM b AS BYTE\n"
                 "DIM s AS STRING = \"1\"\n"
                 "p SGN(b)\n"
                 "p VALINT(s)\n"
                 "p ASC(s)\n"
                 "p ASC(\"a\")",
                 "long\n"
                 "long\n"
                 "long\n"
                 "integer\n"));
    CHECK(stops("DIM SHARED\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DIM\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("VAR\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("STATIC\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("EXTERN\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "  b(2) AS LONG\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T.b); LEN(T.b)",
                 " 4 4\n"));
    CHECK(prints("DIM x AS INTEGER\n"
                 "SUB p\n"
                 "END SUB",
                 ""));
    CHECK(stops("DIM p AS INTEGER\n"
                "SUB p\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("CONST n = SIZEOF(INTEGER)\n"
                 "TYPE T\n"
                 "  a(n) AS BYTE\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "PRINT UBOUND(t.a); SIZEOF(T)",
                 " 8 9\n"));
    CHECK(prints("STOP 1 + 2\n"
                 "PRINT 9",
                 ""));
    CHECK(prints("SYSTEM (1) + 2\n"
                 "PRINT 9",
                 ""));
    CHECK(prints("PRINT 1 : SYSTEM : PRINT 2",
                 " 1\n"));
    CHECK(prints("IF 1 THEN STOP\n"
                 "PRINT 2",
                 ""));
    CHECK(stops("DIM x AS INTEGER = STOP",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("SUB p(BYREF s AS STRING)\n"
                 "  PRINT SIZEOF(s); LEN(s)\n"
                 "END SUB\n"
                 "p \"abc\"",
                 " 24 3\n"));
    CHECK(prints("SUB p(a() AS DOUBLE)\n"
                 "  PRINT SIZEOF(a); LEN(a)\n"
                 "END SUB\n"
                 "DIM d(3) AS DOUBLE\n"
                 "p d()",
                 " 8 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS BYTE\n"
                 "END TYPE\n"
                 "DIM r AS T\n"
                 "WITH r\n"
                 "  PRINT SIZEOF(.a); LEN(.a)\n"
                 "END WITH",
                 " 1 1\n"));
    CHECK(prints("DIM s AS STRING * 6 = \"ab\"\n"
                 "PRINT LEN(s); SIZEOF(s); LEN(s + \"\")",
                 " 6 7 2\n"));
    CHECK(stops("PRINT SIZEOF(LEN(\"abc\")); SIZEOF(CINT(\"3\")); SIZEOF(TRUE + 1)",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(prints("NAMESPACE N\n"
                 "  TYPE T\n"
                 "    a AS SHORT\n"
                 "  END TYPE\n"
                 "  DIM SHARED v AS LONG\n"
                 "END NAMESPACE\n"
                 "PRINT SIZEOF(N.T); SIZEOF(N.v); LEN(N.T)",
                 " 2 4 2\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS SHORT\n"
                 "END TYPE\n"
                 "TYPE U\n"
                 "  t AS T\n"
                 "  b AS BYTE\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(U.t); SIZEOF(U)",
                 " 2 4\n"));
    CHECK(prints("TYPE Vec\n"
                 "    x AS DOUBLE\n"
                 "    y AS INTEGER\n"
                 "END TYPE\n"
                 "TYPE Room\n"
                 "    title AS STRING\n"
                 "    exits(1 TO 4) AS INTEGER\n"
                 "    spot AS Vec\n"
                 "END TYPE\n"
                 "DIM r AS Room\n"
                 "PRINT LEN(r)",
                 " 72\n"));
    CHECK(stops("DIM s AS DOUBLE\n"
                "SUB s\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DIM a(3) AS STRING, n(2) AS INTEGER, s AS STRING, x AS INTEGER\n"
                "PRINT LEN(a())",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 2));
    CHECK(stops("REDIM",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("REDIM SHARED",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(prints("DIM a(3) AS STRING\n"
                 "PRINT LEN(a); SIZEOF(a)",
                 " 24 24\n"));
}

/**
 * DECLARE ... LIB, TYPE<type> value for types that are no TYPE, INTEGER<n>, and a few statements fbc reads differently.
 */
static void test_declare_lib_and_bits(void) {
    CHECK(stops("DECLARE SUB p ALIAS \"pp\" LIB \"foo\" (n AS INTEGER)\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DECLARE SUB p LIB foo (n AS INTEGER)\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DECLARE SUB p LIB (n AS INTEGER)\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DECLARE SUB p LIB \"foo\" LIB \"bar\" ()\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SUB p LIB \"foo\" ()\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DECLARE SUB p LIB \"foo\" OVERLOAD (n AS INTEGER)\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DECLARE SUB p LIB \"\" ()\n"
                "PRINT 1",
                BASIC_ERR_EMPTY_LIB, 1));
    CHECK(stops("DECLARE SUB p LIB \"a\" & \"b\" ()\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("TYPE T\n"
                "  DECLARE SUB m LIB \"foo\" ()\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(prints("PRINT TYPE<INTEGER>(3)",
                 " 3\n"));
    CHECK(prints("PRINT TYPE<DOUBLE>(3.5); TYPE<BYTE>(300); TYPE<STRING>(\"ab\")",
                 " 3.5 44ab\n"));
    CHECK(stops("PRINT TYPE<INTEGER>(3, 4)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(stops("PRINT TYPE<INTEGER>()",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT TYPE<INTEGER>(\"a\")",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(stops("PRINT TYPE<STRING>(5)",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(prints("PRINT SIZEOF(TYPE<INTEGER>(3)); SIZEOF(TYPE<BYTE>(3))",
                 " 8 1\n"));
    CHECK(prints("DIM x AS INTEGER = TYPE<LONG>(7)\n"
                 "PRINT x",
                 " 7\n"));
    CHECK(prints("PRINT TYPE<BOOLEAN>(1)",
                 "true\n"));
    CHECK(stops("PRINT TYPE<STRING * 3>(\"abcd\")",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(prints("PRINT TYPE<UINTEGER>(-1)",
                 "18446744073709551615\n"));
    CHECK(prints("PRINT TYPE<SINGLE>(1/3)",
                 " 0.3333333\n"));
    CHECK(prints("ENUM E\n"
                 "  A\n"
                 "  B\n"
                 "END ENUM\n"
                 "PRINT TYPE<E>(1)",
                 " 1\n"));
    CHECK(prints("TYPE A AS LONG\n"
                 "PRINT TYPE<A>(5)",
                 " 5\n"));
    CHECK(stops("PRINT TYPE<INTEGER>(3).x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("SUB p OVERLOAD (x AS LONG)\n"
                 "  PRINT \"long\"\n"
                 "END SUB\n"
                 "SUB p OVERLOAD (x AS INTEGER)\n"
                 "  PRINT \"integer\"\n"
                 "END SUB\n"
                 "p TYPE<LONG>(1)\n"
                 "p TYPE<INTEGER>(1)",
                 "long\n"
                 "integer\n"));
    CHECK(prints("PRINT TYPE<CONST INTEGER>(3)",
                 " 3\n"));
    CHECK(stops("PRINT TYPE<ANY>(3)",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(stops("PRINT TYPE<ZSTRING * 4>(\"ab\")",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(prints("PRINT TYPE<INTEGER>(2.5); TYPE<INTEGER>(3.5)",
                 " 2 4\n"));
    CHECK(stops("DIM n AS INTEGER = 5\n"
                "TYPE<INTEGER>(n) = 3\n"
                "PRINT n",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("PRINT SIZEOF(UNSIGNED)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("PRINT SIZEOF(INTEGER < 2)",
                BASIC_ERR_INVALID_SIZE, 1));
    CHECK(stops("STOP = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(stops("SYSTEM = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(stops("END = 3",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("PRINT SIZEOF(UNSIGNED INTEGER)",
                 " 8\n"));
    CHECK(stops("PRINT SIZEOF(INTEGER > 2)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT SIZEOF(STRING < 2)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(stops("PRINT SIZEOF(INTEGER <> 2)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT LEN(INTEGER < 2)",
                BASIC_ERR_INVALID_SIZE, 1));
    CHECK(stops("PRINT LEN(UNSIGNED)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("STOP(1) = 3",
                 ""));
    CHECK(stops("DECLARE SUB p ()\n"
                "DECLARE SUB p ()\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DECLARE SUB p LIB \"foo\" ()\n"
                "DECLARE SUB p LIB \"foo\" ()\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DECLARE SUB p LIB \"foo\" ()\n"
                "DECLARE SUB p ()\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DECLARE SUB p ()\n"
                "DECLARE SUB p LIB \"foo\" ()\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("DECLARE SUB p LIB \"foo\" ()\n"
                "DECLARE SUB p LIB \"FOO\" ()\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("CLS = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(stops("RANDOMIZE = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(stops("LOCATE = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(prints("END + 3",
                 ""));
    CHECK(stops("END , 3",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("DIM x AS INTEGER<32> = -1\n"
                 "PRINT x; SIZEOF(x)",
                 "-1 4\n"));
    CHECK(prints("DIM x AS UINTEGER<8> = -1\n"
                 "PRINT x; SIZEOF(x)",
                 "255 1\n"));
    CHECK(prints("DIM x AS INTEGER<16>\n"
                 "x = 70000\n"
                 "PRINT x",
                 " 4464\n"));
    CHECK(prints("PRINT SIZEOF(INTEGER<64>); SIZEOF(UINTEGER<16>)",
                 " 8 2\n"));
    CHECK(stops("DIM x AS INTEGER<12>",
                BASIC_ERR_INVALID_SIZE, 1));
    CHECK(prints("CONST B = 32\n"
                 "DIM x AS INTEGER<B> = -1\n"
                 "PRINT SIZEOF(x)",
                 " 4\n"));
    CHECK(stops("DIM n AS INTEGER = 32\n"
                "DIM x AS INTEGER<n>",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(prints("DIM x AS INTEGER<4 * 8>\n"
                 "PRINT SIZEOF(x)",
                 " 4\n"));
    CHECK(stops("DIM x AS INTEGER<32\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_GREATER, 1));
    CHECK(stops("DIM x AS LONG<32>",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("DIM x AS UNSIGNED INTEGER<16> = -1\n"
                 "PRINT x",
                 "65535\n"));
    CHECK(stops("DIM x AS INTEGER<\"a\">",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("DIM x AS INTEGER<32.5>",
                 ""));
    CHECK(prints("DIM x AS INTEGER<(16 > 8) * -32>\n"
                 "PRINT SIZEOF(x)",
                 " 4\n"));
    CHECK(stops("SUB p OVERLOAD (x AS LONG)\n"
                "  PRINT \"long\"\n"
                "END SUB\n"
                "SUB p OVERLOAD (x AS INTEGER<32>)\n"
                "  PRINT \"i32\"\n"
                "END SUB\n"
                "p 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(prints("PRINT CAST(INTEGER<8>, 300)",
                 " 44\n"));
    CHECK(prints("PRINT CINT<8>(300)",
                 " 44\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER<8>\n"
                 "  b AS INTEGER<16>\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 4\n"));
    CHECK(prints("FUNCTION f() AS UINTEGER<16>\n"
                 "  RETURN -1\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 "65535\n"));
    CHECK(prints("PRINT TYPE<INTEGER<8>>(300)",
                 " 44\n"));
    CHECK(stops("DIM integer AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DIM x AS INTEGER<0>",
                BASIC_ERR_INVALID_SIZE, 1));
    CHECK(stops("PRINT SIZEOF(INTEGER<B>)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("CONST B = 8\n"
                 "TYPE T\n"
                 "  a AS INTEGER<B>\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(T)",
                 " 1\n"));
    CHECK(stops("PRINT TYPE<INTEGER>(1, 2",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(stops("DIM d AS DOUBLE = 1.5\n"
                "PRINT TYPE<STRING>(d)",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(prints("PRINT TYPE<CONST INTEGER>(3) + 1",
                 " 4\n"));
    CHECK(prints("DIM r AS INTEGER\n"
                 "r = TYPE<INTEGER>(3)\n"
                 "PRINT r",
                 " 3\n"));
    CHECK(prints("TYPE T\n"
                 "  x AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT TYPE<T>(3).x",
                 " 3\n"));
    CHECK(stops("PRINT TYPE<INTEGER>(3)(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("PRINT SIZEOF(TYPE<STRING>(\"ab\"))",
                 " 24\n"));
    CHECK(stops("DIM x AS INTEGER\n"
                "SWAP TYPE<INTEGER>(x), x",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(prints("PRINT TYPE<LONG>TRUE",
                 "-1\n"));
    CHECK(prints("PRINT TYPE<LONG>-5",
                 "-5\n"));
    CHECK(prints("PRINT TYPE<LONG> 5 + 1",
                 " 6\n"));
    /* A program links with nothing: LIB names a library it does not need. */
    CHECK(prints("DECLARE SUB p LIB \"foo\" (n AS INTEGER)\n"
                 "SUB p(n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "p 3",
                 " 3\n"));
    CHECK(prints("DECLARE SUB p CDECL LIB \"foo\" ALIAS \"pp\" (n AS INTEGER)\n"
                 "SUB p(n AS INTEGER)\n"
                 "  PRINT n\n"
                 "END SUB\n"
                 "p 4",
                 " 4\n"));
}

/**
 * UNSIGNED BYTE ... LONGINT, LIB in TYPEs, and characters and fields of values in parentheses.
 */
static void test_unsigned_types(void) {
    CHECK(prints("DIM x AS UNSIGNED INTEGER = -1\n"
                 "PRINT x",
                 "18446744073709551615\n"));
    CHECK(prints("DIM a AS UNSIGNED BYTE = -1, b AS UNSIGNED SHORT = -1, c AS UNSIGNED LONG = -1, d AS UNSIGNED LONGINT = -1\n"
                 "PRINT a; b; c; d",
                 "25565535429496729518446744073709551615\n"));
    CHECK(stops("DIM x AS UNSIGNED DOUBLE",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM x AS UNSIGNED STRING",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM x AS UNSIGNED",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM x AS UNSIGNED UINTEGER",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM x AS UNSIGNED UNSIGNED INTEGER",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM unsigned AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("PRINT CAST(UNSIGNED INTEGER, -1)",
                 "18446744073709551615\n"));
    CHECK(prints("SUB p(x AS UNSIGNED LONG)\n"
                 "  PRINT x\n"
                 "END SUB\n"
                 "p -1",
                 "4294967295\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS UNSIGNED BYTE\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.a = 256 + 7\n"
                 "PRINT t.a",
                 "7\n"));
    CHECK(prints("TYPE U AS UNSIGNED SHORT\n"
                 "DIM u AS U = -1\n"
                 "PRINT u",
                 "65535\n"));
    CHECK(prints("DIM x AS CONST UNSIGNED INTEGER = 5\n"
                 "PRINT x",
                 "5\n"));
    CHECK(stops("DIM x AS UNSIGNED BOOLEAN",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("PRINT SIZEOF(UNSIGNED BYTE); LEN(UNSIGNED LONG)",
                 " 1 4\n"));
    CHECK(stops("DIM x AS UNSIGNED SINGLE",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM x AS UNSIGNED ZSTRING * 3",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("PRINT TYPE<UNSIGNED BYTE>(-1)",
                 "255\n"));
    CHECK(stops("TYPE T\n"
                "  DECLARE SUB m ()\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB m LIB \"foo\" ()\n"
                "END TYPE\n"
                "SUB T.m()\n"
                "  PRINT 2\n"
                "END SUB\n"
                "DIM t AS T\n"
                "t.m",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(stops("EXTERN \"C\" LIB \"\"\n"
                "END EXTERN\n"
                "PRINT 1",
                BASIC_ERR_EMPTY_LIB, 1));
    CHECK(stops("DECLARE SUB p LIB \"foo\" ()\n"
                "DECLARE SUB p LIB \"bar\" ()\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("PRINT TYPE<STRING * 3>(\"ab\")",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(prints("PRINT TYPE<INTEGER>(3) + 1",
                 " 4\n"));
    CHECK(prints("DIM n AS INTEGER = 4\n"
                 "PRINT TYPE<INTEGER>(n) * 2",
                 " 8\n"));
    CHECK(stops("PRINT TYPE<INTEGER>({1})",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(prints("PRINT TYPE<LONG>(2147483648)",
                 "-2147483648\n"));
    CHECK(prints("DIM d AS DOUBLE = 2.5\n"
                 "PRINT TYPE<INTEGER>(d); TYPE<LONGINT>(d)",
                 " 2 2\n"));
    CHECK(prints("PRINT TYPE<STRING>(\"a\" + \"b\")",
                 "ab\n"));
    CHECK(prints("PRINT TYPE<STRING>(CHR(65))",
                 "A\n"));
    CHECK(prints("PRINT LEN(TYPE<STRING>(\"abc\"))",
                 " 3\n"));
    CHECK(prints("PRINT TYPE<INTEGER>(TRUE); TYPE<BOOLEAN>(0)",
                 "-1false\n"));
    CHECK(stops("CONST c = TYPE<INTEGER>(3)\n"
                "PRINT c",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("DIM a(TYPE<INTEGER>(2)) AS INTEGER\n"
                 "PRINT UBOUND(a)",
                 " 2\n"));
    CHECK(prints("PRINT TYPE<INTEGER> (3)",
                 " 3\n"));
    CHECK(prints("PRINT TYPE<INTEGER>3",
                 " 3\n"));
    CHECK(stops("PRINT TYPE<INTEGER>",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT TYPE<INTEGER(3)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("FUNCTION f() AS INTEGER\n"
                 "  RETURN TYPE<BYTE>(-1)\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 "-1\n"));
    CHECK(prints("PRINT TYPE<DOUBLE>(1) / 3",
                 " 0.3333333333333333\n"));
    CHECK(prints("VAR v = TYPE<SHORT>(5)\n"
                 "PRINT SIZEOF(v)",
                 " 2\n"));
    CHECK(prints("PRINT TYPE<UINTEGER>(3) - 4",
                 "18446744073709551615\n"));
    CHECK(prints("SELECT CASE TYPE<INTEGER>(2)\n"
                 "CASE 2\n"
                 "  PRINT \"two\"\n"
                 "END SELECT",
                 "two\n"));
    CHECK(stops("PRINT TYPE<STRING>(\"ab\")[1]",
                BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(prints("DIM s AS STRING = \"xy\"\n"
                 "PRINT TYPE<STRING>(s)",
                 "xy\n"));
    CHECK(prints("DIM x AS INTEGER = TYPE(3)\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(prints("DIM b AS BYTE = TYPE(300)\n"
                 "PRINT b",
                 " 44\n"));
    CHECK(prints("PRINT TYPE<UBYTE>(255) + 1",
                 "0\n"));
    CHECK(prints("PRINT TYPE<UBYTE> 255 + 1",
                 "0\n"));
    CHECK(prints("DIM x AS INTEGER<32.5>\n"
                 "PRINT SIZEOF(x)",
                 " 4\n"));
    CHECK(prints("DIM x AS INTEGER<15.5>\n"
                 "PRINT SIZEOF(x)",
                 " 2\n"));
    CHECK(prints("PRINT TYPE<UBYTE>(255) * TYPE<UBYTE>(2)",
                 "254\n"));
    CHECK(prints("PRINT TYPE<STRING>(\"a\") & \"b\"",
                 "ab\n"));
    CHECK(stops("PRINT (3).x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("PRINT (\"ab\")[1]",
                 "98\n"));
    CHECK(stops("DIM n AS INTEGER\n"
                "PRINT (n + 1).x",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("DIM s AS STRING = \"ab\"\n"
                 "PRINT (s)[1]",
                 "98\n"));
    CHECK(prints("PRINT (\"ab\" + \"c\")[1]",
                 "98\n"));
}

/**
 * FreeBASIC's macros with parameters (__FB_QUOTE__, __FB_EVAL__ and the others),
 * as fbc 1.10.1 works them out.
 */
static void test_preprocessor_functions(void) {
    CHECK(prints("#define A 5\n"
                 "PRINT __FB_QUOTE__(A)",
                 "5\n"));
    CHECK(prints("PRINT __FB_QUOTE__(hello   world)",
                 "hello   world\n"));
    CHECK(prints("PRINT __FB_QUOTE__()",
                 "\n"));
    CHECK(prints("PRINT __FB_QUOTE__(a \"b\" c)",
                 "a \"b\" c\n"));
    CHECK(prints("__FB_UNQUOTE__(\"PRINT 1\")",
                 " 1\n"));
    CHECK(prints("PRINT __FB_UNQUOTE__($\"\"\"x\"\"\")",
                 "x\n"));
    CHECK(prints("PRINT __FB_UNQUOTE__(7)",
                 " 7\n"));
    CHECK(prints("DIM abcd AS INTEGER = 3\n"
                 "PRINT __FB_JOIN__(ab, cd)",
                 " 3\n"));
    CHECK(prints("PRINT __FB_ARG_COUNT__(a, b, c); __FB_ARG_COUNT__(); __FB_ARG_COUNT__(x)",
                 " 3 0 1\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(1, a, b, c)); __FB_QUOTE__(__FB_ARG_EXTRACT__(5, a, b))",
                 "b\n"));
    CHECK(stops("PRINT __FB_ARG_EXTRACT__(-1, a, b)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a b c, b)); __FB_QUOTE__(__FB_ARG_RIGHTOF__(a b c, b)); __FB_QUOTE__(__FB_ARG_LEFTOF__(a b c, z, none))",
                 "acnone\n"));
    CHECK(prints("PRINT __FB_EVAL__(1 + 2); __FB_EVAL__(\"a\" + \"b\"); __FB_EVAL__(7 \\ 2)",
                 " 3ab 3\n"));
    CHECK(prints("#define A 5\n"
                 "PRINT __FB_EVAL__(A * 2)",
                 " 10\n"));
    CHECK(prints("PRINT __FB_IIF__(1 > 0, \"yes\", \"no\"); __FB_IIF__(0, 1, 2)",
                 "yes 2\n"));
    CHECK(stops("__FB_UNIQUEID_POP__(s)\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNIQUEID__(s))",
                 "\n"));
    CHECK(prints("#define Q(x) __FB_QUOTE__(x)\n"
                 "PRINT Q(abc)",
                 "abc\n"));
    CHECK(prints("#if __FB_ARG_COUNT__(a, b) = 2\n"
                 "PRINT \"two\"\n"
                 "#endif",
                 "two\n"));
    CHECK(stops("PRINT __FB_QUOTE__",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("DIM x AS INTEGER = 2\n"
                "PRINT __FB_EVAL__(x)",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("PRINT __FB_EVAL__(1 +)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT __FB_JOIN__(a)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("PRINT __FB_IIF__(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __FB_EVAL__(1.5 * 2); __FB_EVAL__(10 / 4); __FB_EVAL__(-3)",
                 " 3 2.5-3\n"));
    CHECK(prints("PRINT __FB_EVAL__(1 = 1); __FB_EVAL__(5 MOD 3); __FB_EVAL__(2 ^ 10)",
                 "-1 2 1024\n"));
    CHECK(prints("#define B(x) x * 2\n"
                 "PRINT __FB_EVAL__(B(3))",
                 " 6\n"));
    CHECK(prints("PRINT __FB_QUOTE__(  spaced  )",
                 "spaced\n"));
    CHECK(prints("PRINT __FB_ARG_COUNT__(a, (b, c), d)",
                 " 3\n"));
    CHECK(prints("PRINT __FB_ARG_COUNT__(a, \"x,y\", d)",
                 " 3\n"));
    CHECK(prints("PRINT LEN(__FB_QUOTE__(a\\b))",
                 " 3\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__LINE__)",
                 "1\n"));
    CHECK(prints("PRINT __FB_EVAL__(\"x\")",
                 "x\n"));
    CHECK(prints("PRINT __FB_UNQUOTE__(\"1 + 2\") * 2",
                 " 5\n"));
    CHECK(prints("#define ARGS 1, 2, 3\n"
                 "PRINT __FB_ARG_COUNT__(ARGS)",
                 " 3\n"));
    CHECK(prints("#macro m(a...)\n"
                 "PRINT __FB_ARG_COUNT__(a)\n"
                 "#endmacro\n"
                 "m(1, 2, 3)\n"
                 "m()",
                 " 3\n"
                 " 0\n"));
    CHECK(prints("PRINT __FB_ARG_EXTRACT__(0, 10, 20)",
                 " 10\n"));
    CHECK(prints("PRINT __FB_ARG_EXTRACT__(1 + 1, 10, 20, 30)",
                 " 30\n"));
    CHECK(prints("#ifdef __FB_QUOTE__\n"
                 "PRINT \"def\"\n"
                 "#endif",
                 "def\n"));
    CHECK(prints("#undef __FB_QUOTE__\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("PRINT __FB_QUOTE__(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __fb_quote__(x)",
                 "x\n"));
    CHECK(prints("PRINT __FB_EVAL__(&hFF); __FB_EVAL__(1e3)",
                 " 255 1000\n"));
    CHECK(prints("PRINT __FB_EVAL__(\"a\" & 1)",
                 "a1\n"));
    CHECK(stops("PRINT __FB_QUERY_SYMBOL__(0, x)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1 + 2))",
                 "3\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(\"a\" + \"b\"))",
                 "$\"ab\"\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(10 / 4))",
                 "2.5\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(0.1 + 0.2))",
                 "0.3\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1 / 3))",
                 "0.3333333333333333\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1e20))",
                 "1e+020\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1e-5))",
                 "1e-005\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(-3))",
                 "-3\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(2.5!))",
                 "2.5\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1 / 3!))",
                 "0.3333333333333333\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1 = 1))",
                 "-1\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(TRUE))",
                 "true\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(&hFFFFFFFFFFFFFFFF))",
                 "-1\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(9223372036854775807 + 1))",
                 "-9223372036854775808\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_EVAL__(5 \\ 0))",
                BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1 / 0))",
                 "1.#INF\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(\"a\" < \"b\"))",
                 "-1\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(\"x\" & 1))",
                 "$\"x1\"\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_EVAL__(3 MOD 0))",
                BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(2 ^ 0.5))",
                 "1.414213562373095\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(NOT 5))",
                 "-6\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(-0.0))",
                 "-0\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(12345678901234567))",
                 "12345678901234567\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_EVAL__(1, 2))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__())",
                 "\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(  7  ))",
                 "7\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1.0))",
                 "1\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(1e300 * 1e300))",
                 "1.#INF\n"));
    CHECK(prints("#define X __FB_EVAL__(1+1)\n"
                 "PRINT __FB_QUOTE__(X)",
                 "2\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_UNQUOTE__(\"a\"\"b\"))",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNQUOTE__(!\"a\\tb\"))",
                 "!\"a\\tb\"\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNQUOTE__(  \"ab\"  ))",
                 "ab\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNQUOTE__(\"ab\" + \"c\"))",
                 "ab\" + \"c\n"));
}

/**
 * More of FreeBASIC's macros with parameters, and #IF's booleans and
 * joined strings, as fbc 1.10.1 works them out.
 */
static void test_preprocessor_functions_more(void) {
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNQUOTE__())",
                 "\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_JOIN__(a b, c d))",
                 "a bc d\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_JOIN__(, x))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_JOIN__(a, b, c))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a + b, +))",
                 "a\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a(1)+b, +))",
                 "\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(\"x y\" AND q, and))",
                 "\"x y\"\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_RIGHTOF__(a b, b))",
                 "\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_RIGHTOF__(a b, b, none))",
                 "none\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(, b))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a b c, b, x, y))",
                 "a\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(1.5 2, 2))",
                 "1.5\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a  >=  b, >=))",
                 "a\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_LEFTOF__(a.b c, c))",
                 "a.b\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(1, a, (b, c), d))",
                 "(b, c)\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(\"1\", a, b))",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(1.7, a, b, c))",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(1))",
                 "\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__())",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(0, a))",
                 "a\n"));
    CHECK(prints("PRINT __FB_ARG_COUNT__(,)",
                 " 2\n"));
    CHECK(prints("PRINT __FB_ARG_COUNT__( )",
                 " 0\n"));
    CHECK(prints("PRINT __FB_ARG_COUNT__(a,)",
                 " 2\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_IIF__(\"x\", a, b))",
                 "b\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_IIF__(0.5, a, b))",
                 "a\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_IIF__(1, a b, c))",
                 "a b\n"));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_IIF__(1, , b))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_IIF__(1, a, b, c))",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("PRINT __FB_QUOTE__(__FB_UNIQUEID__())",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("__FB_UNIQUEID_PUSH__()\n"
                "PRINT 1",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("__FB_UNIQUEID_PUSH__(a b)\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("__FB_UNIQUEID_PUSH__(s)\n"
                 "DIM __FB_UNIQUEID__(s) AS INTEGER = 4\n"
                 "PRINT __FB_UNIQUEID__(s)",
                 " 4\n"));
    CHECK(stops("PRINT __FB_QUOTE__(a, b)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("PRINT __FB_QUOTE__(\"\")",
                 "\"\"\n"));
    CHECK(prints("PRINT __FB_QUOTE__((a, b))",
                 "(a, b)\n"));
    CHECK(prints("#define W(x) __FB_JOIN__(x, 1)\n"
                 "DIM q1 AS INTEGER = 9\n"
                 "PRINT W(q)",
                 " 9\n"));
    CHECK(prints("PRINT __FB_QUOTE__ (x)",
                 "x\n"));
    CHECK(prints("#if __FB_EVAL__(1 + 1) = 2\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#if __FB_IIF__(1, 3, 0)\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(stops("#define __FB_QUOTE__(x) x\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("#ifdef __FB_EVAL__\n"
                 "PRINT 1\n"
                 "#endif",
                 " 1\n"));
    CHECK(prints("PRINT __FB_EVAL__(__FB_ARG_COUNT__(a, b) * 3)",
                 " 6\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(\"a\" + __FB_QUOTE__(b)))",
                 "$\"ab\"\n"));
    CHECK(stops("PRINT __FB_ARG_COUNT__",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNIQUEID__(s)); __FB_QUOTE__(__FB_UNIQUEID__(s))",
                 "\n"));
    CHECK(stops("__FB_UNIQUEID_PUSH__(s)\n"
                "__FB_UNIQUEID_PUSH__(s)\n"
                "__FB_UNIQUEID_POP__(s)\n"
                "__FB_UNIQUEID_POP__(s)\n"
                "__FB_UNIQUEID_POP__(s)\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 5));
    CHECK(prints("#if 0\n"
                 "__FB_UNIQUEID_POP__(s)\n"
                 "#endif\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("#define m __FB_UNIQUEID_POP__(s)\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("#if TRUE\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#if TRUE = -1\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#if \"a\" + \"b\" = \"ab\"\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#if \"x\" & 1 = \"x1\"\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "y\n"));
    CHECK(stops("#if \"a\" + 1\n"
                "PRINT \"y\"\n"
                "#endif",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(prints("PRINT $\"a\"\"b\"; LEN($\"xy\")",
                 "a\"b 2\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_QUOTE__(a))",
                 "$\"a\"\n"));
    CHECK(prints("#define E(x) __FB_EVAL__(x * 2)\n"
                 "#if E(3) = 6\n"
                 "PRINT \"six\"\n"
                 "#endif",
                 "six\n"));
    CHECK(prints("#undef __FB_JOIN__\n"
                 "DIM __FB_JOIN__ AS INTEGER = 3\n"
                 "PRINT __FB_JOIN__",
                 " 3\n"));
    CHECK(stops("#if 0\n"
                "__FB_UNIQUEID_POP__(s)\n"
                "#endif\n"
                "__FB_UNIQUEID_PUSH__(s)\n"
                "PRINT __FB_UNIQUEID__(s) = __FB_UNIQUEID__(s)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 5));
    CHECK(prints("PRINT __FB_EVAL__(\"a\" & 1.5 & TRUE)",
                 "a1.5true\n"));
    CHECK(prints("#if FALSE\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "n\n"));
    CHECK(prints("#if NOT FALSE\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "y\n"));
    CHECK(stops("#if TRUE = \"TRUE\"\n"
                "PRINT \"y\"\n"
                "#endif",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(stops("PRINT __FB_EVAL__(1 2)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("#if 1 2\n"
                "#endif",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("PRINT __FB_EVAL__(-9223372036854775807 - 1)",
                 "-9223372036854775808\n"));
    CHECK(prints("PRINT __FB_EVAL__(\"\")",
                 "\n"));
    CHECK(stops("PRINT \"[\" & __FB_ARG_LEFTOF__(a  b  c, C) & \"]\"",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("#define LIST a, b, c\n"
                 "PRINT __FB_QUOTE__(__FB_ARG_EXTRACT__(2, LIST))",
                 "c\n"));
    CHECK(prints("PRINT __FB_IIF__(TRUE, 1, 2); __FB_IIF__(\"\", 1, 2)",
                 " 1 2\n"));
    CHECK(prints("__FB_UNIQUEID_PUSH__(s)\n"
                 "__FB_UNIQUEID_PUSH__(s)\n"
                 "__FB_UNIQUEID_POP__(s)\n"
                 "__FB_UNIQUEID_POP__(s)\n"
                 "PRINT __FB_QUOTE__(__FB_UNIQUEID__(s))",
                 "\n"));
    CHECK(prints("#define QQ(x) __FB_QUOTE__(x)\n"
                 "PRINT QQ(a \"q\" b)",
                 "a \"q\" b\n"));
    CHECK(stops("PRINT __FB_EVAL__(5 \\ 0)",
                BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(prints("PRINT __FB_ARG_RIGHTOF__(x = 3, =)",
                 " 3\n"));
    CHECK(stops("PRINT __FB_EVAL__(defined(__FB_MAIN__))",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("#if __FB_EVAL__(\"a\") = \"a\"\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("PRINT __FB_UNQUOTE__($\"\")",
                 "\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_UNQUOTE__(\"\"))",
                 "\n"));
}

/**
 * FreeBASIC's macros with parameters that are ordinary macros (RGB,
 * LOBYTE, HIWORD, __FB_MIN_VERSION__ and the others), as fbc 1.10.1
 * defines them: their values, and their names, taken where they are
 * declared.
 */
static void test_preprocessor_builtin_macros(void) {
    CHECK(prints("PRINT LOBYTE(258); HIBYTE(258); LOWORD(65537); HIWORD(65537)",
                 "2111\n"));
    CHECK(prints("PRINT LOBYTE(-1); HIBYTE(-1); LOWORD(-1); HIWORD(-1)",
                 "2552556553565535\n"));
    CHECK(prints("PRINT LOBYTE(2.7); HIWORD(&h123456789)",
                 "39029\n"));
    CHECK(prints("DIM n AS LONGINT = &h1234567890\n"
                 "PRINT HEX(LOWORD(n)); \" \"; HEX(HIWORD(n)); \" \"; HEX(LOBYTE(n)); \" \"; HEX(HIBYTE(n))",
                 "7890 3456 90 78\n"));
    CHECK(stops("DIM lobyte AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("PRINT lobyte",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("PRINT LOBYTE(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("#undef LOBYTE\n"
                 "DIM lobyte AS INTEGER = 4\n"
                 "PRINT lobyte",
                 " 4\n"));
    CHECK(stops("#define LOBYTE(x) x\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("#define LOBYTE(x) (cuint(x) and &h000000FF)\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("#ifdef LOBYTE\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#ifdef RGB\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#undef RGB\n"
                 "DIM rgb AS INTEGER = 2\n"
                 "PRINT rgb",
                 " 2\n"));
    CHECK(prints("#if __FB_MIN_VERSION__(1, 10, 0)\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "y\n"));
    CHECK(prints("#if __FB_MIN_VERSION__(1, 10, 2)\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "n\n"));
    CHECK(prints("#if __FB_MIN_VERSION__(2, 0, 0)\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "n\n"));
    CHECK(prints("PRINT __FB_MIN_VERSION__(0, 18, 2)",
                 "-1\n"));
    CHECK(stops("PRINT __FB_MIN_VERSION__(1, 10)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("#define X LOBYTE\n"
                 "PRINT X(300)",
                 "44\n"));
    CHECK(stops("SUB lobyte\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("PRINT LOBYTE(\"a\")",
                 "0\n"));
    CHECK(prints("DIM r AS ULONG = RGB(1, 2, 3)\n"
                 "PRINT r; RGBA(1, 2, 3, 4)",
                 "427825613167174915\n"));
    CHECK(prints("PRINT __FB_QUOTE__(LOBYTE(x))",
                 "(cuint(x) and &h000000FF)\n"));
    CHECK(prints("#define T(x) #x\n"
                 "PRINT T(LOBYTE(1))",
                 "(cuint(1) and &h000000FF)\n"));
    CHECK(prints("PRINT lobyte (258)",
                 "2\n"));
    CHECK(stops("PRINT RGB(1, 2)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("PRINT RGB(1, 2, 3, 4)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("FUNCTION rgb(a AS INTEGER) AS INTEGER\n"
                "  RETURN a\n"
                "END FUNCTION",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(stops("SUB rgb\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("CONST rgb = 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("PRINT RGB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("DIM a(2) AS INTEGER\n"
                "PRINT RGB(, 1, 2)",
                BASIC_ERR_EXPECTED_EXPRESSION, 2));
    CHECK(prints("CONST c = RGB(1, 2, 3)\n"
                 "PRINT c",
                 "4278256131\n"));
    CHECK(prints("DATA RGB(1, 2, 3)\n"
                 "DIM s AS STRING\n"
                 "READ s\n"
                 "PRINT s",
                 "4278256131\n"));
    CHECK(prints("PRINT RGB(300, -1, 2.6); RGBA(1, 2, 3, 300)",
                 "4281138947738263555\n"));
    CHECK(prints("PRINT LOBYTE(\"12\")",
                 "12\n"));
    CHECK(prints("#undef RGB\n"
                 "FUNCTION rgb(a AS INTEGER) AS INTEGER\n"
                 "  RETURN a * 2\n"
                 "END FUNCTION\n"
                 "PRINT rgb(4)",
                 " 8\n"));
    CHECK(prints("#ifdef LOBYTE\n"
                 "#undef LOBYTE\n"
                 "#endif\n"
                 "#ifndef LOBYTE\n"
                 "PRINT \"gone\"\n"
                 "#endif",
                 "gone\n"));
    CHECK(prints("#if __FB_MIN_VERSION__(1, 9, 9) AND NOT __FB_MIN_VERSION__(1, 10, 2)\n"
                 "PRINT \"1.10.0 or 1.10.1\"\n"
                 "#endif",
                 "1.10.0 or 1.10.1\n"));
    CHECK(prints("PRINT HIBYTE(LOWORD(&hABCD1234))",
                 "18\n"));
    CHECK(prints("ASSERT(1 = 2)\n"
                 "PRINT \"after\"",
                 "after\n"));
    CHECK(prints("#ifdef ASSERT\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(stops("DIM assert AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("ASSERT(1, 2)\n"
                "PRINT 1",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(prints("ASSERTWARN(0)\n"
                 "PRINT \"w\"",
                 "w\n"));
    CHECK(stops("PRINT VA_ARG(0, INTEGER)",
                BASIC_ERR_UNSUPPORTED_GCC, 1));
    CHECK(prints("#ifdef VA_ARG\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(stops("DIM va_next AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("#ifdef OFFSETOF\n"
                 "PRINT \"y\"\n"
                 "#endif",
                 "y\n"));
    CHECK(stops("ASSERT\n"
                "PRINT 1",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("PRINT __FB_QUOTE__(ASSERT(x > 1))",
                 "\n"));
    CHECK(prints("ASSERT(nope)\n"
                 "PRINT 2",
                 " 2\n"));
}

/**
 * TYPEOF of an expression with names in it in the parameters of
 * overloaded procedures, DECLAREs and member procedures, as in fbc
 * 1.10.1: compared by the types they resolve to, where they stand. A
 * parameter's type sees no parameter of its procedure.
 */
static void test_typeof_signatures(void) {
    CHECK(prints("DIM SHARED gi AS INTEGER, gd AS DOUBLE\n"
                 "SUB f OVERLOAD(a AS TYPEOF(gi + 1))\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB f(a AS TYPEOF(gd + 1))\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "f 2.5\n"
                 "f 2",
                 "d\n"
                 "i\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi + 1))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi * 2))\n"
                "END SUB\n"
                "SUB f(a AS TYPEOF(gi + 1))\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "DECLARE SUB f(a AS TYPEOF(gi + 1))\n"
                 "f 2.5\n"
                 "SUB f(a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB",
                 " 2\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "DECLARE SUB f(a AS TYPEOF(gi + 1))\n"
                "SUB f(a AS DOUBLE)\n"
                "  PRINT a\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 3));
    CHECK(prints("DIM SHARED gb AS BYTE\n"
                 "SUB f OVERLOAD(a AS TYPEOF(gb + gb))\n"
                 "  PRINT \"x\"\n"
                 "END SUB\n"
                 "SUB f(a AS BYTE)\n"
                 "  PRINT \"b\"\n"
                 "END SUB\n"
                 "f 1",
                 "x\n"));
    CHECK(stops("DIM SHARED gb AS BYTE\n"
                "SUB f OVERLOAD(a AS TYPEOF(gb + gb))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("FUNCTION g() AS SHORT\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "SUB f OVERLOAD(a AS TYPEOF(g()))\n"
                "END SUB\n"
                "SUB f(a AS SHORT)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 6));
    CHECK(stops("DIM SHARED arr(3) AS LONG\n"
                "SUB f OVERLOAD(a AS TYPEOF(arr(0)))\n"
                "END SUB\n"
                "SUB f(a AS LONG)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("TYPE T\n"
                "  x AS SHORT\n"
                "END TYPE\n"
                "DIM SHARED r AS T\n"
                "SUB f OVERLOAD(a AS TYPEOF(r.x))\n"
                "END SUB\n"
                "SUB f(a AS SHORT)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 7));
    CHECK(stops("DIM SHARED s AS STRING\n"
                "SUB f OVERLOAD(a AS TYPEOF(LEN(s)))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi = 1))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED s AS STRING\n"
                "SUB f OVERLOAD(a AS TYPEOF(s + \"x\"))\n"
                "END SUB\n"
                "SUB f(a AS STRING)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gs AS SINGLE\n"
                "SUB f OVERLOAD(a AS TYPEOF(gs * 2))\n"
                "END SUB\n"
                "SUB f(a AS SINGLE)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gs AS SINGLE\n"
                "SUB f OVERLOAD(a AS TYPEOF(gs * 2.0))\n"
                "END SUB\n"
                "SUB f(a AS DOUBLE)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("CONST k = 5\n"
                "SUB f OVERLOAD(a AS TYPEOF(k + 1))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "FUNCTION f OVERLOAD(a AS INTEGER) AS TYPEOF(gi + 1.5)\n"
                 "  RETURN a\n"
                 "END FUNCTION\n"
                 "FUNCTION f(a AS DOUBLE) AS DOUBLE\n"
                 "  RETURN a\n"
                 "END FUNCTION\n"
                 "PRINT f(1)",
                 " 1\n"));
    CHECK(stops("TYPE T\n"
                "  x AS SHORT\n"
                "  DECLARE SUB m OVERLOAD(a AS TYPEOF(x + 1))\n"
                "  DECLARE SUB m(a AS INTEGER)\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 3));
    CHECK(prints("DIM SHARED gu AS ULONG\n"
                 "SUB f OVERLOAD(a AS TYPEOF(-gu))\n"
                 "END SUB\n"
                 "SUB f(a AS ULONG)\n"
                 "END SUB",
                 ""));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi \\ 2))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi / 2))\n"
                "END SUB\n"
                "SUB f(a AS DOUBLE)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("SUB f OVERLOAD(a AS TYPEOF(nope + 1))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(IIF(gi, 1, 2)))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(CSNG(gi)))\n"
                "END SUB\n"
                "SUB f(a AS SINGLE)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("TYPE T\n"
                "  x AS SHORT\n"
                "  DECLARE SUB m(a AS TYPEOF(x))\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 3));
    CHECK(stops("TYPE T\n"
                "  x AS SHORT\n"
                "  DECLARE SUB m(a AS TYPEOF(x + 1))\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 3));
    CHECK(stops("TYPE T\n"
                "  STATIC x AS SHORT\n"
                "  z AS INTEGER\n"
                "  DECLARE SUB m OVERLOAD(a AS TYPEOF(x + 1))\n"
                "  DECLARE SUB m(a AS INTEGER)\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE T\n"
                "  z AS INTEGER\n"
                "  DECLARE SUB m OVERLOAD(a AS TYPEOF(gi + 1))\n"
                "  DECLARE SUB m(a AS INTEGER)\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(prints("DIM SHARED gi AS INTEGER, gd AS DOUBLE\n"
                 "TYPE T\n"
                 "  z AS INTEGER\n"
                 "  DECLARE SUB m OVERLOAD(a AS TYPEOF(gi + 1))\n"
                 "  DECLARE SUB m(a AS TYPEOF(gd + 1))\n"
                 "END TYPE\n"
                 "SUB T.m(a AS INTEGER)\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB T.m(a AS DOUBLE)\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.m 2.5\n"
                 "v.m 2",
                 "d\n"
                 "i\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE T\n"
                "  z AS INTEGER\n"
                "  DECLARE SUB m(a AS TYPEOF(gi + 1))\n"
                "END TYPE\n"
                "SUB T.m(a AS DOUBLE)\n"
                "END SUB",
                BASIC_ERR_DECLARATION_OUTSIDE_CLASS, 6));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "TYPE T\n"
                 "  z AS INTEGER\n"
                 "  DECLARE SUB m(a AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.m(a AS TYPEOF(gi + 1))\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.m 3",
                 " 3\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE T\n"
                "  z AS INTEGER\n"
                "  DECLARE CONSTRUCTOR(a AS TYPEOF(gi + 1))\n"
                "  DECLARE CONSTRUCTOR(a AS INTEGER)\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "NAMESPACE N\n"
                 "  DECLARE SUB f OVERLOAD(a AS TYPEOF(gi + 1))\n"
                 "  DECLARE SUB f(a AS DOUBLE)\n"
                 "END NAMESPACE\n"
                 "SUB N.f(a AS INTEGER)\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB N.f(a AS DOUBLE)\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "N.f 2\n"
                 "N.f 2.5",
                 "i\n"
                 "d\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "NAMESPACE N\n"
                "  SUB f OVERLOAD(a AS TYPEOF(gi + 1))\n"
                "  END SUB\n"
                "  SUB f(a AS INTEGER)\n"
                "  END SUB\n"
                "END NAMESPACE",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "DECLARE SUB f OVERLOAD(a AS TYPEOF(gi + 1))\n"
                 "DECLARE SUB f(a AS DOUBLE)\n"
                 "f 2\n"
                 "SUB f(a AS INTEGER)\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB f(a AS DOUBLE)\n"
                 "  PRINT \"d\"\n"
                 "END SUB",
                 "i\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "DECLARE SUB f OVERLOAD(a AS INTEGER)\n"
                 "DECLARE SUB f(a AS DOUBLE)\n"
                 "SUB f(a AS TYPEOF(gi + 1))\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "SUB f(a AS DOUBLE)\n"
                 "  PRINT \"d\"\n"
                 "END SUB\n"
                 "f 2\n"
                 "f 1.5",
                 "i\n"
                 "d\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "DECLARE SUB f OVERLOAD(a AS TYPEOF(gi + 1))\n"
                "DECLARE SUB f(a AS INTEGER)",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "DECLARE FUNCTION f(a AS TYPEOF(gi + 1)) AS INTEGER\n"
                "FUNCTION f(a AS INTEGER) AS DOUBLE\n"
                "  RETURN 1\n"
                "END FUNCTION",
                BASIC_ERR_RETURN_TYPE_MISMATCH, 3));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE T\n"
                "  z AS INTEGER\n"
                "  DECLARE OPERATOR +=(a AS TYPEOF(gi + 1))\n"
                "  DECLARE OPERATOR +=(a AS INTEGER)\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 5));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "DECLARE SUB f OVERLOAD(a AS INTEGER)\n"
                "SUB f(a AS TYPEOF(gi + 1), b AS INTEGER = 2)\n"
                "  DIM c AS INTEGER = 7\n"
                "  GOTO x\n"
                "  PRINT \"no\"\n"
                "  x:\n"
                "  PRINT a; b; c\n"
                "END SUB\n"
                "SUB f(a AS DOUBLE)\n"
                "END SUB\n"
                "f 4",
                BASIC_ERR_AMBIGUOUS_OVERLOAD, 12));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi + 1), b AS TYPEOF(a * 2))\n"
                "  PRINT a; b\n"
                "END SUB\n"
                "SUB f(a AS DOUBLE)\n"
                "END SUB\n"
                "f 4, 5",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(stops("SUB f(a AS INTEGER, b AS TYPEOF(a))\n"
                "  PRINT b\n"
                "END SUB\n"
                "f 1, 2",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("SUB f(a AS INTEGER, b AS TYPEOF(a + 1))\n"
                "  PRINT b\n"
                "END SUB\n"
                "f 1, 2",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("DIM SHARED a AS DOUBLE\n"
                 "SUB f(a AS INTEGER, b AS TYPEOF(a))\n"
                 "  PRINT b\n"
                 "END SUB\n"
                 "f 1, 2.5",
                 " 2.5\n"));
    CHECK(prints("DIM SHARED a AS DOUBLE\n"
                 "SUB f(a AS INTEGER, b AS TYPEOF(a + 1))\n"
                 "  PRINT b\n"
                 "END SUB\n"
                 "f 1, 2.5",
                 " 2.5\n"));
    CHECK(prints("DIM SHARED a AS DOUBLE\n"
                 "FUNCTION f(a AS INTEGER) AS TYPEOF(a)\n"
                 "  RETURN 2.5\n"
                 "END FUNCTION\n"
                 "PRINT f(1)",
                 " 2.5\n"));
    CHECK(stops("TYPE T\n"
                "  x AS SHORT\n"
                "  DECLARE SUB m(a AS INTEGER)\n"
                "END TYPE\n"
                "SUB T.m(a AS TYPEOF(x))\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 5));
    CHECK(stops("TYPE T\n"
                "  x AS SHORT\n"
                "  DECLARE SUB m(a AS INTEGER)\n"
                "END TYPE\n"
                "SUB T.m(a AS TYPEOF(x + 1))\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_ONLY_STATIC_MEMBERS, 5));
    CHECK(stops("TYPE T\n"
                "  STATIC x AS DOUBLE\n"
                "  DECLARE SUB m(a AS DOUBLE)\n"
                "END TYPE\n"
                "DIM T.x AS DOUBLE\n"
                "SUB T.m(a AS TYPEOF(x + 1))\n"
                "  PRINT a\n"
                "END SUB\n"
                "DIM v AS T\n"
                "v.m 2.5",
                BASIC_ERR_EMPTY_TYPE, 4));
    CHECK(stops("TYPE T\n"
                "  STATIC x AS DOUBLE\n"
                "  DECLARE SUB m(a AS TYPEOF(x * 2))\n"
                "END TYPE\n"
                "DIM T.x AS DOUBLE\n"
                "SUB T.m(a AS DOUBLE)\n"
                "  PRINT a\n"
                "END SUB\n"
                "DIM v AS T\n"
                "v.m 2.5",
                BASIC_ERR_EMPTY_TYPE, 4));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "SUB f(a AS TYPEOF(gi + 1) = 3)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "f",
                 " 3\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "SUB f(a() AS TYPEOF(gi + 1))\n"
                 "  PRINT a(0)\n"
                 "END SUB\n"
                 "DIM x(2) AS INTEGER\n"
                 "f x()",
                 " 0\n"));
    CHECK(prints("DIM x AS INTEGER\n"
                 "SUB f(a AS TYPEOF(x + 1))\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "f 2.5",
                 " 2\n"));
    CHECK(stops("DIM x AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(x + 1))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE V\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "OPERATOR +(a AS V, b AS TYPEOF(gi + 1)) AS V\n"
                "  RETURN a\n"
                "END OPERATOR\n"
                "OPERATOR +(a AS V, b AS INTEGER) AS V\n"
                "  RETURN a\n"
                "END OPERATOR",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "TYPE V\n"
                 "  n AS INTEGER\n"
                 "END TYPE\n"
                 "OPERATOR +(a AS V, b AS TYPEOF(gi + 1)) AS V\n"
                 "  PRINT \"i\"\n"
                 "  RETURN a\n"
                 "END OPERATOR\n"
                 "OPERATOR +(a AS V, b AS DOUBLE) AS V\n"
                 "  PRINT \"d\"\n"
                 "  RETURN a\n"
                 "END OPERATOR\n"
                 "DIM v AS V\n"
                 "v = v + 1\n"
                 "v = v + 1.5",
                 "i\n"
                 "d\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "TYPE T\n"
                 "  z AS INTEGER\n"
                 "  DECLARE STATIC SUB m(a AS TYPEOF(gi + 1))\n"
                 "  DECLARE CONST SUB c(a AS TYPEOF(gi + 1))\n"
                 "END TYPE\n"
                 "SUB T.m(a AS INTEGER)\n"
                 "  PRINT \"m\"; a\n"
                 "END SUB\n"
                 "SUB T.c(a AS INTEGER)\n"
                 "  PRINT \"c\"; a\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "T.m 1\n"
                 "v.c 2",
                 "m 1\n"
                 "c 2\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE T\n"
                "  z AS INTEGER\n"
                "  DECLARE SUB m(a AS TYPEOF(gi + 1))\n"
                "END TYPE\n"
                "STATIC SUB T.m(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_STATIC_NOT_IN_DECLARE, 6));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "TYPE T\n"
                 "  z AS INTEGER\n"
                 "  DECLARE SUB m(a AS INTEGER)\n"
                 "END TYPE\n"
                 "SUB T.m(a AS TYPEOF(gi + 1))\n"
                 "  GOTO e\n"
                 "  PRINT \"no\"\n"
                 "  e:\n"
                 "  PRINT z + a\n"
                 "END SUB\n"
                 "DIM v AS T\n"
                 "v.z = 4\n"
                 "v.m 3",
                 " 7\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "TYPE T\n"
                 "  z AS INTEGER\n"
                 "  DECLARE CONSTRUCTOR(a AS TYPEOF(gi + 1))\n"
                 "END TYPE\n"
                 "CONSTRUCTOR T(a AS INTEGER)\n"
                 "  z = a\n"
                 "END CONSTRUCTOR\n"
                 "DIM v AS T = T(5)\n"
                 "PRINT v.z",
                 " 5\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "TYPE T\n"
                 "  z AS INTEGER\n"
                 "  DECLARE PROPERTY p(a AS TYPEOF(gi + 1)) AS INTEGER\n"
                 "  DECLARE PROPERTY p(a AS TYPEOF(gi + 1), v AS INTEGER)\n"
                 "END TYPE\n"
                 "PROPERTY T.p(a AS INTEGER) AS INTEGER\n"
                 "  RETURN z + a\n"
                 "END PROPERTY\n"
                 "PROPERTY T.p(a AS INTEGER, v AS INTEGER)\n"
                 "  z = v\n"
                 "END PROPERTY\n"
                 "DIM t1 AS T\n"
                 "t1.p(0) = 3\n"
                 "PRINT t1.p(1)",
                 " 4\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f(a AS TYPEOF(gi + 1))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "DECLARE SUB f(a AS TYPEOF(gi + 1))\n"
                "DECLARE SUB f(a AS INTEGER)",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "TYPE T\n"
                "  z AS INTEGER\n"
                "  DECLARE SUB m(a AS TYPEOF(gi + 1))\n"
                "END TYPE\n"
                "SUB T.m(a AS INTEGER)\n"
                "END SUB\n"
                "SUB T.m(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 8));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "DECLARE SUB f(a AS TYPEOF(gi + 1), b AS INTEGER = 9)\n"
                 "SUB f(a AS INTEGER, b AS INTEGER)\n"
                 "  PRINT a; b\n"
                 "END SUB\n"
                 "f 1",
                 " 1 9\n"));
}

/**
 * __FB_ARGC__, as in fbc 1.10.1: a LONG of the main program's own, 1 as a
 * program here has no arguments; no constant, not seen in procedures,
 * defined for #IFDEF. Also DEFINED, a keyword in a program; a field's
 * starting value naming the main program's variable (LOCAL SYMBOLS CAN'T
 * BE REFERENCED); a keyword as a procedure's name.
 */
static void test_fb_argc(void) {
    CHECK(prints("PRINT __FB_ARGC__",
                 " 1\n"));
    CHECK(stops("SUB s()\n"
                "  PRINT __FB_ARGC__\n"
                "END SUB\n"
                "s",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(prints("#ifdef __FB_ARGC__\n"
                 "PRINT \"def\"\n"
                 "#else\n"
                 "PRINT \"undef\"\n"
                 "#endif",
                 "def\n"));
    CHECK(stops("#if __FB_ARGC__ = 1\n"
                "PRINT \"one\"\n"
                "#endif",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("DIM n AS INTEGER = __FB_ARGC__\n"
                 "PRINT n",
                 " 1\n"));
    CHECK(prints("__FB_ARGC__ = 5\n"
                 "PRINT __FB_ARGC__",
                 " 5\n"));
    CHECK(prints("PRINT SIZEOF(__FB_ARGC__)",
                 " 4\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_ARGC__)",
                 "__FB_ARGC__\n"));
    CHECK(prints("DIM x AS TYPEOF(__FB_ARGC__)\n"
                 "PRINT SIZEOF(x)",
                 " 4\n"));
    CHECK(prints("PRINT __FB_ARGC__ + 1",
                 " 2\n"));
    CHECK(stops("#define __FB_ARGC__ 3",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("#undef __FB_ARGC__\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("DIM __FB_ARGC__ AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("CONST c = __FB_ARGC__",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("PRINT defined(__FB_ARGC__)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("FUNCTION f() AS INTEGER\n"
                "  RETURN __FB_ARGC__\n"
                "END FUNCTION\n"
                "PRINT f()",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(stops("NAMESPACE N\n"
                "  DIM SHARED z AS INTEGER = __FB_ARGC__\n"
                "END NAMESPACE\n"
                "PRINT N.z",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("STATIC s AS INTEGER = __FB_ARGC__\n"
                "PRINT s",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("PRINT __FB_ARGC__(1)",
                BASIC_ERR_ARRAY_NOT_DIMENSIONED, 1));
    CHECK(prints("SWAP __FB_ARGC__, __FB_ARGC__\n"
                 "PRINT __FB_ARGC__",
                 " 1\n"));
    CHECK(prints("__FB_ARGC__ += 2\n"
                 "PRINT __FB_ARGC__",
                 " 3\n"));
    CHECK(prints("PRINT __fb_argc__",
                 " 1\n"));
    CHECK(stops("PRINT __FB_EVAL__(__FB_ARGC__)",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("DIM BYREF r AS LONG = __FB_ARGC__\n"
                 "r = 9\n"
                 "PRINT __FB_ARGC__",
                 " 9\n"));
    CHECK(prints("SUB t(BYREF v AS LONG)\n"
                 "  v = 4\n"
                 "END SUB\n"
                 "t __FB_ARGC__\n"
                 "PRINT __FB_ARGC__",
                 " 4\n"));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER = __FB_ARGC__\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.a",
                BASIC_ERR_LOCAL_REFERENCED, 2));
    CHECK(stops("DIM a AS INTEGER\n"
                "PRINT defined(a)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("PRINT defined",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM defined AS INTEGER",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("defined = 1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM n AS INTEGER = 3\n"
                "TYPE T\n"
                "  a AS INTEGER = n\n"
                "END TYPE\n"
                "DIM v AS T\n"
                "PRINT v.a",
                BASIC_ERR_LOCAL_REFERENCED, 3));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER = n\n"
                "END TYPE\n"
                "DIM n AS INTEGER = 3\n"
                "DIM v AS T\n"
                "PRINT v.a",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(prints("DIM SHARED n AS INTEGER = 3\n"
                 "TYPE T\n"
                 "  a AS INTEGER = n\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "PRINT v.a",
                 " 3\n"));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER = __FB_ARGC__\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_LOCAL_REFERENCED, 2));
    CHECK(prints("TYPE T\n"
                 "  defined AS INTEGER\n"
                 "END TYPE\n"
                 "DIM v AS T\n"
                 "v.defined = 2\n"
                 "PRINT v.defined",
                 " 2\n"));
    CHECK(prints("TYPE T\n"
                 "  defined AS INTEGER\n"
                 "  DECLARE SUB s()\n"
                 "END TYPE\n"
                 "SUB T.s()\n"
                 "END SUB\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("SUB defined()\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("#ifdef defined\n"
                 "PRINT \"def\"\n"
                 "#else\n"
                 "PRINT \"undef\"\n"
                 "#endif",
                 "def\n"));
    CHECK(stops("#define defined 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("PRINT LEN(defined)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("SUB dim()\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("SUB declare()\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("SUB typeof()\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("SUB print()\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("FUNCTION defined() AS INTEGER\n"
                "END FUNCTION",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DECLARE SUB defined()",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
}

/**
 * Small gaps, as in fbc 1.10.1: SIZEOF(UNSIGNED), SIZEOF(INTEGER < 2),
 * STOP = 3; INTEGER<B> of a CONST in overloaded and declared parameters;
 * the line of an error in an operation over continued lines.
 */
static void test_small_gaps(void) {
    CHECK(stops("PRINT SIZEOF(UNSIGNED)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("PRINT SIZEOF(INTEGER < 2)",
                BASIC_ERR_INVALID_SIZE, 1));
    CHECK(stops("STOP = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(prints("CONST B = 16\n"
                 "SUB f OVERLOAD(a AS INTEGER<B>)\n"
                 "  PRINT \"16\"\n"
                 "END SUB\n"
                 "SUB f(a AS INTEGER)\n"
                 "  PRINT \"i\"\n"
                 "END SUB\n"
                 "DIM x AS SHORT = 1\n"
                 "f x\n"
                 "f 5",
                 "16\n"
                 "i\n"));
    CHECK(stops("CONST B = 16\n"
                "SUB f OVERLOAD(a AS INTEGER<B>)\n"
                "END SUB\n"
                "SUB f(a AS SHORT)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("CONST B = 64\n"
                "SUB f OVERLOAD(a AS INTEGER<B>)\n"
                "END SUB\n"
                "SUB f(a AS LONGINT)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(prints("CONST B = 16\n"
                 "DECLARE SUB f(a AS INTEGER<B>)\n"
                 "SUB f(a AS SHORT)\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "f 3",
                 " 3\n"));
    CHECK(stops("CONST B = 32\n"
                "DECLARE SUB f(a AS INTEGER<B>)\n"
                "SUB f(a AS SHORT)\n"
                "  PRINT a\n"
                "END SUB\n"
                "f 3",
                BASIC_ERR_TYPE_MISMATCH, 3));
    CHECK(stops("PRINT 1 + _\n"
                "  2 + _\n"
                "  nope",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(stops("DIM x AS INTEGER = _\n"
                "  1 + _\n"
                "  \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 3));
    CHECK(stops("PRINT _\n"
                "  ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("IF 1 THEN _\n"
                "  PRINT nope",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(prints("PRINT SIZEOF(UNSIGNED INTEGER)",
                 " 8\n"));
    CHECK(prints("PRINT SIZEOF(UNSIGNED LONG)",
                 " 4\n"));
    CHECK(prints("PRINT SIZEOF(INTEGER<16>)",
                 " 2\n"));
    CHECK(stops("PRINT SIZEOF(INTEGER > 2)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("SYSTEM = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(stops("END = 3",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("CLS = 3",
                BASIC_ERR_RESULT_OUTSIDE_FUNCTION, 1));
    CHECK(stops("DIM u AS UNSIGNED\n"
                "PRINT SIZEOF(u)",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("DIM x AS INTEGER = 1 + _\n"
                "  \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DIM x AS INTEGER = 1 _\n"
                " + \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DIM x AS INTEGER = \"a\" + _\n"
                "  1",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DIM x AS INTEGER\n"
                "x = 1 + _\n"
                "  \"a\" + _\n"
                "  2",
                BASIC_ERR_TYPE_MISMATCH, 3));
    CHECK(stops("DIM x AS INTEGER\n"
                "x = _\n"
                "  \"a\"",
                BASIC_ERR_INVALID_ASSIGNMENT, 3));
    CHECK(stops("DIM x AS INTEGER = _\n"
                "  \"a\"",
                BASIC_ERR_INVALID_DATA_TYPES, 2));
    CHECK(stops("PRINT LEFT(\"a\", _\n"
                "  \"b\")",
                BASIC_ERR_NO_MATCHING_OVERLOAD, 2));
    CHECK(stops("PRINT 1 + _\n"
                "  (\"a\")",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DIM s AS STRING = \"a\" * _\n"
                "  2",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("PRINT -_\n"
                "  \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("PRINT NOT _\n"
                "  \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("DIM x AS INTEGER = (1 + _\n"
                "  \"a\") * 2",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(stops("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f _\n"
                "  \"a\"",
                BASIC_ERR_TYPE_MISMATCH, 4));
    CHECK(stops("IF \"a\" + _\n"
                "  1 THEN\n"
                "END IF",
                BASIC_ERR_TYPE_MISMATCH, 2));
}

/**
 * What fbc 1.10.1 reports for a character no token is made of (~, |, `,
 * a lone ! or $) and for other tokens where they do not fit: what it
 * expected there. EXPECTED END-OF-LINE where no statement starts or one
 * has ended, EXPECTED IDENTIFIER where a name belongs, EXPECTED
 * EXPRESSION where a value does; EXPECTED CONSTANT and EXPECTED
 * INITIALIZER after CONST's and VAR's "=", EXPECTED ',' OR ';' after LINE
 * INPUT, DEFAULT TYPES ... for a FUNCTION without AS; LINE's colour and
 * box each left out.
 */
static void test_stray_characters(void) {
    CHECK(stops("PRINT 1 ~ 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT !",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM a AS INTEGER = ~",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT ~1",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM x AS INTEGER\n"
                "x = 1 |",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("DIM a AS INTEGER ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("IF 1 ~ THEN\n"
                "END IF",
                BASIC_ERR_EXPECTED_THEN, 1));
    CHECK(stops("PRINT (1 ~)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(stops("SUB f(a AS INTEGER)\n"
                "END SUB\n"
                "f(~)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(stops("PRINT \"a\"; ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM ~ AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("PRINT `",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("$",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT $",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("FOR i AS INTEGER = 1 TO ~\n"
                "NEXT",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT 1 !2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("SELECT CASE ~\n"
                "END SELECT",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("CONST c = ~",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("#if ~\n"
                "#endif",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("DIM a(~) AS INTEGER",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT 1: ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT CHR(~)",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("END ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT 1\n"
                "~\n"
                "PRINT 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("!",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM a AS ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("PRINT 1 |",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM s AS STRING = \"a\" ~ \"b\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT 1 ~~ 2",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("#define X ~\n"
                "PRINT X",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("SUB f ~\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM a AS INTEGER, ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("WHILE ~\n"
                "WEND",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("PRINT 2 ` 3",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("GOTO ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("TYPE T\n"
                "  ~\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER ~\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("PRINT USING ~; 1",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("DIM ) AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DIM 5 AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("GOTO )",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("GOTO 5",
                BASIC_ERR_BRANCH_OUTSIDE_PROCEDURE, 1));
    CHECK(stops("TYPE T\n"
                "  )\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("TYPE T\n"
                "  5\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER )\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("CONST c = )",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("CONST c = ~ + 1",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops(")",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("PRINT 1: )",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("DIM a AS INTEGER, )",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DIM a AS INTEGER = 1 ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("VAR v = ~",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("CONST c AS INTEGER = ~",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("DIM SHARED ~ AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("GOSUB ~",
                BASIC_ERR_ONLY_VALID_IN_FBLITE, 1));
    CHECK(stops("ON 1 GOTO ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s ~\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(stops("ENUM E\n"
                "  ~\n"
                "END ENUM",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("REDIM ~(3) AS INTEGER",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("SUB ~\n"
                "END SUB",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("NAMESPACE ~\n"
                "END NAMESPACE",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("FOR ~ = 1 TO 2\n"
                "NEXT",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DATA ~",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("READ ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("INPUT ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("LINE INPUT ~",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 1));
    CHECK(stops("IF 1 THEN ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("IF 1 THEN PRINT 1 ELSE ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("CONST c =",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("VAR v =",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("CONST c = )",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("VAR v = )",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("CONST c = 1, d = ~",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("VAR BYREF v = ~",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(stops("DECLARE SUB s ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE SUB s )\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 3));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER, b AS INTEGER )\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("TYPE T\n"
                "  STATIC a AS INTEGER ~\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("TYPE T\n"
                "  CONST k = 1 ~\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER = 1 ~\n"
                "END TYPE",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("LINE INPUT )",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 1));
    CHECK(stops("LINE INPUT",
                BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 1));
    CHECK(stops("DIM s AS STRING\n"
                "LINE INPUT \"x\"; ~",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("SUB s ~\n"
                "END SUB",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(stops("FUNCTION f ~ AS INTEGER\n"
                "END FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DECLARE FUNCTION f ~",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE FUNCTION f ~\n"
                "END TYPE",
                BASIC_ERR_DEFAULT_TYPES, 3));
    CHECK(stops("TYPE t FIELD = 1 AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("TYPE t ~\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("TYPE t EXTENDS OBJECT ~\n"
                "  a AS INTEGER\n"
                "END TYPE",
                BASIC_ERR_SYNTAX, 1));
    CHECK(stops("SCREEN 13\n"
                "LINE (0, 0)-(9, 9), 1, ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("SCREEN 13\n"
                "LINE (0, 0)-(9, 9), ~",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(stops("FUNCTION f\n"
                "END FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("FUNCTION f() CONSTRUCTOR\n"
                "END FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("DECLARE FUNCTION f()",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("FUNCTION f() 5\n"
                "END FUNCTION",
                BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(stops("TYPE T\n"
                "  a AS INTEGER\n"
                "  DECLARE FUNCTION g()\n"
                "END TYPE",
                BASIC_ERR_DEFAULT_TYPES, 3));
}

/**
 * Escaped strings, !"...", as in fbc 1.10.1: \a \b \f \l \n \r \t \v,
 * \\ \' \", decimal, \&h, \&o, \&b, \x and \u escapes, any other letter
 * itself; "$" and plain strings unescaped, each literal of a joined one
 * with its own; in DATA, SELECT CASE, PRINT USING, #IF, #DEFINE and
 * #INCLUDE. A literal ends at a NUL in it, as fbc assigns and passes one
 * (its LEN folded before the program runs, which counts past it, is not
 * copied). A string the line ends in ends there.
 */
static void test_escape_strings(void) {
    CHECK(prints("DIM s AS STRING = !\"\\a\\b\\f\\l\\n\\r\\t\\v\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 87812101013911"));
    CHECK(prints("DIM s AS STRING = !\"\\\\\\'\\\"\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 3923934"));
    CHECK(prints("DIM s AS STRING = !\"\\65\\066\\0657\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 465666555"));
    CHECK(prints("DIM s AS STRING = !\"\\&h41\\&H4a\\&h4G\\x41\\X42\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 665744716566"));
    CHECK(prints("DIM s AS STRING = !\"\\&o101\\&O17\\&b1000001\\&B11\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 46515653"));
    CHECK(prints("DIM s AS STRING = !\"\\q\\z\\y\\?\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 411312212163"));
    CHECK(prints("DIM s AS STRING = !\"a\"\"b\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 3973498"));
    CHECK(prints("DIM s AS STRING = !\"\\300\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 1255"));
    CHECK(prints("DIM s AS STRING = !\"a\\0b\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 197"));
    CHECK(prints("DIM s AS STRING = !\"\\u0041\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 165"));
    CHECK(prints("DIM s AS STRING = !\"\\\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 134"));
    CHECK(prints("DIM s AS STRING = \"a\\nb\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 4979211098"));
    CHECK(prints("DIM s AS STRING = $\"a\\nb\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 4979211098"));
    CHECK(prints("DIM s AS STRING = !\"a\" \"\\n\" !\"\\n\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 4979211010"));
    CHECK(prints("DIM s AS STRING = !\"\\&\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 0"));
    CHECK(prints("DIM s AS STRING = !\"\\&q1\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 211349"));
    CHECK(prints("DIM s AS STRING = !\"\\x\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 0"));
    CHECK(stops("DIM a AS INTEGER = 3\n"
                "PRINT a!\"x\"",
                BASIC_ERR_EXPECTED_END_OF_LINE, 2));
    CHECK(prints("PRINT !\"a\\tb\"",
                 "a	b\n"));
    CHECK(prints("CONST c = !\"a\\nb\"\n"
                 "PRINT LEN(c)",
                 " 3\n"));
    CHECK(prints("PRINT !\"x\\\"",
                 "x\"\n"));
    CHECK(prints("#define S !\"a\\\"b\"\n"
                 "PRINT S",
                 "a\"b\n"));
    CHECK(prints("DIM s AS STRING\n"
                 "s = !\"\\n\"\n"
                 "PRINT ASC(s)",
                 "10\n"));
    CHECK(prints("PRINT !\"\\x4\"; \"|\"",
                 "|\n"));
    CHECK(prints("PRINT !\"\\e\"",
                 "e\n"));
    CHECK(prints("DIM s AS STRING = !\"\\256\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 1255"));
    CHECK(prints("DIM s AS STRING = !\"\\&h\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 0"));
    CHECK(prints("PRINT !\"a\\nb\" = !\"a\\nb\"; !\"a\\n\" = \"a\\n\"",
                 "-1 0\n"));
    CHECK(prints("#define Q(x) #x\n"
                 "PRINT Q(!\"a\\nb\")",
                 "!\"a\\nb\"\n"));
    CHECK(prints("DIM s AS STRING = !\"\\u00e9x\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 2233120"));
    CHECK(prints("DIM s AS STRING = !\"a\\u0041b\"\n"
                 "PRINT LEN(s);\n"
                 "FOR i AS INTEGER = 1 TO LEN(s)\n"
                 "  PRINT ASC(s, i);\n"
                 "NEXT",
                 " 3976598"));
    CHECK(prints("PRINT LEN(!\"a\\u0041b\")",
                 " 3\n"));
    CHECK(prints("DATA !\"a\\tb\", \"c\\td\"\n"
                 "DIM s AS STRING\n"
                 "READ s\n"
                 "PRINT LEN(s);\n"
                 "READ s\n"
                 "PRINT LEN(s)",
                 " 3 4\n"));
    CHECK(prints("SELECT CASE CHR(9)\n"
                 "CASE !\"\\t\"\n"
                 "  PRINT \"tab\"\n"
                 "END SELECT",
                 "tab\n"));
    CHECK(prints("#if !\"a\" = \"a\"\n"
                 "PRINT \"yes\"\n"
                 "#else\n"
                 "PRINT \"no\"\n"
                 "#endif",
                 "yes\n"));
    CHECK(prints("#if !\"\\n\" = \"\\n\"\n"
                 "PRINT \"yes\"\n"
                 "#else\n"
                 "PRINT \"no\"\n"
                 "#endif",
                 "no\n"));
    CHECK(prints("PRINT __FB_QUOTE__(!\"a\\nb\")",
                 "!\"a\\nb\"\n"));
    CHECK(prints("#define Q(x) #x\n"
                 "PRINT LEN(Q(!\"a\\\"b\"))",
                 " 7\n"));
    CHECK(prints("DIM z AS ZSTRING * 8 = !\"a\\tb\"\n"
                 "PRINT LEN(z)",
                 " 3\n"));
    CHECK(prints("PRINT USING !\"#\\t#\"; 1; 2",
                 "1	2\n"));
    CHECK(prints("PRINT !\"a\\&q1\"; \"|\"",
                 "aq1|\n"));
    CHECK(prints("DIM s AS STRING = !\"\\&q\"\n"
                 "PRINT ASC(s)",
                 "113\n"));
    CHECK(prints("PRINT !\"\\x41\\x4a\\x4z\"",
                 "AJz\n"));
    CHECK(prints("#define S \"a\\\"\n"
                 "PRINT S; \"b\"",
                 "a\\b\n"));
    CHECK(prints("#define S !\"\\\"\"\n"
                 "PRINT S",
                 "\"\n"));
    CHECK(prints("#include !\"file.bi\"",
                 ""));
    CHECK(prints("#include $\"file.bi\"",
                 ""));
    CHECK(prints("PRINT !\"a\" !\"b\"",
                 "ab\n"));
    CHECK(prints("DIM s AS STRING = !\"\\u0000a\"\n"
                 "PRINT LEN(s)",
                 " 0\n"));
    CHECK(prints("PRINT !\"\\\"\"",
                 "\"\n"));
    CHECK(prints("PRINT !\"a\\\\\"; \"b\"",
                 "a\\b\n"));
    CHECK(prints("DIM s AS STRING = \"a\" + CHR(0) + \"b\"\n"
                 "PRINT LEN(s); LEN(\"a\" + CHR(0) + \"b\")",
                 " 3 3\n"));
    CHECK(prints("DIM s AS STRING = \"a\" + CHR(0)\n"
                 "s = s + \"b\"\n"
                 "PRINT LEN(s)",
                 " 3\n"));
    CHECK(stops("CONST c = \"a\" + CHR(0) + \"b\"\n"
                "DIM s AS STRING = c\n"
                "PRINT LEN(c); LEN(s)",
                BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("DIM s AS STRING\n"
                 "s = !\"a\\0b\"\n"
                 "PRINT LEN(s)",
                 " 1\n"));
    CHECK(prints("SUB f(s AS STRING)\n"
                 "  PRINT LEN(s)\n"
                 "END SUB\n"
                 "f !\"a\\0b\"",
                 " 1\n"));
    CHECK(prints("PRINT \"abc",
                 "abc\n"));
    CHECK(prints("PRINT \"ab\"\"c",
                 "ab\"c\n"));
    CHECK(prints("DIM s AS STRING = \"x\n"
                 "PRINT s; LEN(s)",
                 "x 1\n"));
    CHECK(prints("PRINT \"a\" ' \"x",
                 "a\n"));
    CHECK(prints("PRINT !\"a\\",
                 "a\n"));
    CHECK(prints("DATA \"abc\n"
                 "DIM s AS STRING\n"
                 "READ s\n"
                 "PRINT s; LEN(s)",
                 "abc 3\n"));
}

/**
 * TYPEOF, as in fbc 1.10.1: a type, or the type of an expression, a
 * variable's as declared, in DIM, CAST, SIZEOF, parameters, results and
 * fields; and the BIT, BITSET and BITRESET macros, whose text uses it.
 */
static void test_typeof(void) {
    CHECK(prints("DIM x AS TYPEOF(1.5) = 2.5\n"
                 "PRINT x",
                 " 2.5\n"));
    CHECK(prints("PRINT CAST(TYPEOF(300), 3.7)",
                 " 4\n"));
    CHECK(prints("DIM b AS BYTE = 5\n"
                 "DIM c AS TYPEOF(b) = 300\n"
                 "PRINT c",
                 " 44\n"));
    CHECK(prints("DIM s AS STRING = \"hi\"\n"
                 "DIM t AS TYPEOF(s) = s & \"!\"\n"
                 "PRINT t",
                 "hi!\n"));
    CHECK(prints("DIM b AS UBYTE = 200\n"
                 "PRINT BIT(b, 7); BIT(b, 0); BITSET(b, 0); BITRESET(b, 7)",
                 "-1 0 201 72\n"));
    CHECK(prints("DIM x AS INTEGER = 0\n"
                 "PRINT BITSET(x, 63)",
                 "-9223372036854775808\n"));
    CHECK(prints("DIM x AS SHORT\n"
                 "PRINT BITSET(x, 15)",
                 " 32768\n"));
    CHECK(prints("PRINT BIT(5, 2); BITSET(5, 1); BITRESET(7, 1)",
                 "-1 7 5\n"));
    CHECK(prints("TYPE P\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM p AS P\n"
                 "DIM q AS TYPEOF(p)\n"
                 "q.a = 4\n"
                 "PRINT q.a",
                 " 4\n"));
    CHECK(prints("DIM x AS TYPEOF(INTEGER) = 7\n"
                 "PRINT x",
                 " 7\n"));
    CHECK(prints("DIM x AS TYPEOF(LONG)\n"
                 "PRINT SIZEOF(x)",
                 " 4\n"));
    CHECK(prints("PRINT SIZEOF(TYPEOF(1.5)); SIZEOF(TYPEOF(1)); SIZEOF(TYPEOF(\"ab\"))",
                 " 8 8 3\n"));
    CHECK(stops("DIM x AS TYPEOF(y)\n"
                "PRINT 1",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(stops("DIM x AS TYPEOF()\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(stops("DIM x AS TYPEOF 1\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(prints("DIM x AS TYPEOF(1 + 1.5) = 1.25\n"
                 "PRINT x",
                 " 1.25\n"));
    CHECK(prints("DIM b AS BYTE\n"
                 "DIM x AS TYPEOF(b + b) = 300\n"
                 "PRINT x",
                 " 300\n"));
    CHECK(prints("DIM x AS UINTEGER\n"
                 "PRINT BIT(x, 64)",
                 " 0\n"));
    CHECK(prints("SUB f(a AS TYPEOF(1.5))\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "f 2.5",
                 " 2.5\n"));
    CHECK(prints("FUNCTION g() AS TYPEOF(1)\n"
                 "  RETURN 3.7\n"
                 "END FUNCTION\n"
                 "PRINT g()",
                 " 4\n"));
    CHECK(stops("DIM x AS CONST TYPEOF(1) = 2\n"
                "PRINT x",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DIM x AS TYPEOF(CONST INTEGER)\n"
                "x = 2\n"
                "PRINT x",
                BASIC_ERR_EXPECTED_INITIALIZER, 1));
    CHECK(prints("DIM a(3) AS INTEGER\n"
                 "DIM x AS TYPEOF(a(1)) = 2.6\n"
                 "PRINT x",
                 " 3\n"));
    CHECK(prints("DIM a(3) AS DOUBLE\n"
                 "DIM x AS TYPEOF(a) = 2.6\n"
                 "PRINT x",
                 " 2.6\n"));
    CHECK(stops("PRINT TYPEOF(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("DIM x AS TYPEOF(\"ab\") * 3\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("DIM s AS STRING * 4\n"
                 "DIM t AS TYPEOF(s)\n"
                 "t = \"abcdef\"\n"
                 "PRINT t",
                 "abcd\n"));
    CHECK(prints("DIM b AS BOOLEAN\n"
                 "DIM c AS TYPEOF(b) = 5\n"
                 "PRINT c",
                 "true\n"));
    CHECK(stops("PRINT CAST(TYPEOF(\"x\"), 3)",
                BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(prints("DIM x AS TYPEOF(LEN(\"a\")) = 2.5\n"
                 "PRINT x",
                 " 2\n"));
    CHECK(prints("DIM i AS TYPEOF(1)\n"
                 "FOR i = 1 TO 2: PRINT i;: NEXT",
                 " 1 2"));
    CHECK(prints("PRINT __FB_QUOTE__(TYPEOF(1))",
                 "TYPEOF(1)\n"));
    CHECK(prints("ENUM E\n"
                 " A\n"
                 " B\n"
                 "END ENUM\n"
                 "DIM x AS TYPEOF(B)\n"
                 "x = B\n"
                 "PRINT x",
                 " 1\n"));
    CHECK(prints("DIM x AS TYPEOF(1.5f) = 1.1\n"
                 "PRINT x",
                 " 1.1\n"));
    CHECK(prints("DIM x AS TYPEOF(&hFFFFFFFFFF) = 1.5\n"
                 "PRINT x; SIZEOF(x)",
                 " 2 8\n"));
    CHECK(stops("DIM typeof AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("DIM x AS TYPEOF(\"ab\") * 4 = \"hello\"\n"
                 "PRINT x",
                 "hel\n"));
    CHECK(stops("DIM x AS TYPEOF(1) * 3\n"
                "PRINT 1",
                BASIC_ERR_SYNTAX, 1));
    CHECK(prints("DIM s AS STRING\n"
                 "DIM x AS TYPEOF(s) * 3 = \"hello\"\n"
                 "PRINT x",
                 "hel\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS TYPEOF(1.5)\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.a = 2.5\n"
                 "PRINT t.a; SIZEOF(T)",
                 " 2.5 8\n"));
    CHECK(prints("CONST K = 3\n"
                 "TYPE T\n"
                 "  a AS TYPEOF(K)\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.a = 2.6\n"
                 "PRINT t.a",
                 " 3\n"));
    CHECK(prints("DIM SHARED g AS BYTE\n"
                 "SUB f(a AS TYPEOF(g))\n"
                 "  PRINT a\n"
                 "END SUB\n"
                 "f 300",
                 " 44\n"));
    CHECK(prints("DIM SHARED g AS BYTE\n"
                 "FUNCTION f() AS TYPEOF(g)\n"
                 "  RETURN 300\n"
                 "END FUNCTION\n"
                 "PRINT f()",
                 " 44\n"));
    CHECK(stops("SUB f(a AS TYPEOF(1))\n"
                "  PRINT \"i\"; a\n"
                "END SUB\n"
                "SUB f(a AS TYPEOF(1.5))\n"
                "  PRINT \"d\"; a\n"
                "END SUB\n"
                "f 2.5\n"
                "f 2",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(prints("DECLARE FUNCTION g() AS TYPEOF(1)\n"
                 "PRINT g()\n"
                 "FUNCTION g() AS INTEGER\n"
                 "  RETURN 3.7\n"
                 "END FUNCTION",
                 " 4\n"));
    CHECK(stops("FUNCTION g() AS TYPEOF(h)\n"
                "  RETURN 1\n"
                "END FUNCTION\n"
                "PRINT g()",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("DIM x AS INTEGER\n"
                 "REDIM a(2) AS TYPEOF(x)\n"
                 "a(1) = 2.5\n"
                 "PRINT a(1)",
                 " 2\n"));
    CHECK(stops("DIM x AS TYPEOF(x)\n"
                "PRINT 1",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("VAR v = CAST(TYPEOF(1.5f), 2)\n"
                 "PRINT v / 3",
                 " 0.6666666666666666\n"));
    CHECK(prints("DIM b AS BYTE = 3\n"
                 "PRINT BIT(b, 1); BIT(b, 2)",
                 "-1 0\n"));
    CHECK(prints("DIM b AS LONGINT = 1\n"
                 "PRINT BITSET(b, 40); BITRESET(-1, 63)",
                 " 1099511627777 9223372036854775807\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT SIZEOF(TYPEOF(T))",
                 " 8\n"));
    CHECK(prints("TYPE T\n"
                 "  a AS INTEGER\n"
                 "END TYPE\n"
                 "DIM x AS TYPEOF(T.a) = 2.5\n"
                 "PRINT x",
                 " 2\n"));
    CHECK(prints("DIM p AS STRING * 3\n"
                 "PRINT SIZEOF(TYPEOF(p)); LEN(TYPEOF(p))",
                 " 4 4\n"));
    CHECK(prints("SUB f OVERLOAD(a AS TYPEOF(1))\n"
                 "  PRINT \"i\"; a\n"
                 "END SUB\n"
                 "SUB f(a AS TYPEOF(1.5))\n"
                 "  PRINT \"d\"; a\n"
                 "END SUB\n"
                 "f 2.5\n"
                 "f 2",
                 "d 2.5\n"
                 "i 2\n"));
    CHECK(prints("TYPE A AS TYPEOF(1.5)\n"
                 "DIM x AS A = 2.5\n"
                 "PRINT x",
                 " 2.5\n"));
    CHECK(prints("CONST k AS TYPEOF(1) = 2.6\n"
                 "PRINT k",
                 " 3\n"));
    CHECK(stops("TYPE T\n"
                "  DECLARE FUNCTION f() AS TYPEOF(1)\n"
                "END TYPE\n"
                "FUNCTION T.f() AS INTEGER\n"
                "  RETURN 3.6\n"
                "END FUNCTION\n"
                "DIM t AS T\n"
                "PRINT t.f()",
                BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(prints("DIM x AS DOUBLE\n"
                 "VAR y = CAST(TYPEOF(x), 1) / 4\n"
                 "PRINT y",
                 " 0.25\n"));
    CHECK(prints("STATIC x AS TYPEOF(1.5) = 1.5\n"
                 "PRINT x",
                 " 1.5\n"));
    CHECK(prints("DIM AS TYPEOF(1.5) a, b = 2.5\n"
                 "PRINT a; b",
                 " 0 2.5\n"));
    CHECK(prints("SUB s(BYREF a AS TYPEOF(1))\n"
                 "  a = 9\n"
                 "END SUB\n"
                 "DIM v AS INTEGER\n"
                 "s v\n"
                 "PRINT v",
                 " 9\n"));
    CHECK(prints("DIM x AS TYPEOF(1), y AS TYPEOF(x)\n"
                 "y = 2.5\n"
                 "PRINT y",
                 " 2\n"));
    CHECK(stops("FUNCTION f(a AS INTEGER) AS TYPEOF(a)\n"
                "  RETURN 2.5\n"
                "END FUNCTION\n"
                "PRINT f(1)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("PRINT BIT(1.5, 0)",
                 " 0\n"));
    CHECK(stops("DIM s AS STRING = \"a\"\n"
                "PRINT BIT(s, 0)",
                BASIC_ERR_TYPE_MISMATCH, 2));
    CHECK(prints("DIM SHARED gi AS INTEGER, gd AS DOUBLE\n"
                 "SUB f OVERLOAD(a AS TYPEOF(gi))\n"
                 "  PRINT \"i\"; a\n"
                 "END SUB\n"
                 "SUB f(a AS TYPEOF(gd))\n"
                 "  PRINT \"d\"; a\n"
                 "END SUB\n"
                 "f 2.5\n"
                 "f 2",
                 "d 2.5\n"
                 "i 2\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "DECLARE SUB f(a AS TYPEOF(gi))\n"
                 "f 2.5\n"
                 "SUB f(a AS INTEGER)\n"
                 "  PRINT a\n"
                 "END SUB",
                 " 2\n"));
    CHECK(prints("DIM SHARED gi AS INTEGER\n"
                 "DECLARE SUB f(a AS INTEGER)\n"
                 "f 2.5\n"
                 "SUB f(a AS TYPEOF(gi))\n"
                 "  PRINT a\n"
                 "END SUB",
                 " 2\n"));
    CHECK(stops("DIM SHARED gi AS INTEGER\n"
                "SUB f OVERLOAD(a AS TYPEOF(gi))\n"
                "END SUB\n"
                "SUB f(a AS INTEGER)\n"
                "END SUB",
                BASIC_ERR_DUPLICATED_DEFINITION, 4));
    CHECK(stops("DIM SHARED gd AS DOUBLE\n"
                "DECLARE SUB f(a AS TYPEOF(gd))\n"
                "SUB f(a AS INTEGER)\n"
                "  PRINT a\n"
                "END SUB",
                BASIC_ERR_TYPE_MISMATCH, 3));
    CHECK(prints("DIM b AS BYTE = 5\n"
                 "PRINT BIT(b, 0); BIT(b, 1); BITSET(b, 1); BITRESET(b, 0)",
                 "-1 0 7 4\n"));
    CHECK(prints("PRINT BIT(5, 0); BITSET(0, 3); BITRESET(7, 1); BIT(1, 63); BITSET(0, 63)",
                 "-1 8 5 0-9223372036854775808\n"));
    CHECK(prints("PRINT BIT(1.5, 0); BITSET(1.5, 1)",
                 " 0 2\n"));
    CHECK(prints("DIM s AS SHORT = 0\n"
                 "PRINT BITSET(s, 15)",
                 " 32768\n"));
    CHECK(stops("PRINT TYPEOF(1)",
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(prints("DIM x AS TYPEOF(1.5) = 2.5\n"
                 "PRINT x",
                 " 2.5\n"));
    CHECK(prints("PRINT CAST(TYPEOF(300), 3.7)",
                 " 4\n"));
}

/**
 * A call that a macro's text leaves open, its "(" not closed there, as
 * fbc 1.10.1 goes on with it: its arguments go on after the macro (in
 * the line, a #MACRO's call, another macro's arguments), the macros in
 * them replaced; none after it is EXPECTED ')'.
 */
static void test_preprocessor_open_calls(void) {
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "PRINT X 3)",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "PRINT X 3) + 1",
                 " 7\n"));
    CHECK(prints("#define G(a, b) a - b\n"
                 "#define X G(10,\n"
                 "PRINT X 4)",
                 " 6\n"));
    CHECK(prints("#define G(a, b) a - b\n"
                 "#define X G(\n"
                 "PRINT X 10, 4)",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "#define Y X 3\n"
                 "PRINT Y)",
                 " 6\n"));
    CHECK(stops("#define F(x) x * 2\n"
                "#define X F(\n"
                "PRINT X",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(stops("#define F(x) x * 2\n"
                "#define X F(\n"
                "PRINT X 3",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
    CHECK(prints("#define X __FB_QUOTE__(\n"
                 "PRINT X abc)",
                 "abc\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F((\n"
                 "PRINT X 3))",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "PRINT X (1 + 2))",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "PRINT X _\n"
                 "  5)",
                 " 10\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "#define N 7\n"
                 "PRINT X N)",
                 " 14\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X(a) F(a\n"
                 "PRINT X(3))",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "PRINT X 1); X 2)",
                 " 2 4\n"));
    CHECK(prints("#define F(x) #x\n"
                 "#define X F(\n"
                 "PRINT X a b)",
                 "a b\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#macro M\n"
                 "PRINT F(\n"
                 "#endmacro\n"
                 "M 3)",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "#define W(v) v\n"
                 "PRINT W(X 4))",
                 " 8\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X 1 + F(\n"
                 "PRINT X 3) + 1",
                 " 8\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "DIM a AS INTEGER = X 3)\n"
                 "PRINT a",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F(\n"
                 "#if X 3) = 6\n"
                 "PRINT \"yes\"\n"
                 "#endif",
                 "yes\n"));
}

/**
 * Replacing macros as fbc does: the name of a macro with parameters, left
 * as it is, is taken; arguments get their macros replaced before they
 * are split, made strings or joined; a macro ending in such a name calls
 * it with the "(" after it.
 */
static void test_preprocessor_expansion(void) {
    CHECK(stops("#define F(x) x\n"
                "DIM f AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "SUB f\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "CONST f = 3\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "TYPE f\n"
                "  n AS INTEGER\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("#define F(x) x\n"
                 "TYPE T\n"
                 "  f AS INTEGER\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.f = 2\n"
                 "PRINT t.f",
                 " 2\n"));
    CHECK(stops("#define F(x) x\n"
                "SUB p(f AS INTEGER)\n"
                "PRINT f\n"
                "END SUB\n"
                "p 3",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "f:\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "DIM a(2) AS INTEGER\n"
                "PRINT a(1)\n"
                "PRINT f",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(stops("#define F(x) x\n"
                "DIM g AS INTEGER, f AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "DIM AS INTEGER f\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "SCOPE\n"
                "DIM f AS INTEGER\n"
                "END SCOPE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(stops("#define F(x) x\n"
                "FOR f AS INTEGER = 1 TO 2\n"
                "NEXT\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("#define F(x) x\n"
                 "ENUM E\n"
                 "  f\n"
                 "END ENUM\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(stops("#define F(x) x\n"
                "DECLARE SUB f()\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("#define F(x) x\n"
                "DIM SHARED f AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(stops("#define F(x) x\n"
                "VAR f = 3\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("#define F(x) x\n"
                 "PRINT \"f\"",
                 "f\n"));
    CHECK(stops("#define F(x) x\n"
                "DIM x AS INTEGER\n"
                "x = f\n"
                "PRINT 1",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(stops("#define F(x) x\n"
                "TYPE T\n"
                "  DECLARE SUB f()\n"
                "END TYPE\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 3));
    CHECK(stops("#define F(x) x\n"
                "NAMESPACE f\n"
                "END NAMESPACE\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 2));
    CHECK(prints("#define F(x) x\n"
                 "#undef F\n"
                 "DIM f AS INTEGER = 2\n"
                 "PRINT f",
                 " 2\n"));
    CHECK(stops("#define F(x) x\n"
                "GOTO f\n"
                "f:\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(stops("DIM rgb AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(prints("TYPE T\n"
                 "  rgb AS INTEGER\n"
                 "END TYPE\n"
                 "PRINT 1",
                 " 1\n"));
    CHECK(prints("TYPE T\n"
                 "  lobyte AS INTEGER\n"
                 "END TYPE\n"
                 "DIM t AS T\n"
                 "t.lobyte = 3\n"
                 "PRINT t.lobyte",
                 " 3\n"));
    CHECK(stops("SUB p(lobyte AS INTEGER)\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(stops("DECLARE SUB ()\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DECLARE SUB\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("DECLARE FUNCTION 5 () AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(stops("SUB ()\n"
                "END SUB\n"
                "PRINT 1",
                BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F\n"
                 "PRINT X(3)",
                 " 6\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F\n"
                 "PRINT X (3)",
                 " 6\n"));
    CHECK(stops("#define F(x) x * 2\n"
                "#define X F\n"
                "PRINT X",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define G(y) F\n"
                 "PRINT G(1)(4)",
                 " 8\n"));
    CHECK(prints("#define F(x) x * 2\n"
                 "#define X F\n"
                 "#define Y X\n"
                 "PRINT Y(5)",
                 " 10\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define A 5\n"
                 "PRINT T(A)",
                 "5\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define F(x) x * 2\n"
                 "PRINT T(F(1))",
                 "1 * 2\n"));
    CHECK(prints("#define T(x) #x\n"
                 "PRINT T(LOBYTE(1))",
                 "(cuint(1) and &h000000FF)\n"));
    CHECK(prints("#define J(a, b) a##b\n"
                 "#define F(x) x * 2\n"
                 "DIM F1 AS INTEGER = 3\n"
                 "PRINT J(F, 1)",
                 " 3\n"));
    CHECK(stops("#define F(x) x * 2\n"
                "#define X F\n"
                "DIM X AS INTEGER\n"
                "PRINT 1",
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(prints("#define F(x) x * 2\n"
                 "#macro M\n"
                 "F\n"
                 "#endmacro\n"
                 "PRINT M(2)",
                 " 4\n"));
    CHECK(stops("#define F(x) x * 2\n"
                "PRINT F _\n"
                "(4)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 2));
    CHECK(stops("#define F(x) x * 2\n"
                "#define X F\n"
                "PRINT X _\n"
                "(3)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 3));
    CHECK(prints("#define T(x) #x\n"
                 "#define A 5\n"
                 "PRINT T(A)",
                 "5\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define A 5\n"
                 "PRINT T(A + A)",
                 "5 + 5\n"));
    CHECK(prints("#define J(a, b) a##b\n"
                 "#define A x\n"
                 "DIM x1 AS INTEGER = 7\n"
                 "DIM A1 AS INTEGER = 8\n"
                 "PRINT J(A, 1)",
                 " 7\n"));
    CHECK(prints("#define J(a, b) a##b\n"
                 "#define B 1\n"
                 "DIM xB AS INTEGER = 7\n"
                 "DIM x1 AS INTEGER = 8\n"
                 "PRINT J(x, B)",
                 " 8\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define A B\n"
                 "#define B 3\n"
                 "PRINT T(A)",
                 "3\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define U(y) T(y)\n"
                 "#define A 5\n"
                 "PRINT U(A)",
                 "5\n"));
    CHECK(prints("#define T(x) #x\n"
                 "PRINT T(__LINE__)",
                 "2\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define A \"q\"\n"
                 "PRINT T(A)",
                 "\"q\"\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define E\n"
                 "PRINT \"[\" & T(E) & \"]\"",
                 "[]\n"));
    CHECK(prints("#define T(x) #x\n"
                 "#define F(x) x * 2\n"
                 "PRINT T(F)",
                 "F\n"));
    CHECK(prints("#define S(x) x\n"
                 "#define A 5\n"
                 "PRINT S(A)",
                 " 5\n"));
    CHECK(stops("#define K(x) #x + x\n"
                "#define A 5\n"
                "PRINT K(A)",
                BASIC_ERR_TYPE_MISMATCH, 3));
    CHECK(stops("#define J(a, b) a ## b\n"
                "#define A x\n"
                "DIM x1 AS INTEGER = 7\n"
                "PRINT J(A, 1)",
                BASIC_ERR_VARIABLE_NOT_DECLARED, 4));
    CHECK(prints("#define T(x) #x\n"
                 "#define A 5\n"
                 "#define C T(A)\n"
                 "PRINT C",
                 "5\n"));
    CHECK(prints("#define ARGS 1, 2\n"
                 "#define F(a, b) b\n"
                 "PRINT F(ARGS)",
                 " 2\n"));
    CHECK(stops("#define ARGS 1, 2\n"
                "#define F(a) a\n"
                "PRINT F(ARGS)",
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 3));
    CHECK(prints("#define C ,\n"
                 "#define F(a, b) a + b\n"
                 "PRINT F(1 C 2)",
                 " 3\n"));
    CHECK(stops("#define P (\n"
                "#define F(a) a\n"
                "PRINT F(P 1)",
                BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 3));
}

/**
 * FreeBASIC's macros with parameters, where SIXTYFOUR BASIC knows less than
 * fbc or names things its own way: no variable or CONST in __FB_EVAL__,
 * no __FB_QUERY_SYMBOL__, its own unique names; and a doubled quote in an
 * argument, which fbc cannot read.
 */
static void test_preprocessor_functions_own(void) {
    CHECK(stops("PRINT __FB_EVAL__(abc)", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(stops("CONST c = 5\n"
                "PRINT __FB_EVAL__(c + 1)",
                BASIC_ERR_EXPECTED_CONSTANT, 2));
    CHECK(stops("PRINT __FB_IIF__(zz, 1, 2)", BASIC_ERR_EXPECTED_CONSTANT, 1));
    CHECK(prints("__FB_UNIQUEID_PUSH__(s)\n"
                 "__FB_UNIQUEID_PUSH__(t)\n"
                 "PRINT __FB_QUOTE__(__FB_UNIQUEID__(s)); __FB_QUOTE__(__FB_UNIQUEID__(t))",
                 "Lt_0000Lt_0001\n"));
    CHECK(prints("PRINT __FB_QUOTE__(__FB_EVAL__(\"a\"\"b\"))", "$\"a\"\"b\"\n"));
    CHECK(prints("#ifdef __FB_QUERY_SYMBOL__\n"
                 "PRINT \"y\"\n"
                 "#else\n"
                 "PRINT \"n\"\n"
                 "#endif",
                 "n\n"));
    CHECK(stops("PRINT __FB_QUERY_SYMBOL__(0, x)", BASIC_ERR_VARIABLE_NOT_DECLARED, 1));
    CHECK(prints("#undef __FB_EVAL__\n"
                 "DIM __FB_EVAL__ AS INTEGER = 4\n"
                 "PRINT __FB_EVAL__",
                 " 4\n"));
}


/**
 * Runs the interpreter's tests.
 */
void test_interpreter(void) {
    test_print_and_operators();
    test_functions();
    test_loops();
    test_branches();
    test_procedures();
    test_arrays();
    test_records();
    test_member_procedures();
    test_constructors();
    test_properties();
    test_operators();
    test_casts();
    test_for_operators();
    test_access();
    test_statics();
    test_inheritance();
    test_runtime_names();
    test_fbc_output();
    test_suffixes_output();
    test_swap();
    test_input_forms();
    test_input_forms_more();
    test_input_typed();
    test_goto_into();
    test_goto_into_more();
    test_whole_types();
    test_whole_types_more();
    test_single();
    test_infinity();
    test_on_error();
    test_on_error_more();
    test_on_error_rest();
    test_on_error_caught();
    test_on_error_ends();
    test_end_code();
    test_assignment_forms();
    test_boolean();
    test_overload();
    test_data();
    test_data_values();
    test_data_conversions();
    test_val_functions();
    test_chr_codes();
    test_conversions();
    test_machine();
    test_prompt();
    test_files();
    test_writing();
    test_manage();
    test_clock_and_file_bi();
    test_procedure_attributes();
    test_redim_fixed();
    test_references();
    test_references_more();
    test_references_kept();
    test_references_orphaned();
    test_enums();
    test_enums_names();
    test_enums_scopes();
    test_enums_shared_names();
    test_enums_overloads();
    test_enums_in_types();
    test_suffixes();
    test_suffixes_more();
    test_pp_define();
    test_pp_macro();
    test_pp_conditions();
    test_pp_directives();
    test_const_qualifier();
    test_const_qualifier_more();
    test_field_alignment();
    test_misplaced_ends();
    test_record_conversions();
    test_made_constructors();
    test_drives();
    test_show();
    test_graphics();
    test_print_using();
    test_print_using_more();
    test_print_files();
    test_width();
    test_print_using_mixed();
    test_print_screen();
    test_optional();
    test_optional_more();
    test_erase();
    test_fixed_strings();
    test_fixed_strings_more();
    test_mid_and_redim();
    test_lset();
    test_type_names();
    test_fbc_corners();
    test_namespaces();
    test_namespaces_members();
    test_namespaces_using();
    test_namespaces_more();
    test_module_constructors();
    test_extern_blocks();
    test_static_shared();
    test_string_index();
    test_operator_results();
    test_stop_system();
    test_var_static_shared();
    test_extern_variables();
    test_sizeof();
    test_sizeof_records();
    test_open_gaps_misc();
    test_declare_lib_and_bits();
    test_unsigned_types();
    test_preprocessor_functions();
    test_preprocessor_functions_more();
    test_preprocessor_functions_own();
    test_preprocessor_builtin_macros();
    test_preprocessor_expansion();
    test_preprocessor_open_calls();
    test_typeof();
    test_escape_strings();
    test_stray_characters();
    test_small_gaps();
    test_fb_argc();
    test_typeof_signatures();
}
