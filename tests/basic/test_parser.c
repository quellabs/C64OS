/*
 * Tests for BASIC's parser (src/basic/parser.c and rules/), through the
 * print_tree visitor: each source text should give the tree written out,
 * or raise the error on the line given.
 */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "basic/parser.h"
#include "basic/visitors/visitors.h"

static uint8_t       memory[256 * 1024];
static char          text[4096];
static basic_error_t errors;

/**
 * Parses a source text, as a program or as a line at READY.
 *
 * @param src     the source text
 * @param prompt  true for a line at READY.
 * @return        true if it parsed; text holds the tree, or errors the error
 */
static bool parse(const char *src, bool prompt) {
    ast_arena_t arena;
    parser_t    p;

    ast_arena_init(&arena, memory, sizeof memory, &errors);
    parser_init(&p, src, (uint32_t)strlen(src), prompt, &arena, &errors);
    if (basic_setjmp(&errors.jump) != 0) {
        text[0] = '\0';
        return false;
    }
    print_tree(parser_parse(&p), text, sizeof text);
    return true;
}

/**
 * Whether a program parses to the given tree; prints both if not.
 *
 * @param src   the source text
 * @param tree  the tree expected, as print_tree writes it
 * @return      true if it does
 */
static bool tree_is(const char *src, const char *tree) {
    bool ok = parse(src, false) && strcmp(text, tree) == 0;
    if (!ok) {
        printf("  source: %s\n  wanted: %s\n  got:    %s (error %d line %u)\n", src, tree, text,
               (int)errors.code, errors.line);
    }
    return ok;
}

/**
 * Whether a line at READY. parses to the given tree; prints both if not.
 *
 * @param src   the line
 * @param tree  the tree expected, as print_tree writes it
 * @return      true if it does
 */
static bool ready_tree_is(const char *src, const char *tree) {
    bool ok = parse(src, true) && strcmp(text, tree) == 0;
    if (!ok) {
        printf("  line:   %s\n  wanted: %s\n  got:    %s (error %d line %u)\n", src, tree, text,
               (int)errors.code, errors.line);
    }
    return ok;
}

/**
 * Whether parsing raises the given error on the given line.
 *
 * @param src     the source text
 * @param prompt  true for a line at READY.
 * @param code    the error expected
 * @param line    the line expected
 * @return        true if it does
 */
static bool fails(const char *src, bool prompt, basic_error_code_t code, uint32_t line) {
    bool ok = !parse(src, prompt) && errors.code == code && errors.line == line;
    if (!ok) {
        printf("  source: %s\n  wanted error %d line %u, got %d line %u: %s\n", src, (int)code,
               line, (int)errors.code, errors.line, text);
    }
    return ok;
}

/**
 * Expressions: precedence, associativity, operands.
 */
