/*
 * TListViewer: a list of items in one or more columns, with a focused item
 * and scroll bars. The arrows, PGUP, PGDN, HOME and END move the focus,
 * a click focuses an item (dragging past the ends scrolls), and a double
 * click or SPACE selects it: the owner gets TV_CM_LIST_ITEM_SELECTED.
 * Where the texts come from is the get_text function.
 *
 * TListBox: a list viewer over an array of strings; its data is a
 * tv_list_box_rec_t with the strings and the item focused.
 */
#include "tvision/tvision.h"

/* cpListViewer: active, inactive, focused, selected, divider. */
static const char list_palette[] = "\x1A\x1A\x1B\x1C\x1D";

/**
 * How many items the view shows at once.
 *
 * @param l  the list
 * @return   rows times columns
 */
static int shown(const tv_list_viewer_t *l) {
    return l->view.size.y * l->num_cols;
}

/**
 * The width of a column, its divider included.
 *
 * @param l  the list
 * @return   cells
 */
static int column_width(const tv_list_viewer_t *l) {
    return l->view.size.x / l->num_cols + 1;
}

/**
 * Draws the item in one cell of the list: its text in the colours of the
 * focused, a selected or a normal item, then the column's divider.
 *
 * @param l     the list
 * @param b     the row's buffer
 * @param item  the item, possibly past the end
 * @param x     its column's left
 * @param row   its row
 */
static void draw_item(tv_list_viewer_t *l, tv_draw_buffer_t *b, int item, int x, int row) {
    tv_view_t *v = &l->view;
    bool active  = (v->state & (TV_SF_SELECTED | TV_SF_ACTIVE)) == (TV_SF_SELECTED | TV_SF_ACTIVE);
    int  width   = column_width(l);
    int  color   = active ? 1 : 2;
    if (active && item == l->focused && l->range > 0) {
        color = 3;
        tv_set_cursor(v, x + 1, row);
    } else if (item < l->range && l->is_selected && l->is_selected(l, item)) {
        color = 4;
    }

    tv_move_char(b, x, ' ', tv_get_color(v, color), width);
    if (item < l->range && l->get_text) {
        const char *text   = l->get_text(l, item);
        int         indent = l->h_bar ? l->h_bar->value : 0;
        for (int i = 0; text[i] && x + 1 + i - indent < x + width - 1; i++) {
            if (i >= indent && x + 1 + i - indent < v->size.x) {
                tv_put_char(b, x + 1 + i - indent, text[i]);
            }
        }
    }
    if (x + width - 1 < v->size.x) {
        tv_move_char(b, x + width - 1, '\xB3', tv_get_color(v, 5), 1);
    }
}

/**
 * TListViewer::draw: the items shown, column by column.
 *
 * @param v  the list
 */
static void list_draw(tv_view_t *v) {
    tv_list_viewer_t *l     = (tv_list_viewer_t *)v;
    int               width = column_width(l);
    for (int row = 0; row < v->size.y; row++) {
        /* The columns cover the row: there is at least one. */
        tv_draw_buffer_t b;
        int              col = 0;
        do {
            draw_item(l, &b, col * v->size.y + row + l->top_item, col * width, row);
        } while (++col < l->num_cols);
        tv_write_line(v, 0, row, v->size.x, 1, &b);
    }
}

/**
 * Focuses an item and scrolls it into view (TListViewer::focusItem).
 *
 * @param l     the list
 * @param item  the item
 */
static void focus_item(tv_list_viewer_t *l, int item) {
    int rows   = l->view.size.y;
    l->focused = item;
    if (item < l->top_item) {
        l->top_item = l->num_cols == 1 ? item : item - item % rows;
    } else if (item >= l->top_item + shown(l)) {
        l->top_item =
            l->num_cols == 1 ? item - rows + 1 : item - item % rows - rows * (l->num_cols - 1);
    }
    if (l->v_bar && l->v_bar->value != item) {
        tv_scroll_bar_set_value(l->v_bar, item);
    }
    tv_draw_view(&l->view);
}

/**
 * Focuses an item, kept in the list (TListViewer::focusItemNum).
 *
 * @param l     the list
 * @param item  the item, maybe outside
 */
void tv_list_viewer_focus_item(tv_list_viewer_t *l, int item) {
    item = item >= l->range ? l->range - 1 : item;
    item = item < 0 ? 0 : item;
    if (item != l->focused || l->range == 0) {
        focus_item(l, item);
    }
}

/**
 * Sets how many items there are; the focus goes back to the first if it
 * is past the end (TListViewer::setRange).
 *
 * @param l      the list
 * @param range  the number of items
 */
