/*
 * CIRCLE (docs/basic.md, "The screen"): ellipses and arcs, drawn as
 * FreeBASIC's CIRCLE draws them, so that a program's pictures come out
 * the same pixel for pixel. BASIC's own drawing, on the bitmap's surface
 * with src/gfx's pixels; the KERNAL has no part in it.
 *
 * An ellipse is traced from its middle row outwards. The middle row runs
 * the width of the horizontal semi-axis on either side; from there the
 * rows above and below are taken one at a time, each a little narrower,
 * an error term in whole numbers saying when the next row comes and when
 * the sides move in. The semi-axes are SINGLEs, as fbc has them, and the
 * whole-number sums start from them cut to whole numbers as fbc's do.
 *
 * An arc is a run of points along the ellipse, from one angle to another
 * in small steps, each rounded to the nearest pixel.
 */
#include "basic/interpreter/number.h"
#include "basic/interpreter/runtime.h"

#define TWO_PI 6.283185307179586 /* in a double, as fbc's run-time library has it */

/* The end angle CIRCLE takes when none is given, as fbc's compiler puts
 * it in: with it and a start of 0 the ellipse is drawn whole. */
#define CIRCLE_FULL (3.141593f * 2)

/* An ellipse being traced: the rows reached and the error that moves them. */
typedef struct {
    const gfx_surface_t *s;
    uint32_t             colour;
    bool                 fill;
    int32_t              left, right; /* the current rows' ends */
    int32_t              up, down;    /* the rows above and below the middle reached */
} trace_t;

/**
 * Fills a row from one column to another, both included, the part on the
 * surface only.
 *
 * @param s       the surface
 * @param y       the row
 * @param x0      the left end
 * @param x1      the right end
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 */
static void fill_row(const gfx_surface_t *s, int32_t y, int32_t x0, int32_t x1, uint32_t colour) {
    if (!s->pixels || y < 0 || (uint32_t)y >= s->height || x1 < 0 || x0 >= (int32_t)s->width) {
        return;
    }
    x0 = x0 < 0 ? 0 : x0;
    x1 = x1 >= (int32_t)s->width ? (int32_t)s->width - 1 : x1;
    gfx_fill(s, x0, y, x1, y, colour);
}

/**
 * Draws one row of the ellipse at its current width: its two ends, or
 * all of it when filling.
 *
 * @param t  the trace
 * @param y  the row
 */
static void draw_row(const trace_t *t, int32_t y) {
    if (t->fill) {
        fill_row(t->s, y, t->left, t->right, t->colour);
        return;
    }
    gfx_plot(t->s, t->left, y, t->colour);
    gfx_plot(t->s, t->right, y, t->colour);
}

/**
 * Traces the rows above and below the middle. Each step moves out a row
 * while the error is above 0, and moves the sides in a column while it
 * is not, until the sides meet. A filled ellipse fills each row once, at
 * its widest, which is when it is first reached.
 *
 * @param t  the trace, at the middle row
 * @param a  the horizontal semi-axis
 * @param b  the vertical semi-axis
 */
static void trace(trace_t *t, float a, float b) {
    int64_t a2      = (int64_t)(a * a);
    int64_t b2      = (int64_t)(b * b);
    int64_t err     = (int64_t)(a * (float)b2);
    int64_t inward  = err * 2; /* what moving the sides in adds */
    int64_t outward = 0;       /* what moving out a row takes away */

    for (int32_t columns = (int32_t)a; columns > 0;) {
        bool moved = err > 0;
        if (moved) {
            t->up--;
            t->down++;
            outward += a2 * 2;
            err -= outward;
        }
        if (err <= 0) {
            columns--;
            t->left++;
            t->right--;
            inward -= b2 * 2;
            err += inward;
        }

        /* A filled row is filled when first reached, at its widest. */
        if (moved || !t->fill) {
            draw_row(t, t->down);
            draw_row(t, t->up);
        }
    }
}

