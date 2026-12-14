/*
 * Tests of windows, dialogs, static texts, buttons and message boxes.
 * The desktop starts on the screen's second row, so a view at desktop row
 * y is on screen row y + 1.
 */
#include "fake.h"

/**
 * Makes a window on the desktop.
 *
 * @param x       its left column in the desktop
 * @param y       its top row
 * @param w       its width
 * @param h       its height
 * @param title   its title
 * @param number  its number
 * @return        the window
 */
static tv_window_t *window_at(int x, int y, int w, int h, const char *title, int number) {
    tv_rect_t    r   = tv_rect(x, y, x + w, y + h);
    tv_window_t *win = tv_window_new(&r, title, number);
    tv_insert(&tv_desk_top->group, &win->group.view);
    return win;
}

/**
 * A window's frame: double lines, title, icons and number while it is
 * selected, single lines once another window is; the window commands are
 * enabled while a window is selected.
 */
static void test_frame(void) {
    tv_program_t app;
    fake_start(&app);
    tv_window_t *w1 = window_at(5, 2, 30, 10, "Doc", 1);
    tv_program_redraw();
    CHECK((uint8_t)fake_char(5, 3) == 0xC9 && (uint8_t)fake_char(34, 12) == 0xD9);
    CHECK(fake_text(17, 3, " Doc "));
    CHECK(fake_char(7, 3) == '[' && (uint8_t)fake_char(8, 3) == 0xFE && fake_char(9, 3) == ']');
    CHECK((uint8_t)fake_char(31, 3) == 0x18 && fake_char(28, 3) == '1');
    CHECK((uint8_t)fake_char(33, 12) == 0xC4); /* the sizing corner */
    CHECK(fake_char(6, 4) == ' ' && fake_screen[4][6].bg == 0x0000AA);
    CHECK(fake_screen[4][35].bg == tv_shadow_color().bg); /* its shadow */
    CHECK(tv_command_enabled(TV_CM_CLOSE) && tv_command_enabled(TV_CM_ZOOM));

    tv_window_t *w2 = window_at(40, 4, 20, 8, "Two", 2);
    tv_program_redraw();
    CHECK(tv_desk_top->group.current == &w2->group.view);
    CHECK((uint8_t)fake_char(5, 3) == 0xDA && fake_char(7, 3) != '[');
    CHECK(fake_text(17, 3, " Doc "));

    /* ALT+1 selects the first window again. */
    fake_key(KEY_ALT('1'));
    tv_program_run(&app);
    CHECK(tv_desk_top->group.current == &w1->group.view);
    CHECK(tv_first(&tv_desk_top->group) == &w1->group.view);
    tv_program_done(&app);
    CHECK(!tv_command_enabled(TV_CM_CLOSE));
}

/**
 * The mouse on a frame: the close box closes, dragging the top line moves.
 */
static void test_frame_mouse(void) {
    tv_program_t app;
    fake_start(&app);
    tv_window_t *w1 = window_at(5, 2, 30, 10, "Doc", 1);
    window_at(10, 4, 20, 8, "Two", 2);

    fake_mouse(13, 5, TV_MB_LEFT); /* the second window's close box */
    fake_mouse(13, 5, 0);
    fake_mouse(15, 3, TV_MB_LEFT); /* the first window's top line */
    fake_mouse(17, 6, TV_MB_LEFT);
    fake_mouse(17, 6, 0);
    tv_program_run(&app);
    CHECK(tv_desk_top->group.current == &w1->group.view);
    CHECK(tv_next_view(&w1->group.view) == tv_desk_top->background);
    CHECK(w1->group.view.origin.x == 7 && w1->group.view.origin.y == 5);
    CHECK(w1->group.view.size.x == 30);
    tv_program_done(&app);
}

/**
 * Zooming fills the desktop, and zooming again goes back.
 */
