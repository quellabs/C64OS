/*
 * PUT (docs/basic.md, "Images"): puts an image's pixels on the screen or on
 * another image, as FreeBASIC's PUT does, in one of its modes; DRAW
 * STRING's fonts are put so too. BASIC's own drawing: the KERNAL has no
 * part in it.
 *
 * A mode makes each pixel put of the image's pixel (src) and the one
 * under it (dst), in the pixel formats of src/gfx:
 *   PSET     src                  PRESET  NOT src, every bit
 *   AND      src AND dst          OR      src OR dst    XOR  src XOR dst
 *   TRANS    src, but none where src is the mask colour: 0 at 8 bits,
 *            &HF81F at 16, &HFF00FF at 32 (any alpha), whose alpha is
 *            then dropped
 *   ALPHA    at 32 bits, each part of dst moved towards src's by src's
 *            alpha / 256; else PSET. An 8-bit image put so on a 32-bit
 *            surface is an alpha mask: its pixels become dst's alpha
 *   ALPHA a  each part of dst moved towards src's by (a + 1) / 256 (at 16
 *            bits by ((a + 7) \ 8) / 32), the mask colour left out; at 8
 *            bits TRANS; a of 0 puts nothing
 *   ADD a    src's parts times a / 256 (at 16 bits as for ALPHA) added
 *            to dst's, each at most its largest; the mask colour left
 *            out; at 8 bits OR
 *   CUSTOM   what the program's FUNCTION f(src, dst, parameter) gives;
 *            at 16 bits it takes and gives &HRRGGBB, as POINT does
 * The moves are rounded down, as fbc's are.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

#define MASK_16 0xF81Fu
#define MASK_32 0xFF00FFu
#define RGB_32  0xFFFFFFu

/* The sizes of a 16-bit pixel's parts: shift and largest value. */
static const uint32_t part_shift[3] = { 0, 5, 11 }, part_max[3] = { 31, 63, 31 };

/**
 * Whether a pixel is the colour TRANS, ALPHA a and ADD leave out.
 *
 * @param src    the pixel
 * @param bytes  bytes per pixel
 * @return       true if it is
 */
static bool masked(uint32_t src, uint32_t bytes) {
    return bytes == 1 ? src == 0 : bytes == 2 ? src == MASK_16 : (src & RGB_32) == MASK_32;
}

/**
 * Moves a part of a colour towards another by a fraction, rounded down.
 *
 * @param d      the part under
 * @param s      the part put
 * @param a      the fraction's top
 * @param shift  its bottom, as a power of 2
 * @return       the new part
 */
static uint32_t towards(uint32_t d, uint32_t s, uint32_t a, uint32_t shift) {
    int32_t step = ((int32_t)s - (int32_t)d) * (int32_t)a;
    int32_t move = step >= 0 ? step >> shift : -((-step + (1 << shift) - 1) >> shift);
    return (uint32_t)((int32_t)d + move);
}

/**
 * Blends two pixels part by part, or adds one to the other: each part of
 * dst moved towards src's by a / 2^shift, or src's part times that added
 * to dst's, at most the part's largest.
 *
 * @param src    the pixel put
 * @param dst    the pixel under
 * @param bytes  bytes per pixel: 2 or 4 (all four bytes are parts)
 * @param a      the fraction's top
 * @param add    true to add
 * @return       the new pixel
 */
static uint32_t mix(uint32_t src, uint32_t dst, uint32_t bytes, uint32_t a, bool add) {
    uint32_t shift = bytes == 4 ? 8 : 5, out = 0;
    for (uint32_t i = 0; i < (bytes == 4 ? 4u : 3u); i++) {
        uint32_t at  = bytes == 4 ? i * 8 : part_shift[i];
        uint32_t max = bytes == 4 ? 255 : part_max[i];
        uint32_t s = (src >> at) & max, d = (dst >> at) & max, v;
        if (add) {
            v = d + ((s * a) >> shift);
            v = v > max ? max : v;
        } else {
            v = towards(d, s, a, shift);
        }
        out |= v << at;
    }
    return out;
}

