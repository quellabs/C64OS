/*
 * Colours. A view's colour number goes through its palette to its owner's
 * number, and so on up; the number that comes out at the top is an entry
 * of the theme, which holds RGB pairs. The classic theme is Turbo Vision's
 * application colours (the palette layout in Borland's guide: 1 the
 * desktop, 2-7 menus and the status line, 8-15 blue windows, 16-23 cyan
 * windows, 24-31 grey windows, 32-63 dialogs and their controls), as VGA
 * attributes turned into RGB.
 */
#include "tvision/tvision.h"
#include "gfx/gfx.h"

#define THEME_SIZE 256

/* The classic colours, entries 1 to 63, as VGA attributes: background in
 * the high nibble, text in the low one. */
static const uint8_t classic[] = {
    0x71, 0x70, 0x78, 0x74, 0x20, 0x28, 0x24, 0x17, 0x1F, 0x1A, 0x31, 0x31, 0x1E, 0x71, 0x1F, 0x37,
    0x3F, 0x3A, 0x13, 0x13, 0x3E, 0x21, 0x3F, 0x70, 0x7F, 0x7A, 0x13, 0x13, 0x70, 0x7F, 0x7E, 0x70,
    0x7F, 0x7A, 0x13, 0x13, 0x70, 0x70, 0x7F, 0x7E, 0x20, 0x2B, 0x2F, 0x78, 0x2E, 0x70, 0x30, 0x3F,
    0x3E, 0x1F, 0x2F, 0x1A, 0x20, 0x72, 0x31, 0x31, 0x30, 0x2F, 0x3E, 0x31, 0x13, 0x38, 0x00,
};

#define ERROR_ATTR  0xCF /* bright white on red: a colour number out of range */
#define SHADOW_ATTR 0x08 /* dark grey on black */

static tv_color_t theme[THEME_SIZE];

/**
 * A VGA attribute's colours.
 *
 * @param attr  the attribute: background in bits 4-6, text in bits 0-3
 * @return      the RGB pair
 */
tv_color_t tv_color_from_attr(uint8_t attr) {
    return (tv_color_t){ gfx_ega_colors[attr & 0x0F], gfx_ega_colors[(attr >> 4) & 0x07] };
}

/**
 * Makes the theme Turbo Vision's classic colours.
 */
void tv_theme_classic(void) {
    for (size_t i = 0; i < THEME_SIZE; i++) {
        uint8_t attr = i >= 1 && i <= sizeof classic ? classic[i - 1] : ERROR_ATTR;
        theme[i]     = tv_color_from_attr(attr);
    }
}

/**
 * A theme entry.
 *
 * @param index  the entry, 1 to 255
 * @return       its colours; the error colours for one out of range
 */
tv_color_t tv_theme_color(int index) {
    if (index < 1 || index >= THEME_SIZE) {
        return tv_color_from_attr(ERROR_ATTR);
    }
    return theme[index];
}

/**
 * The colours of a drop shadow.
 *
 * @return  dark grey on black
 */
tv_color_t tv_shadow_color(void) {
    return tv_color_from_attr(SHADOW_ATTR);
}

/**
 * A palette from a string of colour numbers.
 *
 * @param entries  the numbers, as chars ("\x08\x09")
 * @param length   how many
 * @return         the palette
 */
tv_palette_t tv_palette(const char *entries, size_t length) {
    return (tv_palette_t){ (const uint8_t *)entries, length };
}

/**
 * A view's colour (TView::getColor): its colour number mapped through its
 * palette and its owners', up to the theme. A view or owner without a
 * palette passes the number on as it is.
 *
 * @param v      the view
 * @param index  its colour number, from 1
 * @return       the colours
 */
tv_color_t tv_get_color(const tv_view_t *v, int index) {
    int color = index;
    for (const tv_view_t *p = v; p; p = (const tv_view_t *)p->owner) {
        tv_palette_t pal = tv_get_palette(p);
        if (pal.length == 0) {
            continue;
        }
        if (color < 1 || (size_t)color > pal.length) {
            return tv_color_from_attr(ERROR_ATTR);
        }
        color = pal.entries[color - 1];
        if (color == 0) {
            return tv_color_from_attr(ERROR_ATTR);
        }
    }
    return tv_theme_color(color);
}
