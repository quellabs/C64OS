/*
 * TScrollBar: a bar with an arrow at each end and an indicator between
 * them that shows a value in a range. The arrows step by ar_step, a click
 * between an arrow and the indicator by pg_step, and the indicator can be
 * dragged; each change is broadcast to the owner as
 * TV_CM_SCROLL_BAR_CHANGED, and a click as TV_CM_SCROLL_BAR_CLICKED. A bar
 * one column wide is vertical, any other horizontal.
 */
#include "tvision/tvision.h"

/* cpScrollBar: the page area, the arrows, the indicator. */
static const char scroll_bar_palette[] = "\x04\x05\x05";

/* Arrow back, arrow forward, page area, indicator, page area when empty. */
static const char vertical_chars[]   = "\x1E\x1F\xB1\xFE\xB2";
static const char horizontal_chars[] = "\x11\x10\xB1\xFE\xB2";

/* The parts of a bar a click can be on. */
typedef enum {
    PART_ARROW_BACK,
    PART_ARROW_FORWARD,
    PART_PAGE_BACK,
    PART_PAGE_FORWARD,
    PART_INDICATOR,
} part_t;

/**
 * Whether a bar is vertical.
 *
 * @param s  the bar
 * @return   true if it is
 */
static bool vertical(const tv_scroll_bar_t *s) {
    return s->view.size.x == 1;
}

/**
 * The bar's length, at least 3.
 *
 * @param s  the bar
 * @return   cells
 */
static int bar_size(const tv_scroll_bar_t *s) {
    int size = vertical(s) ? s->view.size.y : s->view.size.x;
    return size < 3 ? 3 : size;
}

/**
 * Where the indicator is for the value (TScrollBar::getPos).
 *
 * @param s  the bar
 * @return   its cell, from 1 to the bar's length less 2
 */
static int indicator_pos(const tv_scroll_bar_t *s) {
    int range = s->max - s->min;
    if (range == 0) {
        return 1;
    }
    return (int)(((long)(s->value - s->min) * (bar_size(s) - 3) + range / 2) / range) + 1;
}

/**
 * Draws the bar with the indicator at a cell (TScrollBar::drawPos).
 *
 * @param s    the bar
 * @param pos  the indicator's cell
 */
static void draw_pos(tv_scroll_bar_t *s, int pos) {
    const tv_view_t *v     = &s->view;
    int              last  = bar_size(s) - 1;
    const char      *chars = s->chars;
    tv_draw_buffer_t b;

    tv_move_char(&b, 0, chars[0], tv_get_color(v, 2), 1);
    if (s->max == s->min) {
        tv_move_char(&b, 1, chars[4], tv_get_color(v, 1), last - 1);
    } else {
        tv_move_char(&b, 1, chars[2], tv_get_color(v, 1), last - 1);
        tv_move_char(&b, pos, chars[3], tv_get_color(v, 3), 1);
    }
    tv_move_char(&b, last, chars[1], tv_get_color(v, 2), 1);

    if (vertical(s)) {
        tv_write_buf(v, 0, 0, 1, v->size.y, b.cells);
    } else {
        tv_write_line(v, 0, 0, v->size.x, 1, &b);
    }
}

/**
 * TScrollBar::draw.
 *
 * @param v  the bar
 */
static void scroll_bar_draw(tv_view_t *v) {
    tv_scroll_bar_t *s = (tv_scroll_bar_t *)v;
    draw_pos(s, indicator_pos(s));
}

/**
 * Sets the value, the range and the steps; the value is kept in the
 * range. A changed value is broadcast to the owner (TScrollBar::setParams).
 *
 * @param s        the bar
 * @param value    the value
 * @param min      the range's lowest value
 * @param max      its highest, below min taken as min
 * @param pg_step  a page's step
 * @param ar_step  an arrow's step
 */
void tv_scroll_bar_set_params(tv_scroll_bar_t *s, int value, int min, int max, int pg_step,
                              int ar_step) {
    max   = max < min ? min : max;
    value = value < min ? min : value > max ? max : value;

    bool moved = value != s->value;
    if (moved || min != s->min || max != s->max) {
        s->value = value;
        s->min   = min;
        s->max   = max;
        tv_draw_view(&s->view);
    }
    s->pg_step = pg_step;
    s->ar_step = ar_step;
    if (moved && s->view.owner) {
        tv_message(&s->view.owner->view, TV_EV_BROADCAST, TV_CM_SCROLL_BAR_CHANGED, s);
    }
}

