/*
 * Images (docs/basic.md, "Images"): IMAGECREATE, IMAGEDESTROY, IMAGEINFO,
 * GET and PUT, as FreeBASIC's. BASIC's own drawing, like PAINT's: the
 * KERNAL has no part in it.
 *
 * An image is memory of the program's laid out as fbc lays it out: a
 * header of 32 bytes (fbc's PUT_HEADER: the type 7, bytes per pixel,
 * width, height and bytes per row, as 32-bit words), then the rows of
 * pixels, each padded to a multiple of 16 bytes, in the screen's pixel
 * formats (src/gfx). A header of any other type is QB's older one, which
 * images are still read from: one 32-bit word, of which the low 3 bits
 * are the bytes per pixel (0: the screen's), the next 13 the width and
 * the top 16 the height; its rows are not padded.
 *
 * Images are reached as pointers are, every byte checked (pointer_check):
 * a header or pixels outside the program's memory is ILLEGAL ADDRESS,
 * where fbc's result is undefined; so are bytes per pixel other than 1,
 * 2 or 4, as ILLEGAL FUNCTION CALL.
 */
#include "basic/interpreter/runtime.h"
#include "lib/analyzer.h"
#include "lib/lib.h"

#define IMAGE_TYPE  7  /* fbc's PUT_HEADER_NEW */
#define HEADER_SIZE 32 /* bytes before the pixels */
#define OLD_SIZE    4  /* the same, in QB's header */
#define ROW_ALIGN   16 /* each row's bytes are a multiple of it */

/* The header's 32-bit words. */
enum {
    WORD_TYPE,
    WORD_BYTES,
    WORD_WIDTH,
    WORD_HEIGHT,
    WORD_PITCH
};

/* What IMAGEINFO gives, in its parameters' order. */
enum {
    INFO_WIDTH,
    INFO_HEIGHT,
    INFO_BYTES,
    INFO_PITCH,
    INFO_PIXELS,
    INFO_SIZE,
    INFO_COUNT
};

/**
 * Reads one of a header's 32-bit words.
 *
 * @param at  the header
 * @param i   the word's number
 * @return    the word
 */
static uint32_t word_at(const uint8_t *at, uint32_t i) {
    uint32_t v;
    memcpy(&v, at + 4 * i, 4);
    return v;
}

/**
 * Writes one of a header's 32-bit words.
 *
 * @param at  the header
 * @param i   the word's number
 * @param v   the word
 */
static void word_put(uint8_t *at, uint32_t i, uint32_t v) {
    memcpy(at + 4 * i, &v, 4);
}

/**
 * The bytes of a row of an image, as fbc pads them.
 *
 * @param width  its pixels
 * @param bytes  bytes per pixel
 * @return       the row's bytes
 */
static uint64_t padded_row(uint64_t width, uint32_t bytes) {
    return (width * bytes + ROW_ALIGN - 1) & ~(uint64_t)(ROW_ALIGN - 1);
}

/**
 * Reads an image's header, as fbc does: fbc's own, or QB's (whose bytes
 * per pixel of 0 are the screen's). The header and the pixels are
 * checked as a pointer's bytes are.
 *
 * @param in       the interpreter
 * @param address  the image's address
 * @param s        receives its pixels, size, depth and bytes per row
 * @param line     the program line, for errors
 */
void image_read(interp_t *in, uint64_t address, gfx_surface_t *s, uint32_t line) {
    pointer_check(in, address, OLD_SIZE, line);
    uint8_t *at = (uint8_t *)(uintptr_t)address;
    uint32_t bytes, header = HEADER_SIZE;
    if (word_at(at, WORD_TYPE) == IMAGE_TYPE) {
        pointer_check(in, address, HEADER_SIZE, line);
        bytes     = word_at(at, WORD_BYTES);
        s->width  = word_at(at, WORD_WIDTH);
        s->height = word_at(at, WORD_HEIGHT);
        s->pitch  = word_at(at, WORD_PITCH);
    } else {
        uint32_t old = word_at(at, WORD_TYPE);
        bytes        = (old & 7) ? old & 7 : in->graphics.surface.depth / 8;
        s->width     = (old >> 3) & 0x1FFF;
        s->height    = old >> 16;
        s->pitch     = s->width * bytes;
        header       = OLD_SIZE;
    }

    /* Only the screen's pixel formats can be drawn with or on. */
    if ((bytes != 1 && bytes != 2 && bytes != 4) || (uint64_t)s->width * bytes > s->pitch) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    s->depth  = bytes * 8;
    s->pixels = at + header;
    if (s->width && s->height) {
        pointer_check(in, address + header, (uint64_t)s->pitch * s->height, line);
    }
}