static void test_expressions(void) {
    CHECK(tree_is("x = 1 + 2 * 3", "(= x (+ 1 (* 2 3)))"));
    CHECK(tree_is("CINT(x) += 1", "(+= (INTEGER x) 1)"));
    CHECK(tree_is("END 1 + x", "(END (+ 1 x))"));
    CHECK(tree_is("x => 1: (x) += 2", "(= x 1) (+= x 2)"));
    CHECK(tree_is("x = (1 + 2) * 3", "(= x (* (+ 1 2) 3))"));
    CHECK(tree_is("x = 1 - 2 - 3", "(= x (- (- 1 2) 3))"));
    CHECK(tree_is("x = 2 ^ 3 ^ 2", "(= x (^ (^ 2 3) 2))"));
    CHECK(tree_is("x = -2 ^ 2", "(= x (- (^ 2 2)))"));
    CHECK(tree_is("x = 2 ^ -1", "(= x (^ 2 (- 1)))"));
    CHECK(tree_is("x = a * b \\ c MOD d + e", "(= x (+ (MOD (\\ (* a b) c) d) e))"));
    CHECK(tree_is("s = \"A\" & 1 + 2", "(= s (& \"A\" (+ 1 2)))"));
    CHECK(tree_is("x = a < b AND NOT c = d OR e XOR f",
                  "(= x (XOR (OR (AND (< a b) (NOT (= c d))) e) f))"));
    CHECK(tree_is("x = a XOR b OR c EQV d IMP e", "(= x (IMP (EQV (XOR a (OR b c)) d) e))"));
    CHECK(tree_is("x = a ORELSE b ANDALSO c XOR d", "(= x (ANDALSO (ORELSE a b) (XOR c d)))"));
    CHECK(tree_is("x = a + b SHL c MOD d", "(= x (+ a (SHL b (MOD c d))))"));
    CHECK(tree_is("x = 1 + NOT a = b", "(= x (+ 1 (NOT (= a b))))"));
    CHECK(tree_is("x = 2 ^ -1 ^ 2", "(= x (^ 2 (- (^ 1 2))))"));
    CHECK(tree_is("x = NOT a + b", "(= x (NOT (+ a b)))"));
    CHECK(tree_is("x = PEEK32($1000) AND $FF", "(= x (AND PEEK32(4096) 255))"));
    CHECK(tree_is("x = LEFT$(s, 2) + MID(s, 3, 1)", "(= x (+ LEFT(s, 2) MID(s, 3, 1)))"));
    CHECK(tree_is("k = INKEY: t = TIMER", "(= k INKEY) (= t TIMER)"));
    CHECK(tree_is("x = max(3, 7) + grid(1, 2)", "(= x (+ max(3, 7) grid(1, 2)))"));
    CHECK(tree_is("x = 1.5E3 + .25", "(= x (+ 1500 0.25))"));
    CHECK(tree_is("s = \"SAY \"\"HI\"\"\"", "(= s \"SAY \"\"HI\"\"\")"));
    CHECK(fails("x = 1 +", false, BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("x = (1", false, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("x = PRINT", false, BASIC_ERR_EXPECTED_EXPRESSION, 1));
}

/**
 * Statements that are not blocks: assignments, calls, PRINT, commands.
 */
static void test_simple_statements(void) {
    CHECK(tree_is("x += 1: s &= \"!\": a(i) = 0", "(+= x 1) (&= s \"!\") (= a(i) 0)"));
    CHECK(tree_is("x MOD= 2: x SHL = 1: x ANDALSO= y", "(MOD= x 2) (SHL= x 1) (ANDALSO= x y)"));
    CHECK(fails("x == 1", false, BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(tree_is("box 10, 20", "(CALL box 10 20)"));
    CHECK(tree_is("box(10, 20)", "(CALL box 10 20)"));
    CHECK(tree_is("box (1 + 2) * 3, 4", "(CALL box (* (+ 1 2) 3) 4)"));
    CHECK(tree_is("play", "(CALL play)"));
    CHECK(tree_is("PRINT", "(PRINT)"));
    CHECK(tree_is("PRINT \"HELLO\"", "(PRINT \"HELLO\")"));
    CHECK(tree_is("? a; b, c;", "(PRINT a ; b , c ;)"));
    CHECK(tree_is("PRINT , x", "(PRINT , x)"));
    CHECK(tree_is("CLS: COLOR 14, 1: COLOR , 2", "(CLS) (COLOR 14 1) (COLOR _ 2)"));
    CHECK(ready_tree_is("POKE32 $1004, RGB(255, 0, 0)",
                        "(POKE32 4100 (ULONG (OR (OR (OR (SHL (ULONG (UBYTE 255)) 16) (SHL (ULONG (UBYTE 0)) 8)) (ULONG (UBYTE 0))) 4278190080)))"));
    CHECK(ready_tree_is("LOAD \"GUESS.BAS\": RUN", "(LOAD \"GUESS.BAS\") (RUN)"));
    CHECK(ready_tree_is("LOAD \"GUESS.BAS\", 9: LOAD x, d", "(LOAD \"GUESS.BAS\" 9) (LOAD x d)"));
    CHECK(ready_tree_is("CHDIR games/2024: CHDIR ..: CHDIR /",
                        "(CHDIR \"games/2024\") (CHDIR \"..\") (CHDIR \"/\")"));

    /* CD, DRIVE and DEVICE are names at READY. too (the wedge has @CD and
     * @#), and DIR is for programs only (the wedge has @$). */
    CHECK(ready_tree_is("CD x: DRIVE 9: device = 2", "(CALL CD x) (CALL DRIVE 9) (= device 2)"));
    CHECK(fails("DIR", true, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT DIR(\"*.TXT\")", true, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT 1: DIR(\"*.TXT\")", true, BASIC_ERR_SYNTAX, 1));
    CHECK(ready_tree_is("NAME a.txt, games/b.txt: FILECOPY a.txt , \"B\" + x: KILL old.txt",
                        "(NAME \"a.txt\" \"games/b.txt\") (FILECOPY \"a.txt\" (+ \"B\" x)) "
                        "(KILL \"old.txt\")"));
    CHECK(ready_tree_is("MKDIR games: RMDIR (d)", "(MKDIR \"games\") (RMDIR d)"));

    /* A program has FreeBASIC's words only: SIXTYFOUR OS's commands are
     * names there, paths are expressions, and the commands are members of
     * the SixtyFour namespace. */
    CHECK(tree_is("border = 1: drive = 2: show(3)",
                  "(= border 1) (= drive 2) (CALL show 3)"));
    CHECK(tree_is("CD x", "(CALL CD x)"));
    CHECK(tree_is("DIR \"*.TXT\"", "(DIR \"*.TXT\")"));
    CHECK(tree_is("POKE32 $1004, 5: sixtyfour.BORDER(2): SIXTYFOUR.Device",
                  "(POKE32 4100 5) (BORDER 2) (DEVICE)"));
    CHECK(tree_is("x = SixtyFour.Device() + PEEK32(4)", "(= x (+ DEVICE() PEEK32(4)))"));
    CHECK(fails("SixtyFour.Cd \"GAMES\"", false, BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(fails("SixtyFour.Drive 9", false, BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(fails("NEW", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("RUN", false, BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("SixtyFour.Load \"X\"", false, BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(fails("SixtyFour.Poke32 4, 5", false, BASIC_ERR_UNDEFINED_SYMBOL, 1));
    CHECK(fails("x = SixtyFour.Border", false, BASIC_ERR_TYPE_MISMATCH, 1));
    CHECK(tree_is("e = KILL(\"A\") + NAME(a, b)", "(= e (+ KILL(\"A\") NAME(a, b)))"));
    CHECK(tree_is("WRITE #1, a, \"B\": WRITE", "(WRITE #1 a \"B\") (WRITE)"));
    CHECK(tree_is("WRITE , 1,", "(WRITE , 1)"));
    CHECK(tree_is("PRINT TAB(3); SPC(n); USING \"#\"; 5",
                  "(PRINT TAB(3) ; SPC(n) ; USING \"#\" 5)"));
    CHECK(tree_is("WIDTH 40, 25: WIDTH #1, 20: WIDTH LPRINT 9: WIDTH \"COM1:\"",
                  "(WIDTH 40 25) (WIDTH #1 20) (WIDTH LPRINT 9) (WIDTH \"COM1:\")"));
    CHECK(tree_is("PRINT WIDTH; WIDTH(#2)", "(PRINT (WIDTH) ; (WIDTH #2))"));
    CHECK(tree_is("INPUT a, b(1): INPUT \"NAME\"; n", "(INPUT a b(1)) (INPUT \"NAME\" ; n)"));
    CHECK(tree_is("LINE INPUT \"LINE\", s: LINE INPUT #1, s: INPUT #f, a, b",
                  "(LINE INPUT \"LINE\" , s) (LINE INPUT #1 s) (INPUT #f a b)"));
    CHECK(fails("LINE INPUT \"p\"; a, b", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("INPUT \"X\" a", false, BASIC_ERR_EXPECTED_COMMA_OR_SEMICOLON, 1));
    CHECK(fails("PRINT a b", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("x = 1 y = 2", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PRINT 1\n)", false, BASIC_ERR_EXPECTED_END_OF_LINE, 2));
}

/**
 * Declarations: DIM in both forms, arrays, VAR, CONST, REDIM, STATIC.
 */
static void test_declarations(void) {
    CHECK(tree_is("DIM score AS DOUBLE", "(DIM (score DOUBLE))"));
    CHECK(tree_is("DIM AS STRING first_name, last_name",
                  "(DIM (first_name STRING) (last_name STRING))"));
    CHECK(tree_is("DIM lives AS DOUBLE = 3, n AS INTEGER",
                  "(DIM (lives DOUBLE = 3) (n INTEGER))"));
    CHECK(tree_is("DIM SHARED hi AS DOUBLE", "(DIM SHARED (hi DOUBLE))"));
    CHECK(tree_is("DIM s AS STRING * 5 = \"ab\", z AS ZSTRING * (n + 1)",
                  "(DIM (s STRING * 5 = \"ab\") (z ZSTRING * (+ n 1)))"));
    CHECK(tree_is("DIM AS STRING * 2 * 3 a", "(DIM (a STRING * (* 2 3)))"));
    CHECK(tree_is("DIM p AS CONST INTEGER PTR PTR, q AS ANY PTR",
                  "(DIM (p CONST INTEGER PTR PTR) (q ANY PTR))"));
    CHECK(tree_is("*p = @x + VARPTR(y) - STRPTR(s) + SADD(s)",
                  "(= (* p) (+ (- (+ (@ x) (VARPTR y)) (STRPTR s)) (STRPTR s)))"));
    CHECK(tree_is("p->x = *(*q)", "(= (-> p).x (* (* q)))"));
    CHECK(tree_is("x = CAST(INTEGER PTR, 8)[1]", "(= x (INDEX (INTEGER PTR 8) 1))"));
    CHECK(tree_is("p = NEW t(1, 2): DELETE p", "(= p (NEW t TYPE<t>(1, 2))) (DELETE p)"));
    CHECK(tree_is("q = NEW(a) INTEGER[n] {ANY}: DELETE[] q",
                  "(= q (NEW (a) INTEGER[n] {ANY})) (DELETE[] q)"));
    CHECK(tree_is("r = NEW STRING(\"x\")", "(= r (NEW STRING \"x\"))"));
    CHECK(tree_is("DIM f AS FUNCTION(a AS INTEGER, AS STRING) AS DOUBLE = PROCPTR(g)",
                  "(DIM (f FUNCTION((a INTEGER), ( STRING)) AS DOUBLE = (PROCPTR g)))"));
    CHECK(tree_is("DIM s AS SUB(BYREF n AS INTEGER) PTR: (*s)(x): arr(0)(1, 2)",
                  "(DIM (s SUB((BYREF n INTEGER)) PTR)) (* s)(x) arr(0)(1, 2)"));
    CHECK(tree_is("DIM AS CONST INTEGER a = 1, b = 2",
                  "(DIM (a CONST INTEGER = 1) (b CONST INTEGER = 2))"));
    CHECK(tree_is("SUB p(BYREF a AS CONST STRING)\nEND SUB",
                  "(SUB p ((BYREF a CONST STRING)) {})"));
    CHECK(tree_is("TYPE t\n  x AS CONST INTEGER\n  DECLARE CONST SUB s()\nEND TYPE\n"
                  "CONST SUB t.s()\nEND SUB",
                  "(TYPE t {(x CONST INTEGER)} {(DECLARE CONST SUB s ())}) (CONST SUB t.s () {})"));
    CHECK(fails("DIM a AS CONST CONST INTEGER = 1", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("CONST SUB p()\nEND SUB", false, BASIC_ERR_CONST_NON_MEMBER, 1));
    CHECK(fails("DECLARE CONST SUB p()", false, BASIC_ERR_SYNTAX, 1));
    CHECK(tree_is("DIM BYREF r AS INTEGER = i", "(DIM (BYREF r INTEGER = i))"));
    CHECK(tree_is("DIM BYREF AS STRING a = s, b = t",
                  "(DIM (BYREF a STRING = s) (BYREF b STRING = t))"));
    CHECK(tree_is("DIM a AS INTEGER, BYREF r AS INTEGER = a(1)",
                  "(DIM (a INTEGER) (BYREF r INTEGER = a(1)))"));
    CHECK(tree_is("DIM SHARED BYREF z AS ZSTRING = (s)", "(DIM SHARED (BYREF z ZSTRING = s))"));
    CHECK(tree_is("VAR BYREF r = v.x, s = 2", "(VAR (BYREF r = v.x) (s = 2))"));
    CHECK(fails("DIM BYREF r(2) AS INTEGER = i", false, BASIC_ERR_ARRAY_OF_REFERENCES, 1));
    CHECK(fails("REDIM BYREF r(2) AS INTEGER", false, BASIC_ERR_ARRAY_OF_REFERENCES, 1));
    CHECK(fails("DIM BYREF r AS INTEGER = i + 1", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("DIM BYREF r AS INTEGER = -i", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM BYREF r AS INTEGER =", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("DIM BYREF r AS STRING * 4 = s", false, BASIC_ERR_BYREF_FIXED_STRING, 1));
    CHECK(fails("DIM BYREF r AS ANY = i", false, BASIC_ERR_INVALID_DATA_TYPES, 1));
    CHECK(fails("DIM BYREF BYREF r AS INTEGER = i", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM BYREF AS INTEGER r = i, BYREF q = i", false,
                BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM z AS ZSTRING", false, BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(fails("DIM n AS INTEGER * 3", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DIM z AS ZSTRING", false, BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(tree_is("DIM scores(10) AS DOUBLE", "(DIM (scores(10) DOUBLE))"));
    CHECK(tree_is("DIM grid(1 TO 8, 1 TO 8) AS DOUBLE", "(DIM (grid(1 TO 8, 1 TO 8) DOUBLE))"));
    CHECK(tree_is("DIM names() AS STRING", "(DIM (names() STRING))"));
    CHECK(tree_is("REDIM names(5): REDIM PRESERVE names(20)",
                  "(REDIM (names(5))) (REDIM PRESERVE (names(20)))"));
    CHECK(tree_is("REDIM PRESERVE SHARED AS INTEGER a(3), b(1 TO 2)",
                  "(REDIM SHARED PRESERVE (a(3) INTEGER) (b(1 TO 2) INTEGER))"));
    CHECK(tree_is("MID(s, 2, n) = \"ab\": MID$(s, 1) => t", "(MID s 2 n \"ab\") (MID s 1 t)"));
    CHECK(fails("REDIM s AS STRING", false, BASIC_ERR_EXPECTED_ARRAY, 1));
    CHECK(fails("REDIM SHARED a(3)", false, BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(tree_is("LSET s = \"ab\": RSET a(1), t", "(LSET s \"ab\") (RSET a(1) t)"));
    CHECK(fails("LSET s \"x\"", false, BASIC_ERR_EXPECTED_COMMA, 1));
    CHECK(fails("MID s, 1 = \"x\"", false, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(tree_is("VAR title = \"MAZE\", x = 7", "(VAR (title = \"MAZE\") (x = 7))"));
    CHECK(tree_is("CONST W = 320, H AS DOUBLE = 200", "(CONST (W = 320) (H DOUBLE = 200))"));
    CHECK(tree_is("STATIC count AS DOUBLE", "(STATIC (count DOUBLE))"));
    CHECK(fails("DIM x", false, BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("DIM x AS 5", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(tree_is("FOR i AS Score = 1 TO 2: NEXT: CONST c AS Score = 1",
                  "(FOR (i Score) 1 2 {}) (CONST (c Score = 1))"));
    CHECK(fails("VAR x", false, BASIC_ERR_EXPECTED_EQUAL, 1));
    CHECK(fails("REDIM x AS DOUBLE", false, BASIC_ERR_EXPECTED_ARRAY, 1));
}

/**
 * TYPE ... END TYPE, declarations of its records, and their fields.
 */
static void test_records(void) {
    CHECK(tree_is("TYPE Vec\n    x AS DOUBLE\n    y AS INTEGER\nEND TYPE",
                  "(TYPE Vec {(x DOUBLE) (y INTEGER)})"));
    CHECK(tree_is("UNION u\n    i AS LONG\n    b AS UBYTE\nEND UNION",
                  "(UNION u {(i LONG) (b UBYTE)})"));
    CHECK(tree_is("TYPE t\n  UNION\n    i AS LONG\n    TYPE\n      a AS SHORT\n    END TYPE\n"
                  "  END UNION\nEND TYPE",
                  "(TYPE t {(i LONG) (a SHORT)})"));
    CHECK(tree_is("TYPE Room: title AS STRING: exits(1 TO 4) AS INTEGER: spot AS Vec: END TYPE",
                  "(TYPE Room {(title STRING) (exits(1 TO 4) INTEGER) (spot Vec)})"));
    CHECK(tree_is("ENUM E EXPLICIT\n    a, b = 5\n    c\nEND ENUM",
                  "(ENUM EXPLICIT E {(a INTEGER = 0) (b INTEGER = 5) (c INTEGER = (+ b 1))})"));
    CHECK(tree_is("TYPE T: ENUM K: p: END ENUM: x AS K: END TYPE: DIM y AS T.K",
                  "(TYPE T {(x K)} (ENUM K {(p INTEGER = 0)})) (DIM (y T.K))"));
    CHECK(tree_is("DIM r AS Room, map(20) AS Room: DIM AS Vec a, b",
                  "(DIM (r Room) (map(20) Room)) (DIM (a Vec) (b Vec))"));
    CHECK(tree_is("REDIM rooms(5) AS Room", "(REDIM (rooms(5) Room))"));
    CHECK(tree_is("FUNCTION f(BYREF r AS Room, p() AS Vec) AS Vec\nEND FUNCTION",
                  "(FUNCTION f ((BYREF r Room) (p() Vec)) Vec {})"));

    /* Fields, as values and as targets. */
    CHECK(tree_is("r.title = \"HALL\": map(i).exits(2) += 1: map(1).spot.x = r.spot.y * 2",
                  "(= r.title \"HALL\") (+= map(i).exits(2) 1) "
                  "(= map(1).spot.x (* r.spot.y 2))"));
    CHECK(tree_is("INPUT r.title, r.exits(1): READ p.x", "(INPUT r.title r.exits(1)) (READ p.x)"));
    CHECK(tree_is("describe r, map(1).spot", "(CALL describe r map(1).spot)"));

    /* Records made on the spot, and fields of values. */
    CHECK(tree_is("r = TYPE<Vec>(1, 2): r = TYPE(3): DIM v AS Vec = (1, (2 + 3) * 4)",
                  "(= r TYPE<Vec>(1, 2)) (= r TYPE(3)) "
                  "(DIM (v Vec = (1, (* (+ 2 3) 4))))"));
    CHECK(tree_is("DIM a(1, 2) AS Vec = {{(1, 2), TYPE(3)}, {(5)}}, x AS DOUBLE = (1 + 2) * 3",
                  "(DIM (a(1, 2) Vec = {{(1, 2), TYPE(3)}, {(5)}}) (x DOUBLE = (* (+ 1 2) 3)))"));
    CHECK(tree_is("TYPE T\n    a(1) AS STRING = {\"A\", \"B\"}\nEND TYPE\nr = TYPE<T>(1, {2, 3})",
                  "(TYPE T {(a(1) STRING = {\"A\", \"B\"})}) (= r TYPE<T>(1, {2, 3}))"));
    CHECK(fails("r = (1, 2)", false, BASIC_ERR_EXPECTED_CLOSING_PARENTHESIS, 1));
    CHECK(fails("PRINT {1}", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("DIM a(1) AS DOUBLE = {1, 2", false, BASIC_ERR_SYNTAX, 1));
    CHECK(tree_is("PRINT f(1).x; TYPE<Vec>().y; r.spot.x", "(PRINT f(1).x ; TYPE<Vec>().y ; r.spot.x)"));
    CHECK(fails("r = TYPE<Vec>", false, BASIC_ERR_SYNTAX, 1));

    /* WITH, and ".field" for the fields of its record. */
    CHECK(tree_is("WITH r\n    .title = \"X\": .spot.x += 1\n    PRINT .title; f(.exits(1))\n"
                  "    INPUT .title\nEND WITH",
                  "(WITH r {(= .title \"X\") (+= .spot.x 1) (PRINT .title ; f(.exits(1))) "
                  "(INPUT .title)})"));
    CHECK(tree_is("WITH m(1).spot: WITH TYPE<Vec>(1): END WITH: END WITH",
                  "(WITH m(1).spot {(WITH TYPE<Vec>(1) {})})"));
    CHECK(fails("WITH r\n.x = 1", false, BASIC_ERR_EXPECTED_END_WITH, 1));

    /* Array fields sized later, and REDIM of them. */
    CHECK(tree_is("TYPE T\n    list(ANY) AS STRING\n    grid(ANY, ANY) AS Vec\nEND TYPE",
                  "(TYPE T {(list(ANY) STRING) (grid(ANY, ANY) Vec)})"));
    CHECK(tree_is("DIM a(ANY) AS DOUBLE", "(DIM (a(ANY) DOUBLE))"));
    CHECK(tree_is("REDIM r.list(1 TO n), m(i).spot.grid(2, (3)) AS Vec, f().a(1), a(2)",
                  "(REDIM (r.list(1 TO n)) (m(i).spot.grid(2, 3) Vec) (f().a(1)) (a(2)))"));
    CHECK(tree_is("WITH r: REDIM PRESERVE .list(4): END WITH",
                  "(WITH r {(REDIM PRESERVE (.list(4)))})"));
    CHECK(fails("DIM a(ANY, 2) AS DOUBLE", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("REDIM a(ANY)", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("REDIM r.list", false, BASIC_ERR_EXPECTED_VAR_LEN_ARRAY, 1));
    CHECK(fails("END WITH", false, BASIC_ERR_END_WITH_WITHOUT_WITH, 1));
    CHECK(tree_is("WITH r\n.x\nEND WITH", "(WITH r {(CALL .x)})"));
    CHECK(fails("r = TYPE<Vec(1)", false, BASIC_ERR_SYNTAX, 1));

    /* A TYPE stands in the program itself, with at least one field. */
    CHECK(fails("TYPE P\n    x AS DOUBLE", false, BASIC_ERR_EXPECTED_END_TYPE, 1));
    CHECK(tree_is("TYPE Score AS INTEGER: TYPE Place AS Room",
                  "(TYPE Score AS INTEGER) (TYPE Place AS Room)"));
    CHECK(fails("TYPE Score AS INTEGER = 1", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("TYPE Score AS INTEGER", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(fails("TYPE P\nEND TYPE", false, BASIC_ERR_EMPTY_TYPE, 2));

    /* Fields may be named as keywords, as in FreeBASIC; END is a field's
     * name only before AS, "(" or ":". */
    CHECK(tree_is("TYPE T\n    print AS INTEGER\n    end(1) AS STRING\n    DIM len AS DOUBLE\n"
                  "    AS INTEGER next, type\nEND TYPE",
                  "(TYPE T {(print INTEGER) (end(1) STRING) (len DOUBLE) (next INTEGER) "
                  "(type INTEGER)})"));
    CHECK(tree_is("r.print = r.end(1) + LEN(r.len): REDIM r.next(2): WITH r: .loop = 1: END WITH",
                  "(= r.print (+ r.end(1) LEN(r.len))) (REDIM (r.next(2))) (WITH r {(= .loop 1)})"));
    CHECK(tree_is("TYPE AS INTEGER Score, Points", "(TYPE Score AS INTEGER) (TYPE Points AS INTEGER)"));
    CHECK(fails("TYPE T\n    left$ AS INTEGER\nEND TYPE", false, BASIC_ERR_SYNTAX, 2));
    CHECK(fails("TYPE T\n    CONST a = 1\nEND TYPE", false, BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\nEND", false, BASIC_ERR_EXPECTED_END_TYPE, 3));
    CHECK(tree_is("TYPE P\n    x AS DOUBLE = 1\n    AS STRING a, b = \"B\"\nEND TYPE",
                  "(TYPE P {(x DOUBLE = 1) (a STRING) (b STRING = \"B\")})"));
    CHECK(fails("SUB s(BYVAL a() AS DOUBLE)\nEND SUB", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("TYPE P\n    x() AS DOUBLE\nEND TYPE", false, BASIC_ERR_SYNTAX, 2));
    CHECK(fails("TYPE P\n    PRINT 1\nEND TYPE", false, BASIC_ERR_SYNTAX, 2));
    CHECK(tree_is("IF 1 THEN\nTYPE P\n    x AS DOUBLE\nEND TYPE\nEND IF",
                  "(IF 1 {(TYPE P {(x DOUBLE)})})"));
    CHECK(fails("TYPE P: x AS DOUBLE: END TYPE", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(fails("ENUM E: a: END ENUM", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(fails("NAMESPACE A: END NAMESPACE", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(fails("EXTERN \"C\": END EXTERN", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(tree_is("r.x", "(CALL r.x)"));
    CHECK(fails("r. = 1", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
}

/**
 * Member procedures: declared in a TYPE, defined as SUB Type.name, called
 * as r.name; THIS.
 */
static void test_member_procedures(void) {
    CHECK(tree_is("TYPE T\n    x AS INTEGER\n    DECLARE SUB display()\n"
                  "    DECLARE FUNCTION sum(k AS INTEGER) AS DOUBLE\nEND TYPE",
                  "(TYPE T {(x INTEGER)} {(DECLARE SUB display ()) "
                  "(DECLARE FUNCTION sum ((k INTEGER)) DOUBLE)})"));
    CHECK(tree_is("SUB T.display(k AS INTEGER)\n    PRINT THIS.x\nEND SUB",
                  "(SUB T.display ((k INTEGER)) {(PRINT THIS.x)})"));
    CHECK(tree_is("FUNCTION T.f() AS T\nEND FUNCTION", "(FUNCTION T.f () T {})"));
    CHECK(tree_is("r.display: r.display(): r.bump 5: r.bump(1, 2): r.bump (1 + 2) * 3, 4",
                  "(CALL r.display) (CALL r.display) (CALL r.bump 5) (CALL r.bump 1 2) "
                  "(CALL r.bump (* (+ 1 2) 3) 4)"));
    CHECK(tree_is("make().display: a(1).b.go 2: THIS.x = r.sum(1) + this.y",
                  "(CALL make().display) (CALL a(1).b.go 2) (= THIS.x (+ r.sum(1) this.y))"));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE x AS INTEGER\nEND TYPE", false,
                BASIC_ERR_SYNTAX, 3));
    CHECK(fails("TYPE T\n    DECLARE SUB display()\nEND TYPE", false, BASIC_ERR_EMPTY_TYPE, 3));
    CHECK(fails("SUB T.(k AS INTEGER)\nEND SUB", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));

    /* Fields named as FreeBASIC's keywords proper (END) only in a TYPE
     * without member procedures; never as an operator. Inside a member
     * procedure, a field named as another keyword hides it. */
    CHECK(fails("TYPE T\n    end AS INTEGER\n    DECLARE SUB go()\nEND TYPE", false,
                BASIC_ERR_KEYWORD_FIELDS_IN_CLASS, 4));
    CHECK(fails("TYPE T\n    and AS INTEGER\nEND TYPE", false, BASIC_ERR_EXPECTED_IDENTIFIER, 2));
    CHECK(tree_is("TYPE T\n    print AS INTEGER\n    DECLARE SUB go()\nEND TYPE\n"
                  "SUB T.go()\n    print = 1: PRINT print\nEND SUB\nSUB other()\n    PRINT 1\nEND SUB",
                  "(TYPE T {(print INTEGER)} {(DECLARE SUB go ())}) "
                  "(SUB T.go () {(= print 1) (CALL PRINT print)}) (SUB other () {(PRINT 1)})"));

    /* SCOPE ... END SCOPE, a block with names of its own. */
    CHECK(tree_is("SCOPE\n    DIM x AS INTEGER = 1\nEND SCOPE", "(SCOPE {(DIM (x INTEGER = 1))})"));
    CHECK(fails("END SCOPE", false, BASIC_ERR_END_SCOPE_WITHOUT_SCOPE, 1));
    CHECK(fails("SCOPE\nPRINT 1", false, BASIC_ERR_EXPECTED_END_SCOPE, 1));
}

/**
 * Constructors and destructors: declared in a TYPE, defined as
 * CONSTRUCTOR Type and DESTRUCTOR Type.
 */
static void test_constructors(void) {
    CHECK(tree_is("TYPE T\n    x AS INTEGER\n    DECLARE CONSTRUCTOR ()\n"
                  "    DECLARE CONSTRUCTOR (v AS INTEGER)\n    DECLARE DESTRUCTOR ()\nEND TYPE",
                  "(TYPE T {(x INTEGER)} {(DECLARE CONSTRUCTOR ()) "
                  "(DECLARE CONSTRUCTOR ((v INTEGER))) (DECLARE DESTRUCTOR ())})"));
    CHECK(tree_is("CONSTRUCTOR T (v AS INTEGER)\n    x = v\n    EXIT CONSTRUCTOR\nEND CONSTRUCTOR",
                  "(CONSTRUCTOR T ((v INTEGER)) {(= x v) (EXIT CONSTRUCTOR)})"));
    CHECK(tree_is("DESTRUCTOR T\n    PRINT x\nEND DESTRUCTOR",
                  "(DESTRUCTOR T () {(PRINT x)})"));
    CHECK(fails("CONSTRUCTOR T ()\n    PRINT 1", false, BASIC_ERR_EXPECTED_END_CONSTRUCTOR, 1));
    CHECK(fails("DESTRUCTOR T ()\n    PRINT 1", false, BASIC_ERR_EXPECTED_END_DESTRUCTOR, 1));
    CHECK(fails("TYPE D\n    x AS INTEGER\n    DECLARE DESTRUCTOR (a AS INTEGER)\nEND TYPE", false,
                BASIC_ERR_DESTRUCTOR_PARAMETERS, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE FUNCTION CONSTRUCTOR () AS INTEGER\n"
                "END TYPE",
                false, BASIC_ERR_DUPLICATED_DEFINITION, 3));
    CHECK(fails("DIM SUB AS INTEGER", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM x AS INTEGER, PRINT AS INTEGER", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM AS INTEGER AND", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("REDIM SUB(3) AS INTEGER", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("VAR NOT = 1", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
    CHECK(fails("DIM PRIVATE AS INTEGER", false, BASIC_ERR_DUPLICATED_DEFINITION, 1));
}

/**
 * Properties: declared in a TYPE, getters with a result type, setters
 * without; defined as PROPERTY Type.name.
 */
static void test_properties(void) {
    CHECK(tree_is("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY v () AS INTEGER\n"
                  "    DECLARE PROPERTY v (n AS INTEGER)\nEND TYPE",
                  "(TYPE T {(x INTEGER)} {(DECLARE PROPERTY v () INTEGER) "
                  "(DECLARE PROPERTY v ((n INTEGER)))})"));
    CHECK(tree_is("PROPERTY T.v () AS INTEGER\n    PROPERTY = x\n    EXIT PROPERTY\nEND PROPERTY",
                  "(PROPERTY T.v () INTEGER {(RESULT x) (EXIT PROPERTY)})"));
    CHECK(tree_is("PROPERTY T.w (i AS INTEGER, n AS INTEGER)\n    x = n\nEND PROPERTY",
                  "(PROPERTY T.w ((i INTEGER) (n INTEGER)) {(= x n)})"));
    CHECK(fails("PROPERTY T.v (n AS INTEGER)\n    PRINT 1", false, BASIC_ERR_EXPECTED_END_PROPERTY,
                1));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY g (a AS INTEGER, b AS INTEGER) "
                "AS INTEGER\nEND TYPE",
                false, BASIC_ERR_PROPERTY_GET_PARAMETERS, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY s ()\nEND TYPE", false,
                BASIC_ERR_PROPERTY_SET_PARAMETERS, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE PROPERTY s (a AS INTEGER, b AS INTEGER, "
                "c AS INTEGER)\nEND TYPE",
                false, BASIC_ERR_PROPERTY_SET_PARAMETERS, 3));
    CHECK(fails("TYPE T\n    x AS INTEGER\n    DECLARE SUB PROPERTY ()\nEND TYPE", false,
                BASIC_ERR_DUPLICATED_DEFINITION, 3));
}

/**
 * OPERATOR heads: global and member ones, self versions, OPERATOR = value,
 * EXIT OPERATOR, and what fbc refuses in the head alone.
 */
static void test_operators(void) {
    CHECK(tree_is("OPERATOR + (a AS V, b AS V) AS V\n    OPERATOR = a\nEND OPERATOR",
                  "(OPERATOR + ((a V) (b V)) V {(RESULT a)})"));
    CHECK(tree_is("OPERATOR - (a AS V) AS V\n    RETURN a\nEND OPERATOR",
                  "(OPERATOR - ((a V)) V {(RETURN a)})"));
    CHECK(tree_is("OPERATOR MOD (a AS V, b AS INTEGER) AS V\nEND OPERATOR",
                  "(OPERATOR MOD ((a V) (b INTEGER)) V {})"));
    CHECK(tree_is("OPERATOR <= (a AS V, b AS V) AS INTEGER\nEND OPERATOR",
                  "(OPERATOR <= ((a V) (b V)) INTEGER {})"));
    CHECK(tree_is("OPERATOR V.+= (b AS V)\n    EXIT OPERATOR\nEND OPERATOR",
                  "(OPERATOR V.+= ((b V)) {(EXIT OPERATOR)})"));
    CHECK(tree_is("OPERATOR V.SHL= (n AS INTEGER)\nEND OPERATOR",
                  "(OPERATOR V.SHL= ((n INTEGER)) {})"));
    CHECK(tree_is("OPERATOR V.CAST () AS STRING\nEND OPERATOR",
                  "(OPERATOR V.CAST () STRING {})"));
    CHECK(tree_is("TYPE V\n    x AS INTEGER\n    DECLARE OPERATOR LET (n AS INTEGER)\n"
                  "    DECLARE OPERATOR NEXT (BYREF e AS V) AS INTEGER\nEND TYPE",
                  "(TYPE V {(x INTEGER)} {(DECLARE OPERATOR LET ((n INTEGER))) "
                  "(DECLARE OPERATOR NEXT ((BYREF e V)) INTEGER)})"));
    CHECK(tree_is("DECLARE OPERATOR NOT (a AS V) AS V", "(DECLARE OPERATOR NOT ((a V)) V)"));
    CHECK(fails("OPERATOR ORELSE (a AS V, b AS V) AS V\nEND OPERATOR", false,
                BASIC_ERR_EXPECTED_OPERATOR, 1));
    CHECK(fails("OPERATOR PRINT (a AS V) AS V\nEND OPERATOR", false, BASIC_ERR_EXPECTED_OPERATOR,
                1));
    CHECK(fails("OPERATOR += (a AS V, b AS V)\nEND OPERATOR", false,
                BASIC_ERR_OPERATOR_MUST_BE_MEMBER, 1));
    CHECK(fails("OPERATOR V.- (a AS V) AS V\nEND OPERATOR", false,
                BASIC_ERR_OPERATOR_CANNOT_BE_MEMBER, 1));
    CHECK(fails("OPERATOR * (a AS V) AS V\nEND OPERATOR", false,
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("OPERATOR V.CAST (n AS INTEGER) AS STRING\nEND OPERATOR", false,
                BASIC_ERR_ARGUMENT_COUNT_MISMATCH, 1));
    CHECK(fails("OPERATOR V.LET (n AS INTEGER) AS V\nEND OPERATOR", false,
                BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("OPERATOR V.CAST ()\nEND OPERATOR", false, BASIC_ERR_EXPECTED_RESULT_TYPE, 1));
    CHECK(fails("OPERATOR + (a AS V, b AS V) AS V\nEND OPERATOR", true,
                BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
}

/**
 * IF in both forms, with ELSEIF and ELSE.
 */
static void test_if(void) {
    CHECK(tree_is("IF a > b THEN PRINT \"A\"", "(IF (> a b) {(PRINT \"A\")})"));
    CHECK(tree_is("IF a > b THEN PRINT \"A\" ELSE PRINT \"B\": x = 1",
                  "(IF (> a b) {(PRINT \"A\")} {(PRINT \"B\") (= x 1)})"));
    CHECK(tree_is("IF a THEN IF b THEN x = 1 ELSE x = 2", "(IF a {(IF b {(= x 1)} {(= x 2)})})"));
    CHECK(tree_is("IF score > high THEN\n"
                  "    high = score\n"
                  "ELSEIF score = high THEN\n"
                  "    PRINT \"TIE\"\n"
                  "ELSE\n"
                  "    PRINT \"TRY AGAIN\"\n"
                  "END IF\n"
                  "PRINT high",
                  "(IF (> score high) {(= high score)} {(ELSEIF (= score high) {(PRINT \"TIE\")} "
                  "{(PRINT \"TRY AGAIN\")})}) (PRINT high)"));
    CHECK(tree_is("IF a THEN\nEND IF", "(IF a {})"));
    CHECK(fails("IF a THEN\nx = 1\n", false, BASIC_ERR_EXPECTED_END_IF, 1));
    CHECK(fails("x = 1\nEND IF", false, BASIC_ERR_END_IF_WITHOUT_IF, 2));
    CHECK(fails("ELSE", false, BASIC_ERR_ELSE_WITHOUT_IF, 1));
    CHECK(fails("x = 1 ELSE", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("IF a PRINT 1", false, BASIC_ERR_EXPECTED_THEN, 1));
}

/**
 * Loops: FOR, DO in all its forms, WHILE; EXIT and CONTINUE.
 */
static void test_loops(void) {
    CHECK(tree_is("FOR i AS INTEGER = 1 TO 10: PRINT i; i * i: NEXT",
                  "(FOR (i INTEGER) 1 10 {(PRINT i ; (* i i))})"));
    CHECK(tree_is("FOR i = 10 TO 1 STEP -1\n    PRINT i\nNEXT i",
                  "(FOR i 10 1 STEP (- 1) {(PRINT i)})"));
    CHECK(tree_is("DO WHILE lives > 0\n    play\nLOOP", "(DO WHILE (> lives 0) {(CALL play)})"));
    CHECK(tree_is("DO UNTIL EOF(1): LOOP", "(DO UNTIL EOF(1) {})"));
    CHECK(tree_is("DO: x += 1: LOOP UNTIL x > 3", "(DO {(+= x 1)} LOOP UNTIL (> x 3))"));
    CHECK(tree_is("DO\n  IF k THEN EXIT DO\n  CONTINUE DO\nLOOP",
                  "(DO {(IF k {(EXIT DO)}) (CONTINUE DO)})"));
    CHECK(tree_is("WHILE INKEY = \"\"\nWEND", "(WHILE (= INKEY \"\") {})"));
    CHECK(tree_is("FOR i = 1 TO 2\nFOR j = 1 TO 2\nNEXT\nNEXT",
                  "(FOR i 1 2 {(FOR j 1 2 {})})"));
    CHECK(fails("FOR i = 1 TO 3\nPRINT i", false, BASIC_ERR_EXPECTED_NEXT, 1));
    CHECK(fails("PRINT 1\nNEXT", false, BASIC_ERR_NEXT_WITHOUT_FOR, 2));
    CHECK(fails("FOR i = 1 TO 3\nNEXT j", false, BASIC_ERR_FOR_NEXT_MISMATCH, 2));
    CHECK(fails("FOR i = 1 TO 2\nNEXT i, j", false, BASIC_ERR_NEXT_WITHOUT_FOR, 2));
    CHECK(fails("FOR i = 1 TO 2\n    FOR j = 1 TO 2\n    NEXT i, j", false,
                BASIC_ERR_FOR_NEXT_MISMATCH, 3));
    CHECK(parse("FOR i = 1 TO 2\n    FOR j = 1 TO 2\n    NEXT j,\nPRINT 1", false));
    CHECK(fails("DO\nWEND", false, BASIC_ERR_EXPECTED_LOOP, 2));
    CHECK(fails("DO\n", false, BASIC_ERR_EXPECTED_LOOP, 1));
    CHECK(fails("LOOP", false, BASIC_ERR_LOOP_WITHOUT_DO, 1));
    CHECK(fails("WHILE 1", false, BASIC_ERR_EXPECTED_WEND, 1));
    CHECK(fails("DO WHILE a\nLOOP UNTIL b", false, BASIC_ERR_SYNTAX, 2));
    CHECK(fails("FOR i = 1 TO 2\nWEND\nNEXT", false, BASIC_ERR_EXPECTED_NEXT, 2));
    CHECK(fails("CONTINUE SUB", false, BASIC_ERR_SYNTAX, 1));
}

/**
 * SELECT CASE, from the spec's example.
 */
static void test_select(void) {
    CHECK(tree_is("SELECT CASE key\n"
                  "    CASE \"Q\", \"q\"\n"
                  "        running = 0\n"
                  "    CASE \"0\" TO \"9\"\n"
                  "        digit = VAL(key)\n"
                  "    CASE IS < \" \"\n"
                  "        ' a control key\n"
                  "    CASE ELSE\n"
                  "        PRINT key;\n"
                  "END SELECT",
                  "(SELECT key {(CASE \"Q\" \"q\" {(= running 0)}) "
                  "(CASE \"0\" TO \"9\" {(= digit VAL(key))}) (CASE (IS < \" \") {}) "
                  "(CASE ELSE {(PRINT key ;)})})"));
    CHECK(tree_is("SELECT CASE x\nEND SELECT", "(SELECT x {})"));
    CHECK(fails("SELECT CASE x\nPRINT 1\nEND SELECT", false, BASIC_ERR_STATEMENT_BEFORE_CASE, 2));
    CHECK(fails("SELECT CASE x\nCASE 1\n", false, BASIC_ERR_EXPECTED_END_SELECT, 1));
    CHECK(fails("END SELECT", false, BASIC_ERR_END_SELECT_WITHOUT_SELECT, 1));
    CHECK(fails("CASE 1", false, BASIC_ERR_CASE_WITHOUT_SELECT, 1));
}

/**
 * SUBs and FUNCTIONs, labels and jumps.
 */
static void test_procedures(void) {
    CHECK(tree_is("SUB box (x AS DOUBLE, BYREF y AS DOUBLE, list() AS STRING)\nEND SUB",
                  "(SUB box ((x DOUBLE) (BYREF y DOUBLE) (list() STRING)) {})"));
    CHECK(tree_is("FUNCTION max (a AS DOUBLE, b AS DOUBLE) AS DOUBLE\n"
                  "    IF a > b THEN RETURN a\n"
                  "    RETURN b\n"
                  "END FUNCTION\n"
                  "PRINT max(3, 7)",
                  "(FUNCTION max ((a DOUBLE) (b DOUBLE)) DOUBLE {(IF (> a b) {(RETURN a)}) "
                  "(RETURN b)}) (PRINT max(3, 7))"));
    CHECK(tree_is("FUNCTION f AS STRING\nFUNCTION = \"X\"\nEXIT FUNCTION\nEND FUNCTION",
                  "(FUNCTION f () STRING {(RESULT \"X\") (EXIT FUNCTION)})"));
    CHECK(tree_is("SUB s\nRETURN\nEND SUB", "(SUB s () {(RETURN)})"));
    CHECK(tree_is("SUB p (a AS INTEGER = 5, s AS STRING = \"x\")\nEND SUB\np , \"y\": p 1,",
                  "(SUB p ((a INTEGER = 5) (s STRING = \"x\")) {}) (CALL p _ \"y\") (CALL p 1 _)"));
    CHECK(tree_is("PRINT f(, 2); f(1, )", "(PRINT f(_, 2) ; f(1, _))"));
    CHECK(tree_is("ERASE a, r.list", "(ERASE a r.list)"));
    CHECK(tree_is("again:\nGOTO again\nEND", "(LABEL again) (GOTO again) (END)"));
    CHECK(tree_is("  top: PRINT 1", "(LABEL top) (PRINT 1)"));
    CHECK(fails("SUB s\n", false, BASIC_ERR_EXPECTED_END_SUB, 1));
    CHECK(fails("FUNCTION f AS DOUBLE\nEND SUB", false, BASIC_ERR_EXPECTED_END_FUNCTION, 2));
    CHECK(fails("FOR i = 1 TO 2\nSUB s\nEND SUB\nNEXT", false, BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 2));
    CHECK(fails("SUB t\nSUB s\nEND SUB\nEND SUB", false, BASIC_ERR_ILLEGAL_INSIDE_FUNCTIONS, 2));
    CHECK(fails("IF 1 THEN SUB s()", false, BASIC_ERR_ILLEGAL_INSIDE_COMPOUND, 1));
    CHECK(fails("FUNCTION f\nEND FUNCTION", false, BASIC_ERR_DEFAULT_TYPES, 1));
    CHECK(fails("END SUB", false, BASIC_ERR_END_PROCEDURE_WITHOUT_PROCEDURE, 1));
}

/**
 * Graphics statements: PSET and LINE in their forms.
 */
static void test_graphics(void) {
    CHECK(tree_is("PSET (10, 20): PSET (x, y), 4", "(PSET (10, 20)) (PSET (x, y) 4)"));
    CHECK(tree_is("LINE (x, y)-(x + w, y + h), , B",
                  "(LINE (x, y) ((+ x w), (+ y h)) _ B)"));
    CHECK(tree_is("LINE (0, 0)-(9, 9), 15, bf", "(LINE (0, 0) (9, 9) 15 BF)"));
    CHECK(tree_is("LINE -(5, 5), 7", "(LINE _ (5, 5) 7)"));
    CHECK(tree_is("LINE (0, 0)-(9, 9)", "(LINE (0, 0) (9, 9))"));
    CHECK(fails("LINE (0, 0)-(9, 9), 1, X", false, BASIC_ERR_SYNTAX, 1));
    CHECK(tree_is("LINE (0, 0)-(9, 9), 1,", "(LINE (0, 0) (9, 9) 1)"));
    CHECK(fails("LINE (0, 0)-(9, 9), ~", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(fails("PSET 10, 20", false, BASIC_ERR_EXPECTED_POINTER, 1)); /* 10 as the image */

    /* An image drawn on, in front of the point; LINE's "-" first means none. */
    CHECK(tree_is("PSET img, (1, 2), 3", "(PSET [img] (1, 2) 3)"));
    CHECK(tree_is("PRESET p, STEP (1, 2)", "(PRESET [p] STEP (1, 2))"));
    CHECK(tree_is("LINE img, (0, 0)-(9, 9), 1, B", "(LINE [img] (0, 0) (9, 9) 1 B)"));
    CHECK(tree_is("LINE img, -(5, 5)", "(LINE [img] _ (5, 5))"));
    CHECK(tree_is("CIRCLE img, STEP (1, 2), 3", "(CIRCLE [img] STEP (1, 2) _ 3)"));
    CHECK(tree_is("PAINT img, (1, 2), 3, 4", "(PAINT [img] (1, 2) 3 4)"));
    CHECK(tree_is("DRAW img, \"U5\"", "(DRAW [img] \"U5\")"));
    CHECK(fails("DRAW \"x\", \"U5\"", false, BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(fails("CIRCLE 5, (1, 2), 3", false, BASIC_ERR_EXPECTED_POINTER, 1));

    /* VIEW and WINDOW. */
    CHECK(tree_is("VIEW: VIEW SCREEN", "(VIEW) (VIEW SCREEN)"));
    CHECK(tree_is("VIEW SCREEN (1, 2)-(3, 4), 5, 6", "(VIEW SCREEN (1, 2) - (3, 4) 5 6)"));
    CHECK(tree_is("VIEW (1, 2)-(3, 4), , 6", "(VIEW (1, 2) - (3, 4) _ 6)"));
    CHECK(tree_is("VIEW (1, 2)-(3, 4), 5", "(VIEW (1, 2) - (3, 4) 5)"));
    CHECK(tree_is("WINDOW: WINDOW SCREEN (0, 0)-(1, 1)", "(WINDOW) (WINDOW SCREEN (0, 0) - (1, 1))"));
    CHECK(fails("VIEW (1, 2), (3, 4)", false, BASIC_ERR_EXPECTED_MINUS, 1));
    CHECK(fails("WINDOW (0, 0)-(1, 1), 5", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
    CHECK(tree_is("VIEW PRINT: VIEW PRINT 3 TO n + 1", "(VIEW PRINT) (VIEW PRINT 3 TO (+ n 1))"));
    CHECK(tree_is("x = VIEW PRINT()", "(= x (VIEW PRINT))"));
    CHECK(tree_is("PRINT VIEW PRINT() AND 255", "(PRINT (AND (VIEW PRINT) 255))"));
    CHECK(fails("VIEW PRINT 3", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("VIEW PRINT 3, 4", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("x = VIEW PRINT", false, BASIC_ERR_EXPECTED_OPENING_PARENTHESIS, 1));
    CHECK(fails("LINE (0, 0), (9, 9)", false, BASIC_ERR_EXPECTED_MINUS, 1));
    CHECK(tree_is("PRESET STEP (1, 2): PRESET (3, 4), 5",
                  "(PRESET STEP (1, 2)) (PRESET (3, 4) 5)"));
    CHECK(tree_is("LINE STEP (1, 1)-STEP (2, 2), 3, B, 255",
                  "(LINE STEP (1, 1) STEP (2, 2) 3 B 255)"));
    CHECK(tree_is("LINE -(9, 9), , , 255", "(LINE _ (9, 9) _ _ 255)"));
    CHECK(tree_is("LINE STEP -(9, 9), 1, BF", "(LINE _ (9, 9) 1 BF)"));
    CHECK(tree_is("LINE (0, 0)-(9, 9), , , s", "(LINE (0, 0) (9, 9) _ _ s)"));
    CHECK(tree_is("CIRCLE (1, 2), 3", "(CIRCLE (1, 2) _ 3)"));
    CHECK(tree_is("CIRCLE STEP (1, 2), 3, 4, , 1.5, 2, f",
                  "(CIRCLE STEP (1, 2) 4 3 _ 1.5 2 F)"));
    CHECK(tree_is("CIRCLE (1, 2), r, , a", "(CIRCLE (1, 2) _ r a)"));
    CHECK(fails("CIRCLE (1, 2), 3, 4, , , , G", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("CIRCLE (1, 2)", false, BASIC_ERR_EXPECTED_COMMA, 1));
    CHECK(tree_is("PAINT (1, 2): PAINT STEP (1, 2), 3, 4", "(PAINT (1, 2)) (PAINT STEP (1, 2) 3 4)"));
    CHECK(tree_is("PAINT (1, 2), , 4", "(PAINT (1, 2) _ 4)"));
    CHECK(tree_is("GET (1, 2)-STEP(3, 4), p", "(GET (1, 2) - STEP (3, 4) p)"));
    CHECK(tree_is("GET q, STEP (1, 2)-(3, 4), p", "(GET [q] STEP (1, 2) - (3, 4) p)"));
    CHECK(tree_is("PUT (1, 2), q", "(PUT (1, 2) q XOR)"));
    CHECK(tree_is("PUT p, STEP (1, 2), q, (0, 0)-(1, 1), ALPHA, 9",
                  "(PUT [p] STEP (1, 2) q (0, 0) - (1, 1) ALPHA 9)"));
    CHECK(tree_is("PUT (1, 2), q, (0, 0)-STEP(1, 1)", "(PUT (1, 2) q (0, 0) - STEP (1, 1) XOR)"));
    CHECK(tree_is("PUT (1, 2), q, trans: PUT (1, 2), q, Add", "(PUT (1, 2) q TRANS) (PUT (1, 2) q ADD)"));
    CHECK(tree_is("PUT (1, 2), q, PRESET: PUT (1, 2), q, AND", "(PUT (1, 2) q PRESET) (PUT (1, 2) q AND)"));
    CHECK(tree_is("PUT (1, 2), q, CUSTOM, f, 3", "(PUT (1, 2) q CUSTOM f 3)"));
    CHECK(fails("PUT (1, 2), q, FOO", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PUT (1, 2), q, (0, 0)-(1, 1),", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("GET (1, 2) (3, 4), q", false, BASIC_ERR_EXPECTED_MINUS, 1));
    CHECK(fails("PUT 5, (1, 2), q", false, BASIC_ERR_EXPECTED_POINTER, 1));
    CHECK(tree_is("DRAW \"U5\" + s", "(DRAW (+ \"U5\" s))"));
    CHECK(tree_is("DRAW STRING (1, 2), \"A\"", "(DRAW STRING (1, 2) \"A\" TRANS)"));
    CHECK(tree_is("DRAW STRING p, STEP (1, 2), t, 5", "(DRAW STRING [p] STEP (1, 2) t 5 TRANS)"));
    CHECK(tree_is("DRAW STRING (1, 2), t, , f, ALPHA, 9",
                  "(DRAW STRING (1, 2) t _ f ALPHA 9)"));
    CHECK(tree_is("DRAW STRING (1, 2), t, 3, f, CUSTOM, g, 4",
                  "(DRAW STRING (1, 2) t 3 f CUSTOM g 4)"));
    CHECK(fails("DRAW STRING (1, 2), t, , f, FOO", false, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("DRAW STRING (1, 2) t", false, BASIC_ERR_EXPECTED_COMMA, 1));
}

/**
 * Files, data, SHOW and #INCLUDE.
 */
static void test_files_and_data(void) {
    CHECK(tree_is("DIM text AS STRING\n"
                  "OPEN \"SCORES.TXT\" FOR INPUT AS #1\n"
                  "DO UNTIL EOF(1)\n"
                  "    LINE INPUT #1, text\n"
                  "    PRINT text\n"
                  "LOOP\n"
                  "CLOSE #1",
                  "(DIM (text STRING)) (OPEN \"SCORES.TXT\" INPUT #1) "
                  "(DO UNTIL EOF(1) {(LINE INPUT #1 text) (PRINT text)}) (CLOSE 1)"));
    CHECK(tree_is("OPEN f FOR OUTPUT AS n: PRINT #n, a; b: CLOSE: CLOSE 1, #2",
                  "(OPEN f OUTPUT #n) (PRINT #n a ; b) (CLOSE) (CLOSE 1 2)"));
    CHECK(tree_is("RESTORE levels\nREAD level, speed(i)\nlevels:\n"
                  "DATA \"EASY\", 1, \"HARD\", -4, +2.5\nRESTORE",
                  "(RESTORE levels) (READ level speed(i)) (LABEL levels) "
                  "(DATA \"EASY\" 1 \"HARD\" (- 4) (+ 2.5)) (RESTORE)"));
    CHECK(ready_tree_is("SHOW DRIVES: show pci: SHOW Usb", "(SHOW DRIVES) (SHOW pci) (SHOW Usb)"));
    CHECK(ready_tree_is("SHOW DISPLAYS: SHOW display \"PCI \" + n",
                        "(SHOW DISPLAYS) (SHOW display (+ \"PCI \" n))"));
    CHECK(fails("OPEN \"X\" FOR READ AS 1", false, BASIC_ERR_SYNTAX, 1));
    CHECK(tree_is("OPEN f FOR BINARY ACCESS READ AS 1 LEN = 4: GET #1, , x, 2, n: PUT #1, 3, y\n"
                  "SEEK #1, 2: z = GET(#1, , x)",
                  "(OPEN f BINARY ACCESS READ #1 LEN 4) (GET #1 _ x 2 n) (PUT #1 3 y) (SEEK #1 2) "
                  "(= z (GET() #1 _ x))"));
    CHECK(fails("OPEN \"X\" AS 1", false, BASIC_ERR_SYNTAX, 1));
    CHECK(tree_is("DATA k * 2, \"a\" + \"b\"", "(DATA (* k 2) (+ \"a\" \"b\"))"));
    CHECK(tree_is("PRINT CINT(x); CAST(T, y); IIF(c, 1, 2)",
                  "(PRINT (INTEGER x) ; (T y) ; (IIF c 1 2))"));
    CHECK(fails("DATA", false, BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("DATA 1,", false, BASIC_ERR_EXPECTED_EXPRESSION, 1));
    CHECK(fails("READ -1", false, BASIC_ERR_EXPECTED_IDENTIFIER, 1));
    CHECK(fails("SHOW MEMORY", true, BASIC_ERR_SYNTAX, 1));
    CHECK(fails("PRINT 1: #INCLUDE \"x\"", false, BASIC_ERR_EXPECTED_END_OF_LINE, 1));
}

/**
 * Lines typed at READY.: blocks must close on the line.
 */
static void test_prompt(void) {
    CHECK(parse("FOR i AS INTEGER = 1 TO 3: PRINT i: NEXT", true));
    CHECK(parse("VAR x = 7: IF x > 5 THEN PRINT \"BIG\" ELSE PRINT \"SMALL\"", true));
    CHECK(fails("FOR i AS INTEGER = 1 TO 3", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(fails("IF x THEN", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(fails("SUB s: END SUB", true, BASIC_ERR_BLOCK_NOT_ALLOWED_AT_READY, 1));
    CHECK(parse("", true) && text[0] == '\0');
}

/**
 * Comments, continued lines, and the lines errors are reported on.
 */
static void test_lines(void) {
    CHECK(tree_is("' a comment\nREM another\n/' a block\ncomment '/ x = 1 ' end",
                  "(= x 1)"));
    CHECK(tree_is("PRINT 1, _\n      2", "(PRINT 1 , 2)"));
    CHECK(tree_is("x = 1\r\ny = 2\r\n", "(= x 1) (= y 2)"));
    CHECK(fails("x = 1\n\ny = &H1FFFFFFFFFFFFFFFF", false, BASIC_ERR_OVERFLOW, 3));
    CHECK(fails("x = 1\nPRINT _\n 1 +", false, BASIC_ERR_EXPECTED_EXPRESSION, 3));
}

/**
 * The spec's example program (docs/basic.md, "An example"), which must
 * parse whole.
 */
static void test_example(void) {
    CHECK(tree_is("' GUESS.BAS - guess a number\n"
                  "CONST TOP = 100\n"
                  "\n"
                  "DIM AS DOUBLE secret, guess, tries\n"
                  "\n"
                  "RANDOMIZE TIMER\n"
                  "secret = INT(RND * TOP) + 1\n"
                  "PRINT \"I'M THINKING OF A NUMBER FROM 1 TO\"; TOP\n"
                  "\n"
                  "DO\n"
                  "    INPUT \"YOUR GUESS\"; guess\n"
                  "    tries += 1\n"
                  "    IF guess < secret THEN\n"
                  "        PRINT \"HIGHER\"\n"
                  "    ELSEIF guess > secret THEN\n"
                  "        PRINT \"LOWER\"\n"
                  "    END IF\n"
                  "LOOP UNTIL guess = secret\n"
                  "\n"
                  "celebrate tries\n"
                  "END\n"
                  "\n"
                  "SUB celebrate (n AS DOUBLE)\n"
                  "    SixtyFour.Border culng((culng(cubyte(255)) shl 16) or (culng(cubyte(0)) shl 8) or culng(cubyte(0)) or (&hFF000000ul))\n"
                  "    PRINT \"GOT IT IN\"; n; \" TRIES!\"\n"
                  "END SUB\n",
                  "(CONST (TOP = 100)) (DIM (secret DOUBLE) (guess DOUBLE) (tries DOUBLE)) "
                  "(RANDOMIZE TIMER) (= secret (+ INT((* RND TOP)) 1)) "
                  "(PRINT \"I'M THINKING OF A NUMBER FROM 1 TO\" ; TOP) "
                  "(DO {(INPUT \"YOUR GUESS\" ; guess) (+= tries 1) "
                  "(IF (< guess secret) {(PRINT \"HIGHER\")} "
                  "{(ELSEIF (> guess secret) {(PRINT \"LOWER\")})})} LOOP UNTIL (= guess secret)) "
                  "(CALL celebrate tries) (END) "
                  "(SUB celebrate ((n DOUBLE)) {(BORDER (ULONG (OR (OR (OR (SHL (ULONG (UBYTE 255)) 16) (SHL (ULONG (UBYTE 0)) 8)) (ULONG (UBYTE 0))) 4278190080))) "
                  "(PRINT \"GOT IT IN\" ; n ; \" TRIES!\")})"));
}

/**
 * Runs the parser's tests.
 */
void test_parser(void) {
    test_expressions();
    test_simple_statements();
    test_declarations();
    test_records();
    test_if();
    test_loops();
    test_select();
    test_procedures();
    test_member_procedures();
    test_constructors();
    test_properties();
    test_operators();
    test_graphics();
    test_files_and_data();
    test_prompt();
    test_lines();
    test_example();
}