/**
 * Sets the value only.
 *
 * @param s      the bar
 * @param value  the value
 */
void tv_scroll_bar_set_value(tv_scroll_bar_t *s, int value) {
    tv_scroll_bar_set_params(s, value, s->min, s->max, s->pg_step, s->ar_step);
}

/**
 * The part of the bar at a cell of it.
 *
 * @param s     the bar
 * @param mark  the cell along the bar
 * @return      the part
 */
static part_t part_at(const tv_scroll_bar_t *s, int mark) {
    int pos = indicator_pos(s);
    if (mark == pos && s->max != s->min) {
        return PART_INDICATOR;
    }
    if (mark < 1) {
        return PART_ARROW_BACK;
    }
    if (mark >= bar_size(s) - 1) {
        return PART_ARROW_FORWARD;
    }
    return mark < pos ? PART_PAGE_BACK : PART_PAGE_FORWARD;
}

/**
 * How much a part moves the value.
 *
 * @param s     the bar
 * @param part  an arrow or the page area
 * @return      the step, negative backwards
 */
static int step_of(const tv_scroll_bar_t *s, part_t part) {
    int step = part == PART_ARROW_BACK || part == PART_ARROW_FORWARD ? s->ar_step : s->pg_step;
    return part == PART_ARROW_BACK || part == PART_PAGE_BACK ? -step : step;
}

/**
 * The cell along the bar that the mouse is at.
 *
 * @param s  the bar
 * @param e  a mouse event
 * @return   the cell
 */
static int mouse_mark(const tv_scroll_bar_t *s, const tv_event_t *e) {
    tv_point_t at = tv_make_local(&s->view, e->mouse.where);
    return vertical(s) ? at.y : at.x;
}

/**
 * Drags the indicator while the button is down; letting go sets the value
 * for where it is.
 *
 * @param s  the bar
 * @param e  the mouse-down event
 */
static void drag_indicator(tv_scroll_bar_t *s, tv_event_t *e) {
    tv_rect_t near = tv_get_extent(&s->view);
    int       last = bar_size(s) - 1;
    int       pos;
    bool      on;
    tv_rect_grow(&near, 1, 1);
    do {
        on = tv_rect_contains(&near, tv_make_local(&s->view, e->mouse.where));
        if (on) {
            int mark = mouse_mark(s, e);
            pos      = mark < 1 ? 1 : mark >= last ? last - 1 : mark;
        } else {
            pos = indicator_pos(s);
        }
        draw_pos(s, pos);
    } while (tv_mouse_event(&s->view, e, TV_EV_MOUSE_MOVE));

    if (on && last > 2) {
        int range = s->max - s->min;
        tv_scroll_bar_set_value(s, ((pos - 1) * range + (last - 2) / 2) / (last - 2) + s->min);
    }
}

/**
 * A click: on an arrow or the page area the value steps, again and again
 * while the button is held; on the indicator it is dragged.
 *
 * @param s  the bar
 * @param e  the mouse-down event
 */
static void click(tv_scroll_bar_t *s, tv_event_t *e) {
    tv_message(&s->view.owner->view, TV_EV_BROADCAST, TV_CM_SCROLL_BAR_CLICKED, s);
    part_t part = part_at(s, mouse_mark(s, e));
    if (part == PART_INDICATOR) {
        drag_indicator(s, e);
        return;
    }
    do {
        if (part_at(s, mouse_mark(s, e)) == part) {
            tv_scroll_bar_set_value(s, s->value + step_of(s, part));
        }
    } while (tv_mouse_event(&s->view, e, TV_EV_MOUSE_AUTO));
}

/**
 * The step a key makes: the arrows step by ar_step, PGUP and PGDN (on a
 * horizontal bar SHIFT with LEFT and RIGHT) by a page; HOME and END go to
 * the ends of a horizontal bar.
 *
 * @param s    the bar
 * @param key  the key
 * @param to   receives the new value
 * @return     false for a key it does not take
 */
