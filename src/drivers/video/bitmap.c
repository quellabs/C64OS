#include "drivers/video/video_internal.h"
#include "gfx/font.h"
#include "gfx/gfx.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/paging.h"
#include "kernel/pages.h"
#include "lib/lib.h"

/* The largest bitmap must fit its room in the memory map. */
_Static_assert((uint64_t)SCREEN_BITMAP_MAX * SCREEN_BITMAP_MAX * 4 <= SCREEN_BITMAP_ROOM,
               "bitmap too big");

static bitmap_t       *bm;    /* the running task's (bitmap_use) */
static video_screen_t *front; /* the one whose native bitmap is on the card (bitmap_to_front) */

/* Where the bitmap shows on the framebuffer: the area, and for every bitmap
 * column and row the framebuffer offset it starts at (one more at the end). */
static video_rect_t area;
static uint32_t     laid_width, laid_height; /* the bitmap size it is for */
static uint32_t     col_start[SCREEN_BITMAP_MAX + 1];
static uint32_t     row_start[SCREEN_BITMAP_MAX + 1];

static uint32_t shown_palette[256];
static uint32_t shown_cursor = VIDEO_NO_CELL;

/* The VGA's default palette (FreeBASIC's too), in the DAC's 6-bit levels:
 * colours 0-15 are the CGA's, 16-31 a grey ramp. */
static const uint8_t cga[16][3] = {
    { 0,  0,  0  },
    { 0,  0,  42 },
    { 0,  42, 0  },
    { 0,  42, 42 },
    { 42, 0,  0  },
    { 42, 0,  42 },
    { 42, 21, 0  },
    { 42, 42, 42 },
    { 21, 21, 21 },
    { 21, 21, 63 },
    { 21, 63, 21 },
    { 21, 63, 63 },
    { 63, 21, 21 },
    { 63, 21, 63 },
    { 63, 63, 21 },
    { 63, 63, 63 },
};
static const uint8_t greys[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };

/* Colours 32-247: 24 hues at three brightnesses (high, medium, low), each
 * in three saturations. A hue names a level (0-4) for red, green and blue;
 * the table below turns the level into a DAC value. Colours 248-255 are black. */
static const uint8_t levels[3][3][5] = {
    { { 0, 16, 31, 47, 63 }, { 31, 39, 47, 55, 63 }, { 45, 49, 54, 58, 63 } },
    { { 0, 7, 14, 21, 28 },  { 14, 17, 21, 24, 28 }, { 20, 22, 24, 26, 28 } },
    { { 0, 4, 8, 12, 16 },   { 8, 10, 12, 14, 16 },  { 11, 12, 13, 15, 16 } },
};
static const uint8_t hues[24][3] = {
    { 0, 0, 4 },
    { 1, 0, 4 },
    { 2, 0, 4 },
    { 3, 0, 4 },
    { 4, 0, 4 },
    { 4, 0, 3 },
    { 4, 0, 2 },
    { 4, 0, 1 },
    { 4, 0, 0 },
    { 4, 1, 0 },
    { 4, 2, 0 },
    { 4, 3, 0 },
    { 4, 4, 0 },
    { 3, 4, 0 },
    { 2, 4, 0 },
    { 1, 4, 0 },
    { 0, 4, 0 },
    { 0, 4, 1 },
    { 0, 4, 2 },
    { 0, 4, 3 },
    { 0, 4, 4 },
    { 0, 3, 4 },
    { 0, 2, 4 },
    { 0, 1, 4 },
};

/**
 * Makes a bitmap the one every function here works on: the running task's.
 *
 * @param b  the state; kept in use until the next call
 */
void bitmap_use(bitmap_t *b) {
    bm = b;
}

/**
 * Turns three 6-bit DAC levels into a colour.
 *
 * @param r  red, 0-63
 * @param g  green, 0-63
 * @param b  blue, 0-63
 * @return   the colour as 0x00RRGGBB
 */
static uint32_t dac_rgb(uint32_t r, uint32_t g, uint32_t b) {
    r = (r << 2) | (r >> 4);
    g = (g << 2) | (g >> 4);
    b = (b << 2) | (b >> 4);
    return (r << 16) | (g << 8) | b;
}

/**
 * Puts the default 256-colour palette in the registers, as the VGA (and
 * FreeBASIC) start with.
 */
void bitmap_init_palette(void) {
    uint32_t *pal = video_regs()->palette;

    for (uint32_t i = 0; i < 16; i++) {
        pal[i]      = dac_rgb(cga[i][0], cga[i][1], cga[i][2]);
        pal[16 + i] = dac_rgb(greys[i], greys[i], greys[i]);
    }

    /* 24 hues for every brightness and saturation, then black to the end. */
    uint32_t n = 32;
    for (uint32_t bright = 0; bright < 3; bright++) {
        for (uint32_t sat = 0; sat < 3; sat++) {
            const uint8_t *lv = levels[bright][sat];
            for (uint32_t h = 0; h < 24; h++) {
                pal[n++] = dac_rgb(lv[hues[h][0]], lv[hues[h][1]], lv[hues[h][2]]);
            }
        }
    }
    while (n < 256) {
        pal[n++] = 0;
    }
}

