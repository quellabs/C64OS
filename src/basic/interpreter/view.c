/*
 * VIEW and WINDOW (docs/basic.md, "Views and windows"), and what the
 * drawing statements draw on, as FreeBASIC's graphics do (gfxlib2,
 * gfx_view.c, gfx_window.c, gfx_core.c's fb_hTranslateCoord).
 *
 * The view is a rectangle of the screen that drawing is cut to. After
 * VIEW its coordinates count from its own corner, after VIEW SCREEN from
 * the screen's. So a statement draws on a canvas: a surface that is the
 * view's rectangle of the work page (or an image, which is a view of its
 * own), and an offset taken off coordinates for VIEW SCREEN.
 *
 * A window gives the view coordinates of its own: WINDOW (x1, y1) -
 * (x2, y2) puts (x1, y1) at its bottom left corner and (x2, y2) at its
 * top right, y counting up; WINDOW SCREEN keeps y counting down. As in
 * fbc, coordinates are SINGLEs, worked out in SINGLE: a point maps onto
 * the view's pixels 0 to width - 1, while PMAP maps onto 0 to width.
 */
#include "basic/interpreter/runtime.h"

/**
 * Makes the view the whole screen again.
 *
 * @param g  the graphics state
 */
static void whole_view(graphics_t *g) {
    g->view_x = g->view_y = 0;
    g->view_w             = g->surface.width;
    g->view_h             = g->surface.height;
    g->view_set = g->view_screen = false;
}

/**
 * Sets VIEW and WINDOW back, for a new graphics mode: the view is the
 * whole screen, there is no window.
 *
 * @param in  the interpreter
 */
void view_reset(interp_t *in) {
    whole_view(&in->graphics);
    in->graphics.window = in->graphics.window_screen = false;
}

/**
 * What a drawing statement draws on: an image, or the screen's work page
 * cut to the view. Either needs a graphics mode.
 *
 * @param in     the interpreter
 * @param image  the image's expression, or NULL for the screen
 * @param c      receives the canvas
 * @param line   the program line, for errors
 */
void graphics_canvas(interp_t *in, const ast_node_t *image, canvas_t *c, uint32_t line) {
    const graphics_t *g = &in->graphics;
    c->x = c->y = 0;
    c->screen   = false;
    if (!image_target(in, image, &c->s, line)) {
        return;
    }

    /* The screen: the view's rectangle of the work page. */
    c->x      = g->view_x;
    c->y      = g->view_y;
    c->screen = g->view_screen;
    c->s.pixels += (size_t)g->view_y * c->s.pitch + (size_t)g->view_x * (c->s.depth / 8);
    c->s.width  = g->view_w;
    c->s.height = g->view_h;
}

/**
 * Maps a point a program gives onto a canvas's pixels, as fbc does: a
 * window's coordinates onto the canvas's size, rounded to the nearest
 * pixel, y turned over unless WINDOW SCREEN, and VIEW SCREEN's taken
 * from the screen's corner. A pixel past what src/gfx takes is ILLEGAL
 * FUNCTION CALL.
 *
 * @param in    the interpreter
 * @param c     the canvas
 * @param x     the point's x
 * @param y     its y
 * @param px    receives the pixel's column, on the canvas
 * @param py    receives its row
 * @param line  the program line, for errors
 */
void graphics_map(interp_t *in, const canvas_t *c, float x, float y, int32_t *px, int32_t *py,
                  uint32_t line) {
    const graphics_t *g = &in->graphics;
    if (g->window) {
        x = ((x - g->win_x) * (float)(c->s.width - 1)) / g->win_w;
        y = ((y - g->win_y) * (float)(c->s.height - 1)) / g->win_h;
    }
    int64_t col = graphics_pixel(in, x, line), row = graphics_pixel(in, y, line);
    if (g->window && !g->window_screen) {
        row = (int64_t)c->s.height - 1 - row;
    }
    if (c->screen) {
        col -= c->x;
        row -= c->y;
    }

    if (col < -GFX_COORD_MAX || col > GFX_COORD_MAX || row < -GFX_COORD_MAX
        || row > GFX_COORD_MAX) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    *px = (int32_t)col;
    *py = (int32_t)row;
}

/**
 * Moves the last point to the middle of the view, as CLS does in a
 * graphics mode: its pixel, in the coordinates programs give. (fbc puts
 * it at the view's middle counted from the screen's corner, which is
 * that pixel only without a window or after VIEW SCREEN: see "Where fbc
 * has a bug".)
 *
 * @param in  the interpreter
 */
void view_centre(interp_t *in) {
    graphics_t *g = &in->graphics;
    if (!g->shown) {
        return;
    }
    float x = (float)(g->view_w / 2), y = (float)(g->view_h / 2);

    /* A window's coordinates of the pixel: graphics_map backwards. */
    if (g->window) {
        float w = (float)(g->view_w - 1), h = (float)(g->view_h - 1);
        y = g->window_screen ? y : h - y;
        x = w > 0 ? x * g->win_w / w + g->win_x : g->win_x;
        y = h > 0 ? y * g->win_h / h + g->win_y : g->win_y;
    } else if (g->view_screen) {
        x += (float)g->view_x;
        y += (float)g->view_y;
    }
    g->x = x;
    g->y = y;
}

