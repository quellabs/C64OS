/*
 * TView: a rectangle on the screen that draws itself and handles events.
 * The virtual functions are called through the view's table, whose NULL
 * entries are its base type's (tv_core.h).
 */
#include <stddef.h>
#include "tvision/tvision.h"
#include "lib/lib.h"

/**
 * The table a virtual function comes from: the view's own, or the first
 * base table up from it that has an entry for it.
 *
 * @param v       the view
 * @param offset  the entry's place in tv_vtable_t
 * @return        that table
 */
static const tv_vtable_t *table_with(const tv_view_t *v, size_t offset) {
    const tv_vtable_t *vt = v->vt;
    for (;;) {
        void (*fn)(void);
        memcpy(&fn, (const char *)vt + offset, sizeof fn);
        if (fn || !vt->base) {
            return vt;
        }
        vt = vt->base;
    }
}

/* A view's virtual function. */
#define METHOD(v, fn) (table_with((v), offsetof(tv_vtable_t, fn))->fn)

/**
 * Draws a view (TView::draw).
 *
 * @param v  the view
 */
void tv_draw(tv_view_t *v) {
    METHOD(v, draw)(v);
}

/**
 * Lets a view handle an event (TView::handleEvent).
 *
 * @param v  the view
 * @param e  the event; cleared if the view dealt with it
 */
void tv_handle_event(tv_view_t *v, tv_event_t *e) {
    METHOD(v, handle_event)(v, e);
}

/**
 * A view's palette (TView::getPalette).
 *
 * @param v  the view
 * @return   its palette; an empty one passes colour numbers on
 */
tv_palette_t tv_get_palette(const tv_view_t *v) {
    return METHOD(v, get_palette)(v);
}

/**
 * Sets or clears a state flag (TView::setState).
 *
 * @param v       the view
 * @param state   a TV_SF_* flag
 * @param enable  set it, or clear it
 */
void tv_set_state(tv_view_t *v, uint16_t state, bool enable) {
    METHOD(v, set_state)(v, state, enable);
}

/**
 * Moves and sizes a view (TView::changeBounds).
 *
 * @param v       the view
 * @param bounds  its new place in its owner
 */
void tv_change_bounds(tv_view_t *v, const tv_rect_t *bounds) {
    METHOD(v, change_bounds)(v, bounds);
}

/**
 * The smallest and largest size a view may have (TView::sizeLimits).
 *
 * @param v    the view
 * @param min  receives the smallest
 * @param max  receives the largest
 */
void tv_size_limits(tv_view_t *v, tv_point_t *min, tv_point_t *max) {
    METHOD(v, size_limits)(v, min, max);
}

/**
 * Whether a view agrees to a command, such as closing (TView::valid).
 *
 * @param v        the view
 * @param command  the command
 * @return         true if it does
 */
bool tv_valid(tv_view_t *v, uint16_t command) {
    return METHOD(v, valid)(v, command);
}

/**
 * How many bytes a view's data takes (TView::dataSize).
 *
 * @param v  the view
 * @return   the size
 */
size_t tv_data_size(tv_view_t *v) {
    return METHOD(v, data_size)(v);
}

/**
 * Copies a view's data out (TView::getData).
 *
 * @param v    the view
 * @param rec  where to
 */
void tv_get_data(tv_view_t *v, void *rec) {
    METHOD(v, get_data)(v, rec);
}

/**
 * Sets a view's data (TView::setData).
 *
 * @param v    the view
 * @param rec  where from
 */
void tv_set_data(tv_view_t *v, const void *rec) {
    METHOD(v, set_data)(v, rec);
}

/**
 * Ends the modal view a view is in (TView::endModal).
 *
 * @param v        the view
 * @param command  what execute gives back
 */
void tv_end_modal(tv_view_t *v, uint16_t command) {
    METHOD(v, end_modal)(v, command);
}

/**
 * Runs a view modally until it ends (TView::execute).
 *
 * @param v  the view
 * @return   the command that ended it
 */
uint16_t tv_execute(tv_view_t *v) {
    return METHOD(v, execute)(v);
}

/**
 * Whether a view is of a type or of one built on it.
 *
 * @param v     the view
 * @param type  the type's table
 * @return      true if it is
 */
bool tv_is_a(const tv_view_t *v, const tv_vtable_t *type) {
    for (const tv_vtable_t *vt = v->vt; vt; vt = vt->base) {
        if (vt == type) {
            return true;
        }
    }
    return false;
}

/**
 * Takes a view out of its owner, lets it free what it holds, and frees it
 * (TObject::destroy).
 *
 * @param v  the view; NULL does nothing
 */
void tv_destroy(tv_view_t *v) {
    if (!v) {
        return;
    }
    if (v->owner) {
        tv_remove(v->owner, v);
    }

    METHOD(v, shutdown)(v);
    tv_free(v);
}