static void test_zoom(void) {
    tv_program_t app;
    fake_start(&app);
    tv_window_t *w = window_at(5, 2, 30, 10, "Doc", 1);
    tv_message(&w->group.view, TV_EV_COMMAND, TV_CM_ZOOM, NULL);
    CHECK(w->group.view.size.x == 80 && w->group.view.size.y == 23 && w->group.view.origin.x == 0);
    CHECK(w->frame->size.x == 80); /* the frame follows */
    tv_program_redraw();
    CHECK((uint8_t)fake_char(76, 1) == 0x12); /* the unzoom icon */
    tv_message(&w->group.view, TV_EV_COMMAND, TV_CM_ZOOM, NULL);
    CHECK(w->group.view.size.x == 30 && w->group.view.origin.x == 5 && w->group.view.origin.y == 2);
    tv_program_done(&app);
}

/**
 * Message boxes: the title and buttons; a shortcut letter, ESC, RETURN on
 * the default button, and TAB to the next button.
 */
static void test_message_box(void) {
    tv_program_t app;
    fake_start(&app);
    fake_key('y');
    CHECK(tv_message_box("Save changes?", TV_MF_CONFIRMATION | TV_MF_YES_NO_CANCEL) == TV_CM_YES);
    CHECK(fake_text(36, 8, "Confirm") && fake_text(23, 10, "Save changes?"));
    CHECK(fake_text(26, 14, "Yes") && fake_text(39, 14, "No") && fake_text(49, 14, "Cancel"));
    CHECK((uint8_t)fake_char(32, 14) == 0xDC && (uint8_t)fake_char(30, 15) == 0xDF);
    CHECK(fake_screen[14][26].fg == tv_color_from_attr(0x2E).fg); /* Y: the shortcut */

    fake_reset();
    fake_key(KEY_CLEAR);
    CHECK(tv_message_box("Gone?", TV_MF_WARNING | TV_MF_YES_NO_CANCEL) == TV_CM_CANCEL);
    fake_reset();
    fake_key(KEY_RETURN);
    CHECK(tv_message_box("Default?", TV_MF_CONFIRMATION | TV_MF_YES_NO_CANCEL) == TV_CM_YES);
    fake_reset();
    fake_key(KEY_TAB);
    fake_key(KEY_RETURN);
    CHECK(tv_message_box("Next?", TV_MF_CONFIRMATION | TV_MF_YES_NO_CANCEL) == TV_CM_NO);
    fake_reset();
    fake_key(KEY_ALT('K'));
    CHECK(tv_message_box("Done.", TV_MF_INFORMATION | TV_MF_OK_BUTTON) == TV_CM_OK);
    CHECK(tv_the_top_view == NULL && tv_first(&tv_desk_top->group) == tv_desk_top->background);
    tv_program_done(&app);
}

/**
 * A click on a button presses it; one on its shadow does not.
 */
static void test_button_click(void) {
    tv_program_t app;
    fake_start(&app);
    tv_rect_t    r = tv_rect(0, 0, 30, 8);
    tv_dialog_t *d = tv_dialog_new(&r, "Click");
    d->window.group.view.options |= TV_OF_CENTERED;
    tv_rect_t b = tv_rect(2, 2, 12, 4);
    tv_insert(&d->window.group, tv_button_new(&b, "~G~o", TV_CM_OK, TV_BF_DEFAULT));

    fake_mouse(27, 11, TV_MB_LEFT); /* the shadow row: nothing */
    fake_mouse(27, 11, 0);
    fake_mouse(29, 10, TV_MB_LEFT);
    fake_mouse(29, 10, 0);
    CHECK(tv_execute_dialog(d, NULL) == TV_CM_OK);
    tv_program_done(&app);
}

/**
 * Static text wraps at spaces, breaks at line ends and centres after \x03.
 */
static void test_static_text(void) {
    tv_program_t app;
    fake_start(&app);
    tv_rect_t r = tv_rect(0, 0, 8, 5);
    tv_insert(&tv_desk_top->group, tv_static_text_new(&r, "hello world foo\n\x03" "ab"));
    tv_program_redraw();
    CHECK(fake_text(0, 1, "hello   ") && fake_text(0, 2, "world   ") && fake_text(0, 3, "foo     "));
    CHECK(fake_text(0, 4, "   ab   "));
    tv_program_done(&app);
}

/**
 * The Workbench style: a plain blue desktop, a white title bar with
 * Turbo Vision's close and zoom boxes on the selected window, half-block edges, the
 * sizing gadget, no shadow; a passive window gets thick blue-and-white
 * edges.
 */
