/*
 * Graphics (docs/basic.md, "The screen"): SCREEN and SCREENRES open a
 * graphics mode, PSET and LINE draw, POINT reads a pixel, PALETTE changes
 * the 8-bit palette, SCREENINFO describes the mode; and the colours COLOR
 * and BORDER take. The KERNAL's graphics calls do the work: the bitmap is
 * the program's, shown in place of text memory.
 *
 * Colours: in text mode 0-15 are FreeBASIC's 16 text colours and anything
 * above is &HRRGGBB; in an 8-bit mode they are palette numbers 0-255, in
 * 16- and 32-bit modes &HRRGGBB.
 */
#include "basic/interpreter/runtime.h"

#define COORDINATE_MAX 65535 /* the KERNAL's limit for a line's ends */
#define WHITE_RGB      0xFFFFFF
#define WHITE_INDEX    15 /* in the default palette */

/* FreeBASIC's 16 text colours (the EGA's), for COLOR 0 to 15 in text mode. */
static const uint32_t text_colors[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

/* FreeBASIC's graphics modes: the size of SCREEN 1 to 21 (0: none). */
static const uint16_t mode_sizes[22][2] = {
    [1] = { 320,  200  },
      [2] = { 640,  200  },
      [7] = { 320,  200  },
      [8] = { 640,  200  },
    [9] = { 640,  350  },
      [11] = { 640,  480  },
      [12] = { 640,  480  },
      [13] = { 320,  200  },
    [14] = { 320,  240  },
      [15] = { 400,  300  },
      [16] = { 512,  384  },
      [17] = { 640,  400  },
    [18] = { 640,  480  },
      [19] = { 800,  600  },
      [20] = { 1024, 768  },
      [21] = { 1280, 1024 },
};

/**
 * A colour as text mode takes it, for BORDER and COLOR in text mode: 0 to
 * 15 FreeBASIC's text colours, anything above an RGB colour.
 *
 * @param in    the interpreter
 * @param node  the colour's expression
 * @return      the colour, 0x00RRGGBB; raises ILLEGAL FUNCTION CALL if
 *              negative or above &HFFFFFF
 */
uint32_t rgb_value(interp_t *in, const ast_node_t *node) {
    int64_t n = eval_integer(in, node);
    if (n < 0 || n > 0xFFFFFF) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return n < 16 ? text_colors[n] : (uint32_t)n;
}

/**
 * A colour as the screen shown takes it: as rgb_value in text mode, a
 * palette number in an 8-bit mode, an RGB colour in the others.
 *
 * @param in    the interpreter
 * @param node  the colour's expression
 * @return      the colour; raises ILLEGAL FUNCTION CALL if out of range
 */
uint32_t colour_value(interp_t *in, const ast_node_t *node) {
    if (!in->graphics.shown) {
        return rgb_value(in, node);
    }
    int64_t n   = eval_integer(in, node);
    int64_t max = in->graphics.depth == 8 ? 255 : 0xFFFFFF;
    if (n < 0 || n > max) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (uint32_t)n;
}

/**
 * Sets the screen's text colours to in->fg and in->bg.
 *
 * @param in  the interpreter
 */
void graphics_colors(interp_t *in) {
    in->io->colors(in->io, in->fg, in->bg);
}

/**
 * Goes back to text mode, with the colours text had, if a graphics mode
 * is shown (SCREEN 0, and the end of a program).
 *
 * @param in  the interpreter
 */
void graphics_text(interp_t *in) {
    if (!in->graphics.shown) {
        return;
    }
    in->io->gfx_mode(in->io, SCREEN_MODE_TEXT);
    in->graphics.shown = false;
    in->fg             = in->graphics.text_fg;
    in->bg             = in->graphics.text_bg;
    graphics_colors(in);
}

/**
 * Puts the default palette back (PALETTE on its own, and the end of a
 * program).
 *
 * @param in  the interpreter
 */
void graphics_reset_palette(interp_t *in) {
    for (uint32_t i = 0; i < 256; i++) {
        in->io->palette_set(in->io, i, in->graphics.palette[i]);
    }
}

/**
 * Opens a graphics mode: a black bitmap of the size and depth asked for,
 * shown in place of text, white text on black, drawing from (0, 0).
 *
 * @param in      the interpreter
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @param line    the program line, for errors
 */
static void open_mode(interp_t *in, int64_t width, int64_t height, int64_t depth, uint32_t line) {
    bool fits = width >= SCREEN_BITMAP_MIN && width <= SCREEN_BITMAP_MAX
                && height >= SCREEN_BITMAP_MIN && height <= SCREEN_BITMAP_MAX
                && (depth == 8 || depth == 16 || depth == 32);
    if (!fits) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    int64_t r = in->io->gfx_set(in->io, (uint32_t)width, (uint32_t)height, (uint32_t)depth);
    if (r == 0) {
        r = in->io->gfx_mode(in->io, SCREEN_MODE_BITMAP);
    }
    if (r < 0) {
        kernal_error(in, r, line);
    }

    /* Text mode's colours are kept for when it comes back. */
    graphics_t *g = &in->graphics;
    if (!g->shown) {
        g->text_fg = in->fg;
        g->text_bg = in->bg;
    }
    g->shown  = true;
    g->depth  = (uint32_t)depth;
    g->width  = (uint32_t)width;
    g->height = (uint32_t)height;
    g->x      = 0;
    g->y      = 0;
    in->fg    = depth == 8 ? WHITE_INDEX : WHITE_RGB;
    in->bg    = 0;
    graphics_colors(in);
}

/**
 * SCREEN mode [, depth]: text mode for 0, else one of FreeBASIC's modes.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void screen(interp_t *in, const ast_node_t *node) {
    int64_t mode  = eval_integer(in, required(in, node, 0));
    int64_t depth = argument(node, 1) ? eval_integer(in, argument(node, 1)) : 8;
    if (mode == 0) {
        graphics_text(in);
        return;
    }
    if (mode < 0 || mode > 21 || mode_sizes[mode][0] == 0) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    open_mode(in, mode_sizes[mode][0], mode_sizes[mode][1], depth, node->line);
}

/**
 * A 0-255 colour part, as PALETTE index, r, g, b takes it.
 *
 * @param in    the interpreter
 * @param node  the part's expression
 * @param max   its largest value
 * @return      the part
 */
static uint32_t part(interp_t *in, const ast_node_t *node, int64_t max) {
    int64_t n = eval_integer(in, node);
    if (n < 0 || n > max) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (uint32_t)n;
}

/**
 * PALETTE index, colour (FreeBASIC's &HBBGGRR, each part 0-63, as in
 * QuickBASIC) or PALETTE index, r, g, b (each 0-255); PALETTE alone puts
 * the default palette back.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void palette(interp_t *in, const ast_node_t *node) {
    if (!argument(node, 0)) {
        graphics_reset_palette(in);
        return;
    }
    uint32_t index = part(in, argument(node, 0), 255);
    uint32_t r, g, b;
    if (argument(node, 2)) {
        r = part(in, required(in, node, 1), 255);
        g = part(in, argument(node, 2), 255);
        b = part(in, required(in, node, 3), 255);
    } else {
        uint32_t bgr = part(in, required(in, node, 1), 0x3F3F3F);
        if (bgr & 0xC0C0C0) {
            interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
        }
        r = (bgr & 0x3F) << 2 | (bgr & 0x3F) >> 4;
        g = (bgr >> 8 & 0x3F) << 2 | (bgr >> 8 & 0x3F) >> 4;
        b = (bgr >> 16 & 0x3F) << 2 | (bgr >> 16 & 0x3F) >> 4;
    }
    in->io->palette_set(in->io, index, r << 16 | g << 8 | b);
}

/**
 * SCREENINFO w, h, depth: the graphics mode's size and depth into the
 * variables named (any may be left out); 0 in text mode.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void screen_info(interp_t *in, const ast_node_t *node) {
    const graphics_t *g         = &in->graphics;
    const double      values[3] = { g->width, g->height, g->depth };
    for (uint32_t i = 0; i < 3; i++) {
        if (argument(node, i)) {
            assign(in, argument(node, i), cell_number(g->shown ? values[i] : 0));
        }
    }
}

/**
 * Runs SCREEN, SCREENRES, PALETTE or SCREENINFO.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_graphics_command(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_SCREEN:
        screen(in, node);
        break;
    case TOK_SCREENRES:
        open_mode(in, eval_integer(in, required(in, node, 0)),
                  eval_integer(in, required(in, node, 1)),
                  argument(node, 2) ? eval_integer(in, argument(node, 2)) : 8, node->line);
        break;
    case TOK_PALETTE:
        palette(in, node);
        break;
    default: /* SCREENINFO */
        screen_info(in, node);
        break;
    }
}

