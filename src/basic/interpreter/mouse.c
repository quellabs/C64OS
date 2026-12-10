/*
 * The mouse (docs/basic.md, "The mouse"): GETMOUSE and SETMOUSE, as
 * FreeBASIC's (gfxlib2, gfx_getmouse.c and gfx_setmouse.c). Their failures
 * do not stop the program: they give the error's number, and set ERR.
 */
#include "basic/interpreter/runtime.h"

#define VALUES 5 /* what GETMOUSE gives */

/**
 * Sets ERR, and gives the number a mouse function gives.
 *
 * @param in      the interpreter
 * @param failed  whether it failed
 * @return        0, or ILLEGAL FUNCTION CALL's number; a LONG
 */
static cell_t outcome(interp_t *in, bool failed) {
    in->err = basic_error_number(failed ? BASIC_ERR_ILLEGAL_FUNCTION_CALL : BASIC_OK);
    return cell_whole(TOK_LONG, in->err);
}

/**
 * GETMOUSE x, y [, wheel [, buttons [, clip]]]: where the mouse is and
 * which buttons are down, into the variables given; all -1 if there is no
 * mouse, or another screen is on the monitor.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @return      0, or ILLEGAL FUNCTION CALL's number
 */
cell_t mouse_get(interp_t *in, const ast_node_t *node) {
    kernal_mouse_t m              = { 0 };
    bool           failed         = in->io->mouse_get(in->io, &m) < 0;
    const int32_t  values[VALUES] = { m.x, m.y, m.wheel, (int32_t)m.buttons, m.clip };
    for (uint32_t i = 0; i < VALUES; i++) {
        const ast_node_t *variable = argument(node, i);
        if (variable) {
            assign(in, variable, cell_whole(TOK_LONGINT, failed ? -1 : values[i]));
        }
    }
    return outcome(in, failed);
}

/**
 * One of SETMOUSE's values.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @param i     which, from 0
 * @param none  what it is if it was left out
 * @return      the value, a LONG
 */
static int32_t value(interp_t *in, const ast_node_t *node, uint32_t i, int32_t none) {
    return argument(node, i) ? (int32_t)eval_integer(in, argument(node, i)) : none;
}

/**
 * SETMOUSE [x] [, y] [, visible] [, clip]: moves the mouse, and shows or
 * hides its pointer. In text mode it fails, as fbc's on a console.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @return      0, or ILLEGAL FUNCTION CALL's number
 */
cell_t mouse_set(interp_t *in, const ast_node_t *node) {
    int32_t x       = value(in, node, 0, KERNAL_MOUSE_KEEP);
    int32_t y       = value(in, node, 1, KERNAL_MOUSE_KEEP);
    int32_t visible = value(in, node, 2, -1);
    int32_t clip    = value(in, node, 3, -1);
    if (!in->graphics.shown) {
        return outcome(in, true);
    }
    return outcome(in, in->io->mouse_set(in->io, x, y, visible, clip) < 0);
}
