/*
 * Tests for BASIC's session (src/basic/session.c) and the program in
 * memory (src/basic/program.c): lines typed at READY., LOAD and RUN of
 * BASIC and native programs, #INCLUDE, and how errors are reported.
 */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "basic/session.h"
#include "drive.h"
#include "machine.h"
#include "shared/keys.h"

#define AREA_SIZE (4 * 1024 * 1024)

static uint8_t   area[AREA_SIZE] __attribute__((aligned(16)));
static session_t session;

static const session_sizes_t sizes = {
    .symbols = 64 * 1024,
    .line    = 256 * 1024,
    .text    = 64 * 1024,
    .program = 512 * 1024,
};

/**
 * Starts a new session on a fresh machine.
 */
static void start(void) {
    machine_reset();
    session_init(&session, &machine_io, area, AREA_SIZE, &sizes);
}

/**
 * Types a line at READY.
 *
 * @param line  the line
 * @return      what it printed
 */
static const char *typed(const char *line) {
    machine_clear_output();
    session_line(&session, line, (uint32_t)strlen(line));
    return machine_output();
}

/**
 * Whether a line prints what is expected; says what it printed if not.
 *
 * @param line    the line
 * @param wanted  what it should print
 * @return        true if it does
 */
static bool gives(const char *line, const char *wanted) {
    const char *got = typed(line);
    if (strcmp(got, wanted) != 0) {
        printf("  line:   %s\n  wanted: [%s]\n  got:    [%s]\n", line, wanted, got);
        return false;
    }
    return true;
}

/**
 * Whether all of the session's heap is free.
 *
 * @return  true if it is
 */
static bool heap_empty(void) {
    return heap_available(&session.heap) == session.heap.size;
}

/**
 * Tests LOAD and RUN of BASIC programs: #INCLUDE, running again, the
 * prompt's variables kept apart, NEW.
 */
static void test_load_and_run(void) {
    start();
    CHECK(gives("RUN", "?NO PROGRAM ERROR\n"));
    CHECK(gives("VAR n = 1", ""));
    CHECK(gives("LOAD \"GUESS.BAS\": PRINT \"NOT HERE\"", ""));
    CHECK(gives("RUN", "HI 3\nDONE\n"));
    CHECK(gives("RUN", "HI 3\nDONE\n"));
    CHECK(gives("PRINT n", " 1\n"));
    CHECK(gives("NEW", ""));
    CHECK(gives("RUN", "?NO PROGRAM ERROR\n"));
    CHECK(gives("PRINT n", "?VARIABLE NOT DECLARED ERROR\n"));
    CHECK(heap_empty());

    /* LOAD from another device leaves the one selected as it was; the
     * program's #INCLUDEs are read from where it was loaded. */
    CHECK(gives("LOAD \"GUESS.BAS\", 9", "") && gives("@#", "08\n"));
    CHECK(gives("RUN", "HI 3\nDONE\n") && gives("@#", "08\n"));
    CHECK(gives("LOAD \"GUESS.BAS\", 10", "?DRIVE NOT READY ERROR\n") && gives("@#", "08\n"));
    CHECK(gives("RUN", "?NO PROGRAM ERROR\n"));
    CHECK(gives("LOAD \"GUESS.BAS\", 0", "?ILLEGAL FUNCTION CALL ERROR\n"));
    CHECK(gives("@#9", "") && gives("LOAD \"NONE.BAS\", 8", "?FILE NOT FOUND ERROR\n"));
    CHECK(gives("@#", "09\n") && gives("@#8", ""));

    CHECK(gives("LOAD \"NONE.BAS\"", "?FILE NOT FOUND ERROR\n"));
    CHECK(gives("RUN", "?NO PROGRAM ERROR\n"));
    CHECK(gives("LOAD \"GAMES\"", "?FILE TYPE MISMATCH ERROR\n"));
    CHECK(gives("#INCLUDE \"UTILS.BAS\"", "?SYNTAX ERROR\n"));

    /* ERROR n: the error of that number, or for a number no error has
     * its number. */
    CHECK(gives("ERROR 5", "?ILLEGAL RESUME ERROR\n"));
    CHECK(gives("ERROR 12345", "?ERROR 12345\n"));
    CHECK(gives("ERROR -7", "?ERROR -7\n"));
    CHECK(gives("PRINT ERR", "-7\n"));
}

/**
 * Tests how a program's errors are reported: with the file and line,
 * before it runs or while it runs, in a file it includes; and that the
 * program's files, graphics and palette go when it ends.
 */
