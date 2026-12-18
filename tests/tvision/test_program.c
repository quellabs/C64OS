/*
 * Tests of views at work in a program: the desktop on the screen, groups
 * and their order, selection and focus, events, clipping, shadows, the
 * cursor, modal views, and drawing again only what changed.
 */
#include <string.h>
#include "fake.h"

/* A view that fills itself with a letter and remembers what it got and
 * how often it was drawn. */
typedef struct {
    tv_view_t view;
    int       draws;
    char      fill;
    char      keys[32];
    int       clicks;
    int       broadcasts;
} probe_t;

/**
 * Draws the probe: its letter in colour 1 (it has no palette of its own,
 * nor have its owners, so that is the theme's first: the desktop's).
 *
 * @param v  the probe
 */
static void probe_draw(tv_view_t *v) {
    ((probe_t *)v)->draws++;
    tv_draw_buffer_t b;
    tv_move_char(&b, 0, ((probe_t *)v)->fill, tv_get_color(v, 1), v->size.x);
    tv_write_line(v, 0, 0, v->size.x, v->size.y, &b);
}

/**
 * Notes keys, clicks and broadcasts; 'q' ends the modal view it is in.
 *
 * @param v  the probe
 * @param e  the event
 */
static void probe_handle_event(tv_view_t *v, tv_event_t *e) {
    probe_t *p = (probe_t *)v;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_KEYDOWN && e->key.char_code == 'q') {
        tv_end_modal(v, TV_CM_OK);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_KEYDOWN && e->key.char_code) {
        size_t n         = strlen(p->keys);
        p->keys[n]       = (char)e->key.char_code;
        p->keys[n + 1]   = 0;
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_MOUSE_DOWN) {
        p->clicks++;
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_BROADCAST && e->message.command == TV_CM_COMMAND_SET_CHANGED) {
        p->broadcasts++;
    }
}

static const tv_vtable_t probe_vtable = {
    .base         = &tv_view_vtable,
    .name         = "Probe",
    .draw         = probe_draw,
    .handle_event = probe_handle_event,
};

/**
 * Makes a selectable probe.
 *
 * @param x     its left column in its owner
 * @param y     its top row
 * @param w     its width
 * @param h     its height
 * @param fill  its letter
 * @return      the probe
 */
static probe_t *probe_new(int x, int y, int w, int h, char fill) {
    tv_rect_t r = tv_rect(x, y, x + w, y + h);
    probe_t  *p = tv_alloc_zero(sizeof *p);
    tv_view_init(&p->view, &r);
    p->view.vt         = &probe_vtable;
    p->view.options   |= TV_OF_SELECTABLE | TV_OF_FIRST_CLICK;
    p->view.event_mask |= TV_EV_BROADCAST;
    p->fill            = fill;
    return p;
}

/**
 * The desktop: the classic pattern in blue on grey between the empty top
 * and bottom rows.
 */
static void test_desk_top(void) {
    tv_program_t app;
    CHECK(fake_start(&app));
    tv_program_redraw();
    CHECK((uint8_t)fake_char(0, 1) == 0xB0 && (uint8_t)fake_char(79, 23) == 0xB0);
    CHECK(fake_screen[1][0].fg == 0x0000AA && fake_screen[1][0].bg == 0xAAAAAA);
    CHECK(fake_char(0, 0) == ' ' && fake_char(0, 24) == ' ');
    CHECK(tv_desk_top->group.view.origin.y == 1 && tv_desk_top->group.view.size.y == 23);
    tv_program_done(&app);
    CHECK(fake_ended);
}

/**
 * A group's ring: views put in go in front; putting one in front of
 * another and taking one out keep the ring whole.
 */
static void test_ring(void) {
    tv_program_t app;
    fake_start(&app);
    tv_group_t *d = &tv_desk_top->group;
    probe_t    *a = probe_new(0, 0, 5, 5, 'a');
    probe_t    *b = probe_new(2, 2, 5, 5, 'b');
    tv_insert(d, &a->view);
    tv_insert(d, &b->view);
    CHECK(tv_first(d) == &b->view && tv_next_view(&b->view) == &a->view);
    CHECK(tv_next_view(&a->view) == tv_desk_top->background);
    CHECK(d->current == &b->view && tv_get_state(&b->view, TV_SF_SELECTED | TV_SF_FOCUSED));

    /* Selecting a makes it current, but leaves it where it is (no top-select). */
    tv_select(&a->view);
    CHECK(d->current == &a->view && !(b->view.state & TV_SF_SELECTED));
    CHECK(tv_first(d) == &b->view);
    tv_make_first(&a->view);
    CHECK(tv_first(d) == &a->view);

    /* b drawn behind a: a's letter where they overlap. */
    tv_program_redraw();
    CHECK(fake_char(3, 4) == 'a' && fake_char(6, 7) == 'b');

    tv_remove(d, &a->view);
    CHECK(tv_first(d) == &b->view && d->current == &b->view && !a->view.owner);
    tv_destroy(&a->view);
    tv_program_done(&app);
}

