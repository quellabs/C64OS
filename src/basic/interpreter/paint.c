/*
 * PAINT (docs/basic.md, "The screen"): fills the area around a point, as
 * far as a border colour, with a colour or an 8 by 8 pattern, as
 * FreeBASIC's PAINT does. BASIC's own drawing, on the bitmap's surface
 * with src/gfx's pixels; the KERNAL has no part in it.
 *
 * The area is every pixel not of the border colour that can be reached
 * from the point going left, right, up and down without crossing one of
 * the border colour, the surface's edges ending it too. It is found and
 * painted a run of pixels at a time: a run is as long as a row of such
 * pixels goes, and the rows above and below it are searched for more.
 * Each pixel is marked when its run is found, so that none is taken
 * twice and what is painted (which may be the border colour) does not
 * change what is found.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

#define PATTERN_SIZE 256 /* bytes: 8 by 8 pixels of up to 4 bytes */
#define RUNS_FIRST   64  /* runs room is made for at first */

/* A run of pixels found, whose neighbouring rows are still to search. */
typedef struct {
    int32_t y, x0, x1;
} run_t;

/* A fill under way. */
typedef struct {
    interp_t            *in;
    const gfx_surface_t *s;
    int32_t              ox, oy;  /* s's corner on the screen, which a pattern lines up with */
    uint32_t             border;  /* the border's pixel value */
    uint32_t             colour;  /* the fill's pixel value */
    const uint8_t       *pattern; /* PATTERN_SIZE bytes, or NULL for the colour */
    uint8_t             *seen;    /* a bit for each pixel: found already */
    run_t               *runs;    /* the runs still to search around */
    size_t               count, room;
    uint32_t             line;
} paint_t;

/**
 * Whether a pixel ends the area: of the border colour, or found already.
 *
 * @param p  the fill
 * @param x  column, on the surface
 * @param y  row, on the surface
 * @return   true if it does
 */
static bool stops(const paint_t *p, int32_t x, int32_t y) {
    size_t at = (size_t)y * p->s->width + (size_t)x;
    if (p->seen[at / 8] & (1u << (at % 8))) {
        return true;
    }
    return gfx_read_raw(p->s->pixels + (size_t)y * p->s->pitch, (uint32_t)x, p->s->depth)
           == p->border;
}

/**
 * Paints a run and marks its pixels found. A pattern's pixel is the one
 * at the column and row on the screen (or the image), each taken modulo
 * 8, of its 8 by 8 pixels, as in fbc.
 *
 * @param p    the fill
 * @param run  the run
 */
static void paint_run(paint_t *p, const run_t *run) {
    uint8_t *row   = p->s->pixels + (size_t)run->y * p->s->pitch;
    uint32_t bytes = p->s->depth / 8;
    int32_t  y     = run->y + p->oy;
    for (int32_t x = run->x0; x <= run->x1; x++) {
        size_t at = (size_t)run->y * p->s->width + (size_t)x;
        p->seen[at / 8] |= (uint8_t)(1u << (at % 8));
        if (p->pattern) {
            memcpy(row + (size_t)x * bytes, p->pattern + ((y & 7) * 8 + ((x + p->ox) & 7)) * bytes,
                   bytes);
        } else {
            gfx_write_raw(row, (uint32_t)x, p->s->depth, p->colour);
        }
    }
}

/**
 * Keeps a run to search around later, making more room if needed.
 *
 * @param p    the fill
 * @param run  the run
 */
static void keep(paint_t *p, run_t run) {
    if (p->count == p->room) {
        size_t room = p->room ? p->room * 2 : RUNS_FIRST;
        run_t *more = heap_alloc(p->in->heap, room * sizeof(run_t), p->line);
        if (p->runs) {
            memcpy(more, p->runs, p->count * sizeof(run_t));
            heap_free(p->in->heap, p->runs);
        }
        p->runs = more;
        p->room = room;
    }
    p->runs[p->count++] = run;
}

/**
 * Takes the run a pixel of the area lies in: as far left and right as
 * the area goes. It is painted, and kept to search around.
 *
 * @param p  the fill
 * @param x  the pixel's column
 * @param y  its row
 * @return   the run's last column
 */
