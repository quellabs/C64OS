/*
 * The 16 colours of the EGA and VGA text modes, which FreeBASIC's COLOR 0
 * to 15 and Turbo Vision's colour attributes name (gfx.h).
 */
#include "gfx/gfx.h"

const uint32_t gfx_ega_colors[GFX_EGA_COLORS] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};
