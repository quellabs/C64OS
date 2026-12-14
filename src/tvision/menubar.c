/*
 * TMenuBar, the menu across the top row, and TMenuBox, a menu in a framed
 * box with a shadow that opens below the bar or beside another box. Both
 * draw their items in the menu colours: the current one in the selection
 * colour, disabled ones greyed, the letters that choose them in the
 * shortcut colour; a box shows each item's key at the right and a
 * triangle for a submenu.
 */
#include "tvision/tvision.h"

/* cpMenuView: normal, disabled, shortcut; selected normal, disabled,
 * shortcut. */
static const char menu_palette[] = "\x02\x03\x04\x05\x06\x07";

#define SUB_MENU_MARK '\x10' /* a triangle pointing right */

/**
 * TMenuView::getPalette: the menu colours.
 *
 * @param v  the menu
 * @return   its palette
 */
static tv_palette_t menu_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(menu_palette, sizeof menu_palette - 1);
}

/**
 * The colours of an item: text and shortcut, by whether it is current and
 * whether it is disabled.
 *
 * @param m         the menu
 * @param item      the item
 * @param shortcut  receives the shortcut's colours
 * @return          the text's colours
 */
static tv_color_t item_colors(const tv_menu_view_t *m, const tv_menu_item_t *item,
                              tv_color_t *shortcut) {
    bool selected = item == m->current;
    int  text     = selected ? 4 : 1;
    int  key      = selected ? 6 : 3;
    if (item->disabled) {
        text = key = selected ? 5 : 2;
    }
    *shortcut = tv_get_color(&m->view, key);
    return tv_get_color(&m->view, text);
}

/**
 * TMenuBar::draw: the items side by side, each with a space either side,
 * and the style's separator between them.
 *
 * @param v  the menu bar
 */
static void menu_bar_draw(tv_view_t *v) {
    const tv_menu_view_t *m      = (const tv_menu_view_t *)v;
    tv_color_t            normal = tv_get_color(v, 1);
    char                  sep    = tv_style()->separator;
    tv_draw_buffer_t      b;
    tv_move_char(&b, 0, ' ', normal, v->size.x);

    int x = 1;
    for (const tv_menu_item_t *p = m->menu ? m->menu->items : NULL; p; p = p->next) {
        if (!p->name) {
            continue;
        }
        if (sep && x > 1 && x < v->size.x) {
            tv_move_char(&b, x++, sep, normal, 1);
        }
        int len = (int)tv_cstr_len(p->name);
        if (x + len < v->size.x) {
            tv_color_t key, color = item_colors(m, p, &key);
            tv_move_char(&b, x, ' ', color, len + 2);
            tv_move_cstr(&b, x + 1, p->name, color, key);
        }
        x += len + 2;
    }
    tv_write_line(v, 0, 0, v->size.x, 1, &b);
}

/**
 * TMenuBar::shutDown: frees its menu.
 *
 * @param v  the menu bar
 */
static void menu_bar_shutdown(tv_view_t *v) {
    tv_menu_free(((tv_menu_view_t *)v)->menu);
}

const tv_vtable_t tv_menu_view_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TMenuView",
    .handle_event = tv_menu_view_handle_event,
    .get_palette  = menu_get_palette,
    .execute      = tv_menu_view_execute,
};

const tv_vtable_t tv_menu_bar_vtable = {
    .base     = &tv_menu_view_vtable,
    .name     = "TMenuBar",
    .draw     = menu_bar_draw,
    .shutdown = menu_bar_shutdown,
};

/**
 * Makes a menu bar (TMenuBar's constructor): one row, as wide as its
 * owner grows, seeing keys before the focused view.
 *
 * @param bounds  its row in the program
 * @param menu    its menu, which it frees
 * @return        the menu bar, or NULL without memory
 */
tv_menu_view_t *tv_menu_bar_new(const tv_rect_t *bounds, tv_menu_t *menu) {
    tv_menu_view_t *m = tv_alloc_zero(sizeof *m);
    if (!m) {
        tv_menu_free(menu);
        return NULL;
    }
    tv_view_init(&m->view, bounds);
    m->view.vt        = &tv_menu_bar_vtable;
    m->view.grow_mode = TV_GF_GROW_HI_X;
    m->view.options |= TV_OF_PRE_PROCESS;
    m->view.event_mask |= TV_EV_BROADCAST;
    m->menu = menu;
    return m;
}

/**
 * Fills a buffer with one line of a box: its frame characters, with a
 * space outside them either side, or on the box's edge in a style that
 * puts them there (the space then inside them, in the fill colours).
 *
 * @param v      the box
 * @param b      the buffer
 * @param chars  left, middle and right
 * @param frame  the frame's colours
 * @param fill   the middle's colours
 */
