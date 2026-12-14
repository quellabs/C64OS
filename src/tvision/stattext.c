/*
 * TStaticText: a text in a view, wrapped at spaces to the view's width.
 * A line break starts a new line; a line starting with \x03 is centred.
 */
#include "tvision/tvision.h"

static const char static_text_palette[] = "\x06";

/**
 * Finds where the line starting at p ends: the last word that fits, or
 * the width if one word is longer.
 *
 * @param s      the text
 * @param p      the line's start
 * @param width  the view's width
 * @return       the line's end
 */
static size_t line_end(const char *s, size_t p, int width) {
    size_t start = p, last = p;
    while (s[p] && s[p] != '\n') {
        while (s[p] == ' ') {
            p++;
        }
        while (s[p] && s[p] != ' ' && s[p] != '\n') {
            p++;
        }
        if (p - start > (size_t)width) {
            return last > start ? last : start + (size_t)width;
        }
        last = p;
    }
    return p;
}

/**
 * TStaticText::draw: the text, line by line.
 *
 * @param v  the static text
 */
static void static_text_draw(tv_view_t *v) {
    const char *s      = ((const tv_static_text_t *)v)->text;
    tv_color_t  color  = tv_get_color(v, 1);
    size_t      p      = 0;
    bool        center = false;

    for (int y = 0; y < v->size.y; y++) {
        tv_draw_buffer_t b;
        tv_move_char(&b, 0, ' ', color, v->size.x);
        if (s && s[p]) {
            if (s[p] == '\x03') {
                center = true;
                p++;
            }
            size_t end = line_end(s, p, v->size.x);
            int    x   = center ? (v->size.x - (int)(end - p)) / 2 : 0;
            for (size_t i = p; i < end; i++) {
                tv_put_char(&b, x + (int)(i - p), s[i]);
            }

            /* The next line starts after the spaces, or the line break. */
            p = end;
            while (s[p] == ' ') {
                p++;
            }
            if (s[p] == '\n') {
                center = false;
                p++;
            }
        }
        tv_write_line(v, 0, y, v->size.x, 1, &b);
    }
}

/**
 * TStaticText::getPalette: the static text colour.
 *
 * @param v  the static text
 * @return   its palette
 */
static tv_palette_t static_text_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(static_text_palette, sizeof static_text_palette - 1);
}

/**
 * TStaticText::shutDown: frees the text.
 *
 * @param v  the static text
 */
static void static_text_shutdown(tv_view_t *v) {
    tv_free(((tv_static_text_t *)v)->text);
}

const tv_vtable_t tv_static_text_vtable = {
    .base        = &tv_view_vtable,
    .name        = "TStaticText",
    .draw        = static_text_draw,
    .get_palette = static_text_get_palette,
    .shutdown    = static_text_shutdown,
};

/**
 * Makes a static text.
 *
 * @param bounds  its place in its owner-to-be
 * @param text    the text, copied
 * @return        the static text, or NULL without memory
 */
tv_view_t *tv_static_text_new(const tv_rect_t *bounds, const char *text) {
    tv_static_text_t *t = tv_alloc_zero(sizeof *t);
    if (!t) {
        return NULL;
    }
    tv_view_init(&t->view, bounds);
    t->view.vt = &tv_static_text_vtable;
    t->text    = tv_strdup(text);
    return &t->view;
}
