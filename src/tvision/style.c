/*
 * Styles: how the views look. The classic style is Turbo Vision's: a
 * shaded blue desktop, double frames on the selected window, buttons with
 * shadows. The Workbench style is in the manner of Amiga Workbench 1.3:
 * white on a plain blue screen, white buttons, no shadows, and what is
 * chosen in black on orange. Window frames are Turbo Vision's in both. Both are drawn with the same characters of code page
 * 437; only the choice differs.
 */
#include "tvision/tvision.h"

const tv_style_t tv_style_classic = {
    .name            = "classic",
    .theme           = tv_theme_classic,
    .desktop         = 0xB0, /* light shade */
    .v_scroll        = "\x1E\x1F\xB1\xFE\xB2",
    .h_scroll        = "\x11\x10\xB1\xFE\xB2",
    .box_frame_edge  = false,
    .rounded_buttons = false,
    .shadow          = { 2, 1 },
    .shadow_attr     = 0x08, /* dark grey on black over what is there */
};

const tv_style_t tv_style_workbench = {
    .name            = "Workbench",
    .theme           = tv_theme_workbench,
    .desktop         = ' ',
    .v_scroll        = "\x1E\x1F\xB0 \xB0",
    .h_scroll        = "\x11\x10\xB0 \xB0",
    .box_frame_edge  = true,
    .rounded_buttons = true,
    .shadow          = { 0, 0 },
    .shadow_attr     = 0x00,
};

static const tv_style_t *current = &tv_style_classic;

/**
 * Picks the style. Pick it before tv_program_init: the desktop and the
 * scroll bars take their characters when they are made.
 *
 * @param style  tv_style_classic, tv_style_workbench or one of the
 *               program's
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