static void box_line(const tv_view_t *v, tv_draw_buffer_t *b, const char *chars, tv_color_t frame,
                     tv_color_t fill) {
    if (tv_style()->box_frame_edge) {
        tv_move_char(b, 0, chars[0], frame, 1);
        tv_move_char(b, 1, chars[1], fill, v->size.x - 2);
        tv_move_char(b, v->size.x - 1, chars[2], frame, 1);
        return;
    }
    tv_move_char(b, 0, ' ', frame, v->size.x);
    tv_put_char(b, 1, chars[0]);
    tv_move_char(b, 2, chars[1], fill, v->size.x - 4);
    tv_put_char(b, v->size.x - 2, chars[2]);
}

/**
 * Draws one item's row of a box: its name, and its key or a submenu's
 * triangle at the right.
 *
 * @param m     the box
 * @param b     the buffer
 * @param item  the item
 */
static void box_item(const tv_menu_view_t *m, tv_draw_buffer_t *b, const tv_menu_item_t *item) {
    const tv_view_t *v      = &m->view;
    tv_color_t       normal = tv_get_color(v, 1);
    if (!item->name) {
        box_line(v, b, "\xC3\xC4\xB4", normal, normal);
        return;
    }
    tv_color_t key, color = item_colors(m, item, &key);
    box_line(v, b, "\xB3 \xB3", normal, color);
    tv_move_cstr(b, 3, item->name, color, key);
    if (item->sub_menu) {
        tv_put_char(b, v->size.x - 4, SUB_MENU_MARK);
    } else if (item->param) {
        tv_move_str(b, v->size.x - 3 - (int)tv_cstr_len(item->param), item->param, color);
    }
}

/**
 * TMenuBox::draw: the frame, and the items one per row.
 *
 * @param v  the box
 */
static void menu_box_draw(tv_view_t *v) {
    const tv_menu_view_t *m      = (const tv_menu_view_t *)v;
    tv_color_t            normal = tv_get_color(v, 1);
    tv_draw_buffer_t      b;
    int                   y = 0;

    box_line(v, &b, "\xDA\xC4\xBF", normal, normal);
    tv_write_line(v, 0, y++, v->size.x, 1, &b);
    for (const tv_menu_item_t *p = m->menu->items; p; p = p->next) {
        box_item(m, &b, p);
        tv_write_line(v, 0, y++, v->size.x, 1, &b);
    }
    box_line(v, &b, "\xC0\xC4\xD9", normal, normal);
    tv_write_line(v, 0, y, v->size.x, 1, &b);
}

const tv_vtable_t tv_menu_box_vtable = {
    .base = &tv_menu_view_vtable,
    .name = "TMenuBox",
    .draw = menu_box_draw,
};

/**
 * The size a box needs for its menu: the widest item, its key and the
 * frame; a row per item and the frame (TMenuBox's getRect).
 *
 * @param menu  the menu
 * @return      width and height
 */
static tv_point_t box_size(const tv_menu_t *menu) {
    tv_point_t size = tv_point(10, 2);
    for (const tv_menu_item_t *p = menu->items; p; p = p->next) {
        if (p->name) {
            int w = (int)tv_cstr_len(p->name) + 6;
            w += p->sub_menu ? 3 : p->param ? (int)tv_cstr_len(p->param) + 2 : 0;
            size.x = w > size.x ? w : size.x;
        }
        size.y++;
    }
    return size;
}

/**
 * Makes a menu box at the top left of an area, or moved up and left so it
 * fits in it (TMenuBox's constructor).
 *
 * @param bounds  the area: from where it opens to its owner's far corner
 * @param menu    its menu, which stays the menu bar's
 * @param parent  the menu it opens from
 * @return        the box, or NULL without memory
 */
tv_menu_view_t *tv_menu_box_new(const tv_rect_t *bounds, tv_menu_t *menu, tv_menu_view_t *parent) {
    tv_point_t size = box_size(menu);
    tv_rect_t  r    = *bounds;
    if (r.a.x + size.x < r.b.x) {
        r.b.x = r.a.x + size.x;
    } else {
        r.a.x = r.b.x - size.x;
    }
    if (r.a.y + size.y < r.b.y) {
        r.b.y = r.a.y + size.y;
    } else {
        r.a.y = r.b.y - size.y;
    }

    tv_menu_view_t *m = tv_alloc_zero(sizeof *m);
    if (m) {
        tv_view_init(&m->view, &r);
        m->view.vt = &tv_menu_box_vtable;
        m->view.state |= TV_SF_SHADOW;
        m->view.options |= TV_OF_PRE_PROCESS;
        m->view.event_mask |= TV_EV_BROADCAST;
        m->menu        = menu;
        m->parent_menu = parent;
    }
    return m;
}