void tv_list_viewer_set_range(tv_list_viewer_t *l, int range) {
    l->range = range;
    if (l->focused >= range) {
        l->focused = 0;
    }
    if (l->v_bar) {
        int page = shown(l) - 1;
        tv_scroll_bar_set_params(l->v_bar, l->focused, 0, range - 1, page < 1 ? 1 : page, 1);
    }
    tv_draw_view(&l->view);
}

/**
 * Tells the owner an item was chosen (TListViewer::selectItem).
 *
 * @param l     the list
 * @param item  the item
 */
static void select_item(tv_list_viewer_t *l, int item) {
    (void)item;
    tv_message(&l->view.owner->view, TV_EV_BROADCAST, TV_CM_LIST_ITEM_SELECTED, l);
}

/**
 * The item under the mouse, or where dragging past an end leads.
 *
 * @param l  the list
 * @param e  a mouse event
 * @return   the item
 */
static int item_at_mouse(const tv_list_viewer_t *l, const tv_event_t *e) {
    tv_point_t at = tv_make_local(&l->view, e->mouse.where);
    if (at.y < 0) {
        return l->focused - 1;
    }
    if (at.y >= l->view.size.y) {
        return l->focused + 1;
    }
    int col = at.x / column_width(l);
    return at.y + l->view.size.y * (col < l->num_cols ? col : l->num_cols - 1) + l->top_item;
}

/**
 * A click: the focus follows the mouse while the button is held; a
 * double click selects the item.
 *
 * @param l  the list
 * @param e  the mouse-down event
 */
static void list_click(tv_list_viewer_t *l, tv_event_t *e) {
    bool twice = e->mouse.double_click;
    do {
        bool in = tv_mouse_in_view(&l->view, e->mouse.where);
        if (in || e->what == TV_EV_MOUSE_AUTO) {
            tv_list_viewer_focus_item(l, item_at_mouse(l, e));
        }
    } while (tv_mouse_event(&l->view, e, TV_EV_MOUSE_MOVE | TV_EV_MOUSE_AUTO));
    if (twice && l->focused < l->range) {
        select_item(l, l->focused);
    }
}

/**
 * The item a key moves the focus to.
 *
 * @param l    the list
 * @param key  the key
 * @param to   receives the item
 * @return     false for a key it does not take
 */
static bool key_item(const tv_list_viewer_t *l, int key, int *to) {
    int rows = l->view.size.y, f = l->focused;
    switch (key) {
    case KEY_UP:
        *to = f - 1;
        break;
    case KEY_DOWN:
        *to = f + 1;
        break;
    case KEY_LEFT:
    case KEY_RIGHT:
        if (l->num_cols == 1) {
            return false;
        }
        *to = key == KEY_LEFT ? f - rows : f + rows;
        break;
    case KEY_PAGE_UP:
        *to = f - shown(l);
        break;
    case KEY_PAGE_DOWN:
        *to = f + shown(l);
        break;
    case KEY_HOME:
        *to = l->top_item;
        break;
    case KEY_END:
        *to = l->top_item + shown(l) - 1;
        break;
    default:
        return false;
    }
    return true;
}

/**
 * Broadcasts: the scroll bars were clicked (the list is selected) or
 * moved (the list follows them).
 *
 * @param l  the list
 * @param e  the broadcast
 */
static void list_broadcast(tv_list_viewer_t *l, const tv_event_t *e) {
    const void *bar = e->message.info;
    if (bar == NULL || (bar != l->v_bar && bar != l->h_bar)) {
        return;
    }
    if (e->message.command == TV_CM_SCROLL_BAR_CLICKED && (l->view.options & TV_OF_SELECTABLE)) {
        tv_select(&l->view);
    } else if (e->message.command == TV_CM_SCROLL_BAR_CHANGED) {
        if (bar == l->v_bar) {
            tv_list_viewer_focus_item(l, l->v_bar->value);
        }
        tv_draw_view(&l->view);
    }
}

/**
 * TListViewer::handleEvent: clicks, keys and the scroll bars.
 *
 * @param v  the list
 * @param e  the event
 */
void tv_list_viewer_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_list_viewer_t *l = (tv_list_viewer_t *)v;
    int               to;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_MOUSE_DOWN) {
        list_click(l, e);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_KEYDOWN && e->key.char_code == ' ' && l->focused < l->range) {
        select_item(l, l->focused);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_KEYDOWN && key_item(l, e->key.key_code, &to)) {
        tv_list_viewer_focus_item(l, to);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_BROADCAST) {
        list_broadcast(l, e);
    }
}