static bool key_value(const tv_scroll_bar_t *s, int key, int *to) {
    int a = s->ar_step, p = s->pg_step;
    if (vertical(s)) {
        *to = s->value + (key == KEY_UP ? -a : key == KEY_DOWN ? a : 0);
        *to += key == KEY_PAGE_UP ? -p : key == KEY_PAGE_DOWN ? p : 0;
        return key == KEY_UP || key == KEY_DOWN || key == KEY_PAGE_UP || key == KEY_PAGE_DOWN;
    }
    *to = s->value + (key == KEY_LEFT ? -a : key == KEY_RIGHT ? a : 0);
    *to += key == KEY_SHIFT(KEY_LEFT) ? -p : key == KEY_SHIFT(KEY_RIGHT) ? p : 0;
    *to = key == KEY_HOME ? s->min : key == KEY_END ? s->max : *to;
    return key == KEY_LEFT || key == KEY_RIGHT || key == KEY_SHIFT(KEY_LEFT)
           || key == KEY_SHIFT(KEY_RIGHT) || key == KEY_HOME || key == KEY_END;
}

/**
 * TScrollBar::handleEvent: clicks, and the keys while it is shown.
 *
 * @param v  the bar
 * @param e  the event
 */
static void scroll_bar_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_scroll_bar_t *s = (tv_scroll_bar_t *)v;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_MOUSE_DOWN) {
        click(s, e);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_KEYDOWN && (v->state & TV_SF_VISIBLE)) {
        int to;
        if (key_value(s, e->key.key_code, &to)) {
            tv_scroll_bar_set_value(s, to);
            tv_clear_event(v, e);
        }
    }
}

/**
 * TScrollBar::getPalette.
 *
 * @param v  the bar
 * @return   its palette
 */
static tv_palette_t scroll_bar_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(scroll_bar_palette, sizeof scroll_bar_palette - 1);
}

const tv_vtable_t tv_scroll_bar_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TScrollBar",
    .draw         = scroll_bar_draw,
    .handle_event = scroll_bar_handle_event,
    .get_palette  = scroll_bar_get_palette,
};

/**
 * Makes a scroll bar: vertical if it is one column wide. It keeps to its
 * owner's right or bottom edge as the owner grows.
 *
 * @param bounds  its place
 * @return        the bar, or NULL without memory
 */
tv_scroll_bar_t *tv_scroll_bar_new(const tv_rect_t *bounds) {
    tv_scroll_bar_t *s = tv_alloc_zero(sizeof *s);
    if (!s) {
        return NULL;
    }
    tv_view_init(&s->view, bounds);
    s->view.vt = &tv_scroll_bar_vtable;
    s->pg_step = 1;
    s->ar_step = 1;
    if (vertical(s)) {
        s->chars          = vertical_chars;
        s->view.grow_mode = TV_GF_GROW_LO_X | TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    } else {
        s->chars          = horizontal_chars;
        s->view.grow_mode = TV_GF_GROW_LO_Y | TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    }
    return s;
}

/**
 * Puts a scroll bar in a window's frame: down its right side or along its
 * bottom (TWindow::standardScrollBar).
 *
 * @param w        the window
 * @param options  TV_SB_VERTICAL or TV_SB_HORIZONTAL, with
 *                 TV_SB_HANDLE_KEYBOARD for the bar to take keys the
 *                 focused view leaves
 * @return         the bar, or NULL without memory
 */
tv_scroll_bar_t *tv_window_standard_scroll_bar(tv_window_t *w, uint16_t options) {
    tv_point_t       size = w->group.view.size;
    tv_rect_t        r    = (options & TV_SB_VERTICAL) ? tv_rect(size.x - 1, 1, size.x, size.y - 1)
                                                       : tv_rect(2, size.y - 1, size.x - 2, size.y);
    tv_scroll_bar_t *s    = tv_scroll_bar_new(&r);
    if (s) {
        if (options & TV_SB_HANDLE_KEYBOARD) {
            s->view.options |= TV_OF_POST_PROCESS;
        }
        tv_insert(&w->group, &s->view);
    }
    return s;
}
