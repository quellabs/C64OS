/*
 * Graphics (docs/basic.md, "The screen"): SCREEN and SCREENRES open a
 * graphics mode, PSET and LINE draw, POINT reads a pixel, PALETTE changes
 * the 8-bit palette, SCREENINFO describes the mode; and the colours COLOR
 * and BORDER take. The KERNAL opens the mode and shows the bitmap in place
 * of text memory; BASIC draws into it itself, with src/gfx, so a PSET costs
 * no KERNAL call (docs/kernel-boundary.md).
 *
 * Colours: in text mode 0-15 are FreeBASIC's 16 text colours and anything
 * above is &HRRGGBB; in an 8-bit mode they are palette numbers 0-255, in
 * 16- and 32-bit modes &HRRGGBB.
 */
#include "basic/interpreter/runtime.h"
#include "gfx/gfx.h"
#include "lib/lib.h"

#define WHITE_RGB   0xFFFFFF
#define ALPHA       0xFF000000u /* FreeBASIC's alpha byte, which RGB sets */
#define WHITE_INDEX 15          /* in the default palette */
#define SCREEN_RATE 60          /* the screen's refresh, in Hz (SCREENINFO) */

/* FreeBASIC's graphics modes: the size of SCREEN 1 to 21 (0: none) and
 * the pages it has when SCREEN names none (gfxlib2, gfx_screen.c). */
static const uint16_t mode_sizes[22][3] = {
    [1] = { 320,  200,  8 },
      [2] = { 640,  200,  1 },
      [7] = { 320,  200,  8 },
    [8] = { 640,  200,  4 },
      [9] = { 640,  350,  2 },
      [11] = { 640,  480,  1 },
    [12] = { 640,  480,  1 },
      [13] = { 320,  200,  1 },
      [14] = { 320,  240,  1 },
    [15] = { 400,  300,  1 },
      [16] = { 512,  384,  1 },
      [17] = { 640,  400,  1 },
    [18] = { 640,  480,  1 },
      [19] = { 800,  600,  1 },
      [20] = { 1024, 768,  1 },
    [21] = { 1280, 1024, 1 },
};

/**
 * A colour as text mode takes it, for BORDER and COLOR in text mode: 0 to
 * 15 FreeBASIC's text colours, anything else an RGB colour. As in
 * FreeBASIC, no colour is wrong: only its low 32 bits count, and of an
 * RGB colour the low 24 (RGB's alpha byte goes).
 *
 * @param in    the interpreter
 * @param node  the colour's expression
 * @return      the colour, 0x00RRGGBB
 */
uint32_t rgb_value(interp_t *in, const ast_node_t *node) {
    uint32_t n = (uint32_t)eval_integer(in, node);
    return n < GFX_EGA_COLORS ? gfx_ega_colors[n] : n & 0xFFFFFF;
}

/**
 * A colour as the screen shown takes it: as rgb_value in text mode, a
 * palette number (its low 8 bits) in an 8-bit mode, the low 32 bits in
 * the others, alpha included, as FreeBASIC keeps them.
 *
 * @param in    the interpreter
 * @param node  the colour's expression
 * @return      the colour
 */