/**
 * Fills the view with a colour, the text on the screen left as it is,
 * and moves the last point to its middle: CLS 1, and VIEW's fill.
 *
 * @param in      the interpreter
 * @param colour  the colour, as programs give it
 */
void view_fill(interp_t *in, uint32_t colour) {
    canvas_t c;
    graphics_canvas(in, NULL, &c, in->line);
    gfx_fill(&c.s, 0, 0, (int32_t)c.s.width - 1, (int32_t)c.s.height - 1, colour);
    view_centre(in);
}

/**
 * Draws VIEW's border: a box around the view, one pixel out, on the
 * whole screen. Its corners are kept to one pixel off the screen, where
 * an edge further off draws nothing either.
 *
 * @param in      the interpreter
 * @param corner  the view's corners, x1 <= x2 and y1 <= y2
 * @param colour  the border's colour
 */
static void view_border(interp_t *in, const int64_t corner[4], uint32_t colour) {
    const gfx_surface_t *s = &in->graphics.surface;
    int32_t              edge[4];
    for (int i = 0; i < 4; i++) {
        int64_t v    = corner[i] + (i < 2 ? -1 : 1);
        int64_t last = i % 2 ? s->height : s->width;
        edge[i]      = (int32_t)(v < -1 ? -1 : v > last ? last : v);
    }
    gfx_box(s, edge[0], edge[1], edge[2], edge[3], colour);
}

/**
 * Reads VIEW's or WINDOW's corners, put in order: x1 <= x2, y1 <= y2.
 *
 * @param in      the interpreter
 * @param points  the corners' POINTs
 * @param whole   whether they are whole numbers (VIEW's LONGs), else SINGLEs
 * @param v       receives x1, y1, x2, y2
 */
static void corners(interp_t *in, const ast_node_t *points, bool whole, double v[4]) {
    const ast_node_t *values[4] = { points->a, points->b, points->next->a, points->next->b };
    for (int i = 0; i < 4; i++) {
        if (whole) {
            v[i] = (double)(int32_t)eval_integer(in, values[i]);
        } else {
            float single = (float)eval_number(in, values[i]);
            v[i]         = single;
        }
    }
    for (int i = 0; i < 2; i++) {
        if (v[i + 2] < v[i]) {
            double t = v[i];
            v[i]     = v[i + 2];
            v[i + 2] = t;
        }
    }
}

/**
 * Sets the view to the rectangle given, as fbc's VIEW does: one wholly
 * off the screen changes nothing; otherwise the border is drawn, the
 * view is the part on the screen, and the fill fills it.
 *
 * @param in           the interpreter
 * @param node         the VIEW: its c and d tell whether a fill and a
 *                     border were given
 * @param corner       its corners, in order
 * @param fill_colour  the fill colour
 * @param border       the border's colour
 */
static void set_view(interp_t *in, const ast_node_t *node, const int64_t corner[4],
                     uint32_t fill_colour, uint32_t border) {
    graphics_t *g = &in->graphics;
    int64_t     w = g->surface.width, h = g->surface.height;
    if (corner[0] >= w || corner[1] >= h || corner[2] < 0 || corner[3] < 0) {
        return;
    }
    g->view_set    = true;
    g->view_screen = node->flags & AST_SCREEN;
    if (node->d) {
        view_border(in, corner, border);
    }

    /* The part on the screen. */
    int64_t x1 = corner[0] < 0 ? 0 : corner[0], y1 = corner[1] < 0 ? 0 : corner[1];
    int64_t x2 = corner[2] >= w ? w - 1 : corner[2], y2 = corner[3] >= h ? h - 1 : corner[3];
    g->view_x = (int32_t)x1;
    g->view_y = (int32_t)y1;
    g->view_w = (uint32_t)(x2 - x1 + 1);
    g->view_h = (uint32_t)(y2 - y1 + 1);
    if (node->c) {
        view_fill(in, fill_colour);
    }
}

/**
 * Runs VIEW [SCREEN] [(x1, y1) - (x2, y2) [, [fill] [, border]]]: sets
 * the view, or without corners sets it back to the whole screen. In
 * text mode it does nothing, as fbc's.
 *
 * @param in    the interpreter
 * @param node  the VIEW
 */
void exec_view(interp_t *in, const ast_node_t *node) {
    double v[4] = { 0 };
    if (node->a) {
        corners(in, node->a, true, v);
    }
    uint32_t fill_colour = node->c ? colour_value(in, node->c) : 0;
    uint32_t border      = node->d ? colour_value(in, node->d) : 0;
    if (!in->graphics.shown) {
        return;
    }

    /* Without corners, the whole screen again. */
    if (!node->a) {
        whole_view(&in->graphics);
        return;
    }
    int64_t corner[4] = { (int64_t)v[0], (int64_t)v[1], (int64_t)v[2], (int64_t)v[3] };
    set_view(in, node, corner, fill_colour, border);
}

