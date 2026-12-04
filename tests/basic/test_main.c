/*
 * Runs BASIC's host-side tests (tools/test-basic.ps1 builds this with the
 * parts of src/basic that need no operating system) and reports the result.
 */
#include <stdio.h>
#include "test.h"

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
 * @return  0 if all checks passed, 1 otherwise
 */
int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0); /* every line out at once, also before a hang */

    test_lexer();
    test_parser();
    test_semantic();
    test_interpreter();
    test_session();

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