/**
 * A coordinate: rounded, and within what the KERNAL takes.
 *
 * @param in    the interpreter
 * @param node  its expression
 * @return      it
 */
static int coordinate(interp_t *in, const ast_node_t *node) {
    int64_t n = eval_integer(in, node);
    if (n < -COORDINATE_MAX || n > COORDINATE_MAX) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (int)n;
}

/**
 * Sets the pen for PSET and LINE: the colour given, or the text colour.
 * Drawing needs a graphics mode.
 *
 * @param in      the interpreter
 * @param colour  the colour's expression, or NULL
 * @param line    the program line, for errors
 */
static void pen(interp_t *in, const ast_node_t *colour, uint32_t line) {
    if (!in->graphics.shown) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    in->io->gfx_pen(in->io, colour ? colour_value(in, colour) : in->fg);
}

/**
 * Runs PSET (x, y) [, colour].
 *
 * @param in    the interpreter
 * @param node  the PSET
 */
void exec_pset(interp_t *in, const ast_node_t *node) {
    int x = coordinate(in, node->a->a);
    int y = coordinate(in, node->a->b);
    pen(in, node->c, node->line);
    in->io->gfx_plot(in->io, x, y);
    in->graphics.x = x;
    in->graphics.y = y;
}

/**
 * Draws a line; both ends are within the KERNAL's range.
 *
 * @param in  the interpreter
 * @param x0  start column
 * @param y0  start row
 * @param x1  end column
 * @param y1  end row
 */
