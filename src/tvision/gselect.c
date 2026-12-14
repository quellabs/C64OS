/*
 * A group's current view, the one selected in it: setting it, moving it
 * to the next or previous view, and passing state changes on to the views.
 */
#include "tvision/tvision.h"

/**
 * Whether a view can be selected: visible, enabled and selectable.
 *
 * @param p  the view
 * @return   true if it can
 */
static bool can_select(const tv_view_t *p) {
    return (p->state & (TV_SF_VISIBLE | TV_SF_DISABLED)) == TV_SF_VISIBLE
           && (p->options & TV_OF_SELECTABLE);
}

/**
 * Makes a view a group's current one (TGroup::setCurrent): the old one
 * loses its selection and focus, the new one gets them.
 *
 * @param g     the group
 * @param p     the view, or NULL for none
 * @param mode  TV_SELECT_ENTER keeps the old one selected (a modal view
 *              starts), TV_SELECT_LEAVE leaves the new one unselected
 */
void tv_set_current(tv_group_t *g, tv_view_t *p, tv_select_mode_t mode) {
    tv_view_t *old = g->current;
    if (old == p) {
        return;
    }

    if (old && (g->view.state & TV_SF_FOCUSED)) {
        tv_set_state(old, TV_SF_FOCUSED, false);
    }
    if (old && mode != TV_SELECT_ENTER) {
        tv_set_state(old, TV_SF_SELECTED, false);
    }
    if (p && mode != TV_SELECT_LEAVE) {
        tv_set_state(p, TV_SF_SELECTED, true);
    }
    g->current = p;
    if (p && (g->view.state & TV_SF_FOCUSED)) {
        tv_set_state(p, TV_SF_FOCUSED, true);
    }
}

/**
 * Makes the frontmost view that can be selected the current one
 * (TGroup::resetCurrent).
 *
 * @param g  the group
 */
void tv_reset_current(tv_group_t *g) {
    tv_view_t *p = tv_first(g);
    while (p && !((p->state & TV_SF_VISIBLE) && (p->options & TV_OF_SELECTABLE))) {
        p = tv_next_view(p);
    }
    tv_set_current(g, p, TV_SELECT_NORMAL);
}

/**
 * The view after (or before) the current one that can be selected.
 *
 * @param g         the group
 * @param forwards  toward the back, or the front
 * @return          that view, or NULL if there is none
 */
static tv_view_t *find_next(tv_group_t *g, bool forwards) {
    tv_view_t *current = g->current;
    if (!current) {
        return NULL;
    }
    tv_view_t *p = current;
    do {
        p = forwards ? p->next : tv_prev(p);
    } while (!can_select(p) && p != current);
    return p != current ? p : NULL;
}

/**
 * Selects the next view that can be selected (TGroup::selectNext), as TAB
 * and SHIFT+TAB do in a dialog.
 *
 * @param g         the group
 * @param forwards  the next one behind, or in front
 */
void tv_select_next(tv_group_t *g, bool forwards) {
    tv_view_t *p = find_next(g, forwards);
    if (p) {
        tv_select(p);
    }
}

/**
 * Focuses the next view that can be selected (TGroup::focusNext), if the
 * current one lets the focus go.
 *
 * @param g         the group
 * @param forwards  the next one behind, or in front
 * @return          true if the focus moved, or there was nowhere to move it
 */
bool tv_focus_next(tv_group_t *g, bool forwards) {
    tv_view_t *p = find_next(g, forwards);
    return p ? tv_focus(p) : true;
}

/* A state change to pass on to a group's views. */
typedef struct {
    uint16_t state;
    bool     enable;
} state_arg_t;

/**
 * Sets the state flag a state_arg_t names on one view.
 *
 * @param p    the view
 * @param arg  the state_arg_t
 */
static void pass_state(tv_view_t *p, void *arg) {
    const state_arg_t *s = arg;
    if (s->state != TV_SF_EXPOSED || (p->state & TV_SF_VISIBLE)) {
        tv_set_state(p, s->state, s->enable);
    }
}

/**
 * TGroup::setState: active and dragging go to all views, exposed to the
 * visible ones, focused to the current one.
 *
 * @param v       the group
 * @param state   a TV_SF_* flag
 * @param enable  set it, or clear it
 */
void tv_group_set_state(tv_view_t *v, uint16_t state, bool enable) {
    tv_group_t *g = (tv_group_t *)v;
    tv_view_set_state(v, state, enable);

    state_arg_t s = { state, enable };
    if (state & (TV_SF_ACTIVE | TV_SF_DRAGGING | TV_SF_EXPOSED)) {
        tv_for_each(g, pass_state, &s);
    }
    if ((state & TV_SF_FOCUSED) && g->current) {
        tv_set_state(g->current, TV_SF_FOCUSED, enable);
    }
}

/**
 * Moves one view to where its grow mode puts it when the group changed
 * size.
 *
 * @param p    the view
 * @param arg  how much the group grew (tv_point_t)
 */
static void follow_size(tv_view_t *p, void *arg) {
    tv_rect_t r = tv_calc_bounds(p, *(const tv_point_t *)arg);
    tv_change_bounds(p, &r);
}

/**
 * TGroup::changeBounds: when the size changes, its views follow.
 *
 * @param v       the group
 * @param bounds  its new place in its owner
 */
void tv_group_change_bounds(tv_view_t *v, const tv_rect_t *bounds) {
    tv_point_t d =
        tv_point(bounds->b.x - bounds->a.x - v->size.x, bounds->b.y - bounds->a.y - v->size.y);
    tv_set_bounds(v, bounds);
    if (d.x != 0 || d.y != 0) {
        tv_for_each((tv_group_t *)v, follow_size, &d);
    }
    tv_draw_view(v);
}
