/*
 * Styles: how the views look. The classic style is Turbo Vision's: a
 * shaded blue desktop, double frames on the selected window, buttons with
 * shadows. The GEOS style is black on white in the manner of GEOS: a grey
 * dithered desktop, thin frames, a striped title bar on the selected
 * window, round black buttons and solid black shadows. Both are drawn
 * with the same characters of code page 437; only the choice differs.
 */
#include "tvision/tvision.h"

const tv_style_t tv_style_classic = {
    .name            = "classic",
    .theme           = tv_theme_classic,
    .desktop         = 0xB0, /* light shade */
    .active_frame    = "\xC9\xCD\xBB\xBA\xC8\xCD\xBC", /* double lines */
    .passive_frame   = "\xDA\xC4\xBF\xB3\xC0\xC4\xD9", /* single lines */
    .dialog_frame    = NULL,
    .close_icon      = "[~\xFE~]",
    .zoom_icon       = "[~\x18~]",
    .unzoom_icon     = "[~\x12~]",
    .v_scroll        = "\x1E\x1F\xB1\xFE\xB2",
    .h_scroll        = "\x11\x10\xB1\xFE\xB2",
    .separator       = 0,
    .box_frame_edge  = false,
    .rounded_buttons = false,
    .shadow          = { 2, 1 },
    .shadow_attr     = 0x08, /* dark grey on black over what is there */
};

/* The GEOS style's characters, from the 8x8 font (src/gfx/font8x8.c):
 * 0xB1 is a checkerboard of single pixels, the 50% grey of GEOS's
 * desktop; 0xCD is two lines a pixel high across the whole cell, so a row
 * of them makes the stripes of a title bar, and 0xD5 and 0xB8 join them to
 * the single lines of the sides. */
const tv_style_t tv_style_geos = {
    .name            = "GEOS",
    .theme           = tv_theme_geos,
    .desktop         = 0xB1, /* medium shade */
    .active_frame    = "\xD5\xCD\xB8\xB3\xC0\xC4\xD9", /* striped top, thin sides */
    .passive_frame   = "\xDA\xC4\xBF\xB3\xC0\xC4\xD9",
    .dialog_frame    = "\xDA\xC4\xBF\xB3\xC0\xC4\xD9", /* dialogs have no stripes */
    .close_icon      = " ~\xFE~ ",
    .zoom_icon       = " ~\x18~ ",
    .unzoom_icon     = " ~\x12~ ",
    .v_scroll        = "\x1E\x1F\xB1 \xB1",
    .h_scroll        = "\x11\x10\xB1 \xB1",
    .separator       = '\xB3',
    .box_frame_edge  = true,
    .rounded_buttons = true,
    .shadow          = { 1, 1 },
    .shadow_attr     = 0x00, /* black on black: a solid shadow */
};

static const tv_style_t *current = &tv_style_classic;

/**
 * Picks the style. Pick it before tv_program_init: the desktop and the
 * scroll bars take their characters when they are made.
 *
 * @param style  tv_style_classic, tv_style_geos or one of the program's
 */
void tv_set_style(const tv_style_t *style) {
    current = style ? style : &tv_style_classic;
    current->theme();
}

/**
 * The style views are drawn in.
 *
 * @return  it
 */
const tv_style_t *tv_style(void) {
    return current;
}
