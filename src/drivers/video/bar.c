/*
 * The screen bar: a grey line of text in the bottom row of the text area,
 * drawn by the refresh over whatever the visible screen shows, as the
 * KERNAL's own (the screens put it up: which screen is on the monitor,
 * which are started). It looks like text mode: the text screen's font and
 * scale, whole cells of its grid (video_grid), inside the border. It is no
 * part of any screen's memory, and programs never see it.
 *
 * Where the refresh draws the picture itself (the framebuffer, or a native
 * bitmap it copies to the card) it leaves the bar's rectangle alone while
 * the bar is up, and redraws everything when it goes. A native bitmap a
 * program draws on the card itself has the bar drawn into its pixels, on
 * every refresh again; what was under it is kept and put back where the
 * program has not drawn since, as with the text cursor.
 */
#include "drivers/video/video_internal.h"
#include "arch/x86_64/cpu.h"
#include "gfx/font.h"
#include "lib/lib.h"

#define MAX_WIDTH 4096 /* pixels across; on a wider screen the bar is this wide */
#define SCALE_MAX 8    /* the text screen's largest glyph scale (video.c) */

#define RGB_BAR      0xA8A8A8
#define RGB_TEXT     0x000000
#define RGB_DIM      0x6C6C6C
#define RGB_MARK     0x383838 /* behind marked text */
#define RGB_MARK_TXT 0xFFFFFF

/* What was asked for (video_set_bar), and what is drawn. */
static video_bar_t wanted, drawn_bar;
static bool        changed; /* wanted differs from what is drawn */

/* Where it is drawn: the surface, the bar's rectangle on it and the glyph
 * scale, and whether into a program's own pixels (direct), with what was
 * there. */
static bool          drawn, direct;
static gfx_surface_t on;
static video_rect_t  at;
static uint32_t      scale;
static uint32_t      under[MAX_WIDTH * 8 * SCALE_MAX];

/* The colours on the surface it is drawn on. */
static uint32_t px_bar, px_text, px_dim, px_mark, px_mark_txt;

/* The rectangles of the framebuffer and of a copied native bitmap that the
 * refresh leaves alone; width 0 for none. */
static video_rect_t fb_keep, card_keep;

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
 * The rectangle of the framebuffer the refresh must not draw on.
 *
 * @return  the rectangle; width 0 if it may draw everywhere
 */
video_rect_t bar_fb_rect(void) {
    return fb_keep;
}

/**
 * The rectangle of a native bitmap that the refresh must not copy to the card.
 *
 * @return  the rectangle, in the bitmap's pixels; width 0 if it may copy all
 */
video_rect_t bar_card_rect(void) {
    return card_keep;
}

/**
 * The part of a line of pixels that is not under the bar: up to two spans,
 * left and right of it.
 *
 * @param keep  the bar's rectangle (bar_fb_rect or bar_card_rect)
 * @param y     the line
 * @param x     the first pixel of the line's stretch
 * @param w     the stretch's width
 * @param out   receives the spans as { start, end }, end exclusive
 * @return      the number of spans: 0, 1 or 2
 */