uint32_t colour_value(interp_t *in, const ast_node_t *node) {
    if (!in->graphics.shown) {
        return rgb_value(in, node);
    }
    uint32_t n = (uint32_t)eval_integer(in, node);
    return in->graphics.surface.depth == 8 ? n & 0xFF : n;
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
    view_print_reset(in);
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
 * shown in place of text, white text on black, drawing from (0, 0). At 32
 * bits, white and black are FreeBASIC's, with their alpha byte
 * (&HFFFFFFFF, &HFF000000), and the bitmap starts so.
 *
 * @param in      the interpreter
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @param pages   how many pages, 1 to SCREEN_PAGES_MAX
 * @param line    the program line, for errors
 */
static void open_mode(interp_t *in, int64_t width, int64_t height, int64_t depth, int64_t pages,
                      uint32_t line) {
    bool fits = width >= SCREEN_BITMAP_MIN && width <= SCREEN_BITMAP_MAX
                && height >= SCREEN_BITMAP_MIN && height <= SCREEN_BITMAP_MAX
                && (depth == 8 || depth == 16 || depth == 32) && pages <= SCREEN_PAGES_MAX;
    if (!fits) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    graphics_t       *g    = &in->graphics;
    kernal_gfx_info_t info = { 0 };
    int64_t r = in->io->gfx_set(in->io, (uint32_t)width, (uint32_t)height, (uint32_t)depth,
                                (uint32_t)pages);
    if (r == 0) {
        r = in->io->gfx_mode(in->io, SCREEN_MODE_BITMAP);
    }
    if (r == 0) {
        r = in->io->gfx_info(in->io, &info);
    }
    if (r == 0) {
        r = in->io->gfx_surface(in->io, &g->surface);
    }
    if (r < 0) {
        kernal_error(in, r, line);
    }

    /* Page 0 is drawn on and shown; the palette ports start at entry 0. */
    g->pages     = info.pages;
    g->page_size = info.page_size;
    g->work = g->visible = 0;
    g->dac_index = g->dac_part = g->dac_levels = 0;
    g->retrace                                 = false;
    view_reset(in);
    view_print_reset(in);

    /* Text mode's colours are kept for when it comes back. */
    if (!g->shown) {
        g->text_fg = in->fg;
        g->text_bg = in->bg;
    }
    g->shown = true;
    g->x     = 0;
    g->y     = 0;
    in->fg   = depth == 8 ? WHITE_INDEX : depth == 32 ? ALPHA | WHITE_RGB : WHITE_RGB;
    in->bg   = depth == 32 ? ALPHA : 0;
    graphics_colors(in);
    if (depth == 32) {
        gfx_clear(&g->surface, in->bg);
    }
}

/**
 * Works out the arguments past the pages, which change nothing: the flags
 * (fbc's window and driver choices) and the refresh rate (60).
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 * @param from  the first of them, from 0
 */
static void ignored_arguments(interp_t *in, const ast_node_t *node, uint32_t from) {
    for (uint32_t i = from; i < from + 2; i++) {
        if (argument(node, i)) {
            eval_integer(in, argument(node, i));
        }
    }
}

/**
 * The pages SCREEN or SCREENRES asks for: none or 0 and less is the
 * mode's own number, as fbc's.
 *
 * @param in      the interpreter
 * @param node    the COMMAND
 * @param i       the pages' argument, from 0
 * @param normal  the mode's own number
 * @return        the pages
 */
static int64_t pages_argument(interp_t *in, const ast_node_t *node, uint32_t i, int64_t normal) {
    int64_t pages = argument(node, i) ? eval_integer(in, argument(node, i)) : 0;
    return pages > 0 ? pages : normal;
}

/**
 * SCREEN mode [, depth [, pages [, flags [, rate]]]]: text mode for 0,
 * else one of FreeBASIC's modes.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void screen(interp_t *in, const ast_node_t *node) {
    int64_t mode  = eval_integer(in, required(in, node, 0));
    int64_t depth = argument(node, 1) ? eval_integer(in, argument(node, 1)) : 8;
    int64_t known = mode > 0 && mode <= 21 ? mode : 0;
    int64_t pages = pages_argument(in, node, 2, mode_sizes[known][2]);
    ignored_arguments(in, node, 3);
    if (mode == 0) {
        graphics_text(in);
        return;
    }
    if (!known || mode_sizes[mode][0] == 0) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    open_mode(in, mode_sizes[mode][0], mode_sizes[mode][1], depth, pages, node->line);

    /* CIRCLE's aspect, as fbc's: a mode's pixels are as tall as a 4:3
     * screen makes them. */
    in->graphics.aspect =
        (float)(4.0 / 3.0 * ((float)mode_sizes[mode][1] / (float)mode_sizes[mode][0]));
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
 * PALETTE index, colour (FreeBASIC's &HBBGGRR, each part 0-63) or
 * PALETTE index, r, g, b (each 0-255); PALETTE alone puts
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
        in->io->palette_set(in->io, index, graphics_dac(bgr));
        return;
    }
    in->io->palette_set(in->io, index, r << 16 | g << 8 | b);
}

