/*
 * Tests of the menu bar, menu boxes and the status line, with the keys
 * and the mouse.
 */
#include "fake.h"

#define CM_OPEN 100
#define CM_COPY 101

/* A view on the desktop that remembers the commands it got. */
typedef struct {
    tv_view_t view;
    uint16_t  last;
    int       count;
} recorder_t;

/**
 * Notes a command.
 *
 * @param v  the recorder
 * @param e  the event
 */
static void recorder_handle_event(tv_view_t *v, tv_event_t *e) {
    recorder_t *r = (recorder_t *)v;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_COMMAND && e->message.command != TV_CM_QUIT) {
        r->last = e->message.command;
        r->count++;
        tv_clear_event(v, e);
    }
}

static const tv_vtable_t recorder_vtable = {
    .base         = &tv_view_vtable,
    .name         = "Recorder",
    .handle_event = recorder_handle_event,
};

/* A hint a test puts in place of the usual ones, or NULL. */
static const char *hint_text;

/**
 * The status line's hint.
 *
 * @param s    the status line
 * @param ctx  the help context
 * @return     the hint
 */
static const char *hint(tv_status_line_t *s, uint16_t ctx) {
    (void)s;
    if (hint_text) {
        return hint_text;
    }
    return ctx == 10 ? "ten" : "hello";
}

/**
 * Whether a text is shown somewhere on a row.
 *
 * @param y  the row
 * @param s  the text
 * @return   true if it is
 */
static bool row_has(int y, const char *s) {
    for (int x = 0; x < FAKE_COLS; x++) {
        if (fake_text(x, y, s)) {
            return true;
        }
    }
    return false;
}

/**
 * Starts a program with a File and an Edit menu, a status line, and a
 * recorder on the desktop.
 *
 * @param app  the program
 * @return     the recorder
 */
static recorder_t *start(tv_program_t *app) {
    fake_start(app);
    tv_enable_command(CM_OPEN);
    tv_menu_t *menu = tv_menu_new(
        tv_sub_menu("~F~ile",
                    tv_menu_item("~O~pen", CM_OPEN, KEY_F(3), "F3",
                                 tv_menu_line(tv_menu_item("E~x~it", TV_CM_QUIT, KEY_ALT('X'),
                                                           "Alt+X", NULL))),
                    tv_sub_menu("~E~dit", tv_menu_item("~C~opy", CM_COPY, 0, NULL, NULL), NULL)));
    tv_program_init_menu_bar(app, menu);
    tv_status_def_t *defs = tv_status_def(
        0, 9,
        tv_status_item("~F1~ Help", KEY_F1, TV_CM_HELP,
                       tv_status_item("~Alt+X~ Exit", KEY_ALT('X'), TV_CM_QUIT,
                                      tv_status_item(NULL, KEY_F(10), TV_CM_MENU, NULL))),
        tv_status_def(10, 20, tv_status_item("~F9~ Ten", KEY_F(9), CM_COPY, NULL), NULL));
    tv_program_init_status_line(app, defs);
    ((tv_status_line_t *)tv_status_line)->hint = hint;

    tv_rect_t   r   = tv_rect(30, 5, 40, 10);
    recorder_t *rec = tv_alloc_zero(sizeof *rec);
    tv_view_init(&rec->view, &r);
    rec->view.vt = &recorder_vtable;
    rec->view.options |= TV_OF_SELECTABLE;
    tv_insert(&tv_desk_top->group, &rec->view);
    return rec;
}

/**
 * The bar and the status line on the screen.
 */
static void test_draw(void) {
    tv_program_t app;
    start(&app);
    tv_program_redraw();
    CHECK(fake_text(2, 0, "File") && fake_text(8, 0, "Edit"));
    CHECK(fake_screen[0][2].fg == 0xAA0000 && fake_screen[0][3].fg == 0x000000);
    CHECK(fake_text(1, 24, "F1 Help") && fake_text(10, 24, "Alt+X Exit"));
    CHECK((uint8_t)fake_char(21, 24) == 0xB3 && fake_text(23, 24, "hello"));
    tv_program_done(&app);
}

/**
 * A menu box: its frame, items, keys, line and shadow.
 */
static void test_box(void) {
    tv_program_t app;
    start(&app);
    tv_menu_item_t *file = ((tv_menu_view_t *)tv_menu_bar)->menu->items;
    tv_rect_t       r    = tv_rect(0, 1, 80, 24);
    tv_menu_view_t *box  = tv_menu_box_new(&r, file->sub_menu, (tv_menu_view_t *)tv_menu_bar);
    CHECK(box->view.size.x == 17 && box->view.size.y == 5);
    tv_insert(&app.group, &box->view);
    tv_program_redraw();
    CHECK((uint8_t)fake_char(1, 1) == 0xDA && (uint8_t)fake_char(15, 1) == 0xBF);
    CHECK(fake_text(3, 2, "Open") && fake_text(12, 2, "F3"));
    CHECK((uint8_t)fake_char(1, 3) == 0xC3 && fake_text(3, 4, "Exit") && fake_text(9, 4, "Alt+X"));
    CHECK((uint8_t)fake_char(1, 5) == 0xC0);
    CHECK(fake_screen[6][3].bg == tv_shadow_color().bg);
    tv_destroy(&box->view);
    tv_program_done(&app);
}

/**
 * Keys: an item's hot key, ALT with a letter and RETURN, the arrows over
 * a line, F10 and a letter, and the status line's keys.
 */