/**
 * TListViewer::getPalette.
 *
 * @param v  the list
 * @return   its palette
 */
static tv_palette_t list_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(list_palette, sizeof list_palette - 1);
}

const tv_vtable_t tv_list_viewer_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TListViewer",
    .draw         = list_draw,
    .handle_event = tv_list_viewer_handle_event,
    .get_palette  = list_get_palette,
};

/**
 * Sets up a list viewer (TListViewer's constructor), empty.
 *
 * @param l         the list, zeroed
 * @param bounds    its place
 * @param num_cols  its columns
 * @param h_bar     its horizontal scroll bar, or NULL
 * @param v_bar     its vertical one, or NULL
 */
void tv_list_viewer_init(tv_list_viewer_t *l, const tv_rect_t *bounds, int num_cols,
                         tv_scroll_bar_t *h_bar, tv_scroll_bar_t *v_bar) {
    tv_view_init(&l->view, bounds);
    l->view.vt = &tv_list_viewer_vtable;
    l->view.options |= TV_OF_FIRST_CLICK | TV_OF_SELECTABLE;
    l->view.event_mask |= TV_EV_BROADCAST;
    l->num_cols = num_cols < 1 ? 1 : num_cols;
    l->h_bar    = h_bar;
    l->v_bar    = v_bar;
    if (v_bar) {
        int page = l->num_cols == 1 ? l->view.size.y - 1 : shown(l);
        tv_scroll_bar_set_params(v_bar, 0, 0, 0, page < 1 ? 1 : page, 1);
    }
    if (h_bar) {
        tv_scroll_bar_set_params(h_bar, 0, 0, l->view.size.x / l->num_cols - 1,
                                 l->view.size.x / l->num_cols, 1);
    }
}

/**
 * A list box's item text.
 *
 * @param l     the list box
 * @param item  the item
 * @return      its text
 */
static const char *list_box_text(tv_list_viewer_t *l, int item) {
    return ((tv_list_box_t *)l)->items[item];
}

/**
 * The data's size: the record.
 *
 * @param v  the list box
 * @return   bytes
 */
static size_t list_box_data_size(tv_view_t *v) {
    (void)v;
    return sizeof(tv_list_box_rec_t);
}

/**
 * Copies the strings and the focused item out.
 *
 * @param v    the list box
 * @param rec  a tv_list_box_rec_t
 */
static void list_box_get_data(tv_view_t *v, void *rec) {
    const tv_list_box_t *lb = (const tv_list_box_t *)v;
    tv_list_box_rec_t   *r  = rec;
    r->items                = lb->items;
    r->count                = lb->list.range;
    r->selection            = lb->list.focused;
}

/**
 * Takes new strings and focuses an item of them.
 *
 * @param v    the list box
 * @param rec  a tv_list_box_rec_t
 */
static void list_box_set_data(tv_view_t *v, const void *rec) {
    tv_list_box_t           *lb = (tv_list_box_t *)v;
    const tv_list_box_rec_t *r  = rec;
    tv_list_box_new_list(lb, r->items, r->count);
    tv_list_viewer_focus_item(&lb->list, r->selection);
}

const tv_vtable_t tv_list_box_vtable = {
    .base      = &tv_list_viewer_vtable,
    .name      = "TListBox",
    .data_size = list_box_data_size,
    .get_data  = list_box_get_data,
    .set_data  = list_box_set_data,
};

/**
 * Gives a list box other strings, focusing the first (TListBox::newList).
 *
 * @param lb     the list box
 * @param items  the strings, which must last while it shows them
 * @param count  how many
 */
void tv_list_box_new_list(tv_list_box_t *lb, const char *const *items, int count) {
    lb->items         = items;
    lb->list.focused  = 0;
    lb->list.top_item = 0;
    tv_list_viewer_set_range(&lb->list, items ? count : 0);
    tv_list_viewer_focus_item(&lb->list, 0);
}

/**
 * Makes a list box (TListBox), empty.
 *
 * @param bounds    its place
 * @param num_cols  its columns
 * @param v_bar     its scroll bar, or NULL
 * @return          the list box, or NULL without memory
 */
tv_list_box_t *tv_list_box_new(const tv_rect_t *bounds, int num_cols, tv_scroll_bar_t *v_bar) {
    tv_list_box_t *lb = tv_alloc_zero(sizeof *lb);
    if (lb) {
        tv_list_viewer_init(&lb->list, bounds, num_cols, NULL, v_bar);
        lb->list.view.vt  = &tv_list_box_vtable;
        lb->list.get_text = list_box_text;
    }
    return lb;
}
