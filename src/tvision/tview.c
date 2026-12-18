/*
 * TView's own behaviour: its table, its place and size, its state, its
 * cursor, and how it is selected and put in front of others.
 */
#include "tvision/tvision.h"

#define MAX_SIZE 0x7FFF

/**
 * TView::draw: fills the view with spaces in its first colour.
 *
 * @param v  the view
 */
void tv_view_draw(tv_view_t *v) {
    tv_draw_buffer_t b;
    tv_move_char(&b, 0, ' ', tv_get_color(v, 1), v->size.x);
    tv_write_line(v, 0, 0, v->size.x, v->size.y, &b);
}

/**
 * TView::handleEvent: a click on a selectable view selects it, and is
 * used up by that unless the view takes the first click too.
 *
 * @param v  the view
 * @param e  the event
 */
void tv_view_handle_event(tv_view_t *v, tv_event_t *e) {
    if (e->what != TV_EV_MOUSE_DOWN) {
        return;
    }
    bool selectable = (v->options & TV_OF_SELECTABLE) != 0;
    if (selectable && !(v->state & (TV_SF_SELECTED | TV_SF_DISABLED))) {
        tv_select(v);
        if (!(v->options & TV_OF_FIRST_CLICK)) {
            tv_clear_event(v, e);
        }
    }
}

/**
 * TView::getPalette: none.
 *
 * @param v  the view
 * @return   an empty palette
 */
tv_palette_t tv_view_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette("", 0);
}

/**
 * TView::setState: sets the flag, and tells the owner and the screen what
 * follows from it.
 *
 * @param v       the view
 * @param state   a TV_SF_* flag
 * @param enable  set it, or clear it
 */
void tv_view_set_state(tv_view_t *v, uint16_t state, bool enable) {
    /* The view is drawn again, shown or hidden, unless only its cursor
     * changed: its place before and after (a shadow may come or go). The
     * cursor is put again in any case. */
    bool redraw = (state & ~(TV_SF_CURSOR_VIS | TV_SF_CURSOR_INS)) != 0;
    if (redraw) {
        tv_mark_view(v);
    }
    v->state = enable ? (uint16_t)(v->state | state) : (uint16_t)(v->state & ~state);
    if (redraw) {
        tv_mark_view(v);
    }
    tv_screen.cursor_moved = true;
    if (!v->owner) {
        return;
    }

    /* A view shown or hidden changes what the owner's selection can be. */
    tv_view_t *owner = &v->owner->view;
    if (state == TV_SF_VISIBLE) {
        if (owner->state & TV_SF_EXPOSED) {
            tv_set_state(v, TV_SF_EXPOSED, enable);
        }
        if (v->options & TV_OF_SELECTABLE) {
            tv_reset_current(v->owner);
        }
    } else if (state == TV_SF_FOCUSED) {
        uint16_t command = enable ? TV_CM_RECEIVED_FOCUS : TV_CM_RELEASED_FOCUS;
        tv_message(owner, TV_EV_BROADCAST, command, v);
    }
}

/**
 * TView::changeBounds: takes the new place and size.
 *
 * @param v       the view
 * @param bounds  its place in its owner
 */
void tv_view_change_bounds(tv_view_t *v, const tv_rect_t *bounds) {
    tv_set_bounds(v, bounds);
    tv_draw_view(v);
}

/**
 * TView::sizeLimits: from nothing up to the owner's size.
 *
 * @param v    the view
 * @param min  receives the smallest
 * @param max  receives the largest
 */
void tv_view_size_limits(tv_view_t *v, tv_point_t *min, tv_point_t *max) {
    *min = tv_point(0, 0);
    *max = v->owner ? v->owner->view.size : tv_point(MAX_SIZE, MAX_SIZE);
}

/**
 * TView::valid: agrees to everything.
 *
 * @param v        the view
 * @param command  the command
 * @return         true
 */
bool tv_view_valid(tv_view_t *v, uint16_t command) {
    (void)v;
    (void)command;
    return true;
}

/**
 * TView::endModal: ends the modal view the program runs.
 *
 * @param v        the view
 * @param command  what execute gives back
 */
void tv_view_end_modal(tv_view_t *v, uint16_t command) {
    tv_view_t *top = tv_top_view(v);
    if (top && top != v) {
        tv_end_modal(top, command);
    }
}

/**
 * TView::shutDown: nothing to free.
 *
 * @param v  the view
 */
static void view_shutdown(tv_view_t *v) {
    (void)v;
}

/**
 * TView::dataSize: no data.
 *
 * @param v  the view
 * @return   0
 */
static size_t view_data_size(tv_view_t *v) {
    (void)v;
    return 0;
}

/**
 * TView::getData and setData: no data to move.
 *
 * @param v    the view
 * @param rec  the record
 */
static void view_no_data(tv_view_t *v, void *rec) {
    (void)v;
    (void)rec;
}

/**
 * TView::setData: no data to take.
 *
 * @param v    the view
 * @param rec  the record
 */
static void view_set_no_data(tv_view_t *v, const void *rec) {
    (void)v;
    (void)rec;
}

