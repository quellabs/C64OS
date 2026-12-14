/*
 * Which view is in front and which is selected: selecting, focusing,
 * putting a view in front of another, and walking an owner's ring.
 */
#include "tvision/tvision.h"

/**
 * The view behind a view in its owner, or NULL for the last (TView::nextView).
 *
 * @param v  the view
 * @return   the next view, or NULL
 */
tv_view_t *tv_next_view(tv_view_t *v) {
    return v->owner && v != v->owner->last ? v->next : NULL;
}

/**
 * The view in front of a view in its owner's ring; the first's is the last
 * (TView::prev).
 *
 * @param v  the view
 * @return   the view before it
 */
tv_view_t *tv_prev(tv_view_t *v) {
    tv_view_t *p = v;
    while (p->next != v) {
        p = p->next;
    }
    return p;
}

/**
 * The modal view events go to (TView::TopView).
 *
 * @param v  any view
 * @return   the modal view
 */
tv_view_t *tv_top_view(tv_view_t *v) {
    if (tv_the_top_view) {
        return tv_the_top_view;
    }
    while (v && !(v->state & TV_SF_MODAL)) {
        v = &v->owner->view;
    }
    return v;
}

/**
 * Selects a view in its owner: makes it the current one, and the frontmost
 * if it asks for that (TView::select).
 *
 * @param v  the view
 */
void tv_select(tv_view_t *v) {
    if (!(v->options & TV_OF_SELECTABLE)) {
        return;
    }
    if (v->options & TV_OF_TOP_SELECT) {
        tv_make_first(v);
    } else if (v->owner) {
        tv_set_current(v->owner, v, TV_SELECT_NORMAL);
    }
}

/**
 * Focuses a view: selects it in its owner and its owner in its owner, if
 * the view that has the focus lets it go (TView::focus).
 *
 * @param v  the view
 * @return   true if the view has the focus now
 */
bool tv_focus(tv_view_t *v) {
    if (v->state & (TV_SF_SELECTED | TV_SF_MODAL)) {
        return true;
    }
    if (!v->owner) {
        return true;
    }

    /* The owner first, then this view, if the current one agrees. */
    if (!tv_focus(&v->owner->view)) {
        return false;
    }
    tv_view_t *current = v->owner->current;
    if (current && (current->options & TV_OF_VALIDATE)
        && !tv_valid(current, TV_CM_RELEASED_FOCUS)) {
        return false;
    }
    tv_select(v);
    return true;
}

/**
 * Puts a view in front of all others in its owner (TView::makeFirst).
 *
 * @param v  the view
 */
void tv_make_first(tv_view_t *v) {
    if (v->owner) {
        tv_put_in_front_of(v, tv_first(v->owner));
    }
}

/**
 * Puts a view in front of another in the same owner, or behind all with
 * NULL (TView::putInFrontOf). A selectable view moved this way becomes
 * the current one if it is the frontmost.
 *
 * @param v       the view
 * @param target  the view it goes in front of, or NULL
 */
void tv_put_in_front_of(tv_view_t *v, tv_view_t *target) {
    tv_group_t *owner = v->owner;
    if (!owner || target == v || target == tv_next_view(v) || (target && target->owner != owner)) {
        return;
    }

    tv_remove_view(owner, v);
    tv_insert_view(owner, v, target);
    tv_screen.dirty = true;
    if (v->options & TV_OF_SELECTABLE) {
        tv_reset_current(owner);
    }
}
