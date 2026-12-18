/*
 * Putting views on the screen. A view's writes go to the screen buffer at
 * its place, clipped to it and to each of its owners. tv_paint draws a
 * view and, for a group, its views from the back to the front, so a view
 * in front always covers the ones behind; then the drop shadows. Only the
 * part of the screen views asked for is drawn again (tv_mark_view), and
 * of the views there only those not hidden behind one that covers all of
 * it.
 */
#include "tvision/tvision.h"

/**
 * The part of the screen a view may write to: its own rectangle on the
 * screen, cut down to each owner's.
 *
 * @param v  the view
 * @return   that rectangle, in screen coordinates; empty if none
 */
static tv_rect_t clip_of(const tv_view_t *v) {
    tv_point_t g = tv_make_global(v, tv_point(0, 0));
    tv_rect_t  r = tv_rect(g.x, g.y, g.x + v->size.x, g.y + v->size.y);
    for (const tv_view_t *o = &v->owner->view; v->owner && o; o = (const tv_view_t *)o->owner) {
        tv_point_t og = tv_make_global(o, tv_point(0, 0));
        tv_rect_t or  = tv_rect(og.x, og.y, og.x + o->size.x, og.y + o->size.y);
        tv_rect_intersect(&r, &or);
    }
    tv_rect_t screen = tv_rect(0, 0, tv_screen.cols, tv_screen.rows);
    tv_rect_intersect(&r, &screen);
    return r;
}

/**
 * The cells a view may change: its rectangle on the screen and its drop
 * shadow's, cut down to its owners' and to the screen.
 *
 * @param v  the view
 * @return   that rectangle, in screen coordinates; empty if none
 */
static tv_rect_t area_of(const tv_view_t *v) {
    if (!(v->state & TV_SF_SHADOW) || !v->owner) {
        return clip_of(v);
    }

    /* The shadow lies outside the view, so it is cut to the owner only. */
    tv_point_t g     = tv_make_global(v, tv_point(0, 0));
    tv_point_t s     = tv_style()->shadow;
    tv_rect_t  r     = tv_rect(g.x, g.y, g.x + v->size.x + s.x, g.y + v->size.y + s.y);
    tv_rect_t  owner = clip_of(&v->owner->view);
    tv_rect_intersect(&r, &owner);
    return r;
}

/**
 * Asks for a part of the screen to be drawn again: the part asked for
 * grows to the smallest rectangle holding it and the one before.
 *
 * @param r  the part, in screen coordinates
 */
void tv_mark_dirty(const tv_rect_t *r) {
    tv_rect_t c      = *r;
    tv_rect_t screen = tv_rect(0, 0, tv_screen.cols, tv_screen.rows);
    tv_rect_intersect(&c, &screen);
    if (tv_rect_empty(&c)) {
        return;
    }

    if (tv_screen.dirty) {
        tv_rect_union(&tv_screen.dirty_area, &c);
    } else {
        tv_screen.dirty_area = c;
        tv_screen.dirty      = true;
    }
}

/**
 * Asks for a view's cells, with its shadow, to be drawn again, if it is
 * in the application's views: one not put in yet is drawn when it is.
 *
 * @param v  the view
 */
void tv_mark_view(const tv_view_t *v) {
    if (!tv_application || !tv_screen.cells) {
        return;
    }
    const tv_view_t *top = v;
    while (top->owner) {
        top = &top->owner->view;
    }
    if (top == &tv_application->group.view) {
        tv_rect_t r = area_of(v);
        tv_mark_dirty(&r);
    }
}

/**
 * Whether a view hides all of a part of the screen: it is visible and over
 * all of it, and draws every cell of it. A view draws all its cells; a
 * group draws only its views, so it hides the part if one of them does.
 *
 * @param v  the view
 * @param r  the part, in screen coordinates
 * @return   true if it hides it
 */
