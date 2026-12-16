/*
 * Runs one BASIC program on the test machine (tests/basic/machine.h), for
 * trying things out on the PC: tools/run-basic.ps1 builds it with the parts
 * of src/basic that need no operating system. It prints what the program
 * printed, its error if it had one, and what text memory holds.
 *
 *     run-basic.exe DISK PROGRAM.BAS [KEY ...]
 *
 * DISK is the folder the disk is made from (its BASIC folder's headers go
 * on the drive). Each KEY is typed in turn when the program reads a key: a
 * number, decimal or 0x hex, for a character or a KEY_* code
 * (shared/keys.h); "snap" for a snapshot of text memory, printed at the
 * end; "mouse:X,Y,B" to put the mouse at a cell with buttons B down.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "drive.h"
#include "machine.h"

/**
 * Records one check: the runner has none of its own, but the tests it is
 * linked with need the function.
 *
 * @param ok    whether it passed
 * @param what  the condition, as written
 * @param file  the source file it is in
 * @param line  the line it is on
 */
void test_check(bool ok, const char *what, const char *file, int line) {
    if (!ok) {
        printf("FAILED %s:%d: %s\n", file, line, what);
    }
}

/**
 * Reads a whole host file.
 *
 * @param path  its path
 * @return      its text, NUL-terminated, to free; NULL if unreadable
 */
static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long  size = ftell(f);
    char *text = malloc((size_t)size + 1);
    fseek(f, 0, SEEK_SET);
    size_t got = fread(text, 1, (size_t)size, f);
    text[got]  = 0;
    fclose(f);
    return text;
}

/**
 * Turns an argument into a key, or a pseudo-key (machine.h).
 *
 * @param arg  the argument
 * @return     the key
 */
static int key_of(const char *arg) {
    int x, y, buttons;
    if (strcmp(arg, "snap") == 0) {
        return MACHINE_KEY_SNAPSHOT;
    }
    if (sscanf(arg, "mouse:%d,%d,%d", &x, &y, &buttons) == 3) {
        return MACHINE_KEY_MOUSE(x, y, buttons);
    }
    return (int)strtol(arg, NULL, 0);
}

/**
 * Runs the program named on the command line.
 *
 * @param argc  the number of arguments
 * @param argv  the disk folder, the program, the keys
 * @return      0 if it ran without an error, 1 otherwise
 */
int main(int argc, char **argv) {
    if (argc < 3) {
        printf("usage: run-basic DISK PROGRAM.BAS [KEY ...]\n");
        return 2;
    }
    char *src = read_file(argv[2]);
    if (!src) {
        printf("cannot read %s\n", argv[2]);
        return 2;
    }

    /* The machine as the tests set it up, with the keys to type. */
    drive_add_headers(argv[1]);
    interpreter_reset();
    machine_set_mouse(0, 0, 0);
    for (int i = 3; i < argc; i++) {
        machine_add_key(key_of(argv[i]));
    }

    bool ok = interpreter_runs(argv[2], src);
    printf("--- output ---\n%s\n--- snapshots ---\n%s--- text memory ---\n%s", machine_output(),
           machine_snapshots(), machine_text());
    free(src);
    return ok ? 0 : 1;
}