/**
 * Keys go to the focused view; a click selects the view under the mouse
 * and goes to it; 'q' ends the run.
 */
static void test_events(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a = probe_new(0, 0, 10, 5, 'a');
    probe_t *b = probe_new(20, 0, 10, 5, 'b');
    tv_insert(&tv_desk_top->group, &a->view);
    tv_insert(&tv_desk_top->group, &b->view);

    fake_keys("hi");
    fake_mouse(3, 2, TV_MB_LEFT); /* row 2 of the screen: row 1 of the desktop */
    fake_mouse(3, 2, 0);
    fake_keys("yo");
    tv_program_run(&app);
    CHECK(strcmp(b->keys, "hi") == 0 && strcmp(a->keys, "yo") == 0);
    CHECK(a->clicks == 1 && b->clicks == 0);
    CHECK(tv_desk_top->group.current == &a->view);
    tv_program_done(&app);
}

/**
 * Writes are clipped to the view's owners and the screen; a shadow darkens
 * two columns right of a view and one row below it.
 */
static void test_clip_and_shadow(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a = probe_new(75, 20, 10, 10, 'a'); /* runs off the desktop */
    tv_insert(&tv_desk_top->group, &a->view);
    probe_t *s = probe_new(10, 5, 4, 3, 's');
    s->view.state |= TV_SF_SHADOW;
    tv_insert(&tv_desk_top->group, &s->view);

    tv_program_redraw();
    CHECK(fake_char(79, 23) == 'a' && fake_char(79, 24) == ' ');
    CHECK(fake_char(10, 6) == 's' && fake_char(14, 7) != 's');
    tv_color_t shade = tv_shadow_color();
    CHECK(fake_screen[7][14].bg == shade.bg && fake_screen[7][15].fg == shade.fg);
    CHECK(fake_screen[9][12].bg == shade.bg && fake_screen[9][11].bg != shade.bg);
    CHECK(fake_screen[6][14].bg != shade.bg); /* the shadow starts a row down */
    tv_program_done(&app);
}

/**
 * The cursor shows where the focused view has it, if it asks for one.
 */
static void test_cursor(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a = probe_new(5, 5, 10, 5, 'a');
    tv_insert(&tv_desk_top->group, &a->view);
    tv_program_redraw();
    CHECK(!fake_cursor_on);

    tv_set_cursor(&a->view, 2, 1);
    tv_show_cursor(&a->view);
    tv_program_redraw();
    CHECK(fake_cursor_on && fake_cursor.x == 7 && fake_cursor.y == 7);
    tv_program_done(&app);
}

/**
 * A modal group gets the events until a view in it ends it; the commands
 * enabled before come back after.
 */
static void test_modal(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a = probe_new(0, 0, 10, 5, 'a');
    tv_insert(&tv_desk_top->group, &a->view);
    tv_rect_t   r     = tv_rect(20, 5, 30, 10);
    tv_group_t *modal = tv_group_new(&r);
    probe_t    *m     = probe_new(0, 0, 10, 5, 'm');
    tv_insert(modal, &m->view);

    fake_keys("abq");
    tv_disable_command(TV_CM_OK);
    tv_command_set_t before = tv_get_commands();
    uint16_t         result = tv_exec_view(&tv_desk_top->group, &modal->view);
    CHECK(result == TV_CM_OK);
    CHECK(strcmp(m->keys, "ab") == 0 && a->keys[0] == 0);
    CHECK(!modal->view.owner && tv_desk_top->group.current == &a->view);
    tv_command_set_t after = tv_get_commands();
    CHECK(memcmp(&before, &after, sizeof before) == 0);
    tv_enable_command(TV_CM_OK);
    tv_destroy(&modal->view);

    /* Running again: a, idle, sees the command set change broadcast. */
    tv_program_run(&app);
    CHECK(a->broadcasts >= 1);
    tv_program_done(&app);
}

/**
 * Views follow their owner's size by their grow mode.
 */
