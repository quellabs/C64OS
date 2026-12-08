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

/* The memory behind one bitmap: its pixels, a copy of what the screen shows
 * (only the refresh uses it), and the characters drawn into it. A native
 * bitmap's pixels are the graphics card's memory, shown as they are, with
 * no copy. */
typedef struct {
    uint8_t       *ram;
    uint8_t       *shown;
    screen_cell_t *cells;
    uint64_t       ram_pages, cell_pages;
    bool           native;
} bitmap_mem_t;

static bitmap_mem_t   mem;
static video_bitmap_t geometry; /* all zero until the first video_set_bitmap */
static uint32_t       cols, rows;

/* Where the bitmap shows on the framebuffer: the area, and for every bitmap
 * column and row the framebuffer offset it starts at (one more at the end). */
static video_rect_t area;
static uint32_t     col_start[SCREEN_BITMAP_MAX + 1];
static uint32_t     row_start[SCREEN_BITMAP_MAX + 1];

static uint32_t shown_palette[256];
static uint32_t shown_cursor = VIDEO_NO_CELL;

/* The cursor of a native bitmap is drawn into its pixels: the cell it is
 * on, what its pixels were, and what the cursor made them. */
static uint32_t cursor_cell = VIDEO_NO_CELL;
static uint32_t cursor_saved[64], cursor_drawn[64];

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
    return gfx_encode(geometry.depth, colour);
}

/**
 * Turns a pixel value into the colour it shows.
 *
 * @param v        the pixel, as stored
 * @param palette  the palette to look 8-bit pixels up in
 * @return         the colour as 0x00RRGGBB
 */
static uint32_t pixel_rgb(uint32_t v, const uint32_t *palette) {
    if (geometry.depth == 8) {
        return palette[v & 0xFF] & 0xFFFFFF;
    }
    return gfx_decode(geometry.depth, v) & 0xFFFFFF;
}

/**
 * Reads one pixel from a row of bitmap memory.
 *
 * @param row  the row's first byte
 * @param x    the column
 * @return     the pixel, as stored
 */
static uint32_t read_pixel(const uint8_t *row, uint32_t x) {
    return gfx_read_raw(row, x, geometry.depth);
}

/**
 * Writes one pixel into a row of bitmap memory.
 *
 * @param row  the row's first byte
 * @param x    the column
 * @param v    the pixel, as to_pixel made it
 */
static void write_pixel(uint8_t *row, uint32_t x, uint32_t v) {
    gfx_write_raw(row, x, geometry.depth, v);
}

/**
 * Works out where the bitmap shows: as large as fits the text area, by a
 * whole factor if it fits at least once (so every pixel is the same size),
 * otherwise shrunk to fit; centred, keeping its shape.
 */