/**
 * Draws an ellipse around a centre, its outline or filled, as FreeBASIC
 * does. A vertical semi-axis of 0 draws the middle row whole.
 *
 * @param s       the surface
 * @param x       the centre's column
 * @param y       its row
 * @param a       the horizontal semi-axis, in pixels
 * @param b       the vertical semi-axis
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @param filled  true to fill it
 * @return        false, drawing nothing, if the centre is out of range or
 *                a semi-axis is larger than 2 * GFX_COORD_MAX
 */
static bool ellipse(const gfx_surface_t *s, int32_t x, int32_t y, float a, float b, uint32_t colour,
                    bool filled) {
    const float most = 2.0f * GFX_COORD_MAX;
    if (!gfx_coords_valid(x, y, x, y) || !(a >= -most && a <= most) || !(b >= -most && b <= most)) {
        return false;
    }

    /* The middle row, as wide as the horizontal semi-axis either side. */
    trace_t t = { s, colour, filled || b == 0.0f, (int32_t)((float)x - a), (int32_t)((float)x + a),
                  y, y };
    draw_row(&t, y);
    if (b != 0.0f) {
        trace(&t, a, b);
    }
    return true;
}

/**
 * The point at an angle on an ellipse, from its centre, rounded to whole
 * pixels; up is positive.
 *
 * @param angle  in radians, 0 to the right, counter-clockwise
 * @param a      the horizontal semi-axis
 * @param b      the vertical semi-axis
 * @param dx     receives the column's distance from the centre
 * @param dy     receives the row's distance, up
 */
static void arc_point(float angle, float a, float b, int32_t *dx, int32_t *dy) {
    float c = (float)(number_cos(angle) * a);
    float s = (float)(number_sin(angle) * b);
    *dx     = c > 0 ? (int32_t)(c + 0.5) : (int32_t)(c - 0.5);
    *dy     = s > 0 ? (int32_t)(s + 0.5) : (int32_t)(s - 0.5);
}

/**
 * Brings an arc's angles into order as FreeBASIC does: the end after the
 * start, and less than a whole turn after it.
 *
 * @param start  the start angle, may move
 * @param end    the end angle, may move
 */
static void order_angles(float *start, float *end) {
    while (*end < *start) {
        *end = (float)(*end + TWO_PI);
    }
    while (*end - *start > TWO_PI) {
        *start = (float)(*start + TWO_PI);
    }
}

/**
 * Draws an arc of an ellipse, counter-clockwise from one angle to
 * another, as points along it. The steps get smaller as the ellipse gets
 * larger, so that they leave no gaps.
 *
 * @param s       the surface
 * @param x       the centre's column
 * @param y       its row
 * @param a       the horizontal semi-axis
 * @param b       the vertical semi-axis
 * @param start   the start angle, in radians, 0 to the right; at most
 *                GFX_COORD_MAX either way
 * @param end     the end angle, the same
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @return        false, drawing nothing, if the centre or an angle is
 *                out of range
 */
static bool arc(const gfx_surface_t *s, int32_t x, int32_t y, float a, float b, float start,
                float end, uint32_t colour) {
    const float most = GFX_COORD_MAX;
    if (!gfx_coords_valid(x, y, x, y) || !(start >= -most && start <= most)
        || !(end >= -most && end <= most)) {
        return false;
    }

    /* A step stops the walk where it no longer moves the angle. */
    order_angles(&start, &end);
    float step = (float)(1 / (number_sqrt(a) * number_sqrt(b) * 1.5));
    for (; start < end + step / 2; start += step) {
        int32_t dx, dy;
        arc_point(start, a, b, &dx, &dy);
        gfx_plot(s, x + dx, y - dy, colour);
        if (start + step == start) {
            break;
        }
    }
    return true;
}

/**
 * One of CIRCLE's values after the radius: the start angle (0), the end
 * angle (1) or the aspect (2), if given.
 *
 * @param node  the CIRCLE
 * @param i     which
 * @return      its expression, or NULL if left out
 */