static void test_workbench_frame(void) {
    tv_program_t app;
    tv_set_style(&tv_style_workbench);
    fake_start(&app);
    window_at(5, 2, 30, 10, "Doc", 1);
    tv_program_redraw();
    CHECK(fake_char(0, 1) == ' ' && fake_screen[1][0].bg == 0x0055AA);
    CHECK(fake_char(5, 3) == ' ' && fake_screen[3][5].bg == 0xFFFFFF);
    CHECK(fake_text(17, 3, " Doc ") && fake_screen[3][18].fg == 0x0055AA);
    CHECK(fake_char(7, 3) == '[' && (uint8_t)fake_char(8, 3) == 0xFE && fake_char(9, 3) == ']');
    CHECK(fake_screen[3][8].fg == 0 && fake_screen[3][8].bg == 0xFFFFFF);
    CHECK(fake_char(30, 3) == '[' && (uint8_t)fake_char(31, 3) == 0x18);
    CHECK((uint8_t)fake_char(5, 4) == 0xDE && (uint8_t)fake_char(34, 4) == 0xDD);
    CHECK(fake_char(6, 4) == ' ' && fake_screen[4][6].bg == 0x0055AA);
    CHECK((uint8_t)fake_char(5, 12) == 0xDC && (uint8_t)fake_char(34, 12) == 0xFE);
    CHECK(fake_screen[4][35].bg == 0x0055AA && fake_screen[13][6].bg == 0x0055AA);

    /* A second window: the first one's edges turn passive. */
    window_at(40, 4, 20, 8, "Two", 2);
    tv_program_redraw();
    CHECK((uint8_t)fake_char(5, 3) == 0xDC && fake_screen[3][5].fg == 0xFFFFFF);
    CHECK(fake_text(17, 3, " Doc ") && fake_screen[3][18].bg == 0x0055AA);
    CHECK((uint8_t)fake_char(5, 4) == 0xDD && (uint8_t)fake_char(34, 4) == 0xDE);
    CHECK((uint8_t)fake_char(5, 12) == 0xDF && (uint8_t)fake_char(34, 12) == 0xDF);
    tv_program_done(&app);
    tv_set_style(&tv_style_classic);
}

/**
 * A button in the Workbench style: white, half a cell in at either end,
 * the focused one with triangles inside; pressed, it turns orange.
 */
static void test_workbench_button(void) {
    tv_program_t app;
    tv_set_style(&tv_style_workbench);
    fake_start(&app);
    tv_rect_t    r  = tv_rect(0, 0, 30, 8);
    tv_dialog_t *d  = tv_dialog_new(&r, "Click");
    tv_rect_t    b  = tv_rect(2, 2, 12, 4);
    tv_view_t   *bt = tv_button_new(&b, "~G~o", TV_CM_OK, TV_BF_DEFAULT);
    tv_insert(&d->window.group, bt);
    tv_insert(&tv_desk_top->group, &d->window.group.view);
    tv_program_redraw();
    CHECK((uint8_t)fake_char(2, 3) == 0xDE && fake_screen[3][2].fg == 0xFFFFFF);
    CHECK(fake_screen[3][2].bg == 0x0055AA && (uint8_t)fake_char(11, 3) == 0xDD);
    CHECK(fake_text(6, 3, "Go") && fake_screen[3][7].fg == 0x0055AA);
    CHECK(fake_screen[3][7].bg == 0xFFFFFF && fake_screen[3][6].fg == 0);
    CHECK((uint8_t)fake_char(3, 3) == 0x10 && (uint8_t)fake_char(10, 3) == 0x11);
    CHECK(fake_char(5, 4) == ' ' && fake_screen[4][5].bg == 0x0055AA); /* no shadow */

    ((tv_button_t *)bt)->down = true;
    tv_draw_view(bt);
    tv_program_redraw();
    CHECK(fake_screen[3][7].bg == 0xFF8800 && fake_screen[3][2].fg == 0xFF8800);
    tv_program_done(&app);
    tv_set_style(&tv_style_classic);
}

/**
 * Runs the tests of this file.
 */
void test_window(void) {
    test_frame();
    test_frame_mouse();
    test_zoom();
    test_message_box();
    test_button_click();
    test_static_text();
    test_workbench_frame();
    test_workbench_button();
}