static void compute_layout(void) {
    video_rect_t t  = video_text_area();
    uint32_t     bw = geometry.width, bh = geometry.height;
    uint32_t     sx = t.w / bw, sy = t.h / bh;
    uint32_t     dw, dh;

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
 * Gives back the memory behind a bitmap, whatever part of it there is. The
 * graphics card's memory is not given back: it is not RAM.
 *
 * @param m  the memory, emptied afterwards
 */
static void free_mem(bitmap_mem_t *m) {
    if (m->ram && !m->native) {
        page_free(virt_to_phys(m->ram), m->ram_pages);
    }
    if (m->shown) {
        page_free(virt_to_phys(m->shown), m->ram_pages);
    }
    if (m->cells) {
        page_free(virt_to_phys(m->cells), m->cell_pages);
    }
    *m = (bitmap_mem_t){ 0 };
}

/**
 * Allocates the memory for a bitmap: room for its characters, and its
 * pixels: the start of the card's memory, cleared, for a native bitmap,
 * otherwise RAM with the refresh's copy.
 *
 * @param m       receives the memory
 * @param bytes   size of the pixels
 * @param cells   number of character cells
 * @param native  whether the pixels are the card's memory
 * @return        false, allocating nothing, if there is not enough memory
 */
static bool alloc_mem(bitmap_mem_t *m, uint64_t bytes, uint64_t cells, bool native) {
    *m            = (bitmap_mem_t){ 0 };
    m->ram_pages  = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    m->cell_pages = (cells * sizeof(screen_cell_t) + PAGE_SIZE - 1) / PAGE_SIZE;
    m->cells      = alloc_zeroed(m->cell_pages);
    if (!m->cells) {
        return false;
    }

    if (native) {
        m->native = true;
        m->ram    = display_vram();
        memset(m->ram, 0, bytes);
        return true;
    }
    m->ram   = alloc_zeroed(m->ram_pages);
    m->shown = m->ram ? alloc_zeroed(m->ram_pages) : NULL;
    if (!m->shown) {
        free_mem(m);
        return false;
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
 * Whether a bitmap size and depth can be asked for.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel
 * @return        true if both sizes lie within SCREEN_BITMAP_MIN to
 *                SCREEN_BITMAP_MAX and the depth is 8, 16 or 32
 */
bool video_bitmap_valid(uint32_t width, uint32_t height, uint32_t depth) {
    bool sizes = width >= SCREEN_BITMAP_MIN && width <= SCREEN_BITMAP_MAX
                 && height >= SCREEN_BITMAP_MIN && height <= SCREEN_BITMAP_MAX;
    return sizes && (depth == 8 || depth == 16 || depth == 32);
}

/**
 * Makes a fresh, black bitmap of a new size and depth, in place of the old
 * one, at the same public address. An 8-bit bitmap gets the default
 * palette. Check the request with video_bitmap_valid first.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel: 8, 16 or 32
 * @param native  in the graphics card's memory, as a mode of its own, if
 *                the card can show it; otherwise in RAM, drawn scaled
 * @return        false, keeping the old bitmap, if there is not enough memory
 */
bool video_set_bitmap(uint32_t width, uint32_t height, uint32_t depth, bool native) {
    uint32_t     pitch = width * (depth / 8);
    bitmap_mem_t fresh;
    native = native && display_can_show(width, height, depth);
    if (!alloc_mem(&fresh, (uint64_t)pitch * height, (uint64_t)(width / 8) * (height / 8),
                   native)) {
        return false;
    }

    /* Swap with interrupts off: the refresh sees the old bitmap or the new
     * one, never half of each. */
    bitmap_mem_t old   = mem;
    uint64_t     flags = cpu_irq_save();
    mem                = fresh;
    geometry           = (video_bitmap_t){ width, height, depth, pitch, native };
    cols               = width / 8;
    rows               = height / 8;
    shown_cursor       = VIDEO_NO_CELL;
    cursor_cell        = VIDEO_NO_CELL; /* the old pixels are gone with it */
    compute_layout();
    if (depth == 8) {
        bitmap_init_palette();
    }
    video_invalidate();
    cpu_irq_restore(flags);

    /* Programs find the new pixels where the old ones were. */
    unmap_public(old.ram_pages);
    free_mem(&old);
    video_map_public(SCREEN_BITMAP_BASE, mem.ram, mem.ram_pages * PAGE_SIZE, native ? PAGE_WC : 0);
    return true;
}

/**
 * The bitmap's size and depth.
 *
 * @return  the geometry; all zero if there is no bitmap
 */
const video_bitmap_t *video_bitmap(void) {
    return &geometry;
}

/**
 * Whether there is a bitmap to show.
 *
 * @return  true once video_set_bitmap has succeeded
 */
bool bitmap_ready(void) {
    return mem.ram != NULL;
}

/**
 * Whether the bitmap is native: the graphics card's memory, shown as a
 * mode of its own.
 *
 * @return  true for a native bitmap
 */
bool bitmap_native(void) {
    return mem.native;
}

/**
 * Where the bitmap shows on the framebuffer.
 *
 * @return  the area; the border fills the rest of the screen
 */
video_rect_t bitmap_area(void) {
    return area;
}

/**
 * Puts the bitmap's read-only registers back, in case a program wrote them.
 *
 * @param regs  the registers
 */
void bitmap_put_regs(screen_regs_t *regs) {
    regs->width  = geometry.width;
    regs->height = geometry.height;
    regs->depth  = geometry.depth;
    regs->pitch  = geometry.pitch;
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
    const uint8_t *src  = mem.ram + (size_t)y * geometry.pitch;
    uint8_t       *seen = mem.shown + (size_t)y * geometry.pitch;
    if (!full && memcmp(src, seen, geometry.pitch) == 0) {
        return;
    }

    for (uint32_t x = 0; x < geometry.width; x++) {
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

    uint32_t bytes = geometry.depth / 8;
    uint32_t first = (i % cols) * 8 * bytes;
    for (uint32_t j = 0; j < 8; j++) {
        size_t row = (size_t)((i / cols) * 8 + j) * geometry.pitch;
        for (uint32_t k = first; k < first + 8 * bytes; k++) {
            mem.shown[row + k] = (uint8_t)~mem.ram[row + k];
        }
    }
}

/**
 * Draws the cursor over a character cell, in the inverse of its colours.
 *
 * @param i  the cell's index
 */
static void draw_cursor(uint32_t i) {
    uint32_t x0 = (i % cols) * 8, y0 = (i / cols) * 8;

    for (uint32_t y = y0; y < y0 + 8; y++) {
        const uint8_t *src = mem.ram + (size_t)y * geometry.pitch;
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
    if (cursor_cell == VIDEO_NO_CELL) {
        return;
    }

    uint32_t x0 = (cursor_cell % cols) * 8, y0 = (cursor_cell / cols) * 8;
    for (uint32_t k = 0; k < 64; k++) {
        uint8_t *row = mem.ram + (size_t)(y0 + k / 8) * geometry.pitch;
        if (read_pixel(row, x0 + k % 8) == cursor_drawn[k]) {
            write_pixel(row, x0 + k % 8, cursor_saved[k]);
        }
    }
    cursor_cell = VIDEO_NO_CELL;
}

/**
 * Draws the cursor into a native bitmap's pixels: the cell's colours
 * swapped, and every other pixel inverted.
 *
 * @param i  the cell's index
 */
static void cursor_on(uint32_t i) {
    uint32_t x0 = (i % cols) * 8, y0 = (i / cols) * 8;
    uint32_t fg = to_pixel(mem.cells[i].fg), bg = to_pixel(mem.cells[i].bg);
    uint32_t all = geometry.depth == 32 ? 0xFFFFFF : (1u << geometry.depth) - 1;

    for (uint32_t k = 0; k < 64; k++) {
        uint8_t *row    = mem.ram + (size_t)(y0 + k / 8) * geometry.pitch;
        uint32_t v      = read_pixel(row, x0 + k % 8);
        cursor_saved[k] = v;
        cursor_drawn[k] = v == fg ? bg : v == bg ? fg : v ^ all;
        write_pixel(row, x0 + k % 8, cursor_drawn[k]);
    }
    cursor_cell = i;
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
    if (geometry.depth == 8) {
        display_set_palette(video_regs()->palette);
    }

    if (cell != cursor_cell) {
        bitmap_cursor_off();
        if (cell != VIDEO_NO_CELL) {
            cursor_on(cell);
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
    bool     on   = cursor && cursor_col < cols && cursor_row < rows;
    uint32_t cell = on ? cursor_row * cols + cursor_col : VIDEO_NO_CELL;
    if (mem.native) {
        native_refresh(cell);
        return;
    }

    /* A new palette changes every pixel's colour. */
    const uint32_t *palette = video_regs()->palette;
    if (geometry.depth == 8 && memcmp(palette, shown_palette, sizeof shown_palette) != 0) {
        memcpy(shown_palette, palette, sizeof shown_palette);
        full = true;
    }

    /* Where the cursor was must be redrawn without it. */
    if (cell != shown_cursor) {
        invalidate_cell(shown_cursor);
        shown_cursor = cell;
    }

    for (uint32_t y = 0; y < geometry.height; y++) {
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
    return cols;
}

/**
 * Character rows of the bitmap: 8 pixels each.
 *
 * @return  the number of rows, 0 without a bitmap
 */
uint32_t bitmap_rows(void) {
    return rows;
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
    if (col >= cols || row >= rows) {
        return;
    }
    uint64_t flags              = hold_cursor();
    mem.cells[row * cols + col] = c;

    /* Bit 0 of a glyph byte is its leftmost pixel. */
    const uint8_t *glyph = font8x8[c.ch < 128 ? c.ch : '?'];
    uint32_t       fg = to_pixel(c.fg), bg = to_pixel(c.bg);
    for (uint32_t gy = 0; gy < 8; gy++) {
        uint8_t *line = mem.ram + (size_t)(row * 8 + gy) * geometry.pitch;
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
    if (col >= cols || row >= rows) {
        return (screen_cell_t){ 0, 0, 0, 0 };
    }
    return mem.cells[row * cols + col];
}

/**
 * Fills rows of the bitmap with one colour.
 *
 * @param first  the first pixel row
 * @param count  how many rows
 * @param v      the pixel value
 */
static void fill_rows(uint32_t first, uint32_t count, uint32_t v) {
    for (uint32_t y = first; y < first + count; y++) {
        uint8_t *line = mem.ram + (size_t)y * geometry.pitch;
        for (uint32_t x = 0; x < geometry.width; x++) {
            write_pixel(line, x, v);
        }
    }
}

/**
 * Fills character cells with spaces in the given colours, without drawing.
 *
 * @param first  index of the first cell
 * @param count  number of cells
 * @param fg     text colour
 * @param bg     background colour
 */
static void blank_cells(uint32_t first, uint32_t count, uint32_t fg, uint32_t bg) {
    for (uint32_t i = first; i < first + count; i++) {
        mem.cells[i] = (screen_cell_t){ ' ', fg, bg, 0 };
    }
}

/**
 * Clears the bitmap to a background colour and forgets its characters, for
 * clearing the screen while the bitmap is shown.
 *
 * @param fg  text colour for the blank cells
 * @param bg  the background, in the bitmap's colour form
 */
void bitmap_clear_text(uint32_t fg, uint32_t bg) {
    if (!mem.ram) {
        return;
    }
    uint64_t flags = hold_cursor();
    fill_rows(0, geometry.height, to_pixel(bg));
    blank_cells(0, cols * rows, fg, bg);
    cpu_irq_restore(flags);
}

/**
 * Moves the bitmap up by one character row (8 pixels) and clears the
 * bottom, for text scrolling while the bitmap is shown.
 *
 * @param fg  text colour for the new bottom row
 * @param bg  background for the new bottom row, in the bitmap's colour form
 */
void bitmap_scroll_up(uint32_t fg, uint32_t bg) {
    if (!mem.ram) {
        return;
    }

    /* The pixels: everything below the top 8 rows moves up. */
    uint64_t flags = hold_cursor();
    size_t   keep  = (size_t)(geometry.height - 8) * geometry.pitch;
    memmove(mem.ram, mem.ram + 8 * (size_t)geometry.pitch, keep);
    fill_rows(geometry.height - 8, 8, to_pixel(bg));

    /* The characters: one row of cells. */
    memmove(mem.cells, mem.cells + cols, (size_t)(rows - 1) * cols * sizeof(screen_cell_t));
    blank_cells((rows - 1) * cols, cols, fg, bg);
    cpu_irq_restore(flags);
}