/**
 * Turns a colour as programs give it into a pixel value for the bitmap's depth.
 *
 * @param colour  a palette index at 8 bits, otherwise 0x00RRGGBB
 * @return        the value to store in a pixel
 */
static uint32_t to_pixel(uint32_t colour) {
    return gfx_encode(bm->geometry.depth, colour);
}

/**
 * Turns a pixel value into the colour it shows.
 *
 * @param v        the pixel, as stored
 * @param palette  the palette to look 8-bit pixels up in
 * @return         the colour as 0x00RRGGBB
 */
static uint32_t pixel_rgb(uint32_t v, const uint32_t *palette) {
    if (bm->geometry.depth == 8) {
        return palette[v & 0xFF] & 0xFFFFFF;
    }
    return gfx_decode(bm->geometry.depth, v) & 0xFFFFFF;
}

/**
 * Reads one pixel from a row of bitmap memory.
 *
 * @param row  the row's first byte
 * @param x    the column
 * @return     the pixel, as stored
 */
static uint32_t read_pixel(const uint8_t *row, uint32_t x) {
    return gfx_read_raw(row, x, bm->geometry.depth);
}

/**
 * Writes one pixel into a row of bitmap memory.
 *
 * @param row  the row's first byte
 * @param x    the column
 * @param v    the pixel, as to_pixel made it
 */
static void write_pixel(uint8_t *row, uint32_t x, uint32_t v) {
    gfx_write_raw(row, x, bm->geometry.depth, v);
}

/**
 * Where a page's pixels start.
 *
 * @param page  the page, below geometry.pages
 * @return      its top row's first byte
 */
static uint8_t *page_pixels(uint32_t page) {
    return bm->mem.ram + (size_t)page * bm->geometry.page_size;
}

/**
 * Where a page's characters start: cols * rows cells, row by row.
 *
 * @param page  the page, below geometry.pages
 * @return      its first cell
 */
static screen_cell_t *page_cells(uint32_t page) {
    return bm->mem.cells + (size_t)page * bm->cols * bm->rows;
}

/**
 * The page the kernel's text goes to: the one the work page register
 * names, at once, or the last page it named if it names none.
 *
 * @return  the page
 */
static uint32_t work_page(void) {
    uint32_t page = video_regs()->work_page;
    return page < bm->geometry.pages ? page : bm->work;
}

/**
 * The bytes one page takes: its rows, rounded up to whole memory pages so
 * that every page starts on one.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel
 * @return        the bytes
 */
static uint64_t page_bytes(uint32_t width, uint32_t height, uint32_t depth) {
    uint64_t bytes = (uint64_t)width * (depth / 8) * height;
    return (bytes + PAGE_SIZE - 1) / PAGE_SIZE * PAGE_SIZE;
}

/**
 * Works out where the bitmap shows: as large as fits the text area, by a
 * whole factor if it fits at least once (so every pixel is the same size),
 * otherwise shrunk to fit; centred, keeping its shape.
 */
static void compute_layout(void) {
    video_rect_t t  = video_text_area();
    uint32_t     bw = bm->geometry.width, bh = bm->geometry.height;

    laid_width  = bw;
    laid_height = bh;
    uint32_t sx = t.w / bw, sy = t.h / bh;
    uint32_t dw, dh;

    if (sx >= 1 && sy >= 1) {
        uint32_t s = sx < sy ? sx : sy;
        dw         = bw * s;
        dh         = bh * s;
    } else if ((uint64_t)bw * t.h > (uint64_t)bh * t.w) {
        dw = t.w; /* wider than the area: the width decides */
        dh = (uint32_t)((uint64_t)bh * t.w / bw);
    } else {
        dh = t.h;
        dw = (uint32_t)((uint64_t)bw * t.h / bh);
    }
    area = (video_rect_t){ t.x + (t.w - dw) / 2, t.y + (t.h - dh) / 2, dw, dh };

    /* Where every column and row starts; a pixel ends where the next starts. */
    for (uint32_t x = 0; x <= bw; x++) {
        col_start[x] = (uint32_t)((uint64_t)x * dw / bw);
    }
    for (uint32_t y = 0; y <= bh; y++) {
        row_start[y] = (uint32_t)((uint64_t)y * dh / bh);
    }
}

/**
 * Works out where the bitmap shows again, if it has another size than the
 * one shown last.
 */
static void check_layout(void) {
    if (bm->geometry.width != laid_width || bm->geometry.height != laid_height) {
        compute_layout();
    }
}

/**
 * Allocates zeroed, physically contiguous pages.
 *
 * @param pages  how many
 * @return       the kernel's address of them, or NULL if there is not enough
 */