/**
 * A colour as the VGA's DAC takes it, &HBBGGRR with 6 bits each (PALETTE
 * index, colour; the palette ports), as 0x00RRGGBB: each level stretched
 * to 8 bits, 63 to 255.
 *
 * @param bgr  the colour
 * @return     the colour, 0x00RRGGBB
 */
uint32_t graphics_dac(uint32_t bgr) {
    uint32_t r = bgr & 0x3F, g = bgr >> 8 & 0x3F, b = bgr >> 16 & 0x3F;
    r = r << 2 | r >> 4;
    g = g << 2 | g >> 4;
    b = b << 2 | b >> 4;
    return r << 16 | g << 8 | b;
}

/**
 * SCREENINFO w, h, depth, bpp, pitch, rate, driver: the graphics mode's
 * size, bits and bytes per pixel, bytes per row of SCREENPTR's bitmap, the
 * screen's 60 Hz and the driver's name ("SIXTYFOUR") into the variables
 * named (any may be left out); 0 and "" in text mode, but the rate.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void screen_info(interp_t *in, const ast_node_t *node) {
    const gfx_surface_t *s         = &in->graphics.surface;
    bool                 shown     = in->graphics.shown;
    const double         values[6] = {
        s->width, s->height, s->depth, s->depth / 8.0, s->pitch, SCREEN_RATE
    };
    for (uint32_t i = 0; i < 6; i++) {
        if (argument(node, i)) {
            assign(in, argument(node, i), cell_number(shown || i == 5 ? values[i] : 0));
        }
    }

    /* The driver: the screen's own. */
    if (argument(node, 6)) {
        const char *driver = shown ? "SIXTYFOUR" : "";
        assign(in, argument(node, 6),
               cell_string(string_new(in->heap, driver, strlen(driver), node->line)));
    }
}

/**
 * SCREENPTR: the address of the bitmap shown, its top row's first byte,
 * where a pointer may draw (graphics_holds); 0 in text mode.
 *
 * @param in  the interpreter
 * @return    the address, a UINTEGER
 */
cell_t graphics_pointer(const interp_t *in) {
    const uint8_t *pixels = in->graphics.shown ? in->graphics.surface.pixels : NULL;
    return cell_whole(TOK_UINTEGER, (int64_t)(uintptr_t)pixels);
}

/**
 * Makes SCREENLIST's list: the real modes of the display the screen is
 * on (display 0) in a depth, sorted by width, then height, as fbc's.
 *
 * @param in     the interpreter
 * @param depth  bits per pixel; one no display shows gives an empty list
 * @param line   the program line, for errors
 */
static void list_modes(interp_t *in, int64_t depth, uint32_t line) {
    graphics_t           *g = &in->graphics;
    kernal_display_info_t info;
    int64_t               count = in->io->display(in->io, 0, &info);
    if (count < 0) {
        kernal_error(in, count, line);
    }

    /* Each mode in the depth, put in its place among those before. */
    uint32_t bit  = depth == 8 ? KERNAL_DEPTH_8 : depth == 16 ? KERNAL_DEPTH_16 : 0;
    bit           = depth == 32 ? KERNAL_DEPTH_32 : bit;
    g->mode_count = g->mode_next = 0;
    for (uint32_t i = 0; count > 0 && i < info.mode_count && i < KERNAL_DISPLAY_MODES_MAX; i++) {
        uint32_t mode = info.modes[i].width << 16 | (info.modes[i].height & 0xFFFF);
        uint32_t at   = g->mode_count;
        if (!(info.modes[i].depths & bit)) {
            continue;
        }
        for (; at > 0 && g->modes[at - 1] > mode; at--) {
            g->modes[at] = g->modes[at - 1];
        }
        g->modes[at] = mode;
        g->mode_count++;
    }
}