int bar_spans(video_rect_t keep, uint32_t y, uint32_t x, uint32_t w, uint32_t out[2][2]) {
    /* Off the bar's lines, the whole stretch. */
    if (keep.w == 0 || y < keep.y || y >= keep.y + keep.h) {
        out[0][0] = x;
        out[0][1] = x + w;
        return w ? 1 : 0;
    }

    /* On them, what lies left and right of it. */
    int n = 0;
    if (x < keep.x) {
        out[n][0]   = x;
        out[n++][1] = x + w < keep.x ? x + w : keep.x;
    }
    if (x + w > keep.x + keep.w) {
        out[n][0]   = x > keep.x + keep.w ? x : keep.x + keep.w;
        out[n++][1] = x + w;
    }
    return n;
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
 * The bar's pixel at a place: a text cell, as the text screen draws it.
 *
 * @param x  the column, from the bar's left edge
 * @param y  the line, from the bar's top
 * @return   the pixel, as stored on the surface
 */
static uint32_t pixel_at(uint32_t x, uint32_t y) {
    /* The text is centred on whole cells; around it, the bar's grey. */
    uint32_t cell  = 8 * scale;
    uint32_t cols  = at.w / cell;
    uint32_t first = drawn_bar.length < cols ? (cols - drawn_bar.length) / 2 : 0;
    uint32_t col   = x / cell;
    if (col < first || col - first >= drawn_bar.length || col - first >= cols) {
        return px_bar;
    }

    /* Bit 0 of a glyph byte is its leftmost pixel (font8x8). */
    uint32_t index = col - first;
    uint8_t  style = drawn_bar.style[index];
    uint32_t bg    = style == VIDEO_BAR_MARK ? px_mark : px_bar;
    uint32_t fg = style == VIDEO_BAR_MARK ? px_mark_txt : style == VIDEO_BAR_DIM ? px_dim : px_text;
    uint8_t  ch = (uint8_t)drawn_bar.text[index];
    return font8x8[ch][y / scale] >> (x / scale % 8) & 1 ? fg : bg;
}

/**
 * Takes the bar out of a program's pixels: puts back each pixel the program
 * has not drawn over since. Called at the start of every refresh, so the
 * refresh sees the program's own pixels.
 */
static void lift_direct(void) {
    for (uint32_t y = 0; y < at.h; y++) {
        uint8_t *row = on.pixels + (size_t)(at.y + y) * on.pitch;
        for (uint32_t x = 0; x < at.w; x++) {
            if (gfx_read_raw(row, at.x + x, on.depth) == pixel_at(x, y)) {
                gfx_write_raw(row, at.x + x, on.depth, under[y * at.w + x]);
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
    if (changed && wanted.length == 0 && (fb_keep.w || card_keep.w)) {
        fb_keep = card_keep = (video_rect_t){ 0, 0, 0, 0 };
        video_invalidate();
    }
}

/**
 * The bar's rectangle on a surface: the bottom row of the text grid there,
 * at most MAX_WIDTH wide, in whole cells.
 *
 * @param native  whether the surface is a native bitmap
 * @param s       the surface
 * @return        the rectangle; width 0 if no text grid fits
 */
static video_rect_t bar_rect(bool native, const gfx_surface_t *s) {
    /* The framebuffer has the text screen's grid; a native bitmap, the grid
     * the text screen would have at its size. */
    video_rect_t area = video_text_area();
    scale             = video_info()->scale;
    if (native) {
        area = video_grid(s->width, s->height, &scale);
    }
    if (area.w == 0) {
        return area;
    }

    uint32_t cell = 8 * scale;
    uint32_t w    = area.w < MAX_WIDTH ? area.w : MAX_WIDTH / cell * cell;
    return (video_rect_t){ area.x + (area.w - w) / 2 / cell * cell, area.y + area.h - cell, w,
                           cell };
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
    video_rect_t r     = bar_rect(native, &s);
    bool         moved = memcmp(&s, &on, sizeof s) != 0 || memcmp(&r, &at, sizeof r) != 0
                         || direct != (native && !bitmap_shadowed());

    on     = s;
    at     = r;
    direct = native && !bitmap_shadowed();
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
    if (at.w == 0) {
        drawn   = false; /* no room for a single cell */
        fb_keep = card_keep = at;
        return;
    }
    if (drawn && !fresh && !full && !moved && !direct) {
        return;
    }
    px_bar      = encode(RGB_BAR, native);
    px_text     = encode(RGB_TEXT, native);
    px_dim      = encode(RGB_DIM, native);
    px_mark     = encode(RGB_MARK, native);
    px_mark_txt = encode(RGB_MARK_TXT, native);

    /* The refresh leaves this rectangle alone from now on: there is the bar. */
    video_rect_t none = { 0, 0, 0, 0 };
    fb_keep           = native ? none : at;
    card_keep         = native && !direct ? at : none;

    pointer_touch(at.x, at.y, at.w, at.h);
    for (uint32_t y = 0; y < at.h; y++) {
        uint8_t *row = on.pixels + (size_t)(at.y + y) * on.pitch;
        for (uint32_t x = 0; x < at.w; x++) {
            if (direct) {
                under[y * at.w + x] = gfx_read_raw(row, at.x + x, on.depth);
            }
            gfx_write_raw(row, at.x + x, on.depth, pixel_at(x, y));
        }
    }
    drawn = true;
}

/**
 * Forgets the bar, for the panic screen: the refresh draws everywhere.
 */
void bar_forget(void) {
    drawn   = false;
    fb_keep = card_keep = (video_rect_t){ 0, 0, 0, 0 };
    memset(&wanted, 0, sizeof wanted);
    changed = false;
}
