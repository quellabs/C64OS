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
#include "basic/semantic.h"
#include "shared/keys.h"

#define SCREEN_COLS 80
#define SCREEN_ROWS 25
#define MEMORY_BASE 0x1000 /* where PEEK and POKE may reach, 256 bytes */

/* The pretend machine: what was printed, the lines and keys to type. */
static char        output[8192];
static uint32_t    output_length;
static int         col, row;
static const char *lines[4];
static uint32_t    line_count, line_next;
static int         keys[8];
static uint32_t    key_count, key_next;
static uint64_t    tick;
static uint8_t     memory[256];

/* What a program runs with. */
static uint8_t       tree_memory[256 * 1024];
static uint8_t       symbol_memory[64 * 1024];
static uint8_t       heap_memory[1024 * 1024] __attribute__((aligned(16)));
static basic_error_t errors;
static heap_t        heap;
static interp_t      interp;
static symbols_t     symbols;
static ast_arena_t   symbol_arena;

/**
 * Prints text on the pretend screen, keeping track of the cursor.
 *
 * @param io      the machine
 * @param text    the text
 * @param length  its length
 */
static void io_write(basic_io_t *io, const char *text, uint32_t length) {
    (void)io;
    for (uint32_t i = 0; i < length && output_length < sizeof output - 1; i++) {
        output[output_length++] = text[i];
        col                     = text[i] == '\n' ? 0 : col + 1;
        row += text[i] == '\n';
    }
    output[output_length] = 0;
}

/**
 * Types the next line the test gave, echoing it as the screen would.
 *
 * @param io    the machine
 * @param buf   receives the line
 * @param size  size of buf
 * @return      its length; 0 when there are no more
 */
static int io_read_line(basic_io_t *io, char *buf, int size) {
    if (line_next >= line_count) {
        return 0;
    }
    int length = (int)strlen(lines[line_next]);
    length     = length < size ? length : size - 1;
    memcpy(buf, lines[line_next++], (size_t)length);
    io_write(io, buf, (uint32_t)length);
    io_write(io, "\n", 1);
    return length;
}

/**
 * The next key the test gave, without waiting.
 *
 * @param io  the machine
 * @return    the key, or KEY_NONE
 */
static int io_try_key(basic_io_t *io) {
    (void)io;
    return key_next < key_count ? keys[key_next++] : KEY_NONE;
}

/**
 * The next key the test gave; with none left, ESC, so that a test cannot
 * wait for ever.
 *
 * @param io  the machine
 * @return    the key
 */
static int io_get_key(basic_io_t *io) {
    int key = io_try_key(io);
    return key == KEY_NONE ? KEY_CLEAR : key;
}

/**
 * Where the cursor is.
 *
 * @param io  the machine
 * @param c   receives the column
 * @param r   receives the row
 */
static void io_cursor_get(basic_io_t *io, int *c, int *r) {
    (void)io;
    *c = col;
    *r = row;
}

/**
 * Moves the cursor.
 *
 * @param io  the machine
 * @param c   the column
 * @param r   the row
 * @return    0, or -1 off the screen
 */
static int io_cursor_set(basic_io_t *io, int c, int r) {
    (void)io;
    if (c >= SCREEN_COLS || r >= SCREEN_ROWS) {
        return -1;
    }
    col = c;
    row = r;
    return 0;
}

/**
 * Clears the screen, noted in the output as <CLS>.
 *
 * @param io  the machine
 */
static void io_clear(basic_io_t *io) {
    io_write(io, "<CLS>", 5);
    col = row = 0;
}

/**
 * Sets the text colours, noted in the output.
 *
 * @param io  the machine
 * @param fg  the text colour
 * @param bg  the background colour
 */
static void io_colors(basic_io_t *io, uint32_t fg, uint32_t bg) {
    char text[32];
    snprintf(text, sizeof text, "<%06X/%06X>", (unsigned)fg, (unsigned)bg);
    io_write(io, text, (uint32_t)strlen(text));
}