/**
 * SCREENLIST(depth): with a depth, the first of the display's real modes
 * in it, as width SHL 16 OR height; without one (or 0), the next; 0 after
 * the last, as fbc. A bitmap of another size still works, drawn scaled
 * into the screen.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN: a the depth, or NULL
 * @return      the mode, a LONG
 */
cell_t graphics_list(interp_t *in, const ast_node_t *node) {
    graphics_t *g     = &in->graphics;
    int64_t     depth = node->a ? eval_integer(in, node->a) : 0;
    if (depth > 0) {
        list_modes(in, depth, node->line);
    }

    uint32_t mode = g->mode_next < g->mode_count ? g->modes[g->mode_next] : 0;
    g->mode_next += mode ? 1 : 0;
    return cell_whole(TOK_LONG, (int32_t)mode);
}

/**
 * A text colour's number among FreeBASIC's 16 text colours.
 *
 * @param rgb  the colour, 0x00RRGGBB
 * @return     0 to 15, or -1 if it is none of them
 */
static int text_colour_number(uint32_t rgb) {
    for (int i = 0; i < GFX_EGA_COLORS; i++) {
        if (gfx_ega_colors[i] == rgb) {
            return i;
        }
    }
    return -1;
}

/**
 * A cell's colours as SCREEN(row, column, flag) gives them. In text mode,
 * as fbc's console: the text colour's number plus 16 times the
 * background's; of an RGB colour, which text mode has besides, the text
 * colour, or with flag 2 the background, as at 32 bits. In a graphics
 * mode as fbc's fb_GfxReadXY: at 8 bits the text colour plus 256 times
 * the background, at 16 the 16-bit colour widened to 32 bits with alpha
 * &HFF, at 32 the colour as given.
 *
 * @param in    the interpreter
 * @param cell  the cell
 * @param flag  the flag, not 0
 * @return      the colours
 */
static uint32_t cell_colours(const interp_t *in, screen_cell_t cell, int32_t flag) {
    uint32_t one = flag == 2 ? cell.bg : cell.fg;
    if (!in->graphics.shown) {
        int fg = text_colour_number(cell.fg), bg = text_colour_number(cell.bg);
        return fg >= 0 && bg >= 0 ? (uint32_t)(fg + bg * 16) : one;
    }
    switch (in->graphics.surface.depth) {
    case 8:
        return cell.fg + (cell.bg << 8);
    case 16:
        return gfx_decode(16, gfx_encode(16, one)) | ALPHA;
    default:
        return one;
    }
}

/**
 * SCREEN(row, column [, flag]): the character at a place of the text, or
 * with a flag its colours (cell_colours); 0 off the screen, as fbc.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN: a the row, then the column and the flag
 * @return      the value, a ULONG
 */
cell_t graphics_read_cell(interp_t *in, const ast_node_t *node) {
    int32_t row  = (int32_t)eval_integer(in, argument(node, 0));
    int32_t col  = (int32_t)eval_integer(in, argument(node, 1));
    int32_t flag = argument(node, 2) ? (int32_t)eval_integer(in, argument(node, 2)) : 0;

    screen_cell_t cell;
    if (row < 1 || col < 1
        || in->io->text_get(in->io, (uint32_t)col - 1, (uint32_t)row - 1, &cell) != 0) {
        return cell_whole(TOK_ULONG, 0);
    }
    return cell_whole(TOK_ULONG, flag == 0 ? cell.ch : cell_colours(in, cell, flag));
}

