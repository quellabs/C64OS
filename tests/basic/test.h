/*
 * A very small test framework for BASIC's host-side tests: CHECK records a
 * failure with its file and line and carries on, and every test file adds
 * its tests to the list in test_main.c.
 */
#ifndef SIXTYFOUR_TEST_H
#define SIXTYFOUR_TEST_H

#include <stdbool.h>

#define CHECK(cond) test_check((cond), #cond, __FILE__, __LINE__)

void test_check(bool ok, const char *what, const char *file, int line);

void test_lexer(void);
void test_parser(void);
void test_semantic(void);
void test_interpreter(void);
void test_session(void);
void test_complete(void);
void test_samples(const char *folder);
void test_tvision(const char *folder);

/* test_interpreter.c's runner, for test_samples.c. */
void interpreter_reset(void);
bool interpreter_runs(const char *name, const char *src);

#endif
