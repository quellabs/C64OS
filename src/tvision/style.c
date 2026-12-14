/*
 * Styles: how the views look. The classic style is Turbo Vision's: a
 * shaded blue desktop, double frames on the selected window, buttons with
 * shadows. The Workbench style is in the manner of Amiga Workbench 1.3:
 * white on a plain blue screen, thick frames with a white title bar on
 * the selected window, white buttons, no shadows, and what is chosen in
 * black on orange. Both are drawn with the same characters of code page
 * 437; only the choice differs.
 */
#include "tvision/tvision.h"

const tv_style_t tv_style_classic = {
    .name            = "classic",
    .theme           = tv_theme_classic,
    .desktop         = 0xB0, /* light shade */
    .active_frame    = "\xC9\xCD\xBB\xBA\xBA\xC8\xCD\xBC", /* double lines */
    .passive_frame   = "\xDA\xC4\xBF\xB3\xB3\xC0\xC4\xD9", /* single lines */
    .close_icon      = "[~\xFE~]",
    .zoom_icon       = "[~\x18~]",
    .unzoom_icon     = "[~\x12~]",
    .size_icon       = "~\xC4\xD9~",
    .v_scroll        = "\x1E\x1F\xB1\xFE\xB2",
    .h_scroll        = "\x11\x10\xB1\xFE\xB2",
    .box_frame_edge  = false,
    .rounded_buttons = false,
    .shadow          = { 2, 1 },
    .shadow_attr     = 0x08, /* dark grey on black over what is there */
};

/* The Workbench style's frames are half blocks (0xDC-0xDF), so a frame is
 * half a cell thick and sits on the window's outer edge. The selected
 * window's frame colour is blue on white: its top row is spaces, a white
 * title bar, and its sides and bottom show the white half. A passive
 * frame is white on blue, so the same edges take the mirrored blocks.
 * The close box is 0x08, a square with a hole, like Intuition's close
 * gadget; the zoom box two offset halves, like its depth gadget. */
const tv_style_t tv_style_workbench = {
    .name            = "Workbench",
    .theme           = tv_theme_workbench,
    .desktop         = ' ',
    .active_frame    = "   \xDE\xDD\xDC\xDC\xDC",
    .passive_frame   = "\xDC\xDC\xDC\xDD\xDE\xDF\xDF\xDF",
    .close_icon      = " ~\x08~ ",
    .zoom_icon       = "~\xDF\xDC~ ",
    .unzoom_icon     = "~\xDC\xDF~ ",
    .size_icon       = "\xDC~\xFE~",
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
