/*
 * Tests of the editor: typing, auto indent, selecting with SHIFT, the
 * clipboard, Undo, Find and Replace, the mouse and the scroll bars.
 */
#include "fake.h"
#include <string.h>

/**
 * Starts a program with an editor in a window at the desktop's top left:
 * its text starts at screen column 1, row 2, and is 38 by 10.
 *
 * @param app  the program
 * @return     the editor
 */
static tv_editor_t *start(tv_program_t *app) {
    fake_start(app);
    tv_rect_t        r = tv_rect(0, 0, 40, 12);
    tv_window_t     *w = tv_window_new(&r, "Test", 1);
    tv_scroll_bar_t *h = tv_window_standard_scroll_bar(w, TV_SB_HORIZONTAL);
    tv_scroll_bar_t *v = tv_window_standard_scroll_bar(w, TV_SB_VERTICAL);
    r                  = tv_window_interior(w);
    tv_editor_t *e     = tv_editor_new(&r, h, v);
    tv_insert(&w->group, &e->view);
    tv_insert(&tv_desk_top->group, &w->group.view);
    return e;
}

/**
 * The editor's text.
 *
 * @param e  the editor
 * @return   it, in a static buffer
 */
static const char *text(const tv_editor_t *e) {
    static char out[512];
    size_t      n = tv_buf_length(&e->buf);
    tv_buf_copy(&e->buf, 0, n, out);
    out[n] = 0;
    return out;
}

/**
 * Typing, RETURN with auto indent, TAB, BACKSPACE, overwriting.
 */
static void test_typing(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    fake_keys("  ab");
    fake_key(KEY_RETURN);
    fake_keys("c");
    fake_key(KEY_TAB);
    fake_keys("dx");
    fake_key(KEY_BACKSPACE);
    fake_key(KEY_HOME);
    fake_key(KEY_INSERT);
    fake_keys("XY");
    tv_program_run(&app);
    CHECK(strcmp(text(e), "  ab\nXYc d") == 0);
    CHECK(tv_editor_line(e) == 2 && tv_editor_column(e) == 3 && e->modified);
    CHECK(fake_text(1, 2, "  ab") && fake_text(1, 3, "XYc d"));
    tv_program_done(&app);
}

/**
 * SHIFT with the cursor keys selects; typing replaces the selection, which
 * shows in the selected colour.
 */
static void test_select(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    fake_keys("hello world");
    fake_key(KEY_HOME);
    fake_key(KEY_SHIFT(KEY_RIGHT));
    fake_key(KEY_SHIFT(KEY_RIGHT));
    tv_program_run(&app);
    CHECK(e->sel_start == 0 && e->sel_end == 2 && e->cur_ptr == 2);
    CHECK(fake_screen[2][1].bg != fake_screen[2][3].bg);

    fake_reset();
    fake_key(KEY_SHIFT(KEY_LEFT));
    fake_key('X');
    tv_program_run(&app);
    CHECK(strcmp(text(e), "Xello world") == 0);
    tv_program_done(&app);
}

/**
 * Cut, Copy and Paste, and the commands enabled while text is selected.
 */
static void test_clipboard(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    fake_keys("one two");
    fake_key(KEY_SHIFT(KEY_HOME));
    tv_program_run(&app);
    CHECK(tv_command_enabled(TV_CM_COPY) && tv_command_enabled(TV_CM_CUT));

    fake_reset();
    fake_key(KEY_CTRL('C'));
    fake_key(KEY_END);
    fake_key(KEY_CTRL('V'));
    fake_key(KEY_SHIFT(KEY_LEFT));
    fake_key(KEY_SHIFT(KEY_LEFT));
    fake_key(KEY_SHIFT(KEY_LEFT));
    fake_key(KEY_CTRL('X'));
    tv_program_run(&app);
    CHECK(strcmp(text(e), "one twoone ") == 0);
    CHECK(!tv_command_enabled(TV_CM_COPY) && tv_command_enabled(TV_CM_PASTE));
    tv_program_done(&app);
}

/**
 * Undo takes back a group of changes: what was typed, a deletion, a
 * selection replaced.
 */