/**
 * Sets the border colour, noted in the output.
 *
 * @param io      the machine
 * @param colour  the colour
 */
static void io_border(basic_io_t *io, uint32_t colour) {
    char text[32];
    snprintf(text, sizeof text, "<B%06X>", (unsigned)colour);
    io_write(io, text, (uint32_t)strlen(text));
}

/**
 * The tick counter, which moves on by one every time it is read.
 *
 * @param io  the machine
 * @return    the ticks
 */
static uint64_t io_ticks(basic_io_t *io) {
    (void)io;
    return tick++;
}

/**
 * The memory PEEK and POKE may reach: 256 bytes at MEMORY_BASE.
 *
 * @param io       the machine
 * @param address  the address
 * @param size     how many bytes
 * @return         a pointer to them, or NULL outside
 */
static uint8_t *io_memory(basic_io_t *io, uint64_t address, uint64_t size) {
    (void)io;
    if (address < MEMORY_BASE || address + size > MEMORY_BASE + sizeof memory) {
        return NULL;
    }
    return &memory[address - MEMORY_BASE];
}

static basic_io_t io = {
    io_write,   io_read_line, io_get_key, io_try_key, io_cursor_get, io_cursor_set, io_clear,
    io_colors,  io_border,    io_ticks,   io_memory,  0xFFFFFF,      0x000000,
};

/**
 * Starts afresh: an empty screen, nothing to type, a new heap and
 * interpreter, and new symbols.
 */
static void reset(void) {
    output_length = 0;
    output[0]     = 0;
    col = row  = 0;
    line_count = line_next = 0;
    key_count = key_next = 0;
    heap_init(&heap, heap_memory, sizeof heap_memory, &errors);
    interp_init(&interp, &heap, &io, &errors);
    ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
    symbols_init(&symbols, &symbol_arena);
}

/**
 * Parses, analyzes and runs a source text with the current symbols and
 * interpreter, as a program or a line at READY. An error found before the
 * line runs declares nothing; one while it runs leaves the heap to be
 * cleaned up, as BASIC.PRG does.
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
    ast_arena_init(&arena, tree_memory, sizeof tree_memory, &errors);
    parser_init(&p, src, (uint32_t)strlen(src), prompt, &arena, &errors);
    semantic_init(&s, &symbols, &arena, prompt, &errors);
    static bool running;
    running = false;
    if (basic_setjmp(&errors.jump) != 0) {
        if (!running) {
            symbols_rollback(&symbols, mark);
        }
        interp_recover(&interp);
        return false;
    }
    ast_node_t *program = parser_parse(&p);
    semantic_analyze(&s, program);
    running = true;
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
    bool ok = ran && strcmp(output, wanted) == 0 && heap_empty();
    if (!ok) {
        printf("  source: %s\n  wanted: [%s]\n  got:    [%s]\n  error %d line %u, heap %s\n", src,
               wanted, output, ran ? 0 : (int)errors.code, errors.line,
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
 * Runs a line at READY., keeping the variables of the lines before, and
 * does what it asks for (CLR, NEW).
 *
 * @param src  the line
 * @return     what it printed
 */
static const char *prompt_line(const char *src) {
    output_length = 0;
    output[0]     = 0;
    execute(src, true);
    if (interp.request != REQUEST_NONE) {
        interp_clear(&interp);
        ast_arena_init(&symbol_arena, symbol_memory, sizeof symbol_memory, &errors);
        symbols_init(&symbols, &symbol_arena);
    }
    return output;
}

/**
 * Tests printing numbers and strings, and the operators.
 */