static const ast_node_t *circle_value(const ast_node_t *node, int i) {
    const ast_node_t *v = node->b->next;
    while (v && i--) {
        v = v->next;
    }
    return v && v->kind != AST_OMITTED ? v : NULL;
}

/**
 * A SINGLE that CIRCLE takes, or a default for one left out.
 *
 * @param in    the interpreter
 * @param node  its expression, or NULL
 * @param none  the default
 * @return      the value
 */
static float single_value(interp_t *in, const ast_node_t *node, float none) {
    return node ? (float)eval_number(in, node) : none;
}

/**
 * Draws a line from an arc's centre to the point at an angle on it, for
 * a pie slice: CIRCLE's negative angles.
 *
 * @param s       the surface
 * @param x       the centre's column
 * @param y       its row
 * @param angle   the angle, positive
 * @param a       the horizontal semi-axis
 * @param b       the vertical semi-axis
 * @param colour  the colour
 */
static void spoke(const gfx_surface_t *s, int32_t x, int32_t y, float angle, float a, float b,
                  uint32_t colour) {
    int32_t dx, dy;
    arc_point(angle, a, b, &dx, &dy);
    gfx_line(s, x, y, x + dx, y - dy, colour);
}

/**
 * Draws CIRCLE's arc: from the start angle to the end one, with a line
 * from the centre for each angle given negative.
 *
 * @param s       the surface
 * @param x       the centre's column
 * @param y       its row
 * @param a       the horizontal semi-axis
 * @param b       the vertical semi-axis
 * @param angles  the start and end angles
 * @param colour  the colour
 * @return        false if an angle is out of range
 */
static bool circle_arc(const gfx_surface_t *s, int32_t x, int32_t y, float a, float b,
                       float angles[2], uint32_t colour) {
    for (int i = 0; i < 2; i++) {
        if (angles[i] < 0) {
            angles[i] = -angles[i];
            spoke(s, x, y, angles[i], a, b, colour);
        }
    }
    return arc(s, x, y, a, b, angles[0], angles[1], colour);
}

/**
 * Runs CIRCLE [image,] [STEP] (x, y), radius [, [colour] [, [start]
 * [, [end] [, [aspect] [, F]]]]]: an ellipse, filled with F, or an arc of
 * it between two angles. The aspect is the height over the width; one
 * above 1 shrinks the width, below 1 the height. A radius of 0 or less
 * draws nothing. The centre becomes the last point. With a window the
 * radius is in its x's units, as fbc takes it.
 *
 * @param in    the interpreter
 * @param node  the CIRCLE
 */
void exec_circle(interp_t *in, const ast_node_t *node) {
    canvas_t c;
    graphics_canvas(in, node->body, &c, node->line);
    float    radius    = (float)eval_number(in, node->b);
    uint32_t colour    = graphics_pen(in, node->c, node->line);
    float    angles[2] = { single_value(in, circle_value(node, 0), 0),
                           single_value(in, circle_value(node, 1), CIRCLE_FULL) };
    float    aspect    = single_value(in, circle_value(node, 2), 0);
    if (!(radius > 0)) {
        return;
    }

    /* The centre, then the semi-axes from the radius and the aspect. */
    float   x, y;
    int32_t cx, cy;
    graphics_place(in, node->a, &x, &y);
    graphics_map(in, &c, x, y, &cx, &cy, node->line);
    if (in->graphics.window) {
        radius *= (float)c.s.width / in->graphics.win_w;
    }
    aspect  = aspect == 0 ? in->graphics.aspect : aspect;
    float a = aspect > 1 ? radius / aspect : radius;
    float b = aspect > 1 ? radius : radius * aspect;

    /* Without angles it is the whole ellipse; with them, as fbc, an arc. */
    bool drawn = angles[0] == 0 && angles[1] == CIRCLE_FULL
                     ? ellipse(&c.s, cx, cy, a, b, colour, node->flags & AST_FILLED)
                     : circle_arc(&c.s, cx, cy, a, b, angles, colour);
    if (!drawn) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
}
