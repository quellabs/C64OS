/*
 * TInputLine: a line of text to type in, which scrolls sideways when the
 * text is longer than the field (arrows at the ends show there is more).
 * The arrows, HOME and END move the cursor, with SHIFT they select;
 * BACKSPACE and DEL delete, INS switches to overwriting, typing replaces
 * the selection. A click puts the cursor, dragging selects, a double click
 * selects all; the whole text is selected when the line gets the focus.
 * Its data is the text, max_len bytes and a 0.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

/* cpInputLine: passive, active, selected text, arrows. */
static const char input_palette[] = "\x13\x13\x14\x15";

#define ARROW_LEFT  '\x11'
#define ARROW_RIGHT '\x10'

/**
 * Whether the field can scroll a way.
 *
 * @param in     the input line
 * @param delta  negative for left, positive for right
 * @return       true if there is text that way
 */
static bool can_scroll(const tv_input_line_t *in, int delta) {
    if (delta < 0) {
        return in->first_pos > 0;
    }
    return (int)strlen(in->data) - in->first_pos + 2 > in->view.size.x;
}

/**
 * TInputLine::draw: the text from the first column shown, the selection,
 * the arrows, and the cursor.
 *
 * @param v  the input line
 */
static void input_draw(tv_view_t *v) {
    const tv_input_line_t *in    = (const tv_input_line_t *)v;
    bool                   focus = (v->state & TV_SF_FOCUSED) != 0;
    tv_color_t             color = tv_get_color(v, focus ? 2 : 1);
    tv_draw_buffer_t       b;
    tv_move_char(&b, 0, ' ', color, v->size.x);

    int len = (int)strlen(in->data) - in->first_pos;
    for (int i = 0; i < len && i < v->size.x - 2; i++) {
        tv_put_char(&b, i + 1, in->data[in->first_pos + i]);
    }
    if (can_scroll(in, 1)) {
        tv_move_char(&b, v->size.x - 1, ARROW_RIGHT, tv_get_color(v, 4), 1);
    }
    if (focus) {
        if (can_scroll(in, -1)) {
            tv_move_char(&b, 0, ARROW_LEFT, tv_get_color(v, 4), 1);
        }
        int l = in->sel_start - in->first_pos, r = in->sel_end - in->first_pos;
        l = l < 0 ? 0 : l;
        r = r > v->size.x - 2 ? v->size.x - 2 : r;
        for (int i = l; i < r; i++) {
            tv_put_color(&b, i + 1, tv_get_color(v, 3));
        }
    }
    tv_write_line(v, 0, 0, v->size.x, 1, &b);
    tv_set_cursor(v, in->cur_pos - in->first_pos + 1, 0);
}

/**
 * Selects from one place to another, in either order.
 *
 * @param in  the input line
 * @param a   one end
 * @param b   the other
 */
static void select_range(tv_input_line_t *in, int a, int b) {
    in->sel_start = a < b ? a : b;
    in->sel_end   = a < b ? b : a;
}

/**
 * Selects all of the text, or nothing (TInputLine::selectAll).
 *
 * @param in      the input line
 * @param enable  select all
 */
void tv_input_line_select_all(tv_input_line_t *in, bool enable) {
    int len       = (int)strlen(in->data);
    in->sel_start = 0;
    in->sel_end   = enable ? len : 0;
    in->cur_pos   = in->sel_end;
    in->first_pos = in->cur_pos - in->view.size.x + 2;
    in->first_pos = in->first_pos < 0 ? 0 : in->first_pos;
    in->anchor    = 0;
    tv_draw_view(&in->view);
}

/**
 * Puts a text in the line, cut to its length, and selects all of it.
 *
 * @param in    the input line
 * @param text  the text
 */
void tv_input_line_set_text(tv_input_line_t *in, const char *text) {
    size_t n = strlen(text);
    n        = n < (size_t)in->max_len ? n : (size_t)in->max_len;
    memcpy(in->data, text, n);
    in->data[n] = 0;
    tv_input_line_select_all(in, true);
}

/**
 * Deletes the selected text, if any.
 *
 * @param in  the input line
 */
static void delete_selection(tv_input_line_t *in) {
    if (in->sel_start < in->sel_end) {
        memmove(in->data + in->sel_start, in->data + in->sel_end,
                strlen(in->data + in->sel_end) + 1);
        in->cur_pos = in->sel_start;
    }
    in->sel_start = in->sel_end = in->cur_pos;
}

/**
 * Types a character at the cursor: in place of the selection, over the
 * next character when overwriting; nothing when the line is full.
 *
 * @param in  the input line
 * @param ch  the character
 */