static void *alloc_zeroed(uint64_t pages) {
    uint64_t phys = page_alloc(pages);
    if (!phys) {
        return NULL;
    }

    void *p = phys_to_virt(phys);
    memset(p, 0, pages * PAGE_SIZE);
    return p;
}

/**
 * Gives back the RAM behind a bitmap, whatever part of it there is.
 *
 * @param m  the memory, emptied afterwards
 */
static void free_mem(bitmap_mem_t *m) {
    if (m->home) {
        page_free(virt_to_phys(m->home), m->ram_pages);
    }
    if (m->shown) {
        page_free(virt_to_phys(m->shown), m->shown_pages);
    }
    if (m->cells) {
        page_free(virt_to_phys(m->cells), m->cell_pages);
    }
    *m = (bitmap_mem_t){ 0 };
}

/**
 * Whether a native bitmap is drawn in RAM and copied to the card
 * (bitmap_shadow).
 *
 * @param m  the bitmap's memory
 * @return   true if it is
 */
static bool shadowed(const bitmap_mem_t *m) {
    return m->native && m->shown;
}

/**
 * Allocates the memory for a bitmap: room for its characters, and RAM for
 * its pixels, which a native bitmap whose screen is on the monitor has at
 * the start of the card's memory, cleared, instead. Any other bitmap, one
 * of several pages and one with a mouse pointer over it (bitmap_shadow)
 * also get the refresh's copy of one page.
 *
 * @param m       receives the memory
 * @param size    bytes from one page to the next, whole memory pages
 * @param pages   how many pages
 * @param cells   character cells on a page
 * @param native  whether the card can show it as a mode of its own
 * @return        false, allocating nothing, if there is not enough memory
 */
static bool alloc_mem(bitmap_mem_t *m, uint64_t size, uint32_t pages, uint64_t cells, bool native) {
    bool copied    = !native || bm->pointer || pages > 1;
    *m             = (bitmap_mem_t){ 0 };
    m->shown_pages = size / PAGE_SIZE;
    m->ram_pages   = m->shown_pages * pages;
    m->cell_pages  = (cells * pages * sizeof(screen_cell_t) + PAGE_SIZE - 1) / PAGE_SIZE;
    m->cells       = alloc_zeroed(m->cell_pages);
    m->home        = alloc_zeroed(m->ram_pages);
    m->shown       = copied ? alloc_zeroed(m->shown_pages) : NULL;
    if (!m->cells || !m->home || (copied && !m->shown)) {
        free_mem(m);
        return false;
    }

    m->native = native;
    m->ram    = m->home;
    if (!copied && front && bm == &front->bitmap) {
        m->ram = display_vram();
        memset(m->ram, 0, m->ram_pages * PAGE_SIZE);
    }
    return true;
}

/**
 * Removes the public mapping of the bitmap's pixels.
 *
 * @param pages  how many pages were mapped
 */
static void unmap_public(uint64_t pages) {
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t phys;
        paging_unmap(SCREEN_BITMAP_BASE + i * PAGE_SIZE, &phys);
    }
}

/**
 * Maps a bitmap's pixels at their public address, in the address space in
 * use: the card's memory write-combining.
 *
 * @param m  the bitmap's memory
 */
static void map_public(const bitmap_mem_t *m) {
    video_map_public(SCREEN_BITMAP_BASE, m->ram, m->ram_pages * PAGE_SIZE,
                     m->ram == m->home ? 0 : PAGE_WC);
}

/**
 * Moves a native bitmap's pixels, all its pages, between the card's memory
 * and its RAM. Its program finds them at the same address as before. Call
 * with interrupts off.
 *
 * @param s   the screen whose bitmap it is; one that is not native, or is
 *            drawn in RAM, stays
 * @param to  where they go: the card's memory, or mem.home
 */
static void move_pixels(video_screen_t *s, uint8_t *to) {
    bitmap_mem_t *m = &s->bitmap.mem;
    if (!m->native || shadowed(m) || m->ram == to) {
        return;
    }
    memcpy(to, m->ram, m->ram_pages * PAGE_SIZE);
    m->ram = to;

    /* The same pages mapped elsewhere: no page table is missing. */
    uint64_t space = paging_space();
    paging_space_use(s->space);
    unmap_public(m->ram_pages);
    map_public(m);
    paging_space_use(space);
}

/**
 * Makes a screen the one whose native bitmap is in the graphics card's
 * memory, as it comes on the monitor: the bitmap there goes to its RAM, and
 * the screen's own, if it has one, takes its place.
 *
 * @param s  the screen, in use (bitmap_use)
 */