/**
 * Calls CUSTOM's FUNCTION for a pixel: f(src, dst, parameter), ULONGs and
 * a pointer, as fbc calls it.
 *
 * @param p    the putter
 * @param src  the pixel put
 * @param dst  the pixel under
 * @return     what it gives, its low 32 bits
 */
static uint32_t blended(const putter_t *p, uint32_t src, uint32_t dst) {
    const uint64_t values[3] = { src, dst, p->param };
    ast_node_t     args[3];
    for (int i = 0; i < 3; i++) {
        args[i] = (ast_node_t){ .kind    = AST_NUMBER,
                                .line    = p->line,
                                .type    = TYPE_DOUBLE,
                                .numeric = i < 2 ? TOK_ULONG : TOK_UINTEGER,
                                .whole   = (int64_t)values[i],
                                .number  = (double)values[i],
                                .next    = i < 2 ? &args[i + 1] : NULL };
    }
    cell_t   result = call_typed(p->in, p->blender, p->type, NULL, args, p->line);
    uint32_t value  = (uint32_t)numeric_value(result, TOK_ULONG).whole;
    cell_clear(p->in->heap, &result);
    return value;
}

/**
 * A pixel as CUSTOM's FUNCTION gives it back, at 16 bits from &HRRGGBB.
 *
 * @param p      the putter
 * @param src    the pixel put
 * @param dst    the pixel under
 * @param bytes  bytes per pixel
 * @return       the new pixel
 */
static uint32_t custom(const putter_t *p, uint32_t src, uint32_t dst, uint32_t bytes) {
    if (bytes != 2) {
        return blended(p, src, dst) & (bytes == 1 ? 0xFF : 0xFFFFFFFF);
    }
    return gfx_encode(16, blended(p, gfx_decode(16, src), gfx_decode(16, dst)));
}

/**
 * Works out one pixel put in a mode that leaves the mask colour out:
 * TRANS, ALPHA a, ADD; and ALPHA. At 8 bits ADD is OR, ALPHA a TRANS
 * and ALPHA PSET; at 16 bits ALPHA is PSET too.
 *
 * @param p      the putter
 * @param src    the pixel put
 * @param dst    the pixel under
 * @param bytes  bytes per pixel under (the image's, but for an alpha mask)
 * @param keep   set to true if dst stays as it is
 * @return       the new pixel
 */
static uint32_t put_masked(const putter_t *p, uint32_t src, uint32_t dst, uint32_t bytes,
                           bool *keep) {
    if (p->mode == PUT_ALPHA) {
        return p->mask      ? (dst & RGB_32) | src << 24
               : bytes == 4 ? mix(src, dst, 4, src >> 24, false)
                            : src;
    }
    *keep = masked(src, bytes) && !(p->mode == PUT_ADD && bytes == 1);
    if (p->mode == PUT_TRANS || bytes == 1) {
        return p->mode == PUT_ADD ? src | dst : bytes == 4 ? src & RGB_32 : src;
    }

    /* The value counts modulo 256; ALPHA's moves by one more 256th. */
    uint32_t value = p->alpha & 0xFF;
    uint32_t a     = bytes == 2 ? (value + 7) >> 3 : p->mode == PUT_ADD ? value : value + 1;
    return mix(src, dst, bytes, a, p->mode == PUT_ADD);
}

/**
 * Works out one pixel put (the modes above).
 *
 * @param p      the putter
 * @param src    the pixel put
 * @param dst    the pixel under
 * @param bytes  bytes per pixel under (the image's, but for an alpha mask)
 * @param keep   set to true if dst stays as it is
 * @return       the new pixel
 */
static uint32_t put_pixel(const putter_t *p, uint32_t src, uint32_t dst, uint32_t bytes,
                          bool *keep) {
    uint32_t all = bytes == 4 ? 0xFFFFFFFF : (1u << (bytes * 8)) - 1;
    *keep        = false;
    switch (p->mode) {
    case PUT_PSET:
        return src;
    case PUT_PRESET:
        return ~src & all;
    case PUT_AND:
        return src & dst;
    case PUT_OR:
        return src | dst;
    case PUT_XOR:
        return src ^ dst;
    case PUT_CUSTOM:
        return custom(p, src, dst, bytes);
    default:
        return put_masked(p, src, dst, bytes, keep);
    }
}

