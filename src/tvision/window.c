/*
 * TWindow: a group with a frame, a title and a number, which can be moved,
 * sized, zoomed and closed. A selected window is active: its frame shows
 * so, and the window commands (TV_CM_CLOSE, TV_CM_ZOOM, TV_CM_RESIZE,
 * TV_CM_NEXT, TV_CM_PREV) are enabled. TAB and SHIFT+TAB move the focus
 * between its views; ALT and its number select it.
 */
#include "tvision/tvision.h"

#define MIN_WIDTH  16 /* minWinSize */
#define MIN_HEIGHT 6

/* The palettes of blue, cyan and grey windows: frame passive and active,
 * frame icons, scroll bar page and controls, scroller normal and
 * selected, reserved. */
static const char *const window_palettes[] = {
    "\x08\x09\x0A\x0B\x0C\x0D\x0E\x0F",
    "\x10\x11\x12\x13\x14\x15\x16\x17",
    "\x18\x19\x1A\x1B\x1C\x1D\x1E\x1F",
};

/**
 * TWindow::getPalette: blue, cyan or grey, as the window's palette says.
 *
 * @param v  the window
 * @return   its palette
 */
static tv_palette_t window_get_palette(const tv_view_t *v) {
    int p = ((const tv_window_t *)v)->palette;
    return tv_palette(window_palettes[p], 8);
}

/**
 * TWindow::sizeLimits: at least 16 by 6.
 *
 * @param v    the window
 * @param min  receives the smallest size
 * @param max  receives the largest
 */
static void window_size_limits(tv_view_t *v, tv_point_t *min, tv_point_t *max) {
    tv_view_size_limits(v, min, max);
    *min = tv_point(MIN_WIDTH, MIN_HEIGHT);
}

/**
 * TWindow::setState: a window selected is active, and enables the window
 * commands; one no longer selected disables them.
 *
 * @param v       the window
 * @param state   a TV_SF_* flag
 * @param enable  set it, or clear it
 */
void tv_window_set_state(tv_view_t *v, uint16_t state, bool enable) {
    const tv_window_t *w = (const tv_window_t *)v;
    tv_group_set_state(v, state, enable);
    if (!(state & TV_SF_SELECTED)) {
        return;
    }
    tv_set_state(v, TV_SF_ACTIVE, enable);

    uint16_t commands[5];
    size_t   n    = 0;
    commands[n++] = TV_CM_NEXT;
    commands[n++] = TV_CM_PREV;
    if (w->flags & (TV_WF_MOVE | TV_WF_GROW)) {
        commands[n++] = TV_CM_RESIZE;
    }
    if (w->flags & TV_WF_CLOSE) {
        commands[n++] = TV_CM_CLOSE;
    }
    if (w->flags & TV_WF_ZOOM) {
        commands[n++] = TV_CM_ZOOM;
    }
    (enable ? tv_enable_commands : tv_disable_commands)(commands, n);
}

/**
 * Closes a window, if it agrees (TWindow::close).
 *
 * @param w  the window
 */
void tv_window_close(tv_window_t *w) {
    if (tv_valid(&w->group.view, TV_CM_CLOSE)) {
        w->frame = NULL;
        tv_destroy(&w->group.view);
    }
}

/**
 * Zooms a window to its largest size, or back to where it was
 * (TWindow::zoom).
 *
 * @param w  the window
 */
void tv_window_zoom(tv_window_t *w) {
    tv_view_t *v = &w->group.view;
    tv_point_t min, max;
    tv_size_limits(v, &min, &max);
    if (v->size.x != max.x || v->size.y != max.y) {
        w->zoom_rect = tv_get_bounds(v);
        tv_locate(v, tv_rect(0, 0, max.x, max.y));
    } else {
        tv_locate(v, w->zoom_rect);
    }
}

/**
 * Whether a window command is meant for this window: it names it, or no
 * window at all.
 *
 * @param v  the window
 * @param e  the command
 * @return   true if it is
 */
static bool for_me(const tv_view_t *v, const tv_event_t *e) {
    return e->message.info == NULL || e->message.info == v;
}

/**
 * The window commands: sizing with the keys, closing (a modal window is
 * cancelled instead), zooming.
 *
 * @param w  the window
 * @param e  the command event
 */
