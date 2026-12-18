/*
 * TStatusLine: the bottom row, with the keys that work now ("~F1~ Help")
 * and a hint. Which keys show depends on the help context of the view
 * that has the focus: each definition covers a range of contexts. The
 * program gives it every key first (input.c), so its keys work wherever
 * the focus is; a click on an item sends its command too.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

/* cpStatusLine: normal, disabled, shortcut; selected normal, disabled,
 * shortcut. */
static const char status_palette[] = "\x02\x03\x04\x05\x06\x07";

#define HINT_SEPARATOR "\xB3 "

/**
 * Makes a status line item (TStatusItem).
 *
 * @param text      its text, with ~ around the key's name; NULL for a key
 *                  that works but does not show
 * @param key_code  the key
 * @param command   the command it sends
 * @param next      the items after it, or NULL
 * @return          the item, or NULL without memory
 */
tv_status_item_t *tv_status_item(const char *text, int key_code, uint16_t command,
                                 tv_status_item_t *next) {
    tv_status_item_t *item = tv_alloc_zero(sizeof *item);
    if (item) {
        item->text     = text;
        item->key_code = key_code;
        item->command  = command;
        item->next     = next;
    }
    return item;
}

/**
 * Makes a status line definition (TStatusDef): the items shown while the
 * focused view's help context is in a range.
 *
 * @param min    the range's first context
 * @param max    its last
 * @param items  the items
 * @param next   the definitions after it, or NULL
 * @return       the definition, or NULL without memory
 */
tv_status_def_t *tv_status_def(uint16_t min, uint16_t max, tv_status_item_t *items,
                               tv_status_def_t *next) {
    tv_status_def_t *def = tv_alloc_zero(sizeof *def);
    if (def) {
        def->min   = min;
        def->max   = max;
        def->items = items;
        def->next  = next;
    }
    return def;
}

/**
 * The colours of an item: by whether it is pressed and whether its
 * command is enabled.
 *
 * @param v         the status line
 * @param item      the item
 * @param selected  the item the mouse presses, or NULL
 * @param shortcut  receives the shortcut's colours
 * @return          the text's colours
 */
static tv_color_t item_colors(const tv_view_t *v, const tv_status_item_t *item,
                              const tv_status_item_t *selected, tv_color_t *shortcut) {
    bool on   = item == selected;
    int  text = on ? 4 : 1, key = on ? 6 : 3;
    if (!tv_command_enabled(item->command)) {
        text = key = on ? 5 : 2;
    }
    *shortcut = tv_get_color(v, key);
    return tv_get_color(v, text);
}

/**
 * Copies a hint, as much of it as a row can show.
 *
 * @param out   where to: TV_MAX_VIEW_WIDTH + 1 characters
 * @param hint  the hint, or NULL for none
 */
static void copy_hint(char *out, const char *hint) {
    size_t n = 0;
    while (hint && hint[n] && n < TV_MAX_VIEW_WIDTH) {
        out[n] = hint[n];
        n++;
    }
    out[n] = 0;
}

/**
 * Whether the hint is not the one last drawn, in as much as a row can
 * show.
 *
 * @param s  the status line
 * @return   true if it changed
 */
static bool hint_changed(tv_status_line_t *s) {
    char now[sizeof s->shown_hint];
    copy_hint(now, s->hint ? s->hint(s, s->help_ctx) : NULL);
    return strcmp(now, s->shown_hint) != 0;
}

/**
 * Draws the items, one of them pressed, and the hint after them
 * (TStatusLine::drawSelect).
 *
 * @param v         the status line
 * @param selected  the item shown pressed, or NULL
 */
static void draw_select(tv_view_t *v, const tv_status_item_t *selected) {
    tv_status_line_t *s      = (tv_status_line_t *)v;
    tv_color_t        normal = tv_get_color(v, 1);
    tv_draw_buffer_t  b;
    tv_move_char(&b, 0, ' ', normal, v->size.x);

    int i = 0;
    for (const tv_status_item_t *t = s->items; t; t = t->next) {
        if (!t->text) {
            continue;
        }
        int len = (int)tv_cstr_len(t->text);
        if (i + len < v->size.x) {
            tv_color_t key, color = item_colors(v, t, selected, &key);
            tv_move_char(&b, i, ' ', color, len + 2);
            tv_move_cstr(&b, i + 1, t->text, color, key);
        }
        i += len + 2;
    }

    const char *hint = s->hint ? s->hint(s, s->help_ctx) : "";
    copy_hint(s->shown_hint, hint);
    if (hint && hint[0] && i < v->size.x - 2) {
        i += tv_move_str(&b, i, HINT_SEPARATOR, normal);
        tv_move_str(&b, i, hint, normal);
    }
    tv_write_line(v, 0, 0, v->size.x, 1, &b);
}

/**
 * TStatusLine::draw: the items and the hint.
 *
 * @param v  the status line
 */
