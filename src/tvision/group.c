/*
 * TGroup: a view made of views. They are kept in a ring: last->next is the
 * first, the frontmost, and each view's next is the one behind it. Events
 * go to the views in three phases (pre-process, the focused view,
 * post-process) for keys and commands, to the view under the mouse for
 * mouse events, and to all views for broadcasts.
 */
#include "tvision/tvision.h"

/**
 * TGroup::draw: nothing of its own; its views are drawn by tv_paint.
 *
 * @param v  the group
 */
static void group_draw(tv_view_t *v) {
    (void)v;
}

const tv_vtable_t tv_group_vtable = {
    .base          = &tv_view_vtable,
    .name          = "TGroup",
    .draw          = group_draw,
    .handle_event  = tv_group_handle_event,
    .set_state     = tv_group_set_state,
    .change_bounds = tv_group_change_bounds,
    .valid         = tv_group_valid,
    .shutdown      = tv_group_shutdown,
    .data_size     = tv_group_data_size,
    .get_data      = tv_group_get_data,
    .set_data      = tv_group_set_data,
    .end_modal     = tv_group_end_modal,
    .execute       = tv_group_execute,
};

/**
 * Sets up a group (TGroup's constructor): empty, selectable, getting all
 * kinds of events.
 *
 * @param g       the group, its memory set to 0
 * @param bounds  its place in its owner-to-be
 */
void tv_group_init(tv_group_t *g, const tv_rect_t *bounds) {
    tv_view_init(&g->view, bounds);
    g->view.vt         = &tv_group_vtable;
    g->view.options    = TV_OF_SELECTABLE;
    g->view.event_mask = 0xFFFF;
}

/**
 * Makes an empty group.
 *
 * @param bounds  its place in its owner-to-be
 * @return        the group, or NULL without memory
 */
tv_group_t *tv_group_new(const tv_rect_t *bounds) {
    tv_group_t *g = tv_alloc_zero(sizeof *g);
    if (g) {
        tv_group_init(g, bounds);
    }
    return g;
}

/**
 * The frontmost view of a group.
 *
 * @param g  the group
 * @return   the view, or NULL if it has none
 */
tv_view_t *tv_first(const tv_group_t *g) {
    return g->last ? g->last->next : NULL;
}

/**
 * Links a view into the ring in front of another, or behind all with NULL
 * (TGroup::insertView).
 *
 * @param g       the group
 * @param p       the view
 * @param target  the view it goes in front of, or NULL
 */
void tv_insert_view(tv_group_t *g, tv_view_t *p, tv_view_t *target) {
    p->owner = g;
    if (!g->last) {
        p->next = p;
        g->last = p;
    } else if (!target) {
        p->next       = g->last->next;
        g->last->next = p;
        g->last       = p;
    } else {
        tv_view_t *before = tv_prev(target);
        p->next           = target;
        before->next      = p;
    }
}

/**
 * Unlinks a view from the ring (TGroup::removeView).
 *
 * @param g  the group
 * @param p  the view, which must be in it
 */
void tv_remove_view(tv_group_t *g, tv_view_t *p) {
    if (!g->last) {
        return;
    }
    tv_view_t *before = tv_prev(p);
    if (p->next == p) {
        g->last = NULL;
    } else {
        before->next = p->next;
        if (g->last == p) {
            g->last = before;
        }
    }
    p->next = NULL;
}

/**
 * Puts a view into a group in front of another (TGroup::insertBefore),
 * centred if its options say so.
 *
 * @param g       the group
 * @param p       the view, not in a group yet; NULL does nothing
 * @param target  the view it goes in front of, or NULL to put it behind all
 */
void tv_insert_before(tv_group_t *g, tv_view_t *p, tv_view_t *target) {
    if (!p || p->owner || (target && target->owner != g)) {
        return;
    }
    if (p->options & TV_OF_CENTER_X) {
        p->origin.x = (g->view.size.x - p->size.x) / 2;
    }
    if (p->options & TV_OF_CENTER_Y) {
        p->origin.y = (g->view.size.y - p->size.y) / 2;
    }

    /* In hidden, then shown, so the group's selection takes it in. */
    uint16_t saved = p->state;
    p->state &= (uint16_t)~TV_SF_VISIBLE;
    tv_insert_view(g, p, target);
    if (saved & TV_SF_VISIBLE) {
        tv_set_state(p, TV_SF_VISIBLE, true);
    }
    if (g->view.state & TV_SF_ACTIVE) {
        tv_set_state(p, TV_SF_ACTIVE, true);
    }
}

/**
 * Puts a view into a group in front of all others (TGroup::insert).
 *
 * @param g  the group
 * @param p  the view
 */
void tv_insert(tv_group_t *g, tv_view_t *p) {
    tv_insert_before(g, p, tv_first(g));
}

/**
 * Takes a view out of its group (TGroup::remove); a visible view stays
 * visible, to be shown when it is put in again.
 *
 * @param g  the group
 * @param p  the view
 */
void tv_remove(tv_group_t *g, tv_view_t *p) {
    if (!p || p->owner != g) {
        return;
    }
    bool visible = p->state & TV_SF_VISIBLE;
    tv_hide(p);
    tv_remove_view(g, p);
    p->owner = NULL;
    if (visible) {
        p->state |= TV_SF_VISIBLE;
    }
    if (g->current == p) {
        g->current = NULL;
    }
    tv_screen.cursor_moved = true;
}

/**
 * Calls a function for each view, front to back (TGroup::forEach). The
 * function may take its view out of the group.
 *
 * @param g    the group
 * @param fn   the function
 * @param arg  passed on to it
 */
void tv_for_each(tv_group_t *g, tv_view_fn_t *fn, void *arg) {
    tv_view_t *term = g->last;
    if (!term) {
        return;
    }
    tv_view_t *p = term->next;
    for (;;) {
        tv_view_t *next = p->next;
        bool       done = p == term;
        fn(p, arg);
        if (done || !g->last) {
            return;
        }
        p = next;
    }
}

/**
 * The first view, front to back, for which a function says true
 * (TGroup::firstThat).
 *
 * @param g    the group
 * @param fn   the function
 * @param arg  passed on to it
 * @return     the view, or NULL
 */
tv_view_t *tv_first_that(const tv_group_t *g, tv_view_test_t *fn, void *arg) {
    for (tv_view_t *p = tv_first(g); p; p = tv_next_view(p)) {
        if (fn(p, arg)) {
            return p;
        }
    }
    return NULL;
}
