/*
 * DRAW STRING (docs/basic.md, "Images"): text drawn on the screen or on an
 * image. Without a font of the program's it is drawn in the 8x8 font the
 * text screen shows, in a colour, as FreeBASIC's is in its 8x8 font. A
 * program's font is an image laid out as FreeBASIC's: its first row
 * holds 0 (the version), the first and the last character's codes and
 * then each one's width, one byte each; the characters lie side by side
 * in the rows below, in order. Its characters are put as PUT puts images,
 * in a mode, TRANS if none is given.
 *
 * The pixels are fbc's, but where fbc's errors (docs/freebasic-bugs.md)
 * go against FreeBASIC's documentation: there the font's mode and value
 * never change the 8x8 font's colour, and the value is the one given.
 */
#include "basic/interpreter/runtime.h"
#include "gfx/font.h"

#define GLYPH_SIZE  8   /* the 8x8 font's characters, in pixels each way */
#define FONT_CODES  128 /* the codes the 8x8 font has */
#define HEADER_ROOM 3   /* the font's version, first and last code */

/* A program's font, read (font_read). */
typedef struct {
    gfx_surface_t glyphs;      /* the characters' rows: the image but its first row */
    uint32_t      first, last; /* the codes it has */
    uint32_t      at[256];     /* where each character starts, in pixels */
    uint8_t       width[256];  /* how wide each is */
} font_t;

/**
 * Draws text in the 8x8 font: each pixel set in a character's rows in the
 * colour, the rest left as it is. The codes the font has not, from 128
 * on, are drawn as '?', as the text screen shows them.
 *
 * @param s       the surface drawn on
 * @param x       the first character's left edge
 * @param y       the characters' top edge
 * @param text    the text
 * @param colour  the colour
 */
static void draw_8x8(const gfx_surface_t *s, int64_t x, int64_t y, const basic_string_t *text,
                     uint32_t colour) {
    for (size_t i = 0; i < text->length && x < (int64_t)s->width; i++, x += GLYPH_SIZE) {
        uint8_t        code  = (uint8_t)text->text[i];
        const uint8_t *glyph = font8x8[code < FONT_CODES ? code : '?'];

        /* Bit 0 of a row is its leftmost pixel (font.h). */
        for (int row = 0; row < GLYPH_SIZE; row++) {
            for (int col = 0; col < GLYPH_SIZE; col++) {
                if (glyph[row] & (1u << col)) {
                    gfx_plot(s, (int32_t)(x + col), (int32_t)(y + row), colour);
                }
            }
        }
    }
}

/**
 * Reads where a font's characters start and how wide each is, from its
 * first row; the codes may be given the wrong way round, as fbc takes
 * them. Widths that add up to more than a row holds are ILLEGAL FUNCTION
 * CALL, as in fbc.
 *
 * @param in    the interpreter
 * @param head  the font's first row
 * @param f     the font, its glyphs read; receives the codes and widths
 * @param line  the program line, for errors
 */
static void font_widths(interp_t *in, const uint8_t *head, font_t *f, uint32_t line) {
    f->first = head[1] < head[2] ? head[1] : head[2];
    f->last  = head[1] < head[2] ? head[2] : head[1];
    pointer_check(in, (uint64_t)(uintptr_t)head + HEADER_ROOM, f->last - f->first + 1, line);

    uint32_t at = 0;
    for (uint32_t code = f->first; code <= f->last; code++) {
        f->at[code]    = at;
        f->width[code] = head[HEADER_ROOM + code - f->first];
        at += f->width[code];
    }
    if (at > f->glyphs.width) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
}

/**
 * Reads a program's font. As fbc's, a font that would draw wholly above or
 * below the surface is not looked at further; one of another depth than
 * the surface's, without a row of characters or of another version is
 * ILLEGAL FUNCTION CALL.
 *
 * @param in       the interpreter
 * @param address  the font's address
 * @param dst      the surface drawn on
 * @param y        the characters' top edge on it
 * @param f        receives the font
 * @param line     the program line, for errors
 * @return         false if nothing of it would be drawn
 */