static void status_draw(tv_view_t *v) {
    draw_select(v, ((tv_status_line_t *)v)->pressed);
}

/**
 * The item at a place on the status line (itemMouseIsIn).
 *
 * @param s      the status line
 * @param mouse  the place, in the status line
 * @return       the item, or NULL
 */
static tv_status_item_t *item_at(const tv_status_line_t *s, tv_point_t mouse) {
    if (mouse.y != 0) {
        return NULL;
    }
    int i = 0;
    for (tv_status_item_t *t = s->items; t; t = t->next) {
        if (t->text) {
            int k = i + (int)tv_cstr_len(t->text) + 2;
            if (mouse.x >= i && mouse.x < k) {
                return t;
            }
            i = k;
        }
    }
    return NULL;
}

/**
 * Follows the mouse while its button is down: the item under it shows
 * pressed; letting go on one sends its command.
 *
 * @param s  the status line
 * @param e  the mouse-down event
 */
static void track_mouse(tv_status_line_t *s, tv_event_t *e) {
    tv_view_t *v = &s->view;
    do {
        s->pressed = item_at(s, tv_make_local(v, e->mouse.where));
        tv_draw_view(v);
    } while (tv_mouse_event(v, e, TV_EV_MOUSE_MOVE));

    const tv_status_item_t *t = s->pressed;
    s->pressed                = NULL;
    if (t && tv_command_enabled(t->command)) {
        tv_event_t c      = { .what = TV_EV_COMMAND };
        c.message.command = t->command;
        tv_put_event(v, &c);
    }
}

/**
 * TStatusLine::handleEvent: clicks on items, keys of items (turned into
 * their commands in place), and redrawing when commands change.
 *
 * @param v  the status line
 * @param e  the event
 */
static void status_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_status_line_t *s = (tv_status_line_t *)v;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_MOUSE_DOWN) {
        track_mouse(s, e);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_KEYDOWN) {
        for (const tv_status_item_t *t = s->items; t; t = t->next) {
            if (e->key.key_code == t->key_code && tv_command_enabled(t->command)) {
                e->what            = TV_EV_COMMAND;
                e->message.command = t->command;
                e->message.info    = NULL;
                return;
            }
        }
    } else if (e->what == TV_EV_BROADCAST && e->message.command == TV_CM_COMMAND_SET_CHANGED) {
        tv_draw_view(v);
    }
}

/**
 * TStatusLine::getPalette: the status line colours.
 *
 * @param v  the status line
 * @return   its palette
 */
static tv_palette_t status_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(status_palette, sizeof status_palette - 1);
}

/**
 * TStatusLine::shutDown: frees the definitions and their items.
 *
 * @param v  the status line
 */
static void status_shutdown(tv_view_t *v) {
    tv_status_def_t *def = ((tv_status_line_t *)v)->defs;
    while (def) {
        tv_status_def_t  *next = def->next;
        tv_status_item_t *item = def->items;
        while (item) {
            tv_status_item_t *after = item->next;
            tv_free(item);
            item = after;
        }
        tv_free(def);
        def = next;
    }
}

const tv_vtable_t tv_status_line_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TStatusLine",
    .draw         = status_draw,
    .handle_event = status_handle_event,
    .get_palette  = status_get_palette,
    .shutdown     = status_shutdown,
};

/**
 * Shows the items for the focused view's help context, when that changed
 * (TStatusLine::update), and the hint, when that changed; the program
 * calls it when it is idle.
 *
 * @param s  the status line
 */
void tv_status_line_update(tv_status_line_t *s) {
    const tv_view_t *top = tv_top_view(&s->view);
    uint16_t         ctx = top ? tv_get_help_ctx(top) : TV_HC_NO_CONTEXT;
    if (s->items && ctx == s->help_ctx) {
        if (hint_changed(s)) {
            tv_draw_view(&s->view);
        }
        return;
    }
    s->help_ctx = ctx;

    tv_status_def_t *def = s->defs;
    while (def && (ctx < def->min || ctx > def->max)) {
        def = def->next;
    }
    s->items = def ? def->items : NULL;
    tv_draw_view(&s->view);
}

/**
 * Makes a status line (TStatusLine's constructor): one row, as wide as
 * its owner grows.
 *
 * @param bounds  its row in the program
 * @param defs    its definitions, which it frees
 * @return        the status line, or NULL without memory
 */
tv_status_line_t *tv_status_line_new(const tv_rect_t *bounds, tv_status_def_t *defs) {
    tv_status_line_t *s = tv_alloc_zero(sizeof *s);
    if (!s) {
        return NULL;
    }
    tv_view_init(&s->view, bounds);
    s->view.vt        = &tv_status_line_vtable;
    s->view.grow_mode = TV_GF_GROW_LO_Y | TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    s->view.options |= TV_OF_PRE_PROCESS;
    s->view.event_mask |= TV_EV_BROADCAST;
    s->defs = defs;
    tv_status_line_update(s);
    return s;
}