static void type_char(tv_input_line_t *in, char ch) {
    delete_selection(in);
    int len = (int)strlen(in->data);
    if (!(in->view.state & TV_SF_CURSOR_INS) && in->cur_pos < len) {
        memmove(in->data + in->cur_pos, in->data + in->cur_pos + 1, (size_t)(len - in->cur_pos));
        len--;
    }
    if (len < in->max_len) {
        memmove(in->data + in->cur_pos + 1, in->data + in->cur_pos,
                (size_t)(len - in->cur_pos + 1));
        in->data[in->cur_pos++] = ch;
    }
    in->sel_start = in->sel_end = in->cur_pos;
}

/**
 * Deletes the character before (BACKSPACE) or at (DEL) the cursor, or
 * the selection.
 *
 * @param in      the input line
 * @param before  BACKSPACE
 */
static void delete_char(tv_input_line_t *in, bool before) {
    if (in->sel_start == in->sel_end) {
        int len = (int)strlen(in->data);
        if (before && in->cur_pos > 0) {
            select_range(in, in->cur_pos - 1, in->cur_pos);
        } else if (!before && in->cur_pos < len) {
            select_range(in, in->cur_pos, in->cur_pos + 1);
        }
    }
    delete_selection(in);
}

/**
 * Moves the cursor for a key; with SHIFT the selection follows it from
 * where it was.
 *
 * @param in   the input line
 * @param key  the key, SHIFT included
 * @return     false if it is not a moving key
 */
static bool move_key(tv_input_line_t *in, int key) {
    int plain = keys_without_shift(key);
    int len   = (int)strlen(in->data);
    int to    = plain == KEY_LEFT    ? in->cur_pos - 1
                : plain == KEY_RIGHT ? in->cur_pos + 1
                : plain == KEY_HOME  ? 0
                : plain == KEY_END   ? len
                                     : -2;
    if (to == -2) {
        return false;
    }
    if (in->sel_start == in->sel_end) {
        in->anchor = in->cur_pos;
    }
    in->cur_pos = to < 0 ? 0 : to > len ? len : to;
    if (plain != key) {
        select_range(in, in->anchor, in->cur_pos);
    } else {
        in->sel_start = in->sel_end = in->cur_pos;
    }
    return true;
}

/**
 * Handles a key; the ones it does not take (TAB, RETURN, ESC) go on.
 *
 * @param in   the input line
 * @param key  the key
 * @param ch   its character, or 0
 * @return     true if it took it
 */
static bool input_key(tv_input_line_t *in, int key, uint8_t ch) {
    if (move_key(in, key)) {
        return true;
    }
    if (key == KEY_BACKSPACE || key == KEY_DELETE) {
        delete_char(in, key == KEY_BACKSPACE);
    } else if (key == KEY_INSERT) {
        tv_set_state(&in->view, TV_SF_CURSOR_INS, !(in->view.state & TV_SF_CURSOR_INS));
    } else if (key == KEY_CTRL('Y')) {
        in->data[0] = 0;
        in->cur_pos = in->sel_start = in->sel_end = 0;
    } else if (ch >= ' ') {
        type_char(in, (char)ch);
    } else {
        return false;
    }
    return true;
}

/**
 * Scrolls so that the cursor is in the field.
 *
 * @param in  the input line
 */
static void keep_cursor_in_view(tv_input_line_t *in) {
    if (in->first_pos > in->cur_pos) {
        in->first_pos = in->cur_pos;
    }
    int first = in->cur_pos - in->view.size.x + 2;
    if (in->first_pos < first) {
        in->first_pos = first;
    }
}

/**
 * The text position under the mouse.
 *
 * @param in  the input line
 * @param e   a mouse event
 * @return    the position, inside the text
 */
static int mouse_pos(const tv_input_line_t *in, const tv_event_t *e) {
    int x   = tv_make_local(&in->view, e->mouse.where).x;
    int pos = in->first_pos + (x < 1 ? 1 : x) - 1;
    int len = (int)strlen(in->data);
    return pos < 0 ? 0 : pos > len ? len : pos;
}

/**
 * A click: on an arrow scrolls while the button is held; a double click
 * selects all; else the cursor goes there and dragging selects.
 *
 * @param in  the input line
 * @param e   the mouse-down event
 */
