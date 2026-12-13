/*
 * The screen bar: a grey bar along the bottom of the monitor, drawn by the
 * refresh over whatever the visible screen shows, as the KERNAL's own (the
 * screens put it up: which screen is on the monitor, which are started).
 * It is no part of any screen's memory, and programs never see it.
 *
 * Where the refresh draws the picture itself (the framebuffer, or a native
 * bitmap it copies to the card) it leaves the bar's rows alone while the bar
 * is up, and redraws them all when it goes. A native bitmap a program draws
 * on the card itself has the bar drawn into its pixels, on every refresh
 * again; what was under it is kept and put back where the program has not
 * drawn since, as with the text cursor.
 */
#include "drivers/video/video_internal.h"
#include "arch/x86_64/cpu.h"
#include "gfx/font.h"
#include "lib/lib.h"

#define MAX_WIDTH 4096 /* pixels across; on a wider screen the bar is this wide */
#define SCALE_MAX 4
#define PAD       2 /* lines above and below the text, before scaling */
#define HEIGHT    (8 + 2 * PAD)

#define RGB_BAR      0xA8A8A8
#define RGB_EDGE     0x787878 /* its top line */
#define RGB_TEXT     0x000000
#define RGB_DIM      0x6C6C6C
#define RGB_MARK     0x383838 /* behind marked text */
#define RGB_MARK_TXT 0xFFFFFF

/* What was asked for (video_set_bar), and what is drawn. */
static video_bar_t wanted, drawn_bar;
static bool        changed; /* wanted differs from what is drawn */

/* Where it is drawn: the surface, its top row and scale, and whether into
 * a program's own pixels (direct), with what was there. */
static bool          drawn, direct;
static gfx_surface_t on;
static uint32_t      top, scale, width;
static uint32_t      under[MAX_WIDTH * HEIGHT * SCALE_MAX];

/* The colours on the surface it is drawn on. */
static uint32_t px_bar, px_edge, px_text, px_dim, px_mark, px_mark_txt;

/* Rows of the framebuffer and of a copied native bitmap the refresh leaves
 * alone, from here down. */
static uint32_t fb_limit = UINT32_MAX, card_limit = UINT32_MAX;

/**
 * Asks for the bar, or for none. It shows from the next refresh on.
 *
 * @param bar  what it shows; NULL, or one of length 0, for no bar
 */
void video_set_bar(const video_bar_t *bar) {
    video_bar_t none = { 0 };
    bar              = bar ? bar : &none;

    uint64_t flags = cpu_irq_save();
    if (memcmp(bar, &wanted, sizeof wanted) != 0) {
        wanted  = *bar;
        changed = true;
    }
    cpu_irq_restore(flags);
}

/**
 * The first framebuffer row the refresh must not draw on.
 *
 * @return  the row, or UINT32_MAX if it may draw everywhere
 */
uint32_t bar_fb_limit(void) {
    return fb_limit;
}

/**
 * The first row of a native bitmap that the refresh must not copy to the card.
 *
 * @return  the row, or UINT32_MAX if it may copy every row
 */
uint32_t bar_card_limit(void) {
    return card_limit;
}

/**
 * The palette entry nearest to a colour, for an 8-bit native bitmap.
 *
 * @param rgb  the colour, as 0x00RRGGBB
 * @return     the entry's index
 */
static uint32_t nearest(uint32_t rgb) {
    const uint32_t *palette = video_regs()->palette;
    uint32_t        best = 0, least = UINT32_MAX;
    for (uint32_t i = 0; i < 256; i++) {
        int32_t  dr = (int32_t)(palette[i] >> 16 & 0xFF) - (int32_t)(rgb >> 16 & 0xFF);
        int32_t  dg = (int32_t)(palette[i] >> 8 & 0xFF) - (int32_t)(rgb >> 8 & 0xFF);
        int32_t  db = (int32_t)(palette[i] & 0xFF) - (int32_t)(rgb & 0xFF);
        uint32_t d  = (uint32_t)(dr * dr + dg * dg + db * db);
        if (d < least) {
            least = d;
            best  = i;
        }
    }
    return best;
}

/**
 * A colour as a pixel of the surface the bar is drawn on.
 *
 * @param rgb     the colour, as 0x00RRGGBB
 * @param native  whether the surface is a native bitmap
 * @return        the pixel
 */
static uint32_t encode(uint32_t rgb, bool native) {
    if (!native) {
        return video_rgb_to_px(rgb);
    }
    return on.depth == 8 ? nearest(rgb) : gfx_encode(on.depth, rgb);
}

/**
 * The bar's pixel at a place.
 *
 * @param x  the column, from the surface's left edge
 * @param y  the line, from the bar's top
 * @return   the pixel, as stored on the surface
 */