/**
 * The address of an image a statement takes (check_types' expect_image):
 * a pointer's value; for an array's name alone, its first element's; for
 * an element that is no pointer, its own, the image then in the array's
 * memory from there on.
 *
 * @param in    the interpreter
 * @param node  the image's expression
 * @param end   if not NULL, receives where an array's elements end (0 for
 *              a pointer)
 * @return      the address
 */
uint64_t image_address(interp_t *in, const ast_node_t *node, uint64_t *end) {
    bool array = (node->kind == AST_NAME || node->kind == AST_MEMBER) && node->symbol
                 && node->symbol->kind == SYM_ARRAY && !(node->a && node->target);
    if (end) {
        *end = 0;
    }
    if (!array) {
        return (uint64_t)numeric_value(eval(in, node), TOK_UINTEGER).whole;
    }

    /* The array itself, for its first element and its end. */
    _Alignas(8) uint8_t room[ARRAY_VIEW_ROOM];
    ast_node_t          whole = *node;
    whole.a                   = NULL;
    const fb_array_t *a       = array_view(in->heap, array_place(in, &whole), (fb_array_t *)room);
    const uint8_t    *at      = node->a ? target_place(in, node).at : a->ptr;
    if (end && a->ptr) {
        *end = (uint64_t)(uintptr_t)a->ptr + (uint64_t)a->size;
    }
    return (uint64_t)(uintptr_t)at;
}

/**
 * What a graphics statement draws on or reads: an image, or the screen's
 * work page if none is given or its address is 0, as in fbc. Either
 * needs a graphics mode.
 *
 * @param in     the interpreter
 * @param image  the image's expression, or NULL
 * @param s      receives the surface
 * @param line   the program line, for errors
 * @return       true for the screen
 */
bool image_target(interp_t *in, const ast_node_t *image, gfx_surface_t *s, uint32_t line) {
    uint64_t address = image ? image_address(in, image, NULL) : 0;
    if (!in->graphics.shown) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
    if (!address) {
        *s = in->graphics.surface;
        return true;
    }
    image_read(in, address, s, line);
    return false;
}

/**
 * The colour IMAGECREATE fills an image with, as fbc's: the one given, at
 * 16 bits made RGB565; else the colour PUT's TRANS leaves out (0, &HF81F
 * at 16 bits, &HFFFF00FF at 32).
 *
 * @param in      the interpreter
 * @param colour  the colour's expression, or NULL
 * @param bytes   the image's bytes per pixel
 * @return        the pixel's value
 */
static uint32_t fill_colour(interp_t *in, const ast_node_t *colour, uint32_t bytes) {
    static const uint32_t mask[5] = { 0, 0, 0xF81F, 0, 0xFFFF00FF };
    if (!colour) {
        return mask[bytes];
    }
    uint32_t value = (uint32_t)eval_integer(in, colour);
    return bytes == 4 ? value : gfx_encode(bytes * 8, value);
}

/**
 * Makes an image: a header, and rows of pixels of one colour.
 *
 * @param in      the interpreter
 * @param width   its width
 * @param height  its height
 * @param bytes   bytes per pixel
 * @param value   the pixels' value
 * @return        its address; 0 if there is not enough memory
 */
static uint64_t new_image(interp_t *in, uint32_t width, uint32_t height, uint32_t bytes,
                          uint32_t value) {
    uint64_t pitch = padded_row(width, bytes);
    uint64_t size  = HEADER_SIZE + pitch * height;
    uint8_t *at =
        size > SIZE_MAX ? NULL : heap_alloc_kept(in->heap, (size_t)size, allocate_taker(in));
    if (!at) {
        return 0;
    }
    word_put(at, WORD_TYPE, IMAGE_TYPE);
    word_put(at, WORD_BYTES, bytes);
    word_put(at, WORD_WIDTH, width);
    word_put(at, WORD_HEIGHT, height);
    word_put(at, WORD_PITCH, (uint32_t)pitch);

    /* Every pixel of the rows, their padding too, as fbc fills them. */
    for (uint64_t i = 0; i < pitch * height / bytes; i++) {
        gfx_write_raw(at + HEADER_SIZE, (uint32_t)i, bytes * 8, value);
    }
    return (uint64_t)(uintptr_t)at;
}

