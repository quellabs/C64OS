/*
 * Tests for completing names with TAB at READY. (src/basic/complete.c), on
 * the test machine's drive (machine.h).
 */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "basic/complete.h"
#include "drive.h"
#include "machine.h"

/**
 * Whether TAB on a line adds what is expected, for how many names.
 *
 * @param line     the line up to the cursor
 * @param add      the text it should add
 * @param matches  how many names should fit
 * @return         true if it does; says what it did if not
 */
static bool adds(const char *line, const char *add, uint32_t matches) {
    completion_t c;
    bool         found = complete_line(&machine_io, line, &c);
    if (!found || strcmp(c.add, add) != 0 || c.matches != matches) {
        printf("  line: %s\n  wanted: [%s] %u\n  got:    [%s] %u%s\n", line, add, matches, c.add,
               c.matches, found ? "" : " (nothing to complete)");
        return false;
    }
    return drive_open_handles() == 0;
}

/**
 * Whether TAB finds nothing being typed in a line.
 *
 * @param line  the line up to the cursor
 * @return      true if it finds nothing
 */
static bool nothing(const char *line) {
    completion_t c;
    return !complete_line(&machine_io, line, &c) && c.matches == 0 && drive_open_handles() == 0;
}

/**
 * Whether the listing for a line is what is expected.
 *
 * @param line    the line up to the cursor
 * @param wanted  what it should print
 * @return        true if it does; says what it printed if not
 */
static bool lists(const char *line, const char *wanted) {
    machine_clear_output();
    complete_list(&machine_io, line);
    if (strcmp(machine_output(), wanted) != 0) {
        printf("  line: %s\n  wanted: [%s]\n  got:    [%s]\n", line, wanted, machine_output());
        return false;
    }
    return drive_open_handles() == 0;
}

/**
 * Tests the wedge's commands: which take names, and of which kind.
 */
static void test_wedge_names(void) {
    machine_reset();
    CHECK(adds("@CD:GA", "MES/", 1));
    CHECK(adds("@cd:ga", "mes/", 1));
    CHECK(adds("@cd:Ga", "mes/", 1));
    CHECK(adds("@cd:gA", "MES/", 1));
    CHECK(adds("  @ \"CD GA", "MES/", 1));
    CHECK(adds("@MD:RE", "", 0));
    CHECK(adds("@$:GU", "ESS.BAS", 1));
    CHECK(adds("@$//GAMES/M", "AZE.BAS", 1));
    CHECK(adds("@S:README.TXT,SC", "ORES.TXT", 1));
    CHECK(adds("@R:NEW.TXT=REA", "DME.TXT", 1));
    CHECK(adds("@T0:LO", "OP.BAS", 1));
    CHECK(nothing("@CDGA"));
    CHECK(nothing("@X:RE"));
    CHECK(nothing("@#9"));
    CHECK(nothing("@"));
}

/**
 * Tests / and ^, strings left open, directories and listings.
 */
static void test_other_names(void) {
    machine_reset();
    CHECK(adds("/GU", "ESS.BAS", 1));
    CHECK(adds("^NAM", "ES", 2));
    CHECK(adds("^NAMES", "", 2));
    CHECK(adds("LOAD \"GAMES/m", "aze.bas", 1));
    CHECK(adds("load \"games/", "maze.bas", 1));
    CHECK(adds("load \"9", "", 0));
    CHECK(adds("LOAD \"/GAMES/MAZE.BAS", "", 1));
    CHECK(adds("PRINT \"A\" + \"REA", "DME.TXT", 1));
    CHECK(adds("LOAD \".HI", "", 0));
    CHECK(adds("LOAD \"GAMES/..", "", 0));
    CHECK(nothing("PRINT \"README\""));
    CHECK(nothing("PRINT 1"));
    CHECK(nothing("LOAD \"NOWHERE/X"));

    /* Names in columns as wide as the longest and two more. */
    CHECK(lists("^NAMES", "NAMES.BAS    NAMESUB.BAS\n"));
    CHECK(lists("LOAD \"GA", "GAMES/\n"));
    CHECK(lists("LOAD \"XYZ", ""));
}

/**
 * Runs the tests of completing names.
 */
void test_complete(void) {
    test_wedge_names();
    test_other_names();
}