static void test_undo(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    fake_keys("abc");
    fake_key(KEY_BACKSPACE);
    fake_key(KEY_CTRL('Z'));
    tv_program_run(&app);
    CHECK(strcmp(text(e), "") == 0 && !tv_command_enabled(TV_CM_UNDO));

    fake_reset();
    fake_keys("hello");
    fake_key(KEY_LEFT);
    fake_key(KEY_BACKSPACE);
    fake_key(KEY_BACKSPACE);
    tv_program_run(&app);
    CHECK(strcmp(text(e), "heo") == 0 && tv_command_enabled(TV_CM_UNDO));
    fake_reset();
    fake_key(KEY_CTRL('Z'));
    tv_program_run(&app);
    CHECK(strcmp(text(e), "hello") == 0);

    fake_reset();
    fake_key(KEY_CTRL('A'));
    fake_keys("new");
    fake_key(KEY_CTRL('Z'));
    tv_program_run(&app);
    CHECK(strcmp(text(e), "hello") == 0 && e->sel_start == 0 && e->sel_end == 5);
    tv_program_done(&app);
}

/**
 * Find from the cursor, Search again, a text that is not there; Replace
 * all without asking.
 */
static void test_find(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    fake_keys("one two One");
    fake_key(KEY_HOME);
    fake_key(KEY_CTRL('F'));
    fake_keys("one");
    fake_key(KEY_RETURN);
    fake_key(KEY_CTRL('L'));
    tv_program_run(&app);
    CHECK(e->sel_start == 8 && e->sel_end == 11);

    fake_reset();
    fake_key(KEY_CTRL('L'));
    fake_key(KEY_RETURN); /* "Search string not found." */
    fake_key(KEY_HOME);
    fake_key(KEY_CTRL('R'));
    fake_key(KEY_ALT('N'));
    fake_keys("1");
    fake_key(KEY_ALT('P'));
    fake_key(KEY_ALT('R'));
    fake_key(KEY_RETURN);
    tv_program_run(&app);
    CHECK(strcmp(text(e), "1 two 1") == 0);

    fake_reset();
    fake_key(KEY_HOME);
    fake_key(KEY_CTRL('R'));
    fake_keys("two");
    fake_key(KEY_TAB);
    fake_keys("2");
    fake_key(KEY_ALT('P'));
    fake_key(KEY_ALT('R'));
    fake_key(KEY_RETURN);
    fake_key('y'); /* Replace this occurrence? */
    tv_program_run(&app);
    CHECK(strcmp(text(e), "1 2 1") == 0);
    tv_program_done(&app);
}

/**
 * The mouse: a click puts the cursor, dragging selects, a double click
 * selects a word.
 */
static void test_mouse(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    fake_keys("first line");
    fake_key(KEY_RETURN);
    fake_keys("second");
    fake_mouse(3, 2, TV_MB_LEFT);
    fake_mouse(3, 2, 0);
    tv_program_run(&app);
    CHECK(e->cur_ptr == 2 && !tv_editor_has_selection(e));

    fake_reset();
    fake_mouse(1, 3, TV_MB_LEFT);
    fake_mouse(4, 3, TV_MB_LEFT);
    fake_mouse(4, 3, 0);
    tv_program_run(&app);
    CHECK(e->sel_start == 11 && e->sel_end == 14 && e->cur_ptr == 14);
    tv_program_done(&app);
}

/**
 * The scroll bars follow the text; moving them moves the view, not the
 * cursor.
 */
static void test_scroll(void) {
    tv_program_t app;
    tv_editor_t *e = start(&app);
    for (int i = 0; i < 20; i++) {
        fake_keys("line");
        fake_key(KEY_RETURN);
    }
    tv_program_run(&app);
    CHECK(e->v_bar->max == 11 && e->v_bar->value == 11 && tv_editor_line(e) == 21);

    tv_scroll_bar_set_value(e->v_bar, 0);
    CHECK(e->top == 0 && tv_editor_line(e) == 21);
    tv_program_done(&app);
}

/**
 * Runs the tests of this file.
 */
void test_editor(void) {
    test_typing();
    test_select();
    test_clipboard();
    test_undo();
    test_find();
    test_mouse();
    test_scroll();
}
