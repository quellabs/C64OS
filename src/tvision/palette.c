/*
 * Colours. A view's colour number goes through its palette to its owner's
 * number, and so on up; the number that comes out at the top is an entry
 * of the theme, which holds RGB pairs. The classic theme is Turbo Vision's
 * application colours (the palette layout in Borland's guide: 1 the
 * desktop, 2-7 menus and the status line, 8-15 blue windows, 16-23 cyan
 * windows, 24-31 grey windows, 32-63 dialogs and their controls), as VGA
 * attributes turned into RGB. The Workbench theme gives the same entries
 * in Amiga Workbench 1.3's blue, white, black and orange.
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

#define ERROR_ATTR 0xCF /* bright white on red: a colour number out of range */

/* The Workbench theme's colours: Workbench 1.3's four pens, and a
 * ghosted blue for what is disabled. */
#define B 0x0055AA /* blue: the screen */
#define W 0xFFFFFF /* white */
#define K 0x000000 /* black */
#define O 0xFF8800 /* orange */
#define G 0x8CA8D0 /* ghosted: disabled text */

/* The Workbench colours, in the classic theme's groups of entries. The
 * rows follow the groups, so the layout is by hand. What is chosen shows
 * in the complement of its colours, as Intuition shows it: white on blue
 * becomes black on orange. */
/* clang-format off */
static const tv_color_t workbench_menu[] = {
    /* 1 the desktop; 2-7 menus: normal, disabled, shortcut, selected
     * normal, disabled, shortcut. */
    { W, B },
    { B, W }, { G, W }, { K, W }, { O, K }, { G, K }, { W, K },
};

static const tv_color_t workbench_window[] = {
    /* 8-15 (and 16-23, 24-31): passive frame, active frame (the title
     * bar), icons, scroll bar page, scroll bar arrows, text, selected
     * text, reserved. */
    { W, B }, { B, W }, { K, W }, { W, B }, { B, W }, { W, B }, { K, O }, { W, B },
};

static const tv_color_t workbench_dialog[] = {
    /* 32-36 frames, icons and scroll bars; 37 static text; 38-40 labels:
     * normal, selected, shortcut. */
    { W, B }, { B, W }, { K, W }, { W, B }, { B, W },
    { W, B },
    { W, B }, { W, B }, { O, B },
    /* 41-46 buttons: normal, default, selected, disabled, shortcut, and
     * what is around them (its text colour is a pressed button's). */
    { B, W }, { B, W }, { B, W }, { G, W }, { K, W }, { O, B },
    /* 47-49 clusters: normal, selected, shortcut; 50-52 input lines:
     * text, selected text, arrows; 53-56 history: arrow, sides, scroll
     * bar page and arrows. */
    { W, B }, { W, B }, { O, B },
    { W, K }, { K, O }, { O, K },
    { B, W }, { W, B }, { W, B }, { B, W },
    /* 57-60 lists: normal, focused, selected, divider; 61 the info pane;
     * 62 a disabled cluster; 63 reserved. */
    { W, B }, { K, O }, { B, W }, { W, B },
    { W, B },
    { G, B },
    { W, B },
};
/* clang-format on */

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
 * Puts a group of colours into the theme.
 *
 * @param first   the entry the group starts at
 * @param colors  the colours
 * @param count   how many
 */
static void put_group(size_t first, const tv_color_t *colors, size_t count) {
    for (size_t i = 0; i < count && first + i < THEME_SIZE; i++) {
        theme[first + i] = colors[i];
    }
}

/**
 * Makes the theme the Workbench colours: white on blue. The three kinds
 * of window look the same.
 */
void tv_theme_workbench(void) {
    for (size_t i = 0; i < THEME_SIZE; i++) {
        theme[i] = tv_color_from_attr(ERROR_ATTR);
    }
    put_group(1, workbench_menu, sizeof workbench_menu / sizeof workbench_menu[0]);
    for (size_t w = 8; w <= 24; w += 8) {
        put_group(w, workbench_window, sizeof workbench_window / sizeof workbench_window[0]);
    }
    put_group(32, workbench_dialog, sizeof workbench_dialog / sizeof workbench_dialog[0]);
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
 * The colours of a drop shadow, the style's.
 *
 * @return  dark grey on black in the classic style
 */
tv_color_t tv_shadow_color(void) {
    return tv_color_from_attr(tv_style()->shadow_attr);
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