static void test_keys(void) {
    tv_program_t app;
    recorder_t  *rec = start(&app);
    fake_key(KEY_F(3));
    fake_key(KEY_ALT('F'));
    fake_key(KEY_RETURN);
    fake_key(KEY_F1);
    fake_key(KEY_F(10));
    fake_key(KEY_RIGHT);
    fake_key(KEY_DOWN);
    fake_key('c');
    tv_program_run(&app);
    CHECK(rec->count == 4 && rec->last == CM_COPY);

    fake_reset();
    fake_key(KEY_ALT('F'));
    fake_key(KEY_DOWN);
    fake_key(KEY_RETURN); /* Exit: the line between is skipped */
    fake_key(KEY_F(3));     /* not reached */
    tv_program_run(&app);
    CHECK(rec->count == 4);
    tv_program_done(&app);
}

/**
 * The mouse: the bar opens its menu, an item is chosen; the status line's
 * items are clicked.
 */
static void test_mouse(void) {
    tv_program_t app;
    recorder_t  *rec = start(&app);
    fake_mouse(3, 24, TV_MB_LEFT); /* F1 Help */
    fake_mouse(3, 24, 0);
    fake_mouse(3, 0, TV_MB_LEFT); /* File */
    fake_mouse(3, 0, 0);
    fake_mouse(5, 2, TV_MB_LEFT); /* Open */
    fake_mouse(5, 2, 0);
    tv_program_run(&app);
    CHECK(rec->count == 2 && rec->last == CM_OPEN);

    fake_reset();
    fake_mouse(3, 0, TV_MB_LEFT);
    fake_mouse(5, 4, TV_MB_LEFT); /* dragged down to Exit */
    fake_mouse(5, 4, 0);
    fake_key(KEY_F(3)); /* not reached */
    tv_program_run(&app);
    CHECK(rec->count == 2);
    tv_program_done(&app);
}

/**
 * The status line shows the items of the focused view's help context;
 * disabled commands are greyed and their keys do nothing.
 */
static void test_context(void) {
    tv_program_t app;
    recorder_t  *rec = start(&app);
    rec->view.help_ctx = 10;
    tv_status_line_update((tv_status_line_t *)tv_status_line);
    fake_key(KEY_F(9));
    tv_program_run(&app);
    CHECK(rec->last == CM_COPY);
    CHECK(fake_text(1, 24, "F9 Ten") && fake_text(10, 24, "ten"));

    fake_reset();
    rec->view.help_ctx = 0;
    tv_disable_command(CM_OPEN);
    fake_key(KEY_F(3));
    tv_program_run(&app);
    CHECK(rec->last == CM_COPY);
    tv_menu_item_t *open = ((tv_menu_view_t *)tv_menu_bar)->menu->items->sub_menu->items;
    CHECK(open->disabled);
    tv_enable_command(CM_OPEN);
    tv_program_done(&app);
}

/**
 * The Workbench style: a white bar with blue items and black shortcut
 * letters, the chosen item orange on black; a menu box's frame on its
 * edge, with no shadow.
 */
static void test_workbench(void) {
    tv_program_t app;
    tv_set_style(&tv_style_workbench);
    start(&app);
    tv_program_redraw();
    CHECK(fake_text(2, 0, "File") && fake_screen[0][2].fg == 0 && fake_screen[0][3].fg == 0x0055AA);
    CHECK(fake_screen[0][0].bg == 0xFFFFFF && fake_text(1, 24, "F1 Help"));

    tv_menu_item_t *file = ((tv_menu_view_t *)tv_menu_bar)->menu->items;
    tv_rect_t       r    = tv_rect(0, 1, 80, 24);
    tv_menu_view_t *box  = tv_menu_box_new(&r, file->sub_menu, (tv_menu_view_t *)tv_menu_bar);
    box->current         = file->sub_menu->items;
    tv_insert(&app.group, &box->view);
    tv_program_redraw();
    CHECK((uint8_t)fake_char(0, 1) == 0xDA && (uint8_t)fake_char(16, 1) == 0xBF);
    CHECK((uint8_t)fake_char(0, 3) == 0xC3 && (uint8_t)fake_char(1, 3) == 0xC4);
    CHECK(fake_text(3, 2, "Open") && fake_screen[2][4].fg == 0xFF8800 && fake_screen[2][4].bg == 0);
    CHECK((uint8_t)fake_char(0, 5) == 0xC0);
    CHECK(fake_screen[2][17].bg == 0x0055AA && fake_screen[6][1].bg == 0x0055AA);
    tv_destroy(&box->view);
    tv_program_done(&app);
    tv_set_style(&tv_style_classic);
}

/**
 * A hint that changes in the same help context (as where the cursor is)
 * is drawn again when the program is idle, and only then.
 */
static void test_hint(void) {
    tv_program_t app;
    start(&app);
    tv_program_redraw();
    CHECK(row_has(24, "hello"));

    hint_text = "moved";
    tv_program_redraw();
    CHECK(row_has(24, "hello"));
    tv_status_line_update((tv_status_line_t *)tv_status_line);
    tv_program_redraw();
    CHECK(row_has(24, "moved") && !row_has(24, "hello"));
    hint_text = NULL;
    tv_program_done(&app);
}

/**
 * Runs the tests of this file.
 */
void test_menu(void) {
    test_draw();
    test_box();
    test_keys();
    test_mouse();
    test_context();
    test_workbench();
    test_hint();
}