void bitmap_to_front(video_screen_t *s) {
    uint64_t flags = cpu_irq_save();

    /* The outgoing one without the cursor, which the refresh drew into it. */
    if (front) {
        bitmap_use(&front->bitmap);
        bitmap_cursor_off();
        bitmap_use(&s->bitmap);
        move_pixels(front, front->bitmap.mem.home);
    }

    /* No picture of the one in the mode of the other meanwhile. */
    if (s->bitmap.mem.native) {
        display_show_text();
    }
    move_pixels(s, display_vram());
    front = s;
    cpu_irq_restore(flags);
}

/**
 * Has a native bitmap drawn in RAM, from where the refresh copies it to the
 * card, or on the card itself. With a mouse pointer over it, it must be the
 * first: a program would find the pointer in its pixels, and draw over it.
 * One of several pages always is: an emulator goes on reading the page its
 * window showed last, which the program by then draws on, so its window
 * would flicker if the card moved from page to page.
 * Without memory for the copy it stays on the card, and has no pointer.
 *
 * @param s   the running task's screen
 * @param on  true for in RAM
 */
void bitmap_shadow(video_screen_t *s, bool on) {
    bitmap_mem_t *m = &bm->mem;
    bm->pointer     = on;
    on              = on || bm->geometry.pages > 1;
    if (!m->native || on == shadowed(m)) {
        return;
    }
    uint8_t *copy = on ? alloc_zeroed(m->shown_pages) : m->shown;
    if (!copy) {
        return;
    }

    /* Its pixels move to where they are drawn from now on. */
    uint64_t flags = cpu_irq_save();
    bitmap_cursor_off();
    if (on) {
        move_pixels(s, m->home);
        m->shown = copy;
    } else {
        m->shown = NULL;
        if (front == s) {
            move_pixels(s, display_vram());
        }
    }
    video_invalidate();
    cpu_irq_restore(flags);
    if (!on) {
        page_free(virt_to_phys(copy), m->shown_pages);
    }
}

/**
 * Whether the bitmap is a native one drawn in RAM (bitmap_shadow).
 *
 * @return  true if it is
 */
bool bitmap_shadowed(void) {
    return shadowed(&bm->mem);
}

/**
 * Whether a bitmap size, depth and number of pages can be asked for.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel
 * @param pages   how many pages
 * @return        true if both sizes lie within SCREEN_BITMAP_MIN to
 *                SCREEN_BITMAP_MAX, the depth is 8, 16 or 32, and 1 to
 *                SCREEN_PAGES_MAX pages fit in SCREEN_BITMAP_ROOM
 */
bool video_bitmap_valid(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages) {
    bool sizes = width >= SCREEN_BITMAP_MIN && width <= SCREEN_BITMAP_MAX
                 && height >= SCREEN_BITMAP_MIN && height <= SCREEN_BITMAP_MAX;
    if (!sizes || (depth != 8 && depth != 16 && depth != 32)) {
        return false;
    }
    return pages >= 1 && pages <= SCREEN_PAGES_MAX
           && page_bytes(width, height, depth) * pages <= SCREEN_BITMAP_ROOM;
}

/**
 * Puts a new bitmap's memory and geometry in place of the old, with
 * interrupts off: the refresh sees the old bitmap or the new one, never
 * half of each. Page 0 becomes the work and the visible page.
 *
 * @param fresh  the new memory
 * @param shape  the new geometry
 */
static void take_bitmap(const bitmap_mem_t *fresh, const video_bitmap_t *shape) {
    uint64_t flags = cpu_irq_save();
    bm->mem        = *fresh;
    bm->geometry   = *shape;
    bm->cols       = shape->width / 8;
    bm->rows       = shape->height / 8;
    bm->work = bm->visible     = 0;
    video_regs()->work_page    = 0;
    video_regs()->visible_page = 0;
    bm->cursor_cell            = VIDEO_NO_CELL; /* the old pixels are gone with it */
    if (shape->depth == 8) {
        bitmap_init_palette();
    }
    bitmap_put_regs(video_regs()); /* the refresh does so only for the visible task */
    video_invalidate();
    cpu_irq_restore(flags);
}

/**
 * Fills character cells with spaces in the given colours, without drawing.
 *
 * @param cells  a page's cells
 * @param first  index of the first cell
 * @param count  number of cells
 * @param fg     text colour
 * @param bg     background colour
 */
static void blank_cells(screen_cell_t *cells, uint32_t first, uint32_t count, uint32_t fg,
                        uint32_t bg) {
    for (uint32_t i = first; i < first + count; i++) {
        cells[i] = (screen_cell_t){ ' ', fg, bg, 0 };
    }
}

/**
 * Makes a new bitmap, as video_set_bitmap, with the refresh held back.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @param pages   how many pages
 * @param native  in the graphics card's memory, as a mode of its own, if
 *                the card can show it; otherwise in RAM, drawn scaled
 * @return        false, keeping the old bitmap, if there is not enough memory
 */