/**
 * Whether bytes are all in the bitmap's pages, SCREENPTR's and the
 * others': the work page is SCREENPTR's now, another may be after
 * SCREENSET.
 *
 * @param in       the interpreter
 * @param address  the first byte
 * @param size     how many
 * @return         true if they are
 */
bool graphics_holds(const interp_t *in, uint64_t address, uint64_t size) {
    const graphics_t *g = &in->graphics;
    uint64_t start      = (uint64_t)(uintptr_t)g->surface.pixels - (uint64_t)g->work * g->page_size;
    uint64_t bytes =
        (uint64_t)(g->pages - 1) * g->page_size + (uint64_t)g->surface.pitch * g->surface.height;
    return g->shown && g->surface.pixels && address >= start && size <= bytes
           && address - start <= bytes - size;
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
    case TOK_SCREENRES: {
        int64_t width  = eval_integer(in, required(in, node, 0));
        int64_t height = eval_integer(in, required(in, node, 1));
        int64_t depth  = argument(node, 2) ? eval_integer(in, argument(node, 2)) : 8;
        int64_t pages  = pages_argument(in, node, 3, 1);
        ignored_arguments(in, node, 4);
        open_mode(in, width, height, depth, pages, node->line);
        in->graphics.aspect = 1; /* square pixels, as fbc's SCREENRES */
        break;
    }
    case TOK_PALETTE:
        palette(in, node);
        break;
    default: /* SCREENINFO */
        screen_info(in, node);
        break;
    }
}

/**
 * A coordinate's pixel, as FreeBASIC finds it: the SINGLE rounded to the
 * nearest whole number, halves away from 0; within what src/gfx takes.
 *
 * @param in    the interpreter
 * @param v     the coordinate
 * @param line  the program line, for errors
 * @return      the pixel's column or row
 */
static int pixel(interp_t *in, float v, uint32_t line) {
    if (!(v > -GFX_COORD_MAX - 1 && v < GFX_COORD_MAX + 1)) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    int n = v > 0 ? (int)(v + 0.5f) : (int)(v - 0.5f);
    if (n < -GFX_COORD_MAX || n > GFX_COORD_MAX) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    return n;
}

/**
 * Works out a point (x, y) as FreeBASIC does, in SINGLE; one written
 * STEP (x, y) is relative to another.
 *
 * @param in      the interpreter
 * @param point   the POINT
 * @param from_x  what a STEP point's x is relative to
 * @param from_y  and its y
 * @param x       receives the x
 * @param y       receives the y
 */
static void place(interp_t *in, const ast_node_t *point, float from_x, float from_y, float *x,
                  float *y) {
    *x = (float)eval_number(in, point->a);
    *y = (float)eval_number(in, point->b);
    if (point->flags & AST_STEP) {
        *x += from_x;
        *y += from_y;
    }
}

/**
 * The colour PSET and LINE draw in: the one given, or the text colour
 * (the background colour for PRESET). Drawing needs a graphics mode.
 *
 * @param in          the interpreter
 * @param colour      the colour's expression, or NULL
 * @param background  whether one left out is the background colour
 * @param line        the program line, for errors
 * @return            the colour, in the bitmap's form
 */
static uint32_t pen(interp_t *in, const ast_node_t *colour, bool background, uint32_t line) {
    if (!in->graphics.shown) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    if (colour) {
        return colour_value(in, colour);
    }
    return background ? in->bg : in->fg;
}

/**
 * The colour a drawing statement draws in: the one given, or the text
 * colour. Drawing needs a graphics mode.
 *
 * @param in      the interpreter
 * @param colour  the colour's expression, or NULL
 * @param line    the program line, for errors
 * @return        the colour, in the bitmap's form
 */
uint32_t graphics_pen(interp_t *in, const ast_node_t *colour, uint32_t line) {
    return pen(in, colour, false, line);
}