static void input_click(tv_input_line_t *in, tv_event_t *e) {
    int x = tv_make_local(&in->view, e->mouse.where).x;
    if ((x == 0 && can_scroll(in, -1)) || (x == in->view.size.x - 1 && can_scroll(in, 1))) {
        int delta = x == 0 ? -1 : 1;
        do {
            if (can_scroll(in, delta)) {
                in->first_pos += delta;
                tv_draw_view(&in->view);
            }
        } while (tv_mouse_event(&in->view, e, TV_EV_MOUSE_AUTO));
        return;
    }
    if (e->mouse.double_click) {
        tv_input_line_select_all(in, true);
        return;
    }
    in->anchor = mouse_pos(in, e);
    do {
        in->cur_pos = mouse_pos(in, e);
        select_range(in, in->anchor, in->cur_pos);
        keep_cursor_in_view(in);
        tv_draw_view(&in->view);
    } while (tv_mouse_event(&in->view, e, TV_EV_MOUSE_MOVE | TV_EV_MOUSE_AUTO));
}

/**
 * TInputLine::handleEvent: clicks and keys while it is selected.
 *
 * @param v  the input line
 * @param e  the event
 */
static void input_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_input_line_t *in = (tv_input_line_t *)v;
    tv_view_handle_event(v, e);
    if (!(v->state & TV_SF_SELECTED)) {
        return;
    }
    if (e->what == TV_EV_MOUSE_DOWN) {
        input_click(in, e);
    } else if (e->what != TV_EV_KEYDOWN || !input_key(in, e->key.key_code, e->key.char_code)) {
        return;
    }
    keep_cursor_in_view(in);
    tv_draw_view(v);
    tv_clear_event(v, e);
}

/**
 * TInputLine::setState: all the text is selected when it gets the focus.
 *
 * @param v       the input line
 * @param state   the flags
 * @param enable  set or clear them
 */
static void input_set_state(tv_view_t *v, uint16_t state, bool enable) {
    tv_view_set_state(v, state, enable);
    if ((state & TV_SF_SELECTED) || ((state & TV_SF_ACTIVE) && (v->state & TV_SF_SELECTED))) {
        tv_input_line_select_all((tv_input_line_t *)v, enable);
    }
}

/**
 * The data's size: the text and its 0.
 *
 * @param v  the input line
 * @return   bytes
 */
static size_t input_data_size(tv_view_t *v) {
    return (size_t)((tv_input_line_t *)v)->max_len + 1;
}

/**
 * Copies the text out.
 *
 * @param v    the input line
 * @param rec  where to
 */
static void input_get_data(tv_view_t *v, void *rec) {
    const tv_input_line_t *in = (const tv_input_line_t *)v;
    memcpy(rec, in->data, (size_t)in->max_len + 1);
}

/**
 * Copies a text in, and selects all of it.
 *
 * @param v    the input line
 * @param rec  the text
 */
static void input_set_data(tv_view_t *v, const void *rec) {
    tv_input_line_t *in = (tv_input_line_t *)v;
    memcpy(in->data, rec, (size_t)in->max_len);
    in->data[in->max_len] = 0;
    tv_input_line_select_all(in, true);
}

/**
 * TInputLine::getPalette.
 *
 * @param v  the input line
 * @return   its palette
 */
static tv_palette_t input_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(input_palette, sizeof input_palette - 1);
}

/**
 * Frees the text.
 *
 * @param v  the input line
 */
static void input_shutdown(tv_view_t *v) {
    tv_free(((tv_input_line_t *)v)->data);
}

const tv_vtable_t tv_input_line_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TInputLine",
    .draw         = input_draw,
    .handle_event = input_handle_event,
    .get_palette  = input_get_palette,
    .set_state    = input_set_state,
    .shutdown     = input_shutdown,
    .data_size    = input_data_size,
    .get_data     = input_get_data,
    .set_data     = input_set_data,
};

/**
 * Makes an input line, empty, in insert mode.
 *
 * @param bounds   its place: one row
 * @param max_len  the most characters it takes
 * @return         the input line, or NULL without memory
 */
tv_input_line_t *tv_input_line_new(const tv_rect_t *bounds, int max_len) {
    tv_input_line_t *in   = tv_alloc_zero(sizeof *in);
    char            *data = tv_alloc_zero((size_t)max_len + 1);
    if (!in || !data) {
        tv_free(in);
        tv_free(data);
        return NULL;
    }
    tv_view_init(&in->view, bounds);
    in->view.vt = &tv_input_line_vtable;
    in->view.state |= TV_SF_CURSOR_VIS | TV_SF_CURSOR_INS;
    in->view.options |= TV_OF_SELECTABLE | TV_OF_FIRST_CLICK;
    in->data    = data;
    in->max_len = max_len;
    return in;
}