/**
 * Puts a row of pixels of one surface on another, pixel by pixel in a mode.
 *
 * @param p      the putter
 * @param from   the row's first pixel
 * @param depth  bits per pixel there
 * @param to     where it goes
 * @param under  bits per pixel there
 * @param w      how many pixels
 */
static void put_row(const putter_t *p, const uint8_t *from, uint32_t depth, uint8_t *to,
                    uint32_t under, uint32_t w) {
    for (uint32_t col = 0; col < w; col++) {
        uint32_t s = gfx_read_raw(from, col, depth);
        uint32_t d = gfx_read_raw(to, col, under);
        bool     keep;
        uint32_t v = put_pixel(p, s, d, under / 8, &keep);
        if (!keep) {
            gfx_write_raw(to, col, under, v);
        }
    }
}

/**
 * Puts a rectangle of pixels of one surface on another in a mode. Both rectangles must lie on their surfaces.
 *
 * @param p    the putter
 * @param src  the surface put
 * @param sx   the rectangle's left column on it
 * @param sy   its top row
 * @param dst  the surface put on
 * @param dx   the left column there
 * @param dy   the top row there
 * @param w    the rectangle's width
 * @param h    its height
 */
void put_block(const putter_t *p, const gfx_surface_t *src, uint32_t sx, uint32_t sy,
               const gfx_surface_t *dst, uint32_t dx, uint32_t dy, uint32_t w, uint32_t h) {
    if ((p->mode == PUT_BLEND && p->alpha == 0) || !w || !h) {
        return; /* ALPHA 0 puts nothing, as in fbc */
    }

    /* PSET takes the pixels as they are: whole rows at a time. */
    bool   copied = p->mode == PUT_PSET && src->depth == dst->depth;
    size_t left = (size_t)sx * (src->depth / 8), left_to = (size_t)dx * (dst->depth / 8);
    for (uint32_t row = 0; row < h; row++) {
        const uint8_t *from = src->pixels + (size_t)(sy + row) * src->pitch + left;
        uint8_t       *to   = dst->pixels + (size_t)(dy + row) * dst->pitch + left_to;
        if (copied) {
            memmove(to, from, (size_t)w * (src->depth / 8));
        } else {
            put_row(p, from, src->depth, to, dst->depth, w);
        }
    }
}

/**
 * Puts a rectangle of an image at a place on a surface, as much of it as
 * falls on the surface.
 *
 * @param p    the putter
 * @param src  the image
 * @param r    the rectangle: x, y, width and height on the image
 * @param dst  the surface
 * @param dx   where its left edge goes
 * @param dy   where its top edge goes
 */
void put_clipped(const putter_t *p, const gfx_surface_t *src, const int64_t r[4],
                 const gfx_surface_t *dst, int64_t dx, int64_t dy) {
    int64_t sx = r[0], sy = r[1], w = r[2], h = r[3];
    if (dx < 0) {
        sx -= dx, w += dx, dx = 0;
    }
    if (dy < 0) {
        sy -= dy, h += dy, dy = 0;
    }
    w = dx + w > dst->width ? (int64_t)dst->width - dx : w;
    h = dy + h > dst->height ? (int64_t)dst->height - dy : h;
    if (w > 0 && h > 0) {
        put_block(p, src, (uint32_t)sx, (uint32_t)sy, dst, (uint32_t)dx, (uint32_t)dy, (uint32_t)w,
                  (uint32_t)h);
    }
}

/**
 * Works out a PUT_MODE's values: ALPHA's or ADD's (ADD's is 255 if left
 * out), CUSTOM's FUNCTION, from its pointer, and parameter.
 *
 * @param in    the interpreter
 * @param mode  the PUT_MODE
 * @param p     receives the putter
 * @param line  the program line, for errors
 */