/**
 * Works out IMAGECREATE(width, height [, [colour] [, depth]]): a new image,
 * of the screen's depth unless one is given, of the colour given or the
 * one TRANS leaves out (fill_colour). As in fbc, a size of 0 or less, a
 * depth that is not 8, 16 or 32 bits (1-8, 9-16 and 25-32 are taken so),
 * no graphics mode or not enough memory gives 0, and no error.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      the image's address, a UINTEGER
 */
cell_t image_create(interp_t *in, const ast_node_t *node) {
    int32_t width  = (int32_t)eval_integer(in, required(in, node, 0));
    int32_t height = (int32_t)eval_integer(in, required(in, node, 1));
    int32_t depth  = argument(node, 3) ? (int32_t)eval_integer(in, argument(node, 3)) : 0;
    if (!in->graphics.shown || width <= 0 || height <= 0) {
        return cell_whole(TOK_UINTEGER, 0);
    }
    uint32_t bytes = depth > 0 ? ((uint32_t)depth + 7) / 8 : in->graphics.surface.depth / 8;
    if (bytes != 1 && bytes != 2 && bytes != 4) {
        return cell_whole(TOK_UINTEGER, 0);
    }
    uint32_t value = fill_colour(in, argument(node, 2), bytes);
    return cell_whole(TOK_UINTEGER,
                      (int64_t)new_image(in, (uint32_t)width, (uint32_t)height, bytes, value));
}

/**
 * Runs IMAGEDESTROY image: gives an image's memory back. 0 does nothing;
 * memory the program did not take is ILLEGAL ADDRESS (in fbc, undefined).
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void image_destroy(interp_t *in, const ast_node_t *node) {
    uint8_t *at = (uint8_t *)(uintptr_t)numeric_value(eval(in, node->a), TOK_UINTEGER).whole;
    size_t   size;
    if (!at) {
        return;
    }
    if (!heap_kept(in->heap, at, &size)) {
        interp_raise(in, BASIC_ERR_ILLEGAL_ADDRESS, node->line);
    }
    heap_free(in->heap, at);
}

/**
 * Reads what IMAGEINFO tells of an image, as fbc's: from its header, which
 * is checked, the bytes per pixel as written (0 stays 0 in QB's).
 *
 * @param in       the interpreter
 * @param address  the image's address
 * @param values   receives INFO_COUNT values
 * @param line     the program line, for errors
 * @return         whether it is an image: not if its address is 0 or its
 *                 type 0
 */
static bool image_facts(interp_t *in, uint64_t address, int64_t values[INFO_COUNT], uint32_t line) {
    if (!address) {
        return false;
    }
    pointer_check(in, address, OLD_SIZE, line);
    const uint8_t *at   = (const uint8_t *)(uintptr_t)address;
    uint32_t       type = word_at(at, WORD_TYPE), header = HEADER_SIZE;
    if (type == 0) {
        return false;
    }
    if (type == IMAGE_TYPE) {
        pointer_check(in, address, HEADER_SIZE, line);
        for (uint32_t i = 0; i < 4; i++) {
            values[INFO_WIDTH + i] = word_at(at, (uint32_t[]){ 2, 3, 1, 4 }[i]);
        }
    } else {
        values[INFO_BYTES]  = type & 7;
        values[INFO_WIDTH]  = (type >> 3) & 0x1FFF;
        values[INFO_HEIGHT] = type >> 16;
        values[INFO_PITCH]  = values[INFO_WIDTH] * values[INFO_BYTES];
        header              = OLD_SIZE;
    }
    values[INFO_PIXELS] = (int64_t)(address + header);
    values[INFO_SIZE]   = header + values[INFO_PITCH] * values[INFO_HEIGHT];
    return true;
}