/**
 * Runs WINDOW [SCREEN] [(x1, y1) - (x2, y2)]: the coordinates the view's
 * corners have from now on. Without corners, or with all four 0, as in
 * fbc, there is no window. In text mode it does nothing, as fbc's.
 *
 * @param in    the interpreter
 * @param node  the WINDOW
 */
void exec_window(interp_t *in, const ast_node_t *node) {
    double v[4] = { 0 };
    if (node->a) {
        corners(in, node->a, false, v);
    }
    graphics_t *g = &in->graphics;
    if (!g->shown) {
        return;
    }

    /* The corner and size, in SINGLE. */
    g->window        = v[0] != 0 || v[1] != 0 || v[2] != 0 || v[3] != 0;
    g->window_screen = g->window && (node->flags & AST_SCREEN);
    g->win_x         = (float)v[0];
    g->win_y         = (float)v[1];
    g->win_w         = (float)v[2] - (float)v[0];
    g->win_h         = (float)v[3] - (float)v[1];
}

/**
 * fbc's PMAP: maps a coordinate between the window's and the view's
 * pixels, in SINGLE. 0 and 1 map a window's x and y onto pixels, 2 and
 * 3 pixels onto a window's; without a window a coordinate stays as it
 * is. Any other function gives 0.
 *
 * @param g     the graphics state
 * @param v     the coordinate
 * @param func  the function, 0 to 3
 * @return      the coordinate mapped
 */
static float pmap(const graphics_t *g, float v, int64_t func) {
    float w = (float)g->view_w, h = (float)g->view_h, flip = (float)((int32_t)g->view_h - 1);
    if (func < 0 || func > 3) {
        return 0;
    }
    if (!g->window) {
        return v;
    }
    switch (func) {
    case 0:
        return ((v - g->win_x) * w) / g->win_w;
    case 1:
        v = ((v - g->win_y) * h) / g->win_h;
        return g->window_screen ? v : flip - v;
    case 2:
        return ((v * g->win_w) / w) + g->win_x;
    default:
        v = g->window_screen ? v : flip - v;
        return ((v * g->win_h) / h) + g->win_y;
    }
}

/**
 * PMAP(coordinate, function): a coordinate mapped between the window's
 * and the view's pixels (pmap); 0 in text mode, as in fbc.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the coordinate, a SINGLE
 */
double view_pmap(interp_t *in, const ast_node_t *node) {
    float   v    = (float)eval_number(in, node->a);
    int64_t func = (int32_t)eval_integer(in, node->a->next);
    if (!in->graphics.shown) {
        return 0;
    }
    return (double)pmap(&in->graphics, v, func);
}

/**
 * A SINGLE as fbc's POINT gives it, a ULONG: its whole part's low 32
 * bits; 0 where it has none (the x86's answer).
 *
 * @param v  the value
 * @return   the ULONG
 */
static uint32_t as_ulong(float v) {
    if (!(v > -9.2e18f && v < 9.2e18f)) {
        return 0;
    }
    return (uint32_t)(int64_t)v;
}

/**
 * POINT(function), fbc's other POINT: the last point, 0 and 1 its x and
 * y as pixels of the view (PMAP's 0 and 1), 2 and 3 as the program gave
 * them; any other function 0. The function is the SINGLE's whole part.
 *
 * @param in    the interpreter
 * @param func  the function
 * @return      the value, a ULONG as fbc's POINT gives it
 */
static double last_point(interp_t *in, float func) {
    const graphics_t *g = &in->graphics;
    int64_t           f = func > -2147483649.0f && func < 2147483648.0f ? (int64_t)func : -1;
    float             v = f == 0   ? pmap(g, g->x, 0)
                          : f == 1 ? pmap(g, g->y, 1)
                          : f == 2 ? g->x
                          : f == 3 ? g->y
                                   : 0;
    return (double)as_ulong(v);
}

/**
 * POINT(x, y [, image]): a pixel's colour (a palette number at 8 bits),
 * or -1 off the view or the image, as in FreeBASIC; POINT(function), the
 * last point (last_point). Only in a graphics mode.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the colour, or the coordinate
 */
double graphics_point(interp_t *in, const ast_node_t *node) {
    float x = (float)eval_number(in, node->a);
    if (!node->a->next) {
        if (!in->graphics.shown) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
        }
        return last_point(in, x);
    }
    float    y = (float)eval_number(in, node->a->next);
    canvas_t c;
    int32_t  px, py;
    graphics_canvas(in, node->a->next->next, &c, node->line);
    graphics_map(in, &c, x, y, &px, &py, node->line);
    return (double)gfx_point(&c.s, px, py);
}