void put_mode(interp_t *in, const ast_node_t *mode, putter_t *p, uint32_t line) {
    *p = (putter_t){ .in = in, .mode = (put_mode_t)mode->whole, .alpha = 255, .line = line };
    if (p->mode != PUT_CUSTOM) {
        p->alpha = mode->b ? (uint32_t)eval_integer(in, mode->b) : 255;
        return;
    }
    uint64_t address = (uint64_t)numeric_value(eval(in, mode->b), TOK_UINTEGER).whole;
    p->type          = mode->b->target;
    p->blender       = procedure_at(in, address, p->type, line);
    p->param         = mode->c ? (uint64_t)eval_integer(in, mode->c) : 0;
}

/**
 * Works out the part of an image PUT puts, as fbc does: (x1, y1) -
 * [STEP] (x2, y2), whole numbers, the second relative to the first if
 * written STEP; put in order, and each kept on the image.
 *
 * @param in      the interpreter
 * @param points  the two POINTs
 * @param src     the image
 * @param part    receives x1, y1, x2, y2
 */
static void put_part(interp_t *in, const ast_node_t *points, const gfx_surface_t *src,
                     int32_t part[4]) {
    const ast_node_t *second = points->next;
    part[0]                  = (int32_t)eval_integer(in, points->a);
    part[1]                  = (int32_t)eval_integer(in, points->b);
    part[2]                  = (int32_t)eval_integer(in, second->a);
    part[3]                  = (int32_t)eval_integer(in, second->b);
    if (second->flags & AST_STEP) {
        part[2] = (int32_t)((uint32_t)part[2] + (uint32_t)part[0]);
        part[3] = (int32_t)((uint32_t)part[3] + (uint32_t)part[1]);
    }

    /* In order, then on the image. */
    for (int i = 0; i < 4; i++) {
        if (i < 2 && part[i + 2] < part[i]) {
            int32_t t   = part[i];
            part[i]     = part[i + 2];
            part[i + 2] = t;
        }
        int32_t last = (int32_t)(i % 2 ? src->height : src->width) - 1;
        part[i]      = part[i] < 0 ? 0 : part[i] > last ? last : part[i];
    }
}

/**
 * Runs PUT [image,] [STEP] (x, y), source [, [(x1, y1) - [STEP] (x2, y2)]
 * [, mode]]: puts an image, or the part given, with its top left corner
 * at the point, which becomes the last point; what falls off the surface
 * is not put. The image must have the surface's depth (ALPHA's alpha
 * mask excepted), and an address other than 0: ILLEGAL FUNCTION CALL if
 * not, as in fbc.
 *
 * @param in    the interpreter
 * @param node  the IMAGE_PUT
 */
void exec_image_put(interp_t *in, const ast_node_t *node) {
    canvas_t      c;
    gfx_surface_t src;
    putter_t      p;
    float         x, y;
    int32_t       px, py;
    graphics_canvas(in, node->a, &c, node->line);
    graphics_place(in, node->b, &x, &y);
    graphics_map(in, &c, x, y, &px, &py, node->line);
    const gfx_surface_t *dst = &c.s;
    put_mode(in, node->d, &p, node->line);
    uint64_t source = image_address(in, node->c, NULL);
    if (!source) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line); /* as fbc's */
    }
    image_read(in, source, &src, node->line);
    if (src.depth != dst->depth) {
        p.mask = p.mode == PUT_ALPHA && src.depth == 8 && dst->depth == 32;
        if (!p.mask) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
        }
    }
    if (!src.width || !src.height) {
        return;
    }

    /* The part put, cut to what lies on the surface. */
    int32_t part[4] = { 0, 0, (int32_t)src.width - 1, (int32_t)src.height - 1 };
    if (node->d->a) {
        put_part(in, node->d->a, &src, part);
    }
    int64_t rect[4] = { part[0], part[1], (int64_t)part[2] - part[0] + 1,
                        (int64_t)part[3] - part[1] + 1 };
    put_clipped(&p, &src, rect, dst, px, py);
}