static void test_program_errors(void) {
    start();
    CHECK(gives("LOAD \"BAD.BAS\"", ""));
    CHECK(gives("RUN", "?EXPECTED EXPRESSION ERROR IN BAD.BAS LINE 2\n"));
    CHECK(gives("LOAD \"ERRINC.BAS\"", ""));
    CHECK(gives("RUN", "?VARIABLE NOT DECLARED ERROR IN BADINC.BAS LINE 3\n"));
    CHECK(gives("LOAD \"GAMES/MAZE.BAS\"", ""));
    CHECK(gives("RUN", "?ARRAY OUT-OF-BOUNDS ERROR IN GAMES/MAZE.BAS LINE 3\n"));
    CHECK(gives("LOAD \"LOOP.BAS\"", ""));
    machine_add_key(KEY_STOP);
    CHECK(gives("RUN", " 1\n?BREAK IN LOOP.BAS LINE 2\n"));
    CHECK(heap_empty());

    CHECK(gives("LOAD \"OPENS.BAS\"", ""));
    CHECK(gives("RUN", "<GFX 320x200x8><MODE 1><00000F/000000><P1=090909><MODE 0>"
                       "<FFFFFF/000000><P1=010101>"));
    CHECK(machine_open_handles() == 0);

    /* The key that ends a SLEEP goes with the program, so neither the
     * prompt nor the next RUN finds it waiting. */
    CHECK(gives("LOAD \"WAIT.BAS\"", ""));
    machine_add_key(' ');
    CHECK(gives("RUN", ""));
    CHECK(gives("PRINT LEN(INKEY)", " 0\n"));

    /* #INCLUDE "file.bi" is built in: its functions and constants. */
    CHECK(gives("LOAD \"FILEBI.BAS\"", ""));
    CHECK(gives("RUN", "-1 32 3\n"));

    CHECK(gives("CLR: LOAD \"X\"", ""));
}

/**
 * Tests LOAD and RUN of native programs.
 */
static void test_native(void) {
    start();
    CHECK(gives("LOAD \"hello.prg\"", ""));
    CHECK(gives("RUN", "<RUN hello.prg>"));
    CHECK(gives("LOAD \"CRASH.PRG\"", ""));
    CHECK(gives("RUN", "<RUN CRASH.PRG>?ILLEGAL ADDRESS ERROR AT 04001020 (ADDRESS 00000000)\n"));
    CHECK(gives("LOAD \"SPIN.PRG\"", ""));
    CHECK(gives("RUN", "<RUN SPIN.PRG>"));
    CHECK(gives("LOAD \"NONE.PRG\"", "?FILE NOT FOUND ERROR\n"));
}

/**
 * Tests pointers at READY.: one line's pointer used on another, to a
 * variable kept, to a string's text a line gave back, and to a string
 * in quotes, whose text stays with the line gone.
 */
static void test_pointers(void) {
    start();
    CHECK(gives("DIM x AS INTEGER = 5", ""));
    CHECK(gives("DIM p AS INTEGER PTR = @x", ""));
    CHECK(gives("*p += 2: PRINT x; *p", " 7 7\n"));
    CHECK(gives("DIM s AS STRING = \"abc\": DIM z AS ZSTRING PTR = STRPTR(s)", ""));
    CHECK(gives("s = STRING(100, \"x\"): PRINT *z", "?ILLEGAL ADDRESS ERROR\n"));
    CHECK(gives("DIM t AS ZSTRING PTR = @\"kept\"", ""));
    CHECK(gives("PRINT *t; LEN(*t)", "kept 4\n"));
}

/**
 * Tests that what a program took itself (ALLOCATE, NEW) and did not give
 * back goes when it ends, the strings in it with it; and that what a
 * line at READY. took stays until CLR.
 */
static void test_kept_memory(void) {
    start();
    CHECK(gives("LOAD \"LEAK.BAS\"", ""));
    CHECK(gives("RUN", "LEAKED\n"));
    CHECK(gives("NEW", ""));
    CHECK(heap_empty());
    CHECK(gives("DIM p AS INTEGER PTR = ALLOCATE(8)", ""));
    CHECK(gives("*p = 5", ""));
    CHECK(gives("PRINT *p", " 5\n"));
    CHECK(gives("CLR", ""));
    CHECK(heap_empty());
}

/**
 * Tests ERFN and ERMN in a program: the procedure running and the file it
 * is in, as fbc's -exx programs give them; both "" at READY. The
 * program's __FB_ARGV__ names its file.
 */
static void test_error_names(void) {
    start();
    CHECK(gives("LOAD \"NAMES.BAS\"", ""));
    CHECK(gives("RUN", "[] [NAMES.BAS]\nSHOW NAMESUB.BAS 3\nNAMES.BAS\nNAMES.BAS[]\n"));
    CHECK(gives("PRINT \"[\"; *ERFN; *ERMN; \"]\"", "[]\n"));
    CHECK(gives("NEW", ""));
    CHECK(heap_empty());
}

