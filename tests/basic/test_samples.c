/*
 * Runs the sample BASIC programs that go on drive A (the disk/ folder), so
 * that a change to BASIC cannot break them unnoticed. Each runs on the
 * pretend machine with what a user would type, and must end without an
 * error and print what it should.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "machine.h"

/**
 * Reads a sample program from the folder.
 *
 * @param folder  the folder
 * @param name    the file's name
 * @return        its text, NUL-terminated, to free; NULL if unreadable
 */
static char *read_sample(const char *folder, const char *name) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("  cannot open %s\n", path);
        return NULL;
    }

    /* The whole file, with a NUL after it. */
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
 * Runs a sample with the machine as the caller set it up, and checks that
 * it ran and printed the text expected somewhere in its output.
 *
 * @param folder  the folder
 * @param name    the file's name
 * @param wanted  text its output must contain
 * @return        true if it did
 */
static bool sample_prints(const char *folder, const char *name, const char *wanted) {
    char *text = read_sample(folder, name);
    if (!text) {
        return false;
    }

    bool ok = interpreter_runs(name, text);
    if (ok && !strstr(machine_output(), wanted)) {
        printf("  %s: wanted [%s] in [%s]\n", name, wanted, machine_output());
        ok = false;
    }
    free(text);
    return ok;
}

/**
 * Plays KEEPER.BAS, the text adventure, from start to finish: a wrong way
 * and a dark cave first, then the whole solution. A QUIT at the end stops
 * it if the solution no longer wins.
 *
 * @param folder  the folder holding the samples
 */
static void test_keeper(const char *folder) {
    static const char *const moves[] = {
        "W",           "W",           "E",           "E",          "N",
        "N",           "LOOK UNDER THE POT", "TAKE KEY", "UNLOCK DOOR WITH KEY", "N",
        "TAKE LANTERN", "MOVE RUG",   "E",           "OPEN DRAWER", "TAKE MATCHES",
        "READ LOGBOOK", "W",          "LIGHT LANTERN", "D",         "GET OIL",
        "U",           "S",           "S",           "E",          "U",
        "EXAMINE DESK", "U",          "D",           "W",          "S",
        "W",           "W",           "TALK TO KEEPER", "TAKE HANDLE", "E",
        "E",           "N",           "E",           "U",          "UNLOCK HATCH",
        "U",           "POUR OIL INTO LAMP", "LIGHT LAMP", "WIND CLOCKWORK", "QUIT",
    };

    interpreter_reset();
    for (size_t i = 0; i < sizeof moves / sizeof moves[0]; i++) {
        machine_add_line(moves[i]);
    }
    CHECK(sample_prints(folder, "GAMES/KEEPER.BAS", "YOU HAVE KEPT THE LIGHT, IN 44 TURNS"));

    /* On the way: the cave is dark without the lantern, the hatch locked
     * without the keeper's key. */
    CHECK(strstr(machine_output(), "PITCH DARK") != NULL);
    CHECK(strstr(machine_output(), "PADLOCKED SHUT") != NULL);
    CHECK(strstr(machine_output(), "AN IRON CRANK HANDLE AND THE KEEPER.") != NULL);
    CHECK(strstr(machine_output(), "ROW AWAY") == NULL);
}

/**
 * Tests the samples: GUESS given up at once and after a guess, PRIMES to
 * its count, the two graphics ones ended with a key, and KEEPER played
 * through.
 *
 * @param folder  the folder holding them
 */
void test_samples(const char *folder) {
    test_keeper(folder);

    interpreter_reset();
    machine_add_line("0");
    CHECK(sample_prints(folder, "GUESS.BAS", "IT WAS"));

    interpreter_reset();
    machine_add_line("50");
    machine_add_line("0");
    CHECK(sample_prints(folder, "GUESS.BAS", "YOUR GUESS? 50\n"));

    interpreter_reset();
    CHECK(sample_prints(folder, "PRIMES.BAS", " 997"));
    CHECK(strstr(machine_output(), " 168 PRIMES UP TO 1000\n") != NULL);

    interpreter_reset();
    machine_add_key(' ');
    CHECK(sample_prints(folder, "COLORS.BAS", "PRESS A KEY"));
    CHECK(machine_pixel(32 + 15 * 16, 20 + 15 * 10) == 255);

    interpreter_reset();
    machine_add_key(' ');
    CHECK(sample_prints(folder, "LINES.BAS", "<GFX 640x480x32>"));
    CHECK(machine_pixel(0, 0) == 0xFFFFFFFF);
}
