/*
 * VIEW PRINT (docs/basic.md, "Views and windows"): keeps text to some rows
 * of the screen, as FreeBASIC's rtlib does (io_view.c, io_viewhlp.c). The
 * KERNAL's console scrolls only those rows (k_text_view); BASIC keeps
 * which they are, for LOCATE, CLS and VIEW PRINT() itself.
 *
 * The rows count from 1 here, as in BASIC; a top of 0 means no VIEW PRINT
 * is set: every row of the screen shown.
 */
#include "basic/interpreter/runtime.h"

/**
 * The rows text is kept to: those VIEW PRINT set, or every row.
 *
 * @param in      the interpreter
 * @param top     receives the first, from 1
 * @param bottom  receives the last
 */
void view_print_rows(interp_t *in, int64_t *top, int64_t *bottom) {
    int cols, rows;
    in->io->screen_size(in->io, &cols, &rows);
    bool set = in->text_top > 0 && in->text_bottom <= rows;
    *top     = set ? in->text_top : 1;
    *bottom  = set ? in->text_bottom : rows;
}

/**
 * Whether VIEW PRINT keeps text to fewer rows than the screen's.
 *
 * @param in  the interpreter
 * @return    true if it does
 */
bool view_print_set(interp_t *in) {
    int     cols, rows;
    int64_t top, bottom;
    in->io->screen_size(in->io, &cols, &rows);
    view_print_rows(in, &top, &bottom);
    return top > 1 || bottom < rows;
}

/**
 * Lets text use every row of the screen shown again, as a new mode, WIDTH
 * and the end of a program do.
 *
 * @param in  the interpreter
 */
void view_print_reset(interp_t *in) {
    int cols, rows;
    in->io->screen_size(in->io, &cols, &rows);
    in->text_top    = 0;
    in->text_bottom = 0;
    if (rows > 0) {
        in->io->text_view(in->io, 0, (uint32_t)rows - 1);
    }
}

/**
 * Sets the rows text is kept to, as fbc's fb_ConsoleViewEx: 0 is the
 * screen's first or last row, a number below 0 keeps the row as it is.
 * Rows that are not the screen's, or a top below the bottom, change
 * nothing and are no error. When something is set the cursor goes to the
 * start of the top row.
 *
 * @param in      the interpreter
 * @param top     the first row, from 1
 * @param bottom  the last
 * @return        the rows afterwards: top + bottom * 65536, or 0 if
 *                they were wrong
 */
static double set_rows(interp_t *in, int64_t top, int64_t bottom) {
    int     cols, rows;
    int64_t now_top, now_bottom;
    in->io->screen_size(in->io, &cols, &rows);
    view_print_rows(in, &now_top, &now_bottom);

    /* Each row: as given, or the screen's edge for 0, or kept. */
    bool update = top >= 0 || bottom >= 0;
    top         = top > 0 ? top : top == 0 ? 1 : now_top;
    bottom      = bottom > 0 ? bottom : bottom == 0 ? rows : now_bottom;
    if (top > bottom || top < 1 || bottom > rows) {
        return 0;
    }

    if (update) {
        in->text_top    = (int32_t)top;
        in->text_bottom = (int32_t)bottom;
        in->io->text_view(in->io, (uint32_t)top - 1, (uint32_t)bottom - 1);
        in->io->cursor_set(in->io, 0, (int)top - 1);
    }
    return (double)top + (double)bottom * 65536;
}

/**
 * Runs VIEW PRINT [top TO bottom]: text is kept to those rows, all of
 * them without.
 *
 * @param in    the interpreter
 * @param node  the VIEW_PRINT
 */
void exec_view_print(interp_t *in, const ast_node_t *node) {
    int64_t top    = node->a ? eval_integer(in, node->a) : 0;
    int64_t bottom = node->b ? eval_integer(in, node->b) : 0;
    set_rows(in, top, bottom);
}

/**
 * VIEW PRINT() as a function: the rows text is kept to, the top plus the
 * bottom times 65536.
 *
 * @param in    the interpreter
 * @param node  the VIEW_PRINT
 * @return      its value, a LONG
 */
cell_t eval_view_print(interp_t *in, const ast_node_t *node) {
    (void)node;
    return cell_whole(TOK_LONG, (int64_t)set_rows(in, -1, -1));
}