/**
 * Tests a procedure pointer at READY.: of a type that lines after it know,
 * 0 until given a procedure (there are none at READY.).
 */
static void test_procedure_pointer(void) {
    start();
    CHECK(gives("DIM f AS FUNCTION(n AS INTEGER) AS INTEGER", ""));
    CHECK(gives("PRINT f = 0", "-1\n"));
    CHECK(gives("PRINT f(1)", "?NULL POINTER ACCESS ERROR\n"));
    CHECK(gives("PRINT f()", "?ARGUMENT COUNT MISMATCH ERROR\n"));
    CHECK(gives("CLR", ""));
    CHECK(heap_empty());
}

/**
 * Tests a name declared again at READY.: with the same type it is the
 * same variable, given its starting value again; with another, even of
 * the same kind of value (BYTE for INTEGER, another pointer, another
 * length, CONST added or taken away), DUPLICATED DEFINITION.
 */
static void test_declared_again(void) {
    start();
    CHECK(gives("DIM n AS INTEGER = 300: DIM f AS STRING * 3 = \"abc\"", ""));
    CHECK(gives("DIM n AS INTEGER = 4: DIM f AS STRING * 3 = \"xy\": PRINT n; LEN(f)", " 4 3\n"));
    CHECK(gives("DIM n AS BYTE", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("DIM f AS STRING * 9", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("DIM f AS ZSTRING * 3", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("DIM f AS STRING", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("DIM p AS INTEGER PTR = @n: DIM p AS INTEGER PTR = @n: PRINT *p", " 4\n"));
    CHECK(gives("DIM p AS SHORT PTR", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("DIM c AS CONST INTEGER = 1: DIM c AS CONST INTEGER = 2: PRINT c", " 2\n"));
    CHECK(gives("DIM c AS INTEGER = 3", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("VAR v = 5: VAR v = 7: PRINT v", " 7\n"));
    CHECK(gives("VAR v = 1.5", "?DUPLICATED DEFINITION ERROR\n"));
    CHECK(gives("VAR q = @n: VAR q = @n: PRINT *q", " 4\n"));
    CHECK(gives("PRINT n; v", " 4 7\n"));
    CHECK(gives("CLR", ""));
    CHECK(heap_empty());
}

/**
 * Tests variables inside a block of a line at READY., again and again: each
 * line makes them anew, and leaves the prompt's own as they are.
 */
static void test_block_variables(void) {
    start();
    CHECK(gives("DIM s AS STRING = \"KEPT\": DIM n AS INTEGER = 7", ""));
    CHECK(gives("DIM r AS OBJECT", ""));
    for (int i = 0; i < 5; i++) {
        CHECK(gives("FOR i AS INTEGER = 1 TO 3: PRINT i;: NEXT: PRINT", " 1 2 3\n"));
        CHECK(gives("SCOPE: DIM t AS STRING: t += \"AB\": PRINT t: END SCOPE", "AB\n"));
        CHECK(gives("SCOPE: DIM a(1 TO 2) AS STRING: a(2) += \"X\": PRINT a(2): END SCOPE", "X\n"));
        CHECK(gives("WITH r: PRINT 3: END WITH", " 3\n"));
        CHECK(gives("PRINT s; n", "KEPT 7\n"));
    }
    CHECK(gives("CLR", ""));
    CHECK(heap_empty());
}

/**
 * Tests the wedge's status, @$, @# and @CD.
 */
static void test_wedge_basics(void) {
    start();
    CHECK(gives("@", "00, OK,00,00\n"));
    CHECK(gives("  @  ", "00, OK,00,00\n"));
    CHECK(gives("@X", "31, SYNTAX ERROR,00,00\n"));
    CHECK(gives("@", "31, SYNTAX ERROR,00,00\n"));
    CHECK(gives("@", "00, OK,00,00\n"));

    /* The listing, as DIR's was, of what matches. */
    CHECK(gives("@$:*.TXT", "<000000/FFFFFF>8 \"SIXTYFOUR  \"<FFFFFF/000000> /\n"
                            "README.TXT                                 12 BYTES\n"
                            "SCORES.TXT                                 27 BYTES\n"
                            "2 FILES, 0 DIRECTORIES, 64 MB FREE\n"));
    CHECK(gives("@ $ maze*", "<000000/FFFFFF>8 \"SIXTYFOUR  \"<FFFFFF/000000> /\n"
                             "0 FILES, 0 DIRECTORIES, 64 MB FREE\n"));
    CHECK(gives("@$:NOWHERE/", "62, FILE NOT FOUND,00,00\n"));
    CHECK(heap_empty());

    /* Devices: only 8 is there. */
    CHECK(gives("@#", "08\n"));
    CHECK(gives("@#8", ""));
    CHECK(gives("@#9", "") && gives("@#", "09\n") && gives("@#8", ""));
    CHECK(gives("@#10", "74, DRIVE NOT READY,00,00\n"));
    CHECK(gives("@#X", "30, SYNTAX ERROR,00,00\n"));

    /* Directories, CMD's // for the top. */
    CHECK(gives("@CD:GAMES", ""));
    CHECK(gives("@cd", "/GAMES\n"));
    CHECK(gives("@CD//", ""));
    CHECK(gives("@CD", "/\n"));
    CHECK(gives("@CD//GAMES", ""));
    CHECK(gives("@CD:..", ""));
    CHECK(gives("@CD:README.TXT", "39, PATH NOT FOUND,00,00\n"));
    CHECK(gives("@CD:NOWHERE", "39, PATH NOT FOUND,00,00\n"));
}

/**
 * Tests the wedge's file commands: @S, @R, @C, @MD, @RD and @T, quotes
 * and the drive's 0.
 */
static void test_wedge_files(void) {
    start();
    CHECK(gives("@S:NONE.TXT", "01, FILES SCRATCHED,00,00\n"));
    CHECK(gives("@\"S0:README.TXT\"", "01, FILES SCRATCHED,01,00\n") && !drive_has("README.TXT"));
    CHECK(gives("@SCRATCH:G*.BAS,LOOP.BAS", "01, FILES SCRATCHED,02,00\n"));
    CHECK(!drive_has("GUESS.BAS") && !drive_has("LOOP.BAS") && drive_has("GAMES/MAZE.BAS"));
    CHECK(gives("@S://GAMES/*", "01, FILES SCRATCHED,01,00\n") && !drive_has("GAMES/MAZE.BAS"));
    CHECK(gives("@S:GAMES", "64, FILE TYPE MISMATCH,00,00\n"));
    CHECK(gives("@S", "34, SYNTAX ERROR,00,00\n"));

    /* Rename and copy: the new name first. */
    CHECK(gives("@R:NEW.TXT=SCORES.TXT", "") && drive_has("NEW.TXT") && !drive_has("SCORES.TXT"));
    CHECK(gives("@R:X.TXT=SCORES.TXT", "62, FILE NOT FOUND,00,00\n"));
    CHECK(gives("@R:NEW.TXT", "30, SYNTAX ERROR,00,00\n"));
    CHECK(gives("@C:COPY.TXT=NEW.TXT", ""));
    CHECK(strcmp(drive_file("COPY.TXT"), drive_file("NEW.TXT")) == 0);

    /* Directories made and removed. */
    CHECK(gives("@MD:SAVES", "") && drive_has("SAVES"));
    CHECK(gives("@MD:SAVES", "63, FILE EXISTS,00,00\n"));
    CHECK(gives("@RD:GAMES", "") && !drive_has("GAMES"));
    CHECK(gives("@RD:SAVES", "") && !drive_has("SAVES"));

    /* A text file shown: CR left out, a last line without end ended. */
    CHECK(gives("@T:COPY.TXT", "ANN, 12\n\"BOB, JR\", 7\nCY,3\n"));
    CHECK(gives("@T:NONE.TXT", "62, FILE NOT FOUND,00,00\n"));
    CHECK(heap_empty() && machine_open_handles() == 0);
}

/**
 * Tests / and ^, and STOP during the wedge's listing and @T.
 */
static void test_wedge_load(void) {
    start();
    CHECK(gives("/GUESS.BAS", ""));
    CHECK(gives("RUN", "HI 3\nDONE\n"));
    CHECK(gives("^ \"//GAMES/MAZE.BAS\"", "?ARRAY OUT-OF-BOUNDS ERROR IN /GAMES/MAZE.BAS LINE 3\n"));
    CHECK(gives("^NONE.BAS", "?FILE NOT FOUND ERROR\n"));

    /* STOP ends them as it ends DIR, and the file is closed. */
    machine_add_key(KEY_STOP);
    CHECK(gives("@T:README.TXT", "HELLO\n?BREAK\n"));
    machine_add_key(KEY_STOP);
    CHECK(strstr(typed("@$"), "?BREAK\n") != NULL);
    CHECK(gives("@", "00, OK,00,00\n"));
    CHECK(heap_empty() && machine_open_handles() == 0);
}

/**
 * Runs the session's tests.
 */
void test_session(void) {
    test_load_and_run();
    test_program_errors();
    test_native();
    test_pointers();
    test_kept_memory();
    test_error_names();
    test_procedure_pointer();
    test_declared_again();
    test_block_variables();
    test_wedge_basics();
    test_wedge_files();
    test_wedge_load();
}
