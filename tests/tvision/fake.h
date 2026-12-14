/*
 * The tests' platform for Turbo Vision (fake.c): an 80 by 25 screen kept
 * in memory, keys and mouse events from a script, and ticks that move on
 * only when the program waits. When the script is used up and the program
 * waits, a modal view gets TV_CM_CANCEL and the program TV_CM_QUIT, so a
 * test can never hang.
 */
#ifndef TVISION_TESTS_FAKE_H
#define TVISION_TESTS_FAKE_H

#include <stdio.h>
#include "tvision/tvision.h"

#define FAKE_COLS 80
#define FAKE_ROWS 25

extern int      checks, failures;
extern tv_cell_t fake_screen[FAKE_ROWS][FAKE_COLS];
extern tv_point_t fake_cursor;
extern bool     fake_cursor_on;
extern bool     fake_ended;

void check(bool ok, const char *file, int line);
#define CHECK(ok) check(ok, __FILE__, __LINE__)

const tv_platform_t *fake_platform(void);
void fake_reset(void);
void fake_key(int key);
void fake_mouse(int x, int y, uint8_t buttons);
void fake_keys(const char *s);
bool fake_start(tv_program_t *app);
char fake_char(int x, int y);
bool fake_text(int x, int y, const char *s);

void test_core(void);
void test_program(void);
void test_window(void);
void test_menu(void);
void test_controls(void);
void test_filedlg(void);
void test_editor(void);

#endif
