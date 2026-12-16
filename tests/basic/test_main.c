/*
 * Runs BASIC's host-side tests (tools/test-basic.ps1 builds this with the
 * parts of src/basic that need no operating system) and reports the result.
 */
#include <stdio.h>
#include "test.h"
#include "drive.h"

static int checks, failures;

/**
 * Records one check, printing it if it failed.
 *
 * @param ok    whether it passed
 * @param what  the condition, as written
 * @param file  the source file it is in
 * @param line  the line it is on
 */
void test_check(bool ok, const char *what, const char *file, int line) {
    checks++;
    if (!ok) {
        failures++;
        printf("FAILED %s:%d: %s\n", file, line, what);
    }
}

/**
 * Runs every test.
 *
 * @param argc  the number of arguments
 * @param argv  the arguments: the folder with the disk's sample programs
 * @return      0 if all checks passed, 1 otherwise
 */
int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0); /* every line out at once, also before a hang */

    /* FreeBASIC's headers, from the disk's BASIC folder, are on the drive. */
    if (argc > 1) {
        drive_add_headers(argv[1]);
    }

    test_lexer();
    test_parser();
    test_semantic();
    test_interpreter();
    test_session();
    test_complete();

    /* The samples, and Turbo Vision's demo, are only run when the runner
     * says where they are. */
    if (argc > 1) {
        test_samples(argv[1]);
        test_tvision(argv[1]);
    }

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