static void test_grow(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a = probe_new(5, 5, 10, 5, 'a');
    a->view.grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    probe_t *b = probe_new(30, 5, 10, 5, 'b');
    b->view.grow_mode = TV_GF_GROW_ALL;
    tv_insert(&tv_desk_top->group, &a->view);
    tv_insert(&tv_desk_top->group, &b->view);

    tv_rect_t r = tv_rect(0, 1, 70, 21);
    tv_change_bounds(&tv_desk_top->group.view, &r);
    CHECK(a->view.size.x == 0 && a->view.size.y == 2); /* 10 - 10, 5 - 3 */
    CHECK(b->view.origin.x == 20 && b->view.origin.y == 2 && b->view.size.x == 10);
    CHECK(tv_desk_top->background->size.x == 70);
    tv_program_done(&app);
}

/**
 * Only the part of the screen views ask for is drawn again, and in it only
 * the views not hidden behind one that covers it all: only the view that
 * asked, nothing for a moved cursor, both where a view moved, and only the
 * front one where it hides the other. The rest of the screen stays.
 */
static void test_redraw(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a = probe_new(0, 0, 20, 7, 'a');
    probe_t *b = probe_new(30, 0, 20, 7, 'b');
    tv_insert(&tv_desk_top->group, &a->view);
    tv_insert(&tv_desk_top->group, &b->view);
    tv_program_redraw();
    CHECK(a->draws == 1 && b->draws == 1);

    /* a asks: b is not drawn, and stays on the screen. */
    tv_draw_view(&a->view);
    tv_program_redraw();
    CHECK(a->draws == 2 && b->draws == 1);
    CHECK(fake_char(30, 1) == 'b' && fake_char(0, 1) == 'a');
    tv_set_cursor(&a->view, 1, 1);
    tv_program_redraw();
    CHECK(a->draws == 2 && b->draws == 1);

    /* b moves onto a: where it was and where it went are drawn apart, so
     * the desktop shows where it was, and where it went b hides a. */
    tv_rect_t r = tv_rect(0, 0, 20, 7);
    tv_locate(&b->view, r);
    tv_program_redraw();
    CHECK(a->draws == 2 && b->draws == 2);
    CHECK(fake_char(0, 1) == 'b' && (uint8_t)fake_char(30, 1) == 0xB0);

    /* a asks again, but b hides all of it. */
    tv_draw_view(&a->view);
    tv_program_redraw();
    CHECK(a->draws == 2 && b->draws == 3);
    CHECK(fake_char(0, 1) == 'b');
    tv_program_done(&app);
}

/**
 * Parts far apart are drawn apart, so a view between them is not drawn;
 * parts that touch along a whole side go together; with more parts than
 * fit, the ones that waste least go together, and all are drawn.
 */
static void test_dirty_parts(void) {
    tv_program_t app;
    fake_start(&app);
    probe_t *a   = probe_new(0, 0, 10, 1, 'a');
    probe_t *mid = probe_new(0, 5, 80, 5, 'm');
    probe_t *b   = probe_new(70, 20, 10, 1, 'b');
    tv_insert(&tv_desk_top->group, &a->view);
    tv_insert(&tv_desk_top->group, &mid->view);
    tv_insert(&tv_desk_top->group, &b->view);
    tv_program_redraw();

    tv_draw_view(&a->view);
    tv_draw_view(&b->view);
    CHECK(tv_screen.dirty_count == 2);
    tv_program_redraw();
    CHECK(a->draws == 2 && b->draws == 2 && mid->draws == 1);

    /* Two rows one over the other make one part. */
    tv_rect_t row1 = tv_rect(20, 1, 30, 2), row2 = tv_rect(20, 2, 30, 3);
    tv_rect_t both = tv_rect(20, 1, 30, 3);
    tv_mark_dirty(&row1);
    tv_mark_dirty(&row2);
    CHECK(tv_screen.dirty_count == 1 && tv_rect_equal(&tv_screen.dirty[0], &both));
    tv_program_redraw();

    /* Five cells far apart: four parts at most, and every cell is drawn. */
    for (int i = 0; i < 5; i++) {
        tv_rect_t cell = tv_rect(i * 15, 1 + i * 4, i * 15 + 1, 2 + i * 4);
        tv_mark_dirty(&cell);
        fake_screen[1 + i * 4][i * 15].ch = '?';
    }
    CHECK(tv_screen.dirty_count == TV_DIRTY_PARTS);
    tv_program_redraw();
    for (int i = 0; i < 5; i++) {
        CHECK(fake_char(i * 15, 1 + i * 4) != '?');
    }
    tv_program_done(&app);
}

/**
 * Runs the tests of this file.
 */
void test_program(void) {
    test_desk_top();
    test_ring();
    test_events();
    test_clip_and_shadow();
    test_cursor();
    test_modal();
    test_grow();
    test_redraw();
    test_dirty_parts();
}