static bool covers(const tv_view_t *v, const tv_rect_t *r) {
    if (!(v->state & TV_SF_VISIBLE)) {
        return false;
    }
    tv_rect_t c = clip_of(v);
    if (c.a.x > r->a.x || c.a.y > r->a.y || c.b.x < r->b.x || c.b.y < r->b.y) {
        return false;
    }
    if (!tv_is_a(v, &tv_group_vtable)) {
        return true;
    }

    const tv_group_t *g = (const tv_group_t *)v;
    for (tv_view_t *p = tv_first(g); p; p = tv_next_view(p)) {
        if (covers(p, r)) {
            return true;
        }
    }
    return false;
}

/**
 * Whether a view and all its owners are visible (TView::exposed, without
 * looking at the views in front).
 *
 * @param v  the view
 * @return   true if it is
 */
bool tv_exposed(const tv_view_t *v) {
    for (const tv_view_t *p = v; p; p = (const tv_view_t *)p->owner) {
        if (!(p->state & TV_SF_VISIBLE)) {
            return false;
        }
    }
    return true;
}

/**
 * Writes a w by h block of cells, row by row, into a view.
 *
 * @param v      the view
 * @param x      the block's left column, in the view
 * @param y      its top row
 * @param w      its width
 * @param h      its height
 * @param cells  w * h cells; with stride 0 the same row for every row
 * @param stride cells from one row to the next in cells
 */
static void put_block(const tv_view_t *v, int x, int y, int w, int h, const tv_cell_t *cells,
                      int stride) {
    if (!tv_screen.cells || !tv_exposed(v)) {
        return;
    }
    tv_rect_t  clip = clip_of(v);
    tv_point_t g    = tv_make_global(v, tv_point(x, y));
    tv_rect_intersect(&clip, &tv_screen.paint_area);

    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            tv_point_t p = tv_point(g.x + col, g.y + row);
            if (tv_rect_contains(&clip, p)) {
                tv_screen.cells[p.y * tv_screen.cols + p.x] = cells[row * stride + col];
            }
        }
    }
}

/**
 * Writes the same row of cells into several rows of a view
 * (TView::writeLine).
 *
 * @param v  the view
 * @param x  the left column, in the view
 * @param y  the top row
 * @param w  how many cells of the row
 * @param h  how many rows
 * @param b  the row
 */
void tv_write_line(const tv_view_t *v, int x, int y, int w, int h, const tv_draw_buffer_t *b) {
    put_block(v, x, y, w < TV_MAX_VIEW_WIDTH ? w : TV_MAX_VIEW_WIDTH, h, b->cells, 0);
}

/**
 * Writes a block of cells into a view (TView::writeBuf).
 *
 * @param v      the view
 * @param x      the left column, in the view
 * @param y      the top row
 * @param w      the block's width
 * @param h      its height
 * @param cells  w * h cells, row by row
 */
void tv_write_buf(const tv_view_t *v, int x, int y, int w, int h, const tv_cell_t *cells) {
    put_block(v, x, y, w, h, cells, w);
}

/**
 * Writes a character several times along a row (TView::writeChar).
 *
 * @param v      the view
 * @param x      the first column, in the view
 * @param y      the row
 * @param c      the character
 * @param color  its colours
 * @param count  how many times
 */
void tv_write_char(const tv_view_t *v, int x, int y, char c, tv_color_t color, int count) {
    tv_draw_buffer_t b;
    count = count < TV_MAX_VIEW_WIDTH ? count : TV_MAX_VIEW_WIDTH;
    tv_move_char(&b, 0, c, color, count);
    put_block(v, x, y, count, 1, b.cells, 0);
}

/**
 * Writes a text along a row (TView::writeStr).
 *
 * @param v      the view
 * @param x      the first column, in the view
 * @param y      the row
 * @param s      the text
 * @param color  its colours
 */
void tv_write_str(const tv_view_t *v, int x, int y, const char *s, tv_color_t color) {
    tv_draw_buffer_t b;
    int              n = tv_move_str(&b, 0, s, color);
    put_block(v, x, y, n < TV_MAX_VIEW_WIDTH ? n : TV_MAX_VIEW_WIDTH, 1, b.cells, 0);
}

