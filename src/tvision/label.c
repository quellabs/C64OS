/*
 * TLabel: a text naming another view, such as an input line. A click on
 * it, or ALT with its letter (the letter alone when nobody takes it),
 * gives that view the focus; it shows brighter while the view has it.
 */
#include "tvision/tvision.h"

/* cpLabel: normal, selected, shortcut, selected shortcut. */
static const char label_palette[] = "\x07\x08\x09\x09";

/**
 * TLabel::draw: the text from the second column, bright while its view
 * has the focus.
 *
 * @param v  the label
 */
static void label_draw(tv_view_t *v) {
    const tv_label_t *l     = (const tv_label_t *)v;
    tv_color_t        color = tv_get_color(v, l->light ? 2 : 1);
    tv_draw_buffer_t  b;
    tv_move_char(&b, 0, ' ', color, v->size.x);
    if (l->text) {
        tv_move_cstr(&b, 1, l->text, color, tv_get_color(v, l->light ? 4 : 3));
    }
    tv_write_line(v, 0, 0, v->size.x, 1, &b);
}

/**
 * Gives the labelled view the focus, if it takes it.
 *
 * @param l  the label
 */
static void focus_link(const tv_label_t *l) {
    if (l->link && (l->link->options & TV_OF_SELECTABLE)) {
        tv_focus(l->link);
    }
}

/**
 * Whether a key is the label's: ALT and its letter, or the letter alone
 * after the focused view left it.
 *
 * @param l  the label
 * @param e  the key event
 * @return   true if it is
 */
static bool label_key(const tv_label_t *l, const tv_event_t *e) {
    char hot   = l->text ? tv_hot_key(l->text) : 0;
    int  ch    = e->key.char_code;
    int  upper = ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
    if (!hot) {
        return false;
    }
    return e->key.key_code == KEY_ALT(hot)
           || (l->view.owner->phase == TV_PH_POST_PROCESS && upper == hot);
}

/**
 * TLabel::handleEvent: a click or its key focuses its view; it follows
 * that view getting and losing the focus.
 *
 * @param v  the label
 * @param e  the event
 */
static void label_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_label_t *l = (tv_label_t *)v;
    tv_view_handle_event(v, e);
    if (e->what == TV_EV_MOUSE_DOWN || (e->what == TV_EV_KEYDOWN && label_key(l, e))) {
        focus_link(l);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_BROADCAST && l->link
               && (e->message.command == TV_CM_RECEIVED_FOCUS
                   || e->message.command == TV_CM_RELEASED_FOCUS)) {
        l->light = (l->link->state & TV_SF_FOCUSED) != 0;
        tv_draw_view(v);
    }
}

/**
 * TLabel::getPalette.
 *
 * @param v  the label
 * @return   its palette
 */
static tv_palette_t label_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(label_palette, sizeof label_palette - 1);
}

/**
 * Frees the text.
 *
 * @param v  the label
 */
static void label_shutdown(tv_view_t *v) {
    tv_free(((tv_label_t *)v)->text);
}

const tv_vtable_t tv_label_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TLabel",
    .draw         = label_draw,
    .handle_event = label_handle_event,
    .get_palette  = label_get_palette,
    .shutdown     = label_shutdown,
};

/**
 * Makes a label for a view.
 *
 * @param bounds  its place: one row
 * @param text    its text, with ~ around its letter
 * @param link    the view it names
 * @return        the label, or NULL without memory
 */
tv_view_t *tv_label_new(const tv_rect_t *bounds, const char *text, tv_view_t *link) {
    tv_label_t *l = tv_alloc_zero(sizeof *l);
    if (!l) {
        return NULL;
    }
    tv_view_init(&l->view, bounds);
    l->view.vt = &tv_label_vtable;
    l->view.options |= TV_OF_PRE_PROCESS | TV_OF_POST_PROCESS;
    l->view.event_mask |= TV_EV_BROADCAST;
    l->text = tv_strdup(text);
    l->link = link;
    return &l->view;
}