static int32_t take(paint_t *p, int32_t x, int32_t y) {
    run_t run = { y, x, x };
    while (run.x0 > 0 && !stops(p, run.x0 - 1, y)) {
        run.x0--;
    }
    while (run.x1 + 1 < (int32_t)p->s->width && !stops(p, run.x1 + 1, y)) {
        run.x1++;
    }
    paint_run(p, &run);
    keep(p, run);
    return run.x1;
}

/**
 * Searches a row beside a run for pixels of the area, and takes the runs
 * they lie in.
 *
 * @param p    the fill
 * @param run  the run
 * @param y    the row above or below it
 */
static void search(paint_t *p, run_t run, int32_t y) {
    if (y < 0 || y >= (int32_t)p->s->height) {
        return;
    }
    for (int32_t x = run.x0; x <= run.x1; x++) {
        if (!stops(p, x, y)) {
            x = take(p, x, y);
        }
    }
}

/**
 * Fills the area around a point, as far as a border colour. Nothing is
 * painted if the point is off the canvas or of the border colour.
 *
 * @param in       the interpreter
 * @param c        the canvas
 * @param x        the point's column, on the canvas
 * @param y        its row
 * @param colour   the fill colour, as programs give it
 * @param border   the border colour, the same
 * @param pattern  PATTERN_SIZE bytes of pixels to fill with, or NULL for
 *                 the colour
 * @param line     the program line, for errors
 */
void graphics_paint(interp_t *in, const canvas_t *c, int32_t x, int32_t y, uint32_t colour,
                    uint32_t border, const uint8_t *pattern, uint32_t line) {
    const gfx_surface_t *s = &c->s;
    if (!s->pixels || x < 0 || y < 0 || (uint32_t)x >= s->width || (uint32_t)y >= s->height) {
        return;
    }
    paint_t p = { .in      = in,
                  .s       = s,
                  .ox      = c->x,
                  .oy      = c->y,
                  .border  = gfx_encode(s->depth, border),
                  .colour  = gfx_encode(s->depth, colour),
                  .pattern = pattern,
                  .line    = line };
    if (gfx_read_raw(s->pixels + (size_t)y * s->pitch, (uint32_t)x, s->depth) == p.border) {
        return;
    }

    /* Each run found is searched around until none is left. */
    size_t pixels = (size_t)s->width * s->height;
    p.seen        = heap_alloc_zero(in->heap, (pixels + 7) / 8, line);
    take(&p, x, y);
    while (p.count) {
        run_t run = p.runs[--p.count];
        search(&p, run, run.y - 1);
        search(&p, run, run.y + 1);
    }
    heap_free(in->heap, p.runs);
    heap_free(in->heap, p.seen);
}

/**
 * Reads PAINT's pattern: up to PATTERN_SIZE bytes of a string, the rest 0.
 *
 * @param in       the interpreter
 * @param node     the pattern's expression
 * @param pattern  receives the bytes
 */
static void read_pattern(interp_t *in, const ast_node_t *node, uint8_t pattern[PATTERN_SIZE]) {
    basic_string_t *text = eval_string(in, node);
    size_t          n    = text->length < PATTERN_SIZE ? text->length : PATTERN_SIZE;
    memset(pattern, 0, PATTERN_SIZE);
    memcpy(pattern, text->text, n);
    string_release(in->heap, text);
}

/**
 * Runs PAINT [image,] [STEP] (x, y) [, [colour | pattern] [, border]]. With a
 * string the area is filled with its pattern, and the colour it would
 * have had is FreeBASIC's &HFFFF0000 (0 at 8 bits), which a border left
 * out is, as in fbc; otherwise a border left out is the fill colour.
 * The point becomes the last point.
 *
 * @param in    the interpreter
 * @param node  the PAINT
 */
void exec_paint(interp_t *in, const ast_node_t *node) {
    canvas_t c;
    graphics_canvas(in, node->body, &c, node->line);
    uint8_t pattern[PATTERN_SIZE];
    bool    patterned = node->c && node->c->type == TYPE_STRING;
    if (patterned) {
        read_pattern(in, node->c, pattern);
    }
    uint32_t colour =
        patterned ? graphics_mask(in, 0xFFFF0000u) : graphics_pen(in, node->c, node->line);
    uint32_t border = node->d ? colour_value(in, node->d) : colour;

    float   x, y;
    int32_t px, py;
    graphics_place(in, node->a, &x, &y);
    graphics_map(in, &c, x, y, &px, &py, node->line);
    graphics_paint(in, &c, px, py, colour, border, patterned ? pattern : NULL, node->line);
}