/**
 * TView::execute: a plain view is not modal.
 *
 * @param v  the view
 * @return   TV_CM_CANCEL
 */
static uint16_t view_execute(tv_view_t *v) {
    (void)v;
    return TV_CM_CANCEL;
}

const tv_vtable_t tv_view_vtable = {
    .base          = NULL,
    .name          = "TView",
    .draw          = tv_view_draw,
    .handle_event  = tv_view_handle_event,
    .get_palette   = tv_view_get_palette,
    .set_state     = tv_view_set_state,
    .change_bounds = tv_view_change_bounds,
    .size_limits   = tv_view_size_limits,
    .valid         = tv_view_valid,
    .shutdown      = view_shutdown,
    .data_size     = view_data_size,
    .get_data      = view_no_data,
    .set_data      = view_set_no_data,
    .end_modal     = tv_view_end_modal,
    .execute       = view_execute,
};

/**
 * Sets up a view (TView's constructor): visible, at its bounds, taking
 * clicks, keys and commands.
 *
 * @param v       the view, its memory set to 0
 * @param bounds  its place in its owner-to-be
 */
void tv_view_init(tv_view_t *v, const tv_rect_t *bounds) {
    v->vt         = &tv_view_vtable;
    v->state      = TV_SF_VISIBLE;
    v->drag_mode  = TV_DM_LIMIT_LO_Y;
    v->event_mask = TV_EV_MOUSE_DOWN | TV_EV_KEYDOWN | TV_EV_COMMAND;
    tv_set_bounds(v, bounds);
}

/**
 * Makes a plain view.
 *
 * @param bounds  its place in its owner-to-be
 * @return        the view, or NULL without memory
 */
tv_view_t *tv_view_new(const tv_rect_t *bounds) {
    tv_view_t *v = tv_alloc_zero(sizeof *v);
    if (v) {
        tv_view_init(v, bounds);
    }
    return v;
}

/**
 * Whether a view has all of some state flags.
 *
 * @param v      the view
 * @param state  TV_SF_* flags
 * @return       true if all are set
 */
bool tv_get_state(const tv_view_t *v, uint16_t state) {
    return (v->state & state) == state;
}

/**
 * Shows a view.
 *
 * @param v  the view
 */
void tv_show(tv_view_t *v) {
    if (!(v->state & TV_SF_VISIBLE)) {
        tv_set_state(v, TV_SF_VISIBLE, true);
    }
}

/**
 * Hides a view.
 *
 * @param v  the view
 */
void tv_hide(tv_view_t *v) {
    if (v->state & TV_SF_VISIBLE) {
        tv_set_state(v, TV_SF_VISIBLE, false);
    }
}

/**
 * Asks for the view to be drawn again before the next wait for an event
 * (TView::drawView).
 *
 * @param v  the view
 */
void tv_draw_view(const tv_view_t *v) {
    tv_mark_view(v);
}

/**
 * Moves the view's cursor (TView::setCursor).
 *
 * @param v  the view
 * @param x  column, in the view
 * @param y  row
 */
void tv_set_cursor(tv_view_t *v, int x, int y) {
    v->cursor              = tv_point(x, y);
    tv_screen.cursor_moved = true;
}

/**
 * Shows the view's cursor while it is focused.
 *
 * @param v  the view
 */
void tv_show_cursor(tv_view_t *v) {
    tv_set_state(v, TV_SF_CURSOR_VIS, true);
}

/**
 * Hides the view's cursor.
 *
 * @param v  the view
 */
void tv_hide_cursor(tv_view_t *v) {
    tv_set_state(v, TV_SF_CURSOR_VIS, false);
}

/**
 * Makes the cursor a line: typing inserts.
 *
 * @param v  the view
 */
void tv_normal_cursor(tv_view_t *v) {
    tv_set_state(v, TV_SF_CURSOR_INS, false);
}

/**
 * Makes the cursor a block: typing overwrites.
 *
 * @param v  the view
 */
void tv_block_cursor(tv_view_t *v) {
    tv_set_state(v, TV_SF_CURSOR_INS, true);
}

/**
 * Marks an event as dealt with (TView::clearEvent).
 *
 * @param v  the view that did it
 * @param e  the event
 */
void tv_clear_event(tv_view_t *v, tv_event_t *e) {
    e->what         = TV_EV_NOTHING;
    e->message.info = v;
}

/**
 * The help context of a view, or of the view focused in it
 * (TView::getHelpCtx, TGroup::getHelpCtx): a dragged view's is
 * TV_HC_DRAGGING.
 *
 * @param v  the view
 * @return   the context
 */
uint16_t tv_get_help_ctx(const tv_view_t *v) {
    if (tv_is_a(v, &tv_group_vtable) && ((const tv_group_t *)v)->current) {
        uint16_t h = tv_get_help_ctx(((const tv_group_t *)v)->current);
        if (h != TV_HC_NO_CONTEXT) {
            return h;
        }
    }
    return (v->state & TV_SF_DRAGGING) ? TV_HC_DRAGGING : v->help_ctx;
}
