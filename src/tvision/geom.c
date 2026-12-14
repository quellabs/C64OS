/*
 * Points and rectangles (TPoint, TRect). A rectangle's corner b is just
 * past its bottom-right cell, so its size is b - a.
 */
#include "tvision/tvision.h"

/**
 * A point.
 *
 * @param x  column
 * @param y  row
 * @return   the point
 */
tv_point_t tv_point(int x, int y) {
    return (tv_point_t){ x, y };
}

/**
 * A rectangle from its corners.
 *
 * @param ax  left column
 * @param ay  top row
 * @param bx  the column right of it
 * @param by  the row below it
 * @return    the rectangle
 */
tv_rect_t tv_rect(int ax, int ay, int bx, int by) {
    return (tv_rect_t){
        { ax, ay },
        { bx, by }
    };
}

/**
 * Moves a rectangle.
 *
 * @param r   the rectangle
 * @param dx  columns to the right
 * @param dy  rows down
 */
void tv_rect_move(tv_rect_t *r, int dx, int dy) {
    r->a.x += dx;
    r->a.y += dy;
    r->b.x += dx;
    r->b.y += dy;
}

/**
 * Grows a rectangle on all sides; negative values shrink it.
 *
 * @param r   the rectangle
 * @param dx  columns more on the left and on the right
 * @param dy  rows more at the top and at the bottom
 */
void tv_rect_grow(tv_rect_t *r, int dx, int dy) {
    r->a.x -= dx;
    r->a.y -= dy;
    r->b.x += dx;
    r->b.y += dy;
}

/**
 * The larger of two numbers.
 *
 * @param a  one
 * @param b  the other
 * @return   the larger
 */
static int larger(int a, int b) {
    return a > b ? a : b;
}

/**
 * The smaller of two numbers.
 *
 * @param a  one
 * @param b  the other
 * @return   the smaller
 */
static int smaller(int a, int b) {
    return a < b ? a : b;
}

/**
 * Shrinks a rectangle to the part it shares with another; nothing shared
 * leaves an empty rectangle.
 *
 * @param r      the rectangle
 * @param other  the other
 */
void tv_rect_intersect(tv_rect_t *r, const tv_rect_t *other) {
    r->a.x = larger(r->a.x, other->a.x);
    r->a.y = larger(r->a.y, other->a.y);
    r->b.x = smaller(r->b.x, other->b.x);
    r->b.y = smaller(r->b.y, other->b.y);
}

/**
 * Grows a rectangle to take in another.
 *
 * @param r      the rectangle
 * @param other  the other
 */
void tv_rect_union(tv_rect_t *r, const tv_rect_t *other) {
    r->a.x = smaller(r->a.x, other->a.x);
    r->a.y = smaller(r->a.y, other->a.y);
    r->b.x = larger(r->b.x, other->b.x);
    r->b.y = larger(r->b.y, other->b.y);
}

/**
 * Whether a point lies in a rectangle.
 *
 * @param r  the rectangle
 * @param p  the point
 * @return   true if it does
 */
bool tv_rect_contains(const tv_rect_t *r, tv_point_t p) {
    return p.x >= r->a.x && p.x < r->b.x && p.y >= r->a.y && p.y < r->b.y;
}

/**
 * Whether a rectangle holds no cell.
 *
 * @param r  the rectangle
 * @return   true if it is empty
 */
bool tv_rect_empty(const tv_rect_t *r) {
    return r->a.x >= r->b.x || r->a.y >= r->b.y;
}

/**
 * Whether two rectangles are the same.
 *
 * @param a  one
 * @param b  the other
 * @return   true if their corners are equal
 */
bool tv_rect_equal(const tv_rect_t *a, const tv_rect_t *b) {
    return a->a.x == b->a.x && a->a.y == b->a.y && a->b.x == b->b.x && a->b.y == b->b.y;
}