static void test_print_and_operators(void) {
    CHECK(prints("PRINT 1 + 2", " 3\n"));
    CHECK(prints("PRINT \"A\"; 5; \"B\"", "A 5B\n"));
    CHECK(prints("PRINT -5; 1 / 3", "-5 0.333333333333333\n"));
    CHECK(prints("PRINT 0.5, 1E20, 1E-5", " 0.5           1e+20         1e-05\n"));
    CHECK(prints("PRINT 123456789012345; 1234567890123456", " 123456789012345 1.23456789012346e+15\n"));
    CHECK(prints("PRINT 0.001; 100000; 2 ^ 0.5", " 0.001 100000 1.4142135623731\n"));
    CHECK(prints("PRINT 2 ^ 10; 10 \\ 3; 10 MOD 3; -7 \\ 2; -7 MOD 2", " 1024 3 1-3-1\n"));
    CHECK(prints("PRINT 1 < 2; 2 < 1; \"A\" < \"B\"; NOT 0; 6 AND 3; 6 OR 3; 6 XOR 3",
                 "-1 0-1-1 2 7 5\n"));
    CHECK(prints("PRINT \"SAY \"\"HI\"\"\"", "SAY \"HI\"\n"));
    CHECK(prints("PRINT \"N=\" & 5 & \"!\"; \"A\" + \"B\"", "N=5!AB\n"));
    CHECK(prints("PRINT 1;\nPRINT 2,\nPRINT 3", " 1 2           3\n"));
    CHECK(prints("PRINT", "\n"));
    CHECK(stops("PRINT 1\nPRINT 1 / 0", BASIC_ERR_DIVISION_BY_ZERO, 2));
    CHECK(stops("PRINT 5 MOD 0", BASIC_ERR_DIVISION_BY_ZERO, 1));
    CHECK(stops("PRINT 1E300 * 1E300", BASIC_ERR_OVERFLOW, 1));
    CHECK(stops("PRINT (-8) ^ 0.5", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
}

/**
 * Tests the built-in functions.
 */
static void test_functions(void) {
    CHECK(prints("PRINT LEFT(\"HELLO\", 2); RIGHT(\"HELLO\", 3); MID(\"HELLO\", 2, 3); "
                 "LEN(\"ABC\"); INSTR(\"HELLO\", \"L\"); UCASE(\"abc\"); \"|\"; TRIM(\"  x  \"); \"|\"",
                 "HELLOELL 3 3ABC|x|\n"));
    CHECK(prints("PRINT MID$(\"HELLO\", 4); INSTR(4, \"HELLO\", \"L\"); LCASE(\"AB\"); SPACE(2); "
                 "STRING(3, \"*\"); STRING(2, 65)",
                 "LO 4ab  ***AA\n"));
    CHECK(prints("PRINT STR(5); VAL(\"12.5abc\") + 1; CHR(65); ASC(\"A\"); HEX(255); OCT(8); "
                 "BIN(5); HEX(-1); HEX(5, 4)",
                 "5 13.5A 65FF10101FFFFFFFFFFFFFFFF0005\n"));
    CHECK(prints("PRINT VAL(\"&HFF\"); VAL(\" -2E3\"); VAL(\"X\")", " 255-2000 0\n"));
    CHECK(prints("PRINT INT(-2.5); FIX(-2.5); ABS(-3); SGN(-2); SQR(16); EXP(0); LOG(1); "
                 "SIN(0); COS(0); ATN(1) * 4",
                 "-3-2 3-1 4 1 0 0 1 3.14159265358979\n"));
    CHECK(prints("PRINT EXP(1); LOG(10); TAN(0)", " 2.71828182845905 2.30258509299405 0\n"));
    CHECK(prints("RANDOMIZE 1\nDIM r AS DOUBLE = RND\nRANDOMIZE 1\nPRINT RND = r; RND(0) = r; "
                 "RND < 1",
                 "-1-1-1\n"));
    CHECK(prints("PRINT RGB(255, 128, 1); TIME", " 1674444900:00:00\n"));
    CHECK(stops("PRINT SQR(-1)", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("PRINT CHR(256)", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("PRINT LOG(0)", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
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
    CHECK(stops("DIM b AS BYTE = 100\nb += 100", BASIC_ERR_OVERFLOW, 2));
    CHECK(stops("DIM u AS UINTEGER = -1", BASIC_ERR_OVERFLOW, 1));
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
    CHECK(stops("SUB s (t AS STRING)\n    PRINT t & 1 / 0\nEND SUB\ns \"X\"",
                BASIC_ERR_DIVISION_BY_ZERO, 2));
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
    CHECK(stops("DIM a(3) AS DOUBLE\nPRINT a(4)", BASIC_ERR_SUBSCRIPT_OUT_OF_RANGE, 2));
    CHECK(stops("DIM a() AS DOUBLE\nPRINT a(0)", BASIC_ERR_SUBSCRIPT_OUT_OF_RANGE, 2));
    CHECK(stops("DIM a(-1) AS DOUBLE", BASIC_ERR_SUBSCRIPT_OUT_OF_RANGE, 1));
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
    CHECK(stops("DIM x AS DOUBLE\nREAD x\nREAD x\nDATA 1", BASIC_ERR_OUT_OF_DATA, 3));
    CHECK(stops("DIM x AS DOUBLE\nREAD x\nDATA \"A\"", BASIC_ERR_TYPE_MISMATCH, 2));
}

/**
 * Tests the screen, keyboard and memory statements and functions.
 */
static void test_machine(void) {
    reset();
    lines[0]   = "42, HELLO";
    lines[1]   = "A, B";
    line_count = 2;
    execute("DIM n AS DOUBLE, s AS STRING\nINPUT \"NUMBER\"; n, s\nPRINT n * 2; s\n"
            "LINE INPUT \"NAME: \", s\nPRINT s",
            false);
    CHECK(strcmp(output, "NUMBER? 42, HELLO\n 84HELLO\nNAME: A, B\nA, B\n") == 0);

    reset();
    keys[0]   = 'A';
    keys[1]   = KEY_UP;
    key_count = 2;
    execute("PRINT INKEY; ASC(INKEY, 2); INKEY; \"|\"", false);
    CHECK(strcmp(output, "A 72|\n") == 0);

    CHECK(prints("COLOR 14, 1: COLOR , &H123456: BORDER 2: CLS: LOCATE 3, 5: PRINT CSRLIN",
                 "<FFFF55/0000AA><FFFF55/123456><B00AA00><CLS> 3\n"));
    CHECK(prints("POKE &H1000, 65: POKE32 &H1004, &H12345678\n"
                 "PRINT PEEK(&H1000); HEX(PEEK32(&H1004)); PEEK(&H1004)",
                 " 6512345678 120\n"));
    CHECK(prints("SLEEP 100: PRINT TIMER > 0", "-1\n"));
    CHECK(stops("POKE 0, 1", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("POKE &H1000, 256", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));
    CHECK(stops("LOCATE 100, 1", BASIC_ERR_ILLEGAL_FUNCTION_CALL, 1));

    /* ESC stops a program, even a loop that runs no statements. */
    reset();
    keys[0]   = KEY_CLEAR;
    key_count = 1;
    CHECK(!execute("PRINT 1\nDO\nLOOP", false) && errors.code == BASIC_ERR_BREAK && errors.line == 2);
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
    CHECK(strcmp(prompt_line("VAR s = \"X\": PRINT 1 / 0"), "") == 0);
    CHECK(errors.code == BASIC_ERR_DIVISION_BY_ZERO);
    CHECK(strcmp(prompt_line("PRINT s; a"), "X 7\n") == 0);
    CHECK(strcmp(prompt_line("VAR t = 1: PRINT nope"), "") == 0);
    CHECK(errors.code == BASIC_ERR_VARIABLE_NOT_DECLARED);
    CHECK(strcmp(prompt_line("FOR i AS INTEGER = 1 TO 3: PRINT i;: NEXT"), " 1 2 3") == 0);
    CHECK(strcmp(prompt_line("CLR: PRINT \"NOT HERE\""), "") == 0);
    prompt_line("PRINT a");
    CHECK(errors.code == BASIC_ERR_VARIABLE_NOT_DECLARED);
    interp_clear(&interp);
    CHECK(heap_empty());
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
    test_data();
    test_machine();
    test_prompt();
}
