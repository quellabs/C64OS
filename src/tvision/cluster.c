/*
 * TCluster and its kinds TCheckBoxes and TRadioButtons: items in columns,
 * one per row, each with a box: " [X] " for check boxes, which are on or
 * off each, " (*) " for radio buttons, of which one is on. The arrows move
 * between items (radio buttons follow), SPACE or a click presses one, and
 * ALT with an item's letter (or the letter alone when the cluster has the
 * focus or nobody takes it) moves to it and presses it. Its data is the
 * value: a bit per check box, the index of the radio button on.
 */
#include "tvision/tvision.h"

/* cpCluster: normal, selected, shortcut, selected shortcut, disabled. */
static const char cluster_palette[] = "\x10\x11\x12\x12\x1F";

/**
 * Whether a cluster is radio buttons.
 *
 * @param c  the cluster
 * @return   true for radio buttons, false for check boxes
 */
static bool is_radio(const tv_cluster_t *c) {
    return tv_is_a(&c->view, &tv_radio_buttons_vtable);
}

/**
 * Whether an item is on (TCluster::mark).
 *
 * @param c     the cluster
 * @param item  the item
 * @return      true if it is
 */
static bool marked(const tv_cluster_t *c, int item) {
    return is_radio(c) ? c->value == (uint16_t)item : (c->value & (1u << item)) != 0;
}

/**
 * Presses an item: a check box turns over, a radio button turns on
 * (TCluster::press).
 *
 * @param c     the cluster
 * @param item  the item
 */
static void press(tv_cluster_t *c, int item) {
    if (is_radio(c)) {
        c->value = (uint16_t)item;
    } else {
        c->value ^= (uint16_t)(1u << item);
    }
}

/**
 * The width of a column: the widest item, its box and a space.
 *
 * @param c  the cluster
 * @return   cells
 */
static int column_width(const tv_cluster_t *c) {
    int width = 0;
    for (int i = 0; i < c->count; i++) {
        int w = (int)tv_cstr_len(c->items[i]);
        width = w > width ? w : width;
    }
    return width + 6;
}

/**
 * Where an item is: its column's left and its row.
 *
 * @param c     the cluster
 * @param item  the item
 * @return      the cell its box starts at
 */
static tv_point_t item_at(const tv_cluster_t *c, int item) {
    int rows = c->view.size.y < 1 ? 1 : c->view.size.y;
    return tv_point(item / rows * column_width(c), item % rows);
}

/**
 * TCluster::drawBox: each row's items with their boxes and marks, and the
 * cursor in the current item's box.
 *
 * @param v  the cluster
 */
static void cluster_draw(tv_view_t *v) {
    const tv_cluster_t *c      = (const tv_cluster_t *)v;
    bool                focus  = (v->state & TV_SF_FOCUSED) != 0;
    const char         *icon   = is_radio(c) ? " ( ) " : " [ ] ";
    char                marker = is_radio(c) ? '\x07' : 'X';

    for (int row = 0; row < v->size.y; row++) {
        tv_draw_buffer_t b;
        tv_move_char(&b, 0, ' ', tv_get_color(v, 1), v->size.x);
        for (int i = row; i < c->count; i += v->size.y) {
            bool       on    = focus && i == c->sel;
            tv_color_t color = tv_get_color(v, on ? 2 : 1);
            tv_color_t key   = tv_get_color(v, on ? 4 : 3);
            int        x     = item_at(c, i).x;
            if (x + 5 >= v->size.x) {
                break;
            }
            tv_move_str(&b, x, icon, color);
            if (marked(c, i)) {
                tv_put_char(&b, x + 2, marker);
            }
            tv_move_cstr(&b, x + 5, c->items[i], color, key);
        }
        tv_write_line(v, 0, row, v->size.x, 1, &b);
    }
    tv_point_t at = item_at(c, c->sel);
    tv_set_cursor(v, at.x + 2, at.y);
}