static bool font_read(interp_t *in, uint64_t address, const gfx_surface_t *dst, int64_t y,
                      font_t *f, uint32_t line) {
    gfx_surface_t image;
    image_read(in, address, &image, line);
    int64_t height = (int64_t)image.height - 1;
    if (y + height <= 0 || y >= (int64_t)dst->height) {
        return false;
    }

    /* The header row, all of whose bytes are checked as a pointer's. */
    if (image.depth != dst->depth || image.pitch < HEADER_ROOM + 1 || height <= 0) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    pointer_check(in, (uint64_t)(uintptr_t)image.pixels, (uint64_t)image.pitch * image.height,
                  line);
    if (image.pixels[0] != 0) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }

    /* The characters, as wide as a row holds pixels. */
    f->glyphs        = image;
    f->glyphs.pixels = image.pixels + image.pitch;
    f->glyphs.height = (uint32_t)height;
    f->glyphs.width  = image.pitch / (image.depth / 8);
    font_widths(in, image.pixels, f, line);
    return true;
}

/**
 * Draws text in a program's font, each character put as PUT puts a part
 * of an image. A character the font has not moves on by the font's
 * height, as fbc's does, and draws nothing.
 *
 * @param p     the putter, of DRAW STRING's mode
 * @param f     the font
 * @param dst   the surface drawn on
 * @param x     the first character's left edge
 * @param y     the characters' top edge
 * @param text  the text
 */
static void draw_font(const putter_t *p, const font_t *f, const gfx_surface_t *dst, int64_t x,
                      int64_t y, const basic_string_t *text) {
    for (size_t i = 0; i < text->length && x < (int64_t)dst->width; i++) {
        uint8_t code = (uint8_t)text->text[i];
        if (code < f->first || code > f->last) {
            x += f->glyphs.height;
            continue;
        }
        int64_t rect[4] = { f->at[code], 0, f->width[code], f->glyphs.height };
        put_clipped(p, &f->glyphs, rect, dst, x, y);
        x += f->width[code];
    }
}

/**
 * Works out DRAW STRING's text, kept until the statement ends, so that it
 * is given back too if a CUSTOM FUNCTION stops the program.
 *
 * @param in    the interpreter
 * @param node  the text's expression
 * @return      the text, NULL for ""
 */
static const basic_string_t *text_of(interp_t *in, const ast_node_t *node) {
    cell_t text = { .tag = CELL_STRING, .string = eval_string(in, node) };
    return temporary(in, text, node->line)->string;
}

/**
 * Runs DRAW STRING [image,] [STEP] (x, y), text [, [colour] [, [font]
 * [, mode]]]. Its point becomes the last point. In text mode it does
 * nothing, as fbc's: no error.
 *
 * @param in    the interpreter
 * @param node  the DRAW_STRING
 */
void exec_draw_string(interp_t *in, const ast_node_t *node) {
    const basic_string_t *text = text_of(in, node->c);
    if (!in->graphics.shown) {
        return;
    }
    gfx_surface_t dst;
    float         fx, fy;
    image_target(in, node->a, &dst, node->line);
    graphics_place(in, node->b, &fx, &fy);
    int64_t x = graphics_pixel(in, fx, node->line);
    int64_t y = graphics_pixel(in, fy, node->line);

    /* Without a font (or with one of 0), the 8x8 font in the colour. */
    const ast_node_t *mode    = node->d;
    uint64_t          address = mode->d ? image_address(in, mode->d, NULL) : 0;
    if (!address) {
        uint32_t colour = graphics_pen(in, mode->a, node->line);
        if (text) {
            draw_8x8(&dst, x, y, text, colour);
        }
        return;
    }

    /* With one, in its mode; the colour does not count. */
    putter_t p;
    font_t   f;
    put_mode(in, mode, &p, node->line);
    if (font_read(in, address, &dst, y, &f, node->line) && text) {
        draw_font(&p, &f, &dst, x, y, text);
    }
}