/**
 * A colour given as a number to a drawing command, as the graphics mode
 * takes it: its low byte at 8 bits. Drawing needs a graphics mode.
 *
 * @param in      the interpreter
 * @param colour  the colour
 * @return        it, as programs give colours at the mode's depth
 */
uint32_t graphics_mask(interp_t *in, uint32_t colour) {
    if (!in->graphics.shown) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, in->line);
    }
    return in->graphics.surface.depth == 8 ? colour & 0xFF : colour;
}

/**
 * Works out a drawing statement's point, relative to the last one if
 * written STEP, and makes it the last point.
 *
 * @param in     the interpreter
 * @param point  the POINT
 * @param x      receives the x
 * @param y      receives the y
 */
void graphics_place(interp_t *in, const ast_node_t *point, float *x, float *y) {
    place(in, point, in->graphics.x, in->graphics.y, x, y);
    in->graphics.x = *x;
    in->graphics.y = *y;
}

/**
 * A coordinate's pixel, as FreeBASIC finds it (pixel).
 *
 * @param in    the interpreter
 * @param v     the coordinate
 * @param line  the program line, for errors
 * @return      the pixel's column or row
 */
int32_t graphics_pixel(interp_t *in, float v, uint32_t line) {
    return pixel(in, v, line);
}

/**
 * Runs PSET [image,] [STEP] (x, y) [, colour], or PRESET the same.
 *
 * @param in    the interpreter
 * @param node  the PSET
 */
void exec_pset(interp_t *in, const ast_node_t *node) {
    canvas_t c;
    float    x, y;
    int32_t  px, py;
    graphics_canvas(in, node->body, &c, node->line);
    place(in, node->a, in->graphics.x, in->graphics.y, &x, &y);
    uint32_t colour = pen(in, node->c, node->flags & AST_PRESET, node->line);

    in->graphics.x = x;
    in->graphics.y = y;
    graphics_map(in, &c, x, y, &px, &py, node->line);
    gfx_plot(&c.s, px, py, colour);
}

/**
 * The style a LINE draws in: 16 bits, of which only the low ones count.
 *
 * @param in     the interpreter
 * @param style  the style's expression, or NULL for a solid line
 * @return       the pattern
 */
static uint32_t line_style(interp_t *in, const ast_node_t *style) {
    return style ? (uint32_t)eval_integer(in, style) & 0xFFFF : 0xFFFF;
}

/**
 * Runs LINE [image,] [[STEP] (x1, y1)] - [STEP] (x2, y2) [, colour
 * [, B | BF [, style]]]: a line, a box or a filled box. Without a start
 * it starts where drawing last ended, where the end becomes the last
 * point. A filled box takes no style.
 *
 * @param in    the interpreter
 * @param node  the LINE
 */
void exec_line(interp_t *in, const ast_node_t *node) {
    canvas_t c;
    graphics_canvas(in, node->body, &c, node->line);
    float x0 = in->graphics.x, y0 = in->graphics.y, x1, y1;
    if (node->a) {
        place(in, node->a, x0, y0, &x0, &y0);
    }
    place(in, node->b, x0, y0, &x1, &y1);
    uint32_t colour = pen(in, node->c, false, node->line);
    uint32_t style  = line_style(in, node->d);
    in->graphics.x  = x1;
    in->graphics.y  = y1;

    /* The points' pixels, then the shape between them. */
    int32_t              a, b, cx, d;
    const gfx_surface_t *s = &c.s;
    graphics_map(in, &c, x0, y0, &a, &b, node->line);
    graphics_map(in, &c, x1, y1, &cx, &d, node->line);
    if (node->flags & AST_FILLED) {
        gfx_fill(s, a, b, cx, d, colour);
    } else if (node->flags & AST_BOX) {
        gfx_box_styled(s, a, b, cx, d, colour, style);
    } else {
        gfx_line_styled(s, a, b, cx, d, colour, style);
    }
}