/**
 * Moves to an item; radio buttons turn it on (TCluster::movedTo).
 *
 * @param c     the cluster
 * @param item  the item
 */
static void move_to(tv_cluster_t *c, int item) {
    c->sel = item;
    if (is_radio(c)) {
        press(c, item);
    }
}

/**
 * The item at a place in the cluster (TCluster::findSel).
 *
 * @param c   the cluster
 * @param at  the place
 * @return    the item, or -1
 */
static int item_under(const tv_cluster_t *c, tv_point_t at) {
    if (at.x < 0 || at.y < 0 || at.y >= c->view.size.y) {
        return -1;
    }
    int item = at.x / column_width(c) * c->view.size.y + at.y;
    return item < c->count ? item : -1;
}

/**
 * A click: the item under it is pressed when the button is let go on it.
 *
 * @param c  the cluster
 * @param e  the mouse-down event
 */
static void cluster_click(tv_cluster_t *c, tv_event_t *e) {
    tv_view_t *v    = &c->view;
    int        item = item_under(c, tv_make_local(v, e->mouse.where));
    if (item < 0) {
        return;
    }
    c->sel = item;
    tv_draw_view(v);
    do {
        tv_draw_view(v);
    } while (tv_mouse_event(v, e, TV_EV_MOUSE_MOVE));
    if (item_under(c, tv_make_local(v, e->mouse.where)) == item) {
        press(c, item);
        tv_draw_view(v);
    }
}

/**
 * The item whose letter a key is: ALT with it, or the letter alone when
 * the cluster has the focus or is post-processing.
 *
 * @param c  the cluster
 * @param e  the key event
 * @return   the item, or -1
 */
static int item_of_key(const tv_cluster_t *c, const tv_event_t *e) {
    int  ch    = e->key.char_code;
    int  upper = ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
    bool alone = (c->view.state & TV_SF_FOCUSED) || c->view.owner->phase == TV_PH_POST_PROCESS;
    for (int i = 0; i < c->count; i++) {
        char hot = tv_hot_key(c->items[i]);
        if (hot && (e->key.key_code == KEY_ALT(hot) || (alone && upper == hot))) {
            return i;
        }
    }
    return -1;
}

/**
 * A key: the arrows move between items (wrapping round), SPACE presses
 * the current one, an item's letter moves to it and presses it.
 *
 * @param c  the cluster
 * @param e  the key event
 * @return   true if it took the key
 */
static bool cluster_key(tv_cluster_t *c, const tv_event_t *e) {
    int  key   = e->key.key_code;
    bool focus = (c->view.state & TV_SF_FOCUSED) != 0;
    int  rows  = c->view.size.y < 1 ? 1 : c->view.size.y;
    int  step  = key == KEY_UP ? -1 : key == KEY_DOWN ? 1 : key == KEY_LEFT ? -rows : 0;
    step       = key == KEY_RIGHT ? rows : step;
    if (focus && step != 0) {
        move_to(c, ((c->sel + step) % c->count + c->count) % c->count);
        return true;
    }
    if (focus && e->key.char_code == ' ') {
        press(c, c->sel);
        return true;
    }
    int item = item_of_key(c, e);
    if (item < 0) {
        return false;
    }
    tv_focus(&c->view);
    c->sel = item;
    press(c, item);
    return true;
}

/**
 * TCluster::handleEvent: clicks and keys.
 *
 * @param v  the cluster
 * @param e  the event
 */
static void cluster_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_cluster_t *c = (tv_cluster_t *)v;
    tv_view_handle_event(v, e);
    if (c->count == 0) {
        return;
    }
    if (e->what == TV_EV_MOUSE_DOWN) {
        cluster_click(c, e);
    } else if (e->what != TV_EV_KEYDOWN || !cluster_key(c, e)) {
        return;
    }
    tv_draw_view(v);
    tv_clear_event(v, e);
}

/**
 * TCluster::getPalette.
 *
 * @param v  the cluster
 * @return   its palette
 */