static bool make_bitmap(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages,
                        bool native) {
    uint32_t pitch = width * (depth / 8);
    uint32_t size  = (uint32_t)page_bytes(width, height, depth);
    native         = native && display_can_show(width, height, depth);

    bitmap_mem_t fresh;
    uint32_t     cells = (width / 8) * (height / 8);
    if (!alloc_mem(&fresh, size, pages, cells, native)) {
        return false;
    }

    /* Nothing printed yet: spaces, which the screen editor leaves off the
     * end of a line, in the colours text starts with. */
    blank_cells(fresh.cells, 0, cells * pages, depth == 8 ? 15 : 0xFFFFFF, 0);

    bitmap_mem_t   old   = bm->mem;
    video_bitmap_t shape = { .width     = width,
                             .height    = height,
                             .depth     = depth,
                             .pitch     = pitch,
                             .pages     = pages,
                             .page_size = size,
                             .native    = native };
    take_bitmap(&fresh, &shape);

    /* Programs find the new pixels where the old ones were. */
    unmap_public(old.ram_pages);
    free_mem(&old);
    map_public(&bm->mem);
    return true;
}

/**
 * Makes a fresh, black bitmap of a new size, depth and number of pages, in
 * place of the old one, at the same public address. An 8-bit bitmap gets
 * the default palette. Check the request with video_bitmap_valid first.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @param pages   how many pages
 * @param native  as a mode of the graphics card's own, if the card can show
 *                it; otherwise drawn scaled
 * @return        false, keeping the old bitmap, if there is not enough memory
 */
bool video_set_bitmap(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages,
                      bool native) {
    video_hold(true);
    bool made = make_bitmap(width, height, depth, pages, native);
    video_hold(false);
    return made;
}

/**
 * The bitmap's size and depth.
 *
 * @return  the geometry; all zero if there is no bitmap
 */
const video_bitmap_t *video_bitmap(void) {
    return &bm->geometry;
}

/**
 * Whether there is a bitmap to show.
 *
 * @return  true once video_set_bitmap has succeeded
 */
bool bitmap_ready(void) {
    return bm->mem.ram != NULL;
}

/**
 * Whether the bitmap is native: shown as a mode of the graphics card's own.
 *
 * @return  true for a native bitmap
 */
bool bitmap_native(void) {
    return bm->mem.native;
}

/**
 * Where the bitmap shows on the framebuffer.
 *
 * @return  the area; the border fills the rest of the screen
 */
video_rect_t bitmap_area(void) {
    check_layout();
    return area;
}

/**
 * Puts the bitmap's read-only registers back, in case a program wrote them.
 *
 * @param regs  the registers
 */
void bitmap_put_regs(screen_regs_t *regs) {
    regs->width     = bm->geometry.width;
    regs->height    = bm->geometry.height;
    regs->depth     = bm->geometry.depth;
    regs->pitch     = bm->geometry.pitch;
    regs->pages     = bm->geometry.pages;
    regs->page_size = bm->geometry.page_size;

    /* The page registers take any page there is; another value is put back. */
    bm->work           = regs->work_page < bm->geometry.pages ? regs->work_page : bm->work;
    bm->visible        = regs->visible_page < bm->geometry.pages ? regs->visible_page : bm->visible;
    regs->work_page    = bm->work;
    regs->visible_page = bm->visible;
}

/**
 * Has the card show a native bitmap: its only page, or the one that the
 * refresh copies there (bitmap_shadow).
 */
void bitmap_show_native(void) {
    display_show_bitmap(&bm->geometry);
}

/**
 * Draws one bitmap pixel onto the framebuffer, as the rectangle it covers.
 *
 * @param x    column
 * @param y    row
 * @param rgb  its colour as 0x00RRGGBB
 */
static void draw_pixel(uint32_t x, uint32_t y, uint32_t rgb) {
    uint32_t w = col_start[x + 1] - col_start[x];
    uint32_t h = row_start[y + 1] - row_start[y];

    /* A shrunk bitmap has pixels that cover no framebuffer pixel at all. */
    if (w && h) {
        video_fill_rect(area.x + col_start[x], area.y + row_start[y], w, h, video_rgb_to_px(rgb));
    }
}

/**
 * Redraws the pixels of one bitmap row that differ from what the screen
 * shows. The row is compared as a whole first, so an unchanged row costs one
 * memcmp.
 *
 * @param y     the row
 * @param full  redraw every pixel
 */
static void refresh_row(uint32_t y, bool full) {
    const uint8_t *src  = page_pixels(bm->visible) + (size_t)y * bm->geometry.pitch;
    uint8_t       *seen = bm->mem.shown + (size_t)y * bm->geometry.pitch;
    if (!full && memcmp(src, seen, bm->geometry.pitch) == 0) {
        return;
    }

    for (uint32_t x = 0; x < bm->geometry.width; x++) {
        uint32_t v = read_pixel(src, x);
        if (full || v != read_pixel(seen, x)) {
            draw_pixel(x, y, pixel_rgb(v, shown_palette));
            write_pixel(seen, x, v);
        }
    }
}