static void window_command(tv_window_t *w, tv_event_t *e) {
    tv_view_t *v       = &w->group.view;
    uint16_t   command = e->message.command;
    if (command == TV_CM_RESIZE && (w->flags & (TV_WF_MOVE | TV_WF_GROW))) {
        tv_rect_t  limits = tv_get_extent(&v->owner->view);
        tv_point_t min, max;
        tv_size_limits(v, &min, &max);
        tv_clear_event(v, e);
        tv_drag_view(v, e, (uint8_t)(v->drag_mode | (w->flags & (TV_WF_MOVE | TV_WF_GROW))),
                     &limits, min, max);
    } else if (command == TV_CM_CLOSE && (w->flags & TV_WF_CLOSE) && for_me(v, e)) {
        tv_clear_event(v, e);
        if (v->state & TV_SF_MODAL) {
            tv_event_t cancel      = { .what = TV_EV_COMMAND };
            cancel.message.command = TV_CM_CANCEL;
            tv_put_event(v, &cancel);
        } else {
            tv_window_close(w);
        }
    } else if (command == TV_CM_ZOOM && (w->flags & TV_WF_ZOOM) && for_me(v, e)) {
        tv_clear_event(v, e);
        tv_window_zoom(w);
    }
}

/**
 * TWindow::handleEvent: its views first, then the window commands, TAB
 * and SHIFT+TAB, and selecting it by its number.
 *
 * @param v  the window
 * @param e  the event
 */
void tv_window_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_window_t *w = (tv_window_t *)v;
    tv_group_handle_event(v, e);

    if (e->what == TV_EV_COMMAND) {
        window_command(w, e);
    } else if (e->what == TV_EV_KEYDOWN
               && (e->key.key_code == KEY_TAB || e->key.key_code == KEY_SHIFT_TAB)) {
        tv_focus_next(&w->group, e->key.key_code == KEY_SHIFT_TAB);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_BROADCAST && e->message.command == TV_CM_SELECT_WINDOW_NUM
               && (uintptr_t)e->message.info == (uintptr_t)w->number
               && (v->options & TV_OF_SELECTABLE)) {
        tv_select(v);
        tv_clear_event(v, e);
    }
}

/**
 * TWindow::shutDown: frees the title, then the views.
 *
 * @param v  the window
 */
void tv_window_shutdown(tv_view_t *v) {
    tv_window_t *w = (tv_window_t *)v;
    tv_free(w->title);
    w->title = NULL;
    w->frame = NULL;
    tv_group_shutdown(v);
}

const tv_vtable_t tv_window_vtable = {
    .base         = &tv_group_vtable,
    .name         = "TWindow",
    .handle_event = tv_window_handle_event,
    .get_palette  = window_get_palette,
    .set_state    = tv_window_set_state,
    .size_limits  = window_size_limits,
    .shutdown     = tv_window_shutdown,
};

/**
 * Sets up a window (TWindow's constructor): blue, with a shadow, all
 * four abilities, its frame inside it, growing with its owner.
 *
 * @param w       the window, its memory set to 0
 * @param bounds  its place in its owner-to-be
 * @param title   its title, copied; NULL for none
 * @param number  1 to 9 to select it with ALT, or TV_WN_NO_NUMBER
 */
void tv_window_init(tv_window_t *w, const tv_rect_t *bounds, const char *title, int number) {
    tv_group_init(&w->group, bounds);
    tv_view_t *v = &w->group.view;
    v->vt        = &tv_window_vtable;
    v->state |= TV_SF_SHADOW;
    v->options |= TV_OF_SELECTABLE | TV_OF_TOP_SELECT;
    v->grow_mode = TV_GF_GROW_ALL | TV_GF_GROW_REL;
    w->flags     = TV_WF_MOVE | TV_WF_GROW | TV_WF_CLOSE | TV_WF_ZOOM;
    w->zoom_rect = tv_get_bounds(v);
    w->number    = number;
    w->palette   = TV_WP_BLUE_WINDOW;
    w->title     = tv_strdup(title);

    tv_rect_t extent = tv_get_extent(v);
    w->frame         = tv_frame_new(&extent);
    tv_insert(&w->group, w->frame);
}

/**
 * Makes a window.
 *
 * @param bounds  its place in its owner-to-be
 * @param title   its title, copied
 * @param number  its number, or TV_WN_NO_NUMBER
 * @return        the window, or NULL without memory
 */
tv_window_t *tv_window_new(const tv_rect_t *bounds, const char *title, int number) {
    tv_window_t *w = tv_alloc_zero(sizeof *w);
    if (w) {
        tv_window_init(w, bounds, title, number);
    }
    return w;
}

/**
 * Gives a window another title.
 *
 * @param w      the window
 * @param title  the title, copied
 */
void tv_window_set_title(tv_window_t *w, const char *title) {
    tv_free(w->title);
    w->title = tv_strdup(title);
    tv_draw_view(&w->group.view);
}

/**
 * The part of a window inside its frame, for the views put into it.
 *
 * @param w  the window
 * @return   that rectangle, in the window
 */
tv_rect_t tv_window_interior(const tv_window_t *w) {
    tv_rect_t r = tv_get_extent(&w->group.view);
    tv_rect_grow(&r, -1, -1);
    return r;
}