static void draw(interp_t *in, int x0, int y0, int x1, int y1) {
    in->io->gfx_line(in->io, x0, y0, x1, y1);
}

/**
 * Fills a box, one row at a time, only the rows on the bitmap.
 *
 * @param in  the interpreter
 * @param x0  one corner's column
 * @param y0  its row
 * @param x1  the other corner's column
 * @param y1  its row
 */
static void fill(interp_t *in, int x0, int y0, int x1, int y1) {
    int top    = y0 < y1 ? y0 : y1;
    int bottom = y0 < y1 ? y1 : y0;
    if (top < 0) {
        top = 0;
    }
    if (bottom >= (int)in->graphics.height) {
        bottom = (int)in->graphics.height - 1;
    }
    for (int y = top; y <= bottom; y++) {
        draw(in, x0, y, x1, y);
    }
}

/**
 * Runs LINE [(x1, y1)] - (x2, y2) [, colour [, B | BF]]: a line, a box or
 * a filled box. Without a start it starts where drawing last ended.
 *
 * @param in    the interpreter
 * @param node  the LINE
 */
void exec_line(interp_t *in, const ast_node_t *node) {
    int x0 = (int)in->graphics.x, y0 = (int)in->graphics.y;
    if (node->a) {
        x0 = coordinate(in, node->a->a);
        y0 = coordinate(in, node->a->b);
    }
    int x1 = coordinate(in, node->b->a);
    int y1 = coordinate(in, node->b->b);
    pen(in, node->c, node->line);

    if (node->flags & AST_FILLED) {
        fill(in, x0, y0, x1, y1);
    } else if (node->flags & AST_BOX) {
        draw(in, x0, y0, x1, y0);
        draw(in, x1, y0, x1, y1);
        draw(in, x1, y1, x0, y1);
        draw(in, x0, y1, x0, y0);
    } else {
        draw(in, x0, y0, x1, y1);
    }
    in->graphics.x = x1;
    in->graphics.y = y1;
}

/**
 * POINT(x, y): a pixel's colour (a palette number at 8 bits), or -1 off
 * the bitmap, as in FreeBASIC.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the colour
 */
double graphics_point(interp_t *in, const ast_node_t *node) {
    int x = coordinate(in, node->a);
    int y = coordinate(in, required(in, node, 1));
    if (!in->graphics.shown) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    int64_t colour = in->io->gfx_pixel(in->io, x, y);
    return colour < 0 ? -1 : (double)colour;
}