/**
 * Makes the next refresh redraw a character cell's pixels, by making their
 * shown copy differ.
 *
 * @param i  the cell's index, or VIDEO_NO_CELL for none
 */
static void invalidate_cell(uint32_t i) {
    if (i == VIDEO_NO_CELL) {
        return;
    }

    const uint8_t *ram   = page_pixels(bm->visible);
    uint32_t       bytes = bm->geometry.depth / 8;
    uint32_t       first = (i % bm->cols) * 8 * bytes;
    for (uint32_t j = 0; j < 8; j++) {
        size_t row = (size_t)((i / bm->cols) * 8 + j) * bm->geometry.pitch;
        for (uint32_t k = first; k < first + 8 * bytes; k++) {
            bm->mem.shown[row + k] = (uint8_t)~ram[row + k];
        }
    }
}

/**
 * Draws the cursor over a character cell, in the inverse of its colours.
 *
 * @param i  the cell's index
 */
static void draw_cursor(uint32_t i) {
    uint32_t x0 = (i % bm->cols) * 8, y0 = (i / bm->cols) * 8;

    for (uint32_t y = y0; y < y0 + 8; y++) {
        const uint8_t *src = page_pixels(bm->visible) + (size_t)y * bm->geometry.pitch;
        for (uint32_t x = x0; x < x0 + 8; x++) {
            draw_pixel(x, y, pixel_rgb(read_pixel(src, x), shown_palette) ^ 0xFFFFFF);
        }
    }
}

/**
 * Takes the cursor out of a native bitmap's pixels: puts back each pixel
 * the cursor drew that nothing has drawn over since.
 */
void bitmap_cursor_off(void) {
    if (bm->cursor_cell == VIDEO_NO_CELL) {
        return;
    }

    uint32_t x0 = (bm->cursor_cell % bm->cols) * 8, y0 = (bm->cursor_cell / bm->cols) * 8;
    for (uint32_t k = 0; k < 64; k++) {
        uint8_t *row = page_pixels(bm->cursor_page) + (size_t)(y0 + k / 8) * bm->geometry.pitch;
        if (read_pixel(row, x0 + k % 8) == bm->cursor_drawn[k]) {
            write_pixel(row, x0 + k % 8, bm->cursor_saved[k]);
        }
    }
    bm->cursor_cell = VIDEO_NO_CELL;
}

/**
 * Draws the cursor into a native bitmap's visible page: the cell's colours
 * swapped, and every other pixel inverted.
 *
 * @param i  the cell's index
 */
static void cursor_on(uint32_t i) {
    screen_cell_t c  = page_cells(bm->visible)[i];
    uint32_t      x0 = (i % bm->cols) * 8, y0 = (i / bm->cols) * 8;
    uint32_t      fg = to_pixel(c.fg), bg = to_pixel(c.bg);
    uint32_t      all = bm->geometry.depth == 32 ? 0xFFFFFF : (1u << bm->geometry.depth) - 1;

    bm->cursor_page = bm->visible;
    for (uint32_t k = 0; k < 64; k++) {
        uint8_t *row        = page_pixels(bm->visible) + (size_t)(y0 + k / 8) * bm->geometry.pitch;
        uint32_t v          = read_pixel(row, x0 + k % 8);
        bm->cursor_saved[k] = v;
        bm->cursor_drawn[k] = v == fg ? bg : v == bg ? fg : v ^ all;
        write_pixel(row, x0 + k % 8, bm->cursor_drawn[k]);
    }
    bm->cursor_cell = i;
}

/**
 * Takes the cursor out of a native bitmap and turns interrupts off, so the
 * refresh does not draw it again while the kernel writes text into the
 * pixels. Give the result to cpu_irq_restore when done.
 *
 * @return  the interrupt state to restore
 */
static uint64_t hold_cursor(void) {
    uint64_t flags = cpu_irq_save();
    bitmap_cursor_off();
    return flags;
}

/**
 * Brings a native bitmap up to date on the card: the palette, at 8 bits,
 * and the cursor, which moves or goes off only when it has to.
 *
 * @param cell  the cursor's cell, or VIDEO_NO_CELL if it is off
 */
static void native_refresh(uint32_t cell) {
    if (bm->geometry.depth == 8) {
        display_set_palette(video_regs()->palette);
    }

    if (cell != bm->cursor_cell || bm->visible != bm->cursor_page) {
        bitmap_cursor_off();
        if (cell != VIDEO_NO_CELL) {
            cursor_on(cell);
        }
    }
}

/**
 * Copies the rows of a native bitmap's visible page that changed to the
 * card (bitmap_shadow).
 *
 * @param full  copy every row
 */
