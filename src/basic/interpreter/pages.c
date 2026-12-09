/*
 * The bitmap's pages (docs/basic.md, "Pages"): SCREENSET, SCREENCOPY,
 * FLIP, PCOPY and SCREENSYNC, as FreeBASIC's (gfxlib2, gfx_page.c and
 * gfx_vsync.c). Drawing and PRINT go to the work page; the screen shows
 * the visible page, from the next frame on, so a page never shows half
 * drawn. Their failures do not stop the program: they give the error's
 * number, and set ERR.
 */
#include "basic/interpreter/runtime.h"
#include "lib/lib.h"

/**
 * A page argument: -1 if it was left out, as fbc's default.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @param i     which argument, from 0
 * @return      the page
 */
static int64_t page_argument(interp_t *in, const ast_node_t *node, uint32_t i) {
    return argument(node, i) ? eval_integer(in, argument(node, i)) : -1;
}

/**
 * Sets ERR, as the page functions do for a failure and for success.
 *
 * @param in    the interpreter
 * @param code  what happened
 * @return      its number, a LONG
 */
static cell_t result(interp_t *in, basic_error_code_t code) {
    in->err = basic_error_number(code);
    return cell_whole(TOK_LONG, in->err);
}

/**
 * Hands the work and the visible page on, and draws on the work page from
 * now on: the surface src/gfx draws on, and SCREENPTR.
 *
 * @param in    the interpreter
 * @param line  the program line, for errors
 */
static void take_pages(interp_t *in, uint32_t line) {
    graphics_t *g = &in->graphics;
    in->io->gfx_page(in->io, g->work, g->visible);
    int64_t r = in->io->gfx_surface(in->io, &g->surface);
    if (r < 0) {
        kernal_error(in, r, line);
    }
}

/**
 * SCREENSET [work] [, visible]: the page drawn on and the page shown; one
 * left out stays, both left out are page 0, a page there is not changes
 * nothing.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @return      the pages before, work OR visible SHL 8; -1 in text mode
 */
cell_t pages_set(interp_t *in, const ast_node_t *node) {
    graphics_t *g       = &in->graphics;
    int64_t     work    = page_argument(in, node, 0);
    int64_t     visible = page_argument(in, node, 1);
    if (!g->shown) {
        return cell_whole(TOK_LONG, -1);
    }

    int64_t before = g->work | g->visible << 8;
    if (work < 0 && visible < 0) {
        work = visible = 0;
    }
    g->work    = work >= 0 && work < g->pages ? (uint32_t)work : g->work;
    g->visible = visible >= 0 && visible < g->pages ? (uint32_t)visible : g->visible;
    take_pages(in, node->line);
    return cell_whole(TOK_LONG, before);
}

/**
 * Copies the view's pixels (all of them without a VIEW) from one page
 * onto the same place of another, as fbc's fb_GfxPageCopy does. The pages
 * are in the program's own memory, one after another from page 0.
 *
 * @param in    the interpreter
 * @param from  the page copied
 * @param to    the page copied onto
 */
static void copy_pixels(interp_t *in, uint32_t from, uint32_t to) {
    graphics_t *g     = &in->graphics;
    uint8_t    *first = g->surface.pixels - (size_t)g->work * g->page_size;
    size_t      offset =
        (size_t)g->view_y * g->surface.pitch + (size_t)g->view_x * (g->surface.depth / 8);
    const uint8_t *src = first + (size_t)from * g->page_size + offset;
    uint8_t       *dst = first + (size_t)to * g->page_size + offset;
    for (uint32_t row = 0; row < g->view_h; row++) {
        memmove(dst + (size_t)row * g->surface.pitch, src + (size_t)row * g->surface.pitch,
                (size_t)g->view_w * (g->surface.depth / 8));
    }
}

/**
 * SCREENCOPY [from] [, to], FLIP and PCOPY the same: copies a page onto
 * another, the work page onto the visible one if they are left out. As
 * fbc's, it copies the view's pixels (all of them without a VIEW) and all
 * the text. In text mode PCOPY copies text's one page onto itself; the
 * others fail.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @return      0, or ILLEGAL FUNCTION CALL's number
 */
cell_t pages_copy(interp_t *in, const ast_node_t *node) {
    graphics_t *g    = &in->graphics;
    int64_t     from = page_argument(in, node, 0);
    int64_t     to   = page_argument(in, node, 1);
    if (!g->shown) {
        bool one = node->op == TOK_PCOPY && from < 1 && to < 1;
        return result(in, one ? BASIC_OK : BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    }

    from = from < 0 ? g->work : from;
    to   = to < 0 ? g->visible : to;
    if (from >= g->pages || to >= g->pages) {
        return result(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    }
    int64_t r = in->io->text_copy(in->io, (uint32_t)from, (uint32_t)to);
    if (r < 0) {
        return result(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    }
    if (from != to) {
        copy_pixels(in, (uint32_t)from, (uint32_t)to);
    }
    return result(in, BASIC_OK);
}

/**
 * SCREENSYNC: waits for the next frame, which shows a visible page set
 * before it.
 *
 * @param in  the interpreter
 * @return    0; ILLEGAL FUNCTION CALL's number in text mode
 */
cell_t pages_sync(interp_t *in) {
    if (!in->graphics.shown) {
        return result(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL);
    }
    in->io->gfx_sync(in->io);
    return result(in, BASIC_OK);
}