static uint32_t pixel_at(uint32_t x, uint32_t y) {
    if (y < scale || scale == 0) { /* scale 0: never placed (place) */
        return px_edge;
    }

    /* The text is centred; outside it, and between its lines, only the
     * marked characters' background. */
    uint32_t cell  = 8 * scale;
    uint32_t left  = drawn_bar.length * cell < width ? (width - drawn_bar.length * cell) / 2 : 0;
    uint32_t index = x >= left ? (x - left) / cell : UINT32_MAX;
    if (index >= drawn_bar.length) {
        return px_bar;
    }

    uint8_t  style = drawn_bar.style[index];
    uint32_t bg    = style == VIDEO_BAR_MARK ? px_mark : px_bar;
    uint32_t fg = style == VIDEO_BAR_MARK ? px_mark_txt : style == VIDEO_BAR_DIM ? px_dim : px_text;
    uint32_t gy = y / scale - PAD;
    if (y / scale < PAD || gy >= 8) {
        return bg;
    }
    uint8_t ch = (uint8_t)drawn_bar.text[index];
    return font8x8[ch < 128 ? ch : '?'][gy] >> ((x - left) / scale % 8) & 1 ? fg : bg;
}

/**
 * Takes the bar out of a program's pixels: puts back each pixel the program
 * has not drawn over since. Called at the start of every refresh, so the
 * refresh sees the program's own pixels.
 */
static void lift_direct(void) {
    for (uint32_t y = 0; y < HEIGHT * scale; y++) {
        uint8_t *row = on.pixels + (size_t)(top + y) * on.pitch;
        for (uint32_t x = 0; x < width; x++) {
            if (gfx_read_raw(row, x, on.depth) == pixel_at(x, y)) {
                gfx_write_raw(row, x, on.depth, under[y * width + x]);
            }
        }
    }
    drawn = false;
}

/**
 * Gets the bar ready for a refresh: takes it out of a program's pixels,
 * and once it is to go, lets the refresh draw everything again, all of it.
 */
void bar_begin(void) {
    if (drawn && direct) {
        pointer_lift();
        lift_direct();
    }
    if (changed && wanted.length == 0 && (fb_limit != UINT32_MAX || card_limit != UINT32_MAX)) {
        fb_limit = card_limit = UINT32_MAX;
        video_invalidate();
    }
}

/**
 * Picks the surface the bar goes on, and where on it.
 *
 * @param native  whether the screen shows a native bitmap
 * @param fb      the framebuffer, for any other
 * @return        true if the bar must be drawn afresh there
 */
static bool place(bool native, const gfx_surface_t *fb) {
    gfx_surface_t s = *fb;
    if (native) {
        const video_bitmap_t *b = video_bitmap();
        s = (gfx_surface_t){ display_vram(), b->width, b->height, b->depth, b->pitch };
    }
    bool moved = memcmp(&s, &on, sizeof s) != 0 || direct != (native && !bitmap_shadowed());

    on     = s;
    direct = native && !bitmap_shadowed();
    scale  = on.height / 360;
    scale  = scale < 1 ? 1 : scale > SCALE_MAX ? SCALE_MAX : scale;
    width  = on.width < MAX_WIDTH ? on.width : MAX_WIDTH;
    top    = on.height > HEIGHT * scale ? on.height - HEIGHT * scale : 0;
    return moved;
}

/**
 * Draws the bar, after the refresh, if it is up and not already there.
 *
 * @param native  whether the screen shows a native bitmap
 * @param full    whether the refresh drew everything afresh
 * @param fb      the framebuffer, as a surface
 */
void bar_end(bool native, bool full, const gfx_surface_t *fb) {
    uint64_t flags = cpu_irq_save();
    bool     fresh = changed;
    drawn_bar      = wanted;
    changed        = false;
    cpu_irq_restore(flags);
    if (drawn_bar.length == 0) {
        drawn = false;
        return;
    }

    bool moved = place(native, fb);
    if (drawn && !fresh && !full && !moved && !direct) {
        return;
    }
    px_bar      = encode(RGB_BAR, native);
    px_edge     = encode(RGB_EDGE, native);
    px_text     = encode(RGB_TEXT, native);
    px_dim      = encode(RGB_DIM, native);
    px_mark     = encode(RGB_MARK, native);
    px_mark_txt = encode(RGB_MARK_TXT, native);

    /* The refresh leaves these rows alone from now on: there is the bar. */
    fb_limit   = native ? UINT32_MAX : top;
    card_limit = native && !direct ? top : UINT32_MAX;

    pointer_touch(0, top, width, HEIGHT * scale);
    for (uint32_t y = 0; y < HEIGHT * scale; y++) {
        uint8_t *row = on.pixels + (size_t)(top + y) * on.pitch;
        for (uint32_t x = 0; x < width; x++) {
            if (direct) {
                under[y * width + x] = gfx_read_raw(row, x, on.depth);
            }
            gfx_write_raw(row, x, on.depth, pixel_at(x, y));
        }
    }
    drawn = true;
}

/**
 * Forgets the bar, for the panic screen: the refresh draws everywhere.
 */
void bar_forget(void) {
    drawn    = false;
    fb_limit = card_limit = UINT32_MAX;
    memset(&wanted, 0, sizeof wanted);
    changed = false;
}