static void copy_to_card(bool full) {
    uint32_t     pitch = bm->geometry.pitch;
    uint32_t     bytes = bm->geometry.depth / 8; /* per pixel: depth 8, 16 or 32 */
    video_rect_t keep  = bar_card_rect();

    for (uint32_t y = 0; y < bm->geometry.height; y++) {
        const uint8_t *src  = page_pixels(bm->visible) + (size_t)y * pitch;
        uint8_t       *seen = bm->mem.shown + (size_t)y * pitch;
        if (!full && memcmp(src, seen, pitch) == 0) {
            continue;
        }

        /* The row, but not where the screen bar is (bar.c); the bar's going
         * redraws everything. */
        uint32_t spans[2][2];
        int      n = bar_spans(keep, y, 0, bm->geometry.width, spans);
        pointer_touch(0, y, bm->geometry.width, 1);
        memcpy(seen, src, pitch);
        for (int k = 0; k < n; k++) {
            size_t from = (size_t)spans[k][0] * bytes;
            size_t to   = spans[k][1] == bm->geometry.width ? pitch : (size_t)spans[k][1] * bytes;
            memcpy(display_vram() + (size_t)y * pitch + from, seen + from, to - from);
        }
    }
}

/**
 * Brings the screen up to date with the bitmap. A native bitmap is on the
 * card already. Otherwise this redraws the pixels that changed (all of
 * them after a palette change), then the cursor if it is on.
 *
 * @param full        redraw every pixel
 * @param cursor_col  the cursor's character column
 * @param cursor_row  the cursor's character row
 * @param cursor      whether the cursor is on
 */
void bitmap_refresh(bool full, uint32_t cursor_col, uint32_t cursor_row, bool cursor) {
    bool     on   = cursor && cursor_col < bm->cols && cursor_row < bm->rows;
    uint32_t cell = on ? cursor_row * bm->cols + cursor_col : VIDEO_NO_CELL;
    if (bm->mem.native) {
        native_refresh(cell);
        if (shadowed(&bm->mem)) {
            copy_to_card(full);
        }
        return;
    }

    /* If all is drawn afresh, no cursor is on the screen yet. */
    check_layout();
    if (full) {
        shown_cursor = VIDEO_NO_CELL;
    }

    /* A new palette changes every pixel's colour. */
    const uint32_t *palette = video_regs()->palette;
    if (bm->geometry.depth == 8 && memcmp(palette, shown_palette, sizeof shown_palette) != 0) {
        memcpy(shown_palette, palette, sizeof shown_palette);
        full = true;
    }

    /* Where the cursor was must be redrawn without it. */
    if (cell != shown_cursor) {
        invalidate_cell(shown_cursor);
        shown_cursor = cell;
    }

    for (uint32_t y = 0; y < bm->geometry.height; y++) {
        refresh_row(y, full);
    }
    if (cell != VIDEO_NO_CELL) {
        draw_cursor(cell);
    }
}

/**
 * Character columns of the bitmap: 8 pixels each.
 *
 * @return  the number of columns, 0 without a bitmap
 */
uint32_t bitmap_cols(void) {
    return bm->cols;
}

/**
 * Character rows of the bitmap: 8 pixels each.
 *
 * @return  the number of rows, 0 without a bitmap
 */
uint32_t bitmap_rows(void) {
    return bm->rows;
}

/**
 * Draws a character into the bitmap with the 8x8 font, and remembers it so
 * the screen editor can read it back. Does nothing outside the grid.
 *
 * @param col  character column
 * @param row  character row
 * @param c    the character and its colours, in the bitmap's colour form
 */
void bitmap_put_char(uint32_t col, uint32_t row, screen_cell_t c) {
    if (col >= bm->cols || row >= bm->rows) {
        return;
    }
    uint64_t flags                         = hold_cursor();
    uint32_t page                          = work_page();
    page_cells(page)[row * bm->cols + col] = c;

    /* Bit 0 of a glyph byte is its leftmost pixel. */
    const uint8_t *glyph = font8x8[c.ch < FONT8X8_CODES ? c.ch : '?'];
    uint32_t       fg = to_pixel(c.fg), bg = to_pixel(c.bg);
    for (uint32_t gy = 0; gy < 8; gy++) {
        uint8_t *line = page_pixels(page) + (size_t)(row * 8 + gy) * bm->geometry.pitch;
        for (uint32_t gx = 0; gx < 8; gx++) {
            write_pixel(line, col * 8 + gx, (glyph[gy] >> gx) & 1 ? fg : bg);
        }
    }
    cpu_irq_restore(flags);
}

/**
 * The character last drawn into a cell of the bitmap.
 *
 * @param col  character column
 * @param row  character row
 * @return     the cell, or an all-zero cell outside the grid
 */
screen_cell_t bitmap_get_char(uint32_t col, uint32_t row) {
    if (col >= bm->cols || row >= bm->rows) {
        return (screen_cell_t){ 0, 0, 0, 0 };
    }
    return page_cells(work_page())[row * bm->cols + col];
}

/**
 * Fills rows of a page with one colour.
 *
 * @param pixels  the page's pixels
 * @param first   the first pixel row
 * @param count   how many rows
 * @param v       the pixel value
 */
