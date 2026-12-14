/*
 * Tests of the controls: input lines, labels, check boxes, radio buttons,
 * list boxes and scroll bars, in a dialog run with its data.
 */
#include "fake.h"
#include <string.h>

/* The dialog's data, in the order its views were inserted. */
typedef struct {
    tv_list_box_rec_t list;
    char              name[32];
    uint16_t          checks;
    uint16_t          radio;
} rec_t;

static const char *const names[]  = { "one", "two",   "three", "four", "five",
                                      "six", "seven", "eight", "nine", "ten" };
static const char *const check_items[] = { "~A~uto", "~B~ackup" };
static const char *const radios[] = { "~2~", "~4~", "~8~" };

static tv_list_box_t *list;

/**
 * Makes the dialog at the desktop's top left: its row 0 is the screen's
 * row 1, where the desktop starts.
 *
 * @return  the dialog
 */
static tv_dialog_t *make_dialog(void) {
    tv_rect_t    r = tv_rect(0, 0, 50, 15);
    tv_dialog_t *d = tv_dialog_new(&r, "Controls");
    tv_group_t  *g = &d->window.group;

    r                   = tv_rect(20, 8, 21, 12);
    tv_scroll_bar_t *sb = tv_scroll_bar_new(&r);
    r                   = tv_rect(3, 8, 20, 12);
    list                = tv_list_box_new(&r, 1, sb);
    tv_insert(g, &list->list.view);
    tv_insert(g, &sb->view);

    r                   = tv_rect(3, 2, 15, 3);
    tv_input_line_t *in = tv_input_line_new(&r, 31);
    tv_insert(g, &in->view);
    r = tv_rect(2, 1, 12, 2);
    tv_insert(g, tv_label_new(&r, "~N~ame", &in->view));

    r = tv_rect(3, 4, 20, 6);
    tv_insert(g, tv_check_boxes_new(&r, check_items, 2));
    r = tv_rect(25, 4, 40, 7);
    tv_insert(g, tv_radio_buttons_new(&r, radios, 3));
    r = tv_rect(30, 10, 40, 12);
    tv_insert(g, tv_button_new(&r, "O~K~", TV_CM_OK, TV_BF_DEFAULT));
    return d;
}

/**
 * The data goes in and shows: the name, the marks, the list.
 */
static void test_show(void) {
    tv_program_t app;
    fake_start(&app);
    rec_t rec = { { names, 10, 0 }, "hello", 1, 2 };
    CHECK(tv_execute_dialog(make_dialog(), &rec) == TV_CM_CANCEL);
    CHECK(fake_text(4, 3, "hello"));
    CHECK(fake_text(3, 5, " [X] Auto") && fake_text(3, 6, " [ ] Backup"));
    CHECK(fake_text(25, 7, " (\x07) 8") && fake_text(25, 5, " ( ) 2"));
    CHECK(fake_text(4, 9, "one") && fake_text(4, 12, "four"));
    CHECK((uint8_t)fake_char(20, 9) == 0x1E && (uint8_t)fake_char(20, 12) == 0x1F);
    CHECK((uint8_t)fake_char(20, 10) == 0xFE);
    tv_program_done(&app);
}

/**
 * Keys: a label's letter focuses its input line, typing replaces the
 * selected text, letters press check boxes and radio buttons, the arrows
 * move in the list, RETURN presses OK.
 */
static void test_keys(void) {
    tv_program_t app;
    fake_start(&app);
    rec_t rec = { { names, 10, 0 }, "hello", 1, 2 };
    fake_key(KEY_ALT('N'));
    fake_keys("abc");
    fake_key(KEY_ALT('B'));
    fake_key(KEY_ALT('4'));
    fake_mouse(5, 9, TV_MB_LEFT);
    fake_mouse(5, 9, 0);
    fake_key(KEY_DOWN);
    fake_key(KEY_DOWN);
    fake_key(KEY_RETURN);
    CHECK(tv_execute_dialog(make_dialog(), &rec) == TV_CM_OK);
    CHECK(strcmp(rec.name, "abc") == 0 && rec.checks == 3 && rec.radio == 1);
    CHECK(rec.list.selection == 2 && rec.list.count == 10);
    tv_program_done(&app);
}

/**
 * Editing an input line: selecting with SHIFT, typing over it, deleting,
 * scrolling with the arrows shown.
 */
static void test_input_line(void) {
    tv_program_t app;
    fake_start(&app);
    rec_t rec = { { names, 10, 0 }, "hello world", 0, 0 };
    fake_key(KEY_ALT('N'));
    fake_key(KEY_HOME);
    fake_key(KEY_SHIFT(KEY_RIGHT));
    fake_key(KEY_SHIFT(KEY_RIGHT));
    fake_key('X');
    fake_key(KEY_END);
    fake_key(KEY_BACKSPACE);
    fake_key(KEY_INSERT);
    fake_key(KEY_HOME);
    fake_key('Y');
    fake_key(KEY_CLEAR);
    tv_execute_dialog(make_dialog(), &rec);
    CHECK(strcmp(rec.name, "hello world") == 0); /* ESC: the data stays */
    CHECK(fake_text(4, 3, "Yllo worl"));

    fake_reset();
    fake_key(KEY_ALT('N'));
    fake_key(KEY_END);
    fake_key(KEY_RETURN);
    strcpy(rec.name, "a long name of many letters");
    tv_execute_dialog(make_dialog(), &rec);
    CHECK((uint8_t)fake_char(3, 3) == 0x11 && fake_text(4, 3, "ny letters"));
    tv_program_done(&app);
}

/**
 * The list's scroll bar: its arrow moves the focus; dragging the
 * indicator to the end goes to the last item.
 */
static void test_scroll_bar(void) {
    tv_program_t app;
    fake_start(&app);
    rec_t rec = { { names, 10, 0 }, "", 0, 0 };
    fake_mouse(20, 12, TV_MB_LEFT);
    fake_mouse(20, 12, 0);
    fake_key(KEY_RETURN);
    tv_execute_dialog(make_dialog(), &rec);
    CHECK(rec.list.selection == 1);

    fake_reset();
    fake_mouse(20, 10, TV_MB_LEFT);
    fake_mouse(20, 11, TV_MB_LEFT);
    fake_mouse(20, 11, 0);
    fake_key(KEY_RETURN);
    tv_execute_dialog(make_dialog(), &rec);
    CHECK(rec.list.selection == 9 && list->list.top_item == 6);
    CHECK(fake_text(4, 12, "ten"));
    tv_program_done(&app);
}

/**
 * Runs the tests of this file.
 */
void test_controls(void) {
    test_show();
    test_keys();
    test_input_line();
    test_scroll_bar();
}
