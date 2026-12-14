/*
 * Tests of the parts that need no program: rectangles, draw buffers,
 * colours, memory, commands.
 */
#include <string.h>
#include "fake.h"

/**
 * Rectangles: intersection, union, containing a point.
 */
static void test_rects(void) {
    tv_rect_t r = tv_rect(0, 0, 10, 5);
    tv_rect_t o = tv_rect(5, 2, 20, 20);
    tv_rect_intersect(&r, &o);
    CHECK(r.a.x == 5 && r.a.y == 2 && r.b.x == 10 && r.b.y == 5);
    CHECK(tv_rect_contains(&r, tv_point(9, 4)));
    CHECK(!tv_rect_contains(&r, tv_point(10, 4)));

    tv_rect_t apart = tv_rect(30, 30, 40, 40);
    tv_rect_intersect(&r, &apart);
    CHECK(tv_rect_empty(&r));

    tv_rect_t u = tv_rect(1, 1, 2, 2);
    tv_rect_t w = tv_rect(5, 0, 6, 9);
    tv_rect_union(&u, &w);
    CHECK(u.a.x == 1 && u.a.y == 0 && u.b.x == 6 && u.b.y == 9);
    tv_rect_grow(&u, 1, 1);
    CHECK(u.a.x == 0 && u.b.y == 10);
}

/**
 * Draw buffers: texts with tildes take no cell for the tildes and switch
 * colours; the shortcut is the letter between them.
 */
static void test_draw_buffer(void) {
    tv_draw_buffer_t b;
    tv_color_t       n = { 1, 2 }, h = { 3, 4 };
    int              len = tv_move_cstr(&b, 1, "~F~ile", n, h);
    CHECK(len == 4);
    CHECK(b.cells[1].ch == 'F' && b.cells[1].fg == 3);
    CHECK(b.cells[2].ch == 'i' && b.cells[2].fg == 1);
    CHECK(tv_cstr_len("~F~ile") == 4);
    CHECK(tv_hot_key("E~x~it") == 'X');
    CHECK(tv_hot_key("Plain") == 0);

    tv_move_char(&b, 0, '-', n, 3);
    tv_put_char(&b, 1, '+');
    tv_put_color(&b, 2, h);
    CHECK(b.cells[0].ch == '-' && b.cells[1].ch == '+' && b.cells[2].fg == 3);
    tv_move_str(&b, TV_MAX_VIEW_WIDTH - 1, "xyz", n); /* past the end: no harm */
    CHECK(b.cells[TV_MAX_VIEW_WIDTH - 1].ch == 'x');
}

/**
 * Colours: VGA attributes, and the classic theme's desktop colour.
 */
static void test_colors(void) {
    tv_color_t c = tv_color_from_attr(0x71);
    CHECK(c.fg == 0x0000AA && c.bg == 0xAAAAAA);
    tv_theme_classic();
    tv_color_t desk = tv_theme_color(1);
    CHECK(desk.fg == 0x0000AA && desk.bg == 0xAAAAAA);
    tv_color_t bad = tv_theme_color(200);
    CHECK(bad.fg == 0xFFFFFF && bad.bg == 0xAA0000);
}

/**
 * Memory: freed blocks are used again, and joined to their neighbours.
 */
static void test_memory(void) {
    fake_reset();
    tv_memory_init(fake_platform()->grow);
    char *a = tv_alloc(100);
    char *b = tv_alloc(100);
    char *c = tv_alloc(100);
    CHECK(a && b && c && a != b && b != c);
    CHECK(((uintptr_t)a & 15) == 0);

    tv_free(b);
    CHECK(tv_alloc(50) == b);
    tv_free(a);
    tv_free(b);
    char *big = tv_alloc(220); /* fits only where a and b were joined */
    CHECK(big == a);

    char *s = tv_strdup("text");
    CHECK(s && strcmp(s, "text") == 0);
    char *huge = tv_alloc(1024 * 1024); /* more than one growth step */
    CHECK(huge != NULL);
    tv_free(huge);
    tv_free(c);
}

/**
 * Commands: the window commands start disabled; a set can be saved and put
 * back; commands above 255 are always enabled.
 */
static void test_commands(void) {
    CHECK(tv_command_enabled(TV_CM_OK));
    CHECK(!tv_command_enabled(TV_CM_CLOSE));
    CHECK(tv_command_enabled(1000));

    tv_command_set_t saved = tv_get_commands();
    tv_commands_changed();
    tv_disable_command(TV_CM_OK);
    CHECK(!tv_command_enabled(TV_CM_OK));
    CHECK(tv_commands_changed());
    CHECK(!tv_commands_changed());
    tv_set_commands(&saved);
    CHECK(tv_command_enabled(TV_CM_OK));
    CHECK(tv_commands_changed());
}

/**
 * Runs the tests of this file.
 */
void test_core(void) {
    test_rects();
    test_draw_buffer();
    test_colors();
    test_memory();
    test_commands();
}