static tv_palette_t cluster_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(cluster_palette, sizeof cluster_palette - 1);
}

/**
 * The data's size: the value.
 *
 * @param v  the cluster
 * @return   bytes
 */
static size_t cluster_data_size(tv_view_t *v) {
    (void)v;
    return sizeof(uint16_t);
}

/**
 * Copies the value out.
 *
 * @param v    the cluster
 * @param rec  where to
 */
static void cluster_get_data(tv_view_t *v, void *rec) {
    *(uint16_t *)rec = ((tv_cluster_t *)v)->value;
}

/**
 * Copies a value in.
 *
 * @param v    the cluster
 * @param rec  the value
 */
static void cluster_set_data(tv_view_t *v, const void *rec) {
    tv_cluster_t *c = (tv_cluster_t *)v;
    c->value        = *(const uint16_t *)rec;
    if (is_radio(c) && c->value < c->count) {
        c->sel = c->value;
    }
    tv_draw_view(v);
}

/**
 * Frees the list of items.
 *
 * @param v  the cluster
 */
static void cluster_shutdown(tv_view_t *v) {
    tv_free(((tv_cluster_t *)v)->items);
}

const tv_vtable_t tv_cluster_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TCluster",
    .draw         = cluster_draw,
    .handle_event = cluster_handle_event,
    .get_palette  = cluster_get_palette,
    .shutdown     = cluster_shutdown,
    .data_size    = cluster_data_size,
    .get_data     = cluster_get_data,
    .set_data     = cluster_set_data,
};

const tv_vtable_t tv_check_boxes_vtable = {
    .base = &tv_cluster_vtable,
    .name = "TCheckBoxes",
};

const tv_vtable_t tv_radio_buttons_vtable = {
    .base = &tv_cluster_vtable,
    .name = "TRadioButtons",
};

/**
 * Makes a cluster of a kind.
 *
 * @param bounds  its place: a row per item, columns when there are more
 * @param type    tv_check_boxes_vtable or tv_radio_buttons_vtable
 * @param items   the items' texts, with ~ around their letters; they
 *                must last as long as the cluster
 * @param count   how many, at most 16
 * @return        the cluster, or NULL without memory
 */
static tv_view_t *cluster_new(const tv_rect_t *bounds, const tv_vtable_t *type,
                              const char *const *items, int count) {
    tv_cluster_t *c    = tv_alloc_zero(sizeof *c);
    const char  **list = tv_alloc_zero(sizeof *list * (size_t)(count > 0 ? count : 1));
    if (!c || !list) {
        tv_free(c);
        tv_free(list);
        return NULL;
    }
    tv_view_init(&c->view, bounds);
    c->view.vt = type;
    c->view.options |=
        TV_OF_SELECTABLE | TV_OF_FIRST_CLICK | TV_OF_PRE_PROCESS | TV_OF_POST_PROCESS;
    c->view.state |= TV_SF_CURSOR_VIS;
    for (int i = 0; i < count; i++) {
        list[i] = items[i];
    }
    c->items = list;
    c->count = count > 16 ? 16 : count;
    return &c->view;
}

/**
 * Makes check boxes (TCheckBoxes).
 *
 * @param bounds  their place
 * @param items   their texts, which must last as long as they do
 * @param count   how many, at most 16
 * @return        the check boxes, or NULL without memory
 */
tv_view_t *tv_check_boxes_new(const tv_rect_t *bounds, const char *const *items, int count) {
    return cluster_new(bounds, &tv_check_boxes_vtable, items, count);
}

/**
 * Makes radio buttons (TRadioButtons).
 *
 * @param bounds  their place
 * @param items   their texts, which must last as long as they do
 * @param count   how many, at most 16
 * @return        the radio buttons, or NULL without memory
 */
tv_view_t *tv_radio_buttons_new(const tv_rect_t *bounds, const char *const *items, int count) {
    return cluster_new(bounds, &tv_radio_buttons_vtable, items, count);
}
