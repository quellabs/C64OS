/*
 * INP, OUT and WAIT (docs/basic.md, "Ports"). A program reaches no
 * hardware, but while a graphics mode is shown the VGA ports FreeBASIC's
 * graphics emulate work as there (gfxlib2, gfx_vgaemu.c): &H3DA's bit 3
 * (the VGA's "in vertical retrace") is set at the next frame and clear
 * after, in turn (retrace: not fbc's, which is always set), and at 8 bits &H3C7, &H3C8 and &H3C9 read and write the
 * palette, an entry as three 6-bit levels, red first. Any other port is
 * NO PRIVILEGES, as fbc's on a system that keeps programs from the ports:
 * INP gives its number, negated, and sets ERR; OUT and WAIT stop.
 */
#include "basic/interpreter/runtime.h"

#define PORT_DAC_READ  0x3C7 /* the palette entry to read from */
#define PORT_DAC_WRITE 0x3C8 /* the palette entry to write to */
#define PORT_DAC_DATA  0x3C9 /* a level of the entry; then the next level */
#define PORT_STATUS    0x3DA /* bit 3: in vertical retrace */

/**
 * Moves the palette ports on to the next level: after blue, the next
 * entry's red.
 *
 * @param g  the graphics state
 */
static void next_level(graphics_t *g) {
    if (++g->dac_part == 3) {
        g->dac_part  = 0;
        g->dac_index = (g->dac_index + 1) & 255;
    }
}

/**
 * Reads &H3DA. Its bit 3 is set during the vertical retrace and clear the
 * rest of the time, as on a VGA: reads alternate, and the read that finds
 * it set comes at the next frame; the first after a mode is set finds it
 * clear. So both WAIT &H3DA, 8 and QB's WAIT &H3DA, 8, 8 end, where fbc's
 * always gives 8 and never ends the second (docs/fbc-bug-wait-3da.md).
 *
 * @param in  the interpreter
 * @return    8 in the retrace, else 0
 */
static int64_t retrace(interp_t *in) {
    graphics_t *g   = &in->graphics;
    bool        set = g->retrace;
    g->retrace      = !set;
    if (!set) {
        return 0;
    }
    in->io->gfx_sync(in->io);
    return 8;
}

/**
 * Reads a port, if it is one the graphics mode emulates.
 *
 * @param in    the interpreter
 * @param port  the port
 * @return      its value, or -1 for one it does not
 */
static int64_t port_in(interp_t *in, uint32_t port) {
    graphics_t *g = &in->graphics;
    if (!g->shown) {
        return -1;
    }
    if (port == PORT_STATUS) {
        return retrace(in);
    }
    if (port != PORT_DAC_DATA || g->surface.depth > 8) {
        return -1;
    }

    /* The entry's red, green or blue, at the DAC's 6 bits. */
    uint32_t rgb   = in->io->palette_get(in->io, g->dac_index);
    uint32_t level = rgb >> (16 - 8 * g->dac_part) & 0xFF;
    next_level(g);
    return level >> 2;
}

/**
 * Writes a port, if it is one the graphics mode emulates.
 *
 * @param in     the interpreter
 * @param port   the port
 * @param value  the byte written
 * @return       false for a port it does not
 */
static bool port_out(interp_t *in, uint32_t port, uint32_t value) {
    graphics_t *g = &in->graphics;
    if (!g->shown || g->surface.depth > 8) {
        return false;
    }
    if (port == PORT_DAC_READ || port == PORT_DAC_WRITE) {
        g->dac_index  = value & 255;
        g->dac_part   = 0;
        g->dac_levels = 0;
        return true;
    }
    if (port != PORT_DAC_DATA) {
        return false;
    }

    /* Three levels make a colour, &HBBGGRR as PALETTE takes it. */
    g->dac_levels |= (value & 0x3F) << (8 * g->dac_part);
    if (g->dac_part == 2) {
        in->io->palette_set(in->io, g->dac_index, graphics_dac(g->dac_levels));
        g->dac_levels = 0;
    }
    next_level(g);
    return true;
}

/**
 * WAIT port, and [, xor]: reads the port until a bit of AND is set in
 * what it gives, after XOR. STOP breaks the wait.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @param port  the port
 */
static void port_wait(interp_t *in, const ast_node_t *node, uint32_t port) {
    int64_t mask = eval_integer(in, argument(node, 1));
    int64_t flip = argument(node, 2) ? eval_integer(in, argument(node, 2)) : 0;
    for (;;) {
        int64_t value = port_in(in, port);
        if (value < 0) {
            interp_raise(in, BASIC_ERR_NO_PRIVILEGES, node->line);
        }
        if ((value ^ flip) & mask) {
            return;
        }
        interp_check_break(in, node->line);
    }
}

/**
 * INP(port), OUT port, value and WAIT port, and [, xor]; a port is 16
 * bits, a value 8, as fbc's USHORT and UBYTE.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN or COMMAND
 * @return      INP's value, or -8 for NO PRIVILEGES; 0 for OUT and WAIT
 */
cell_t ports_call(interp_t *in, const ast_node_t *node) {
    uint32_t port = (uint32_t)eval_integer(in, argument(node, 0)) & 0xFFFF;
    if (node->op == TOK_WAIT) {
        port_wait(in, node, port);
        return cell_whole(TOK_LONG, 0);
    }
    if (node->op == TOK_OUT) {
        uint32_t value = (uint32_t)eval_integer(in, argument(node, 1)) & 0xFF;
        if (!port_out(in, port, value)) {
            interp_raise(in, BASIC_ERR_NO_PRIVILEGES, node->line);
        }
        return cell_whole(TOK_LONG, 0);
    }

    /* INP: a port no program reaches fails without stopping. */
    int64_t value = port_in(in, port);
    if (value < 0) {
        in->err = basic_error_number(BASIC_ERR_NO_PRIVILEGES);
        value   = -(int64_t)in->err;
    }
    return cell_whole(TOK_LONG, value);
}