/**
 * Works out IMAGEINFO(image [, width [, height [, bytes [, pitch [, pixels
 * [, size]]]]]]), as a function or a statement: an image's facts into the
 * variables given, and 0. As in fbc, for no image (0, or of type 0) they
 * are -1 (the pixels' address 0) and the result is 1, ILLEGAL FUNCTION
 * CALL's number, with no error.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @return      0, or 1 for no image; a LONG
 */
cell_t image_info(interp_t *in, const ast_node_t *node) {
    uint64_t address = (uint64_t)numeric_value(eval(in, node->a), TOK_UINTEGER).whole;
    int64_t  values[INFO_COUNT];
    bool     found = image_facts(in, address, values, node->line);
    for (uint32_t i = 0; i < INFO_COUNT; i++) {
        const ast_node_t *variable = argument(node, i + 1);
        if (!variable) {
            continue;
        }
        if (i == INFO_PIXELS) {
            assign(in, variable, cell_whole(TOK_UINTEGER, found ? values[i] : 0));
        } else {
            assign(in, variable, cell_whole(TOK_LONGINT, found ? values[i] : -1));
        }
    }
    return cell_whole(TOK_LONG, found ? 0 : 1);
}

/**
 * Works out GET's corners, as fbc does: the first relative to the last
 * point if written STEP, the second to the first; the second becomes the
 * last point. They are put in order, and must lie on the canvas (in the
 * view, on the screen).
 *
 * @param in      the interpreter
 * @param points  the two POINTs
 * @param c       the canvas read
 * @param corner  receives x1, y1, x2, y2
 */
static void get_corners(interp_t *in, const ast_node_t *points, const canvas_t *c,
                        int32_t corner[4]) {
    uint32_t             line = points->line;
    const gfx_surface_t *s    = &c->s;
    float                x, y;
    graphics_place(in, points, &x, &y);
    graphics_map(in, c, x, y, &corner[0], &corner[1], line);
    graphics_place(in, points->next, &x, &y);
    graphics_map(in, c, x, y, &corner[2], &corner[3], line);
    for (int i = 0; i < 2; i++) {
        if (corner[i + 2] < corner[i]) {
            int32_t t     = corner[i];
            corner[i]     = corner[i + 2];
            corner[i + 2] = t;
        }
    }
    if (corner[0] < 0 || corner[1] < 0 || corner[2] >= (int32_t)s->width
        || corner[3] >= (int32_t)s->height) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, line);
    }
}

/**
 * Runs GET [image,] [STEP] (x1, y1) - [STEP] (x2, y2), dest: copies the
 * pixels of a rectangle of the screen (or of an image) into an image made
 * at dest, as fbc does: its header, then its rows, padded. Into an array
 * the image must fit: ILLEGAL FUNCTION CALL if not, its header written
 * already.
 *
 * @param in    the interpreter
 * @param node  the IMAGE_GET
 */
void exec_image_get(interp_t *in, const ast_node_t *node) {
    canvas_t canvas;
    int32_t  c[4];
    graphics_canvas(in, node->a, &canvas, node->line);
    get_corners(in, node->b, &canvas, c);
    const gfx_surface_t s     = canvas.s;
    uint32_t            bytes = s.depth / 8, width = (uint32_t)(c[2] - c[0] + 1);
    uint32_t            height = (uint32_t)(c[3] - c[1] + 1);
    uint64_t            pitch  = padded_row(width, bytes);

    /* The header, then the room for the rows is checked. */
    uint64_t end, address = image_address(in, node->c, &end);
    pointer_check(in, address, HEADER_SIZE, node->line);
    ANALYZER_ASSUME(address != 0); /* pointer_check raises an error for 0 */
    uint8_t *at = (uint8_t *)(uintptr_t)address;
    for (uint32_t i = 0; i < 5; i++) {
        word_put(at, i, (uint32_t[]){ IMAGE_TYPE, bytes, width, height, (uint32_t)pitch }[i]);
    }
    if (end && address + HEADER_SIZE + pitch * height > end) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    pointer_check(in, address + HEADER_SIZE, pitch * height, node->line);

    for (uint32_t row = 0; row < height; row++) {
        const uint8_t *from = s.pixels + (size_t)(c[1] + (int32_t)row) * s.pitch;
        memmove(at + HEADER_SIZE + row * pitch, from + (size_t)c[0] * bytes, width * bytes);
    }
}