static void fill_rows(uint8_t *pixels, uint32_t first, uint32_t count, uint32_t v) {
    for (uint32_t y = first; y < first + count; y++) {
        uint8_t *line = pixels + (size_t)y * bm->geometry.pitch;
        for (uint32_t x = 0; x < bm->geometry.width; x++) {
            write_pixel(line, x, v);
        }
    }
}

/**
 * The pixel rows under some character rows: 8 for each, and the bottom
 * character row takes the pixel rows below it that hold no whole one.
 *
 * @param top     the first character row
 * @param bottom  the last
 * @param first   receives the first pixel row
 * @param count   receives how many there are
 */
static void pixel_band(uint32_t top, uint32_t bottom, uint32_t *first, uint32_t *count) {
    uint32_t end = bottom + 1 >= bm->rows ? bm->geometry.height : (bottom + 1) * 8;
    *first       = top * 8;
    *count       = end - *first;
}

/**
 * Keeps a range of character rows within the bitmap.
 *
 * @param top     the first row
 * @param bottom  the last; past the last row it becomes that one
 * @return        false if no rows are left, or there is no bitmap
 */
static bool clip_rows(uint32_t top, uint32_t *bottom) {
    if (*bottom >= bm->rows) {
        *bottom = bm->rows - 1;
    }
    return bm->mem.ram && top <= *bottom;
}

/**
 * Clears some character rows of the work page: their pixels to the
 * background colour, and their characters to spaces.
 *
 * @param top     the first row
 * @param bottom  the last; past the last row means up to it
 * @param fg      text colour for the blank cells
 * @param bg      the background, in the bitmap's colour form
 */
void bitmap_clear_rows(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg) {
    if (!clip_rows(top, &bottom)) {
        return;
    }

    uint32_t first, count;
    pixel_band(top, bottom, &first, &count);
    uint64_t flags = hold_cursor();
    uint32_t page  = work_page();
    fill_rows(page_pixels(page), first, count, to_pixel(bg));
    blank_cells(page_cells(page), top * bm->cols, (bottom - top + 1) * bm->cols, fg, bg);
    cpu_irq_restore(flags);
}

/**
 * Clears the work page to a background colour and forgets its characters,
 * for clearing the screen while the bitmap is shown.
 *
 * @param fg  text colour for the blank cells
 * @param bg  the background, in the bitmap's colour form
 */
void bitmap_clear_text(uint32_t fg, uint32_t bg) {
    if (!bm->mem.ram) {
        return;
    }
    uint64_t flags = hold_cursor();
    uint32_t page  = work_page();
    fill_rows(page_pixels(page), 0, bm->geometry.height, to_pixel(bg));
    blank_cells(page_cells(page), 0, bm->cols * bm->rows, fg, bg);
    cpu_irq_restore(flags);
}

/**
 * Moves some character rows of the work page up by one (8 pixels) and
 * clears the bottom one, for text scrolling while the bitmap is shown.
 *
 * @param top     the first row that moves; it is lost
 * @param bottom  the last; past the last row means up to it
 * @param fg      text colour for the new bottom row
 * @param bg      background for the new bottom row, in the bitmap's colour form
 */
void bitmap_scroll_up(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg) {
    if (!clip_rows(top, &bottom)) {
        return;
    }

    /* The pixels: everything in the band below its top 8 rows moves up. */
    uint32_t       first, count;
    uint64_t       flags  = hold_cursor();
    uint32_t       page   = work_page();
    uint8_t       *pixels = page_pixels(page);
    screen_cell_t *cells  = page_cells(page);
    pixel_band(top, bottom, &first, &count);
    uint8_t *band = pixels + (size_t)first * bm->geometry.pitch;
    memmove(band, band + 8 * (size_t)bm->geometry.pitch, (size_t)(count - 8) * bm->geometry.pitch);
    fill_rows(pixels, first + count - 8, 8, to_pixel(bg));

    /* The characters: one row of cells. */
    memmove(cells + top * bm->cols, cells + (top + 1) * bm->cols,
            (size_t)(bottom - top) * bm->cols * sizeof(screen_cell_t));
    blank_cells(cells, bottom * bm->cols, bm->cols, fg, bg);
    cpu_irq_restore(flags);
}

/**
 * Copies the characters printed into one page of the bitmap onto another,
 * for FreeBASIC's SCREENCOPY: the program copies the pixels itself, as
 * they are in its memory, but the characters are the KERNAL's.
 *
 * @param from  the page copied
 * @param to    the page copied onto
 * @return      false if either is not a page
 */
bool video_copy_text(uint32_t from, uint32_t to) {
    if (from >= bm->geometry.pages || to >= bm->geometry.pages) {
        return false;
    }
    if (from != to) {
        memcpy(page_cells(to), page_cells(from),
               (size_t)bm->cols * bm->rows * sizeof(screen_cell_t));
    }
    return true;
}
