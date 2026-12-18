/*
 * Where views are: bounds, local and global positions, moving and sizing
 * with the limits a view sets, and how a view follows its owner's size
 * (grow mode).
 */
#include "tvision/tvision.h"

/**
 * A view's place in its owner (TView::getBounds).
 *
 * @param v  the view
 * @return   its rectangle in the owner's coordinates
 */
tv_rect_t tv_get_bounds(const tv_view_t *v) {
    return tv_rect(v->origin.x, v->origin.y, v->origin.x + v->size.x, v->origin.y + v->size.y);
}

/**
 * A view's own rectangle (TView::getExtent).
 *
 * @param v  the view
 * @return   (0, 0) to its size
 */
tv_rect_t tv_get_extent(const tv_view_t *v) {
    return tv_rect(0, 0, v->size.x, v->size.y);
}

/**
 * Sets a view's place and size without drawing (TView::setBounds).
 *
 * @param v       the view
 * @param bounds  its place in its owner
 */
void tv_set_bounds(tv_view_t *v, const tv_rect_t *bounds) {
    v->origin = bounds->a;
    v->size   = tv_point(bounds->b.x - bounds->a.x, bounds->b.y - bounds->a.y);
}

/**
 * A point in a view, as a point on the screen (TView::makeGlobal).
 *
 * @param v  the view
 * @param p  the point, in the view
 * @return   the point on the screen
 */
tv_point_t tv_make_global(const tv_view_t *v, tv_point_t p) {
    for (const tv_view_t *o = v; o; o = (const tv_view_t *)o->owner) {
        p.x += o->origin.x;
        p.y += o->origin.y;
    }
    return p;
}

/**
 * A point on the screen, as a point in a view (TView::makeLocal).
 *
 * @param v  the view
 * @param p  the point on the screen
 * @return   the point in the view
 */
tv_point_t tv_make_local(const tv_view_t *v, tv_point_t p) {
    tv_point_t origin = tv_make_global(v, tv_point(0, 0));
    return tv_point(p.x - origin.x, p.y - origin.y);
}

/**
 * Whether a point on the screen is in a view (TView::mouseInView).
 *
 * @param v      the view
 * @param where  the point on the screen
 * @return       true if it is
 */
bool tv_mouse_in_view(const tv_view_t *v, tv_point_t where) {
    tv_rect_t extent = tv_get_extent(v);
    return tv_rect_contains(&extent, tv_make_local(v, where));
}

/**
 * Whether a mouse event happened in a visible view (TView::containsMouse).
 *
 * @param v  the view
 * @param e  the mouse event
 * @return   true if it did
 */
bool tv_contains_mouse(const tv_view_t *v, const tv_event_t *e) {
    return (v->state & TV_SF_VISIBLE) && tv_mouse_in_view(v, e->mouse.where);
}

/**
 * Keeps a number between two others.
 *
 * @param value  the number
 * @param min    the smallest it may be
 * @param max    the largest
 * @return       the number, kept in range
 */
static int range(int value, int min, int max) {
    if (value < min) {
        return min;
    }
    return value > max ? max : value;
}

/**
 * Moves and sizes a view, within its size limits (TView::locate).
 *
 * @param v       the view
 * @param bounds  its new place in its owner
 */
void tv_locate(tv_view_t *v, tv_rect_t bounds) {
    tv_point_t min, max;
    tv_size_limits(v, &min, &max);
    bounds.b.x = bounds.a.x + range(bounds.b.x - bounds.a.x, min.x, max.x);
    bounds.b.y = bounds.a.y + range(bounds.b.y - bounds.a.y, min.y, max.y);

    tv_rect_t now = tv_get_bounds(v);
    if (!tv_rect_equal(&bounds, &now)) {
        tv_mark_view(v);
        tv_change_bounds(v, &bounds);
        tv_mark_view(v);
    }
}

/**
 * Sets a view's size, keeping its place (TView::growTo).
 *
 * @param v  the view
 * @param x  its width
 * @param y  its height
 */
void tv_grow_to(tv_view_t *v, int x, int y) {
    tv_locate(v, tv_rect(v->origin.x, v->origin.y, v->origin.x + x, v->origin.y + y));
}

/**
 * Moves a view, keeping its size (TView::moveTo).
 *
 * @param v  the view
 * @param x  its left column in its owner
 * @param y  its top row
 */
void tv_move_to(tv_view_t *v, int x, int y) {
    tv_locate(v, tv_rect(x, y, x + v->size.x, y + v->size.y));
}

/**
 * Moves one edge of a view as its owner grows: by the growth, or in
 * proportion with TV_GF_GROW_REL.
 *
 * @param v      the view
 * @param i      the edge's position
 * @param s      the owner's new size that way
 * @param d      how much the owner grew that way
 * @return       the edge's new position
 */
static int grow_edge(const tv_view_t *v, int i, int s, int d) {
    if (!(v->grow_mode & TV_GF_GROW_REL)) {
        return i + d;
    }
    return s - d != 0 ? (i * s + ((s - d) >> 1)) / (s - d) : i;
}

/**
 * Where a view goes when its owner grows by delta (TView::calcBounds).
 *
 * @param v      the view
 * @param delta  how much the owner grew
 * @return       the view's new place in its owner
 */
tv_rect_t tv_calc_bounds(tv_view_t *v, tv_point_t delta) {
    tv_rect_t  r = tv_get_bounds(v);
    tv_point_t s = v->owner->view.size;

    /* Each edge the grow mode names moves with the owner. */
    if (v->grow_mode & TV_GF_GROW_LO_X) {
        r.a.x = grow_edge(v, r.a.x, s.x, delta.x);
    }
    if (v->grow_mode & TV_GF_GROW_HI_X) {
        r.b.x = grow_edge(v, r.b.x, s.x, delta.x);
    }
    if (v->grow_mode & TV_GF_GROW_LO_Y) {
        r.a.y = grow_edge(v, r.a.y, s.y, delta.y);
    }
    if (v->grow_mode & TV_GF_GROW_HI_Y) {
        r.b.y = grow_edge(v, r.b.y, s.y, delta.y);
    }

    /* Then the size is kept within the view's limits. */
    tv_point_t min, max;
    tv_size_limits(v, &min, &max);
    r.b.x = r.a.x + range(r.b.x - r.a.x, min.x, max.x);
    r.b.y = r.a.y + range(r.b.y - r.a.y, min.y, max.y);
    return r;
}