/**
 * Darkens the cells of a view's drop shadow, within its owner: the
 * style's columns right of it and rows below it (in the classic style
 * two and one), offset by as many.
 *
 * @param v  the view
 */
static void paint_shadow(tv_view_t *v) {
    tv_rect_t  clip     = clip_of(&v->owner->view);
    tv_point_t g        = tv_make_global(v, tv_point(0, 0));
    tv_color_t shade    = tv_shadow_color();
    tv_point_t s        = tv_style()->shadow;
    tv_rect_t  parts[2] = {
        tv_rect(g.x + v->size.x, g.y + s.y, g.x + v->size.x + s.x, g.y + v->size.y + s.y),
        tv_rect(g.x + s.x, g.y + v->size.y, g.x + v->size.x, g.y + v->size.y + s.y),
    };
    tv_rect_intersect(&clip, &tv_screen.paint_area);

    for (int i = 0; i < 2; i++) {
        tv_rect_intersect(&parts[i], &clip);
        for (int y = parts[i].a.y; y < parts[i].b.y; y++) {
            for (int x = parts[i].a.x; x < parts[i].b.x; x++) {
                tv_cell_t *cell = &tv_screen.cells[y * tv_screen.cols + x];
                cell->fg        = shade.fg;
                cell->bg        = shade.bg;
            }
        }
    }
}

/**
 * Draws a group's views from the back (the last) to the front (the
 * first), over what the group draws itself: from the frontmost one that
 * covers all of area on, if one does, which hides the group and the views
 * behind.
 *
 * @param g     the group
 * @param area  the group's share of the part being drawn
 */
static void paint_group(tv_group_t *g, const tv_rect_t *area) {
    tv_view_t *ring[256];
    size_t     n = 0;
    for (tv_view_t *p = tv_first(g); p && n < sizeof ring / sizeof ring[0]; p = tv_next_view(p)) {
        ring[n++] = p;
    }

    /* Nothing behind a view that hides all of the area shows. */
    size_t from = 0;
    while (from < n && !covers(ring[from], area)) {
        from++;
    }
    if (from == n) {
        tv_draw(&g->view);
    } else {
        from++;
    }
    while (from > 0) {
        tv_paint(ring[--from]);
    }
}

/**
 * Draws a visible view, its views if it is a group, and its shadow, into
 * the part of the screen buffer being drawn. A view outside that part is
 * not drawn.
 *
 * @param v  the view
 */
void tv_paint(tv_view_t *v) {
    if (!(v->state & TV_SF_VISIBLE)) {
        return;
    }

    tv_rect_t area = clip_of(v);
    tv_rect_intersect(&area, &tv_screen.paint_area);
    if (!tv_rect_empty(&area)) {
        if (tv_is_a(v, &tv_group_vtable)) {
            paint_group((tv_group_t *)v, &area);
        } else {
            tv_draw(v);
        }
    }
    if ((v->state & TV_SF_SHADOW) && v->owner) {
        paint_shadow(v);
    }
}

/**
 * Puts the screen's cursor where the focused view has its cursor, if that
 * view shows one and the place is on the view (TView::resetCursor).
 *
 * @param top  the view the program runs: the root of the views
 */
void tv_place_cursor(tv_view_t *top) {
    tv_view_t *v = top;
    while (tv_is_a(v, &tv_group_vtable) && ((tv_group_t *)v)->current) {
        v = ((tv_group_t *)v)->current;
    }

    tv_screen.cursor_on = false;
    if (!tv_get_state(v, TV_SF_CURSOR_VIS | TV_SF_FOCUSED) || !tv_exposed(v)) {
        return;
    }
    tv_rect_t  clip = clip_of(v);
    tv_point_t at   = tv_make_global(v, v->cursor);
    if (tv_rect_contains(&clip, at)) {
        tv_screen.cursor    = at;
        tv_screen.cursor_on = true;
    }
}
