#include "drivers/video/video.h"
#include "drivers/video/font.h"
#include "lib/lib.h"
#include "arch/x86_64/paging.h"
#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"

#define MAX_COLS     256
#define MAX_ROWS     160
#define MAX_CELLS    (MAX_COLS * MAX_ROWS)
#define MAX_SCALE    8
#define TARGET_LINES 360 /* scale = screen height / TARGET_LINES, so ~45 rows of text */
#define NO_CELL      0xFFFFFFFFu

/* The largest text grid and bitmap must fit their room in the memory map. */
_Static_assert(MAX_CELLS * sizeof(screen_cell_t) <= SCREEN_TEXT_ROOM, "text memory too big");
_Static_assert(MAX_CELLS * 64ULL * sizeof(uint32_t) <= SCREEN_BITMAP_ROOM, "bitmap too big");

/* Screen memory that must exist from boot, before the page allocator: the
 * registers (one page) and text memory, in the kernel image. video_map
 * also maps them at their public addresses. The bitmap comes later. */
static union {
    screen_regs_t regs;
    uint8_t       page[PAGE_SIZE];
} regs_page __attribute__((aligned(PAGE_SIZE)));

static screen_cell_t text_ram[MAX_CELLS] __attribute__((aligned(PAGE_SIZE)));
static uint32_t     *bitmap_ram;

static screen_regs_t *const regs = &regs_page.regs;

/* What the framebuffer shows now, to compare screen memory with. */
static screen_cell_t shown_text[MAX_CELLS];
static uint32_t     *shown_bitmap;
static uint32_t      shown_mode, shown_border, shown_cursor = NO_CELL;
static bool          shown_valid; /* false: redraw everything next frame */

static video_info_t   info;
static pixel_format_t format;
static uint32_t      *fb;                 /* framebuffer base */
static uint64_t       fb_phys;            /* its physical address */
static uint32_t       pitch;              /* pixels per scan line */
static uint32_t       cell;               /* cell size in pixels */
static uint32_t       origin_x, origin_y; /* top-left of the text area */

/**
 * Converts a colour to the framebuffer's pixel format.
 *
 * @param rgb  colour as 0x00RRGGBB; the top byte is ignored
 * @return     the same colour as a framebuffer pixel
 */
static uint32_t rgb_to_px(uint32_t rgb) {
    rgb &= 0xFFFFFF;
    if (format == PIXEL_BGRX) {
        return rgb; /* bytes B,G,R,x == 0x00RRGGBB little-endian */
    }
    return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

/**
 * Fills a rectangle of the framebuffer with one colour.
 *
 * @param x   left edge in pixels
 * @param y   top edge in pixels
 * @param w   width in pixels
 * @param h   height in pixels
 * @param px  the colour, in the framebuffer's pixel format
 */
static void fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t px) {
    for (uint32_t j = 0; j < h; j++) {
        uint32_t *p = fb + (size_t)(y + j) * pitch + x;
        for (uint32_t i = 0; i < w; i++) {
            p[i] = px;
        }
    }
}

/**
 * Draws one text cell into the framebuffer.
 *
 * @param col     column
 * @param row     row
 * @param c       the cell's character and colours
 * @param cursor  draw it with the colours swapped
 */
static void draw_cell(uint32_t col, uint32_t row, screen_cell_t c, bool cursor) {
    uint32_t       fg    = rgb_to_px(cursor ? c.bg : c.fg);
    uint32_t       bg    = rgb_to_px(cursor ? c.fg : c.bg);
    const uint8_t *glyph = font8x8[c.ch < 128 ? c.ch : '?'];
    uint32_t       line[8 * MAX_SCALE];
    uint32_t      *dst = fb + (size_t)(origin_y + row * cell) * pitch + origin_x + col * cell;

    /* Each glyph row becomes one scaled pixel line, copied scale times;
     * bit 0 of a glyph byte is its leftmost pixel. */
    for (uint32_t gy = 0; gy < 8; gy++) {
        uint8_t bits = glyph[gy];
        for (uint32_t gx = 0; gx < 8; gx++) {
            uint32_t px = (bits >> gx) & 1 ? fg : bg;
            for (uint32_t s = 0; s < info.scale; s++) {
                line[gx * info.scale + s] = px;
            }
        }
        for (uint32_t s = 0; s < info.scale; s++) {
            memcpy(dst, line, cell * sizeof(uint32_t));
            dst += pitch;
        }
    }
}

/**
 * Fills the border around the text area with a colour.
 *
 * @param rgb  colour as 0x00RRGGBB
 */
static void draw_border(uint32_t rgb) {
    uint32_t px     = rgb_to_px(rgb);
    uint32_t text_w = info.cols * cell, text_h = info.rows * cell;

    /* Top and bottom over the full width, left and right beside the text. */
    fill_rect(0, 0, info.width, origin_y, px);
    fill_rect(0, origin_y + text_h, info.width, info.height - origin_y - text_h, px);
    fill_rect(0, origin_y, origin_x, text_h, px);
    fill_rect(origin_x + text_w, origin_y, info.width - origin_x - text_w, text_h, px);
}

/**
 * Whether two cells look the same.
 *
 * @param a  one cell
 * @param b  the other
 * @return   true if character, colours and reserved field are equal
 */
static bool same_cell(const screen_cell_t *a, const screen_cell_t *b) {
    return a->ch == b->ch && a->fg == b->fg && a->bg == b->bg && a->reserved == b->reserved;
}

/**
 * Makes the next text scan redraw one cell, by making its shown copy differ.
 *
 * @param i  the cell's index, or NO_CELL for none
 */
static void invalidate_cell(uint32_t i) {
    if (i != NO_CELL) {
        shown_text[i].reserved = ~text_ram[i].reserved;
    }
}

/**
 * The cell the cursor is drawn on, from the registers.
 *
 * @return  the cell's index, or NO_CELL if the cursor is off or off screen
 */
static uint32_t cursor_cell(void) {
    if (!regs->cursor_on || regs->cursor_col >= info.cols || regs->cursor_row >= info.rows) {
        return NO_CELL;
    }
    return regs->cursor_row * info.cols + regs->cursor_col;
}

/**
 * Redraws the text cells that differ from what the screen shows, and the
 * cells the cursor left and entered.
 *
 * @param full  redraw every cell
 */
static void refresh_text(bool full) {
    uint32_t n      = info.cols * info.rows;
    uint32_t cursor = cursor_cell();

    if (cursor != shown_cursor) {
        invalidate_cell(shown_cursor);
        invalidate_cell(cursor);
        shown_cursor = cursor;
    }

    /* Take a copy of each cell first: a program may be writing it right now. */
    for (uint32_t i = 0; i < n; i++) {
        screen_cell_t c = text_ram[i];
        if (full || !same_cell(&c, &shown_text[i])) {
            draw_cell(i % info.cols, i / info.cols, c, i == cursor);
            shown_text[i] = c;
        }
    }
}

/**
 * Redraws the bitmap pixels that differ from what the screen shows. Rows are
 * compared as a whole first, so an unchanged bitmap costs one memcmp a row.
 *
 * @param full  redraw every pixel
 */
static void refresh_bitmap(bool full) {
    uint32_t w = info.bitmap_width, s = info.scale;

    for (uint32_t y = 0; y < info.bitmap_height; y++) {
        const uint32_t *src  = bitmap_ram + (size_t)y * w;
        uint32_t       *seen = shown_bitmap + (size_t)y * w;
        if (!full && memcmp(src, seen, w * sizeof(uint32_t)) == 0) {
            continue;
        }

        /* Each pixel is a square of scale by scale framebuffer pixels. */
        for (uint32_t x = 0; x < w; x++) {
            uint32_t rgb = src[x];
            if (full || rgb != seen[x]) {
                fill_rect(origin_x + x * s, origin_y + y * s, s, s, rgb_to_px(rgb));
                seen[x] = rgb;
            }
        }
    }
}

/**
 * Puts back the read-only registers, in case a program wrote them, and
 * turns a mode that cannot be shown into text mode.
 *
 * @return  the mode to show
 */
static uint32_t check_regs(void) {
    regs->cols   = info.cols;
    regs->rows   = info.rows;
    regs->width  = bitmap_ram ? info.bitmap_width : 0;
    regs->height = bitmap_ram ? info.bitmap_height : 0;

    if (regs->mode != SCREEN_MODE_BITMAP || !bitmap_ram) {
        regs->mode = SCREEN_MODE_TEXT;
    }
    return regs->mode;
}

/**
 * Brings the framebuffer up to date with screen memory: redraws the border
 * if its colour changed, and whatever changed in the memory the mode shows
 * (all of it after a mode switch). Runs on every timer tick; call it
 * directly where interrupts are off, as on the panic screen.
 */
void video_refresh(void) {
    static bool busy;
    if (busy || !fb) {
        return; /* already running (an interrupt during a direct call), or no screen */
    }
    busy = true;

    uint32_t mode = check_regs();
    bool     full = !shown_valid || mode != shown_mode;
    if (full || regs->border != shown_border) {
        shown_border = regs->border;
        draw_border(shown_border);
    }

    if (mode == SCREEN_MODE_BITMAP) {
        refresh_bitmap(full);
    } else {
        refresh_text(full);
    }
    shown_mode  = mode;
    shown_valid = true;
    busy        = false;
}

/**
 * Sets up the display on a framebuffer: picks the glyph scale for the
 * resolution and sizes the text grid with at least one cell of border on
 * each side, and the bitmap to match. Draws nothing yet.
 *
 * @param framebuffer  the framebuffer the loader found
 * @return             false if the screen is too small for a single cell
 */
bool video_init(const framebuffer_t *framebuffer) {
    info.width  = framebuffer->width;
    info.height = framebuffer->height;
    format      = framebuffer->format;
    pitch       = framebuffer->pitch;

    /* The glyph scale gives about TARGET_LINES pixel lines of text. */
    info.scale = info.height / TARGET_LINES;
    info.scale = info.scale < 1 ? 1 : info.scale > MAX_SCALE ? MAX_SCALE : info.scale;
    cell       = 8 * info.scale;
    if (info.width < 3 * cell || info.height < 3 * cell) {
        return false; /* no room for a border plus at least one cell */
    }

    /* Leave at least one cell of border on every side; centre the text area. */
    info.cols          = info.width / cell - 2;
    info.rows          = info.height / cell - 2;
    info.cols          = info.cols > MAX_COLS ? MAX_COLS : info.cols;
    info.rows          = info.rows > MAX_ROWS ? MAX_ROWS : info.rows;
    origin_x           = (info.width - info.cols * cell) / 2;
    origin_y           = (info.height - info.rows * cell) / 2;
    info.bitmap_width  = info.cols * 8;
    info.bitmap_height = info.rows * 8;

    /* Until memmap_init has mapped it write-combining, through the window. */
    fb_phys = framebuffer->base;
    fb      = phys_to_virt(fb_phys);
    check_regs();
    return true;
}

/**
 * Maps memory the kernel already has at a public address, for programs.
 * Panics if a page table cannot be allocated.
 *
 * @param base  the public address, page-aligned
 * @param virt  the kernel's address of the memory, page-aligned
 * @param size  bytes; rounded up to whole pages
 */
static void map_public(uint64_t base, const void *virt, uint64_t size) {
    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        uint64_t phys;
        if (!paging_translate((uint64_t)(uintptr_t)virt + off, &phys)
            || !paging_map(base + off, phys, PAGE_WRITABLE | PAGE_USER)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE SCREEN MEMORY");
        }
    }
}

/**
 * Allocates zeroed, physically contiguous pages.
 *
 * @param bytes  how much memory
 * @return       the kernel's address of it, or NULL if there is not enough
 */
static void *alloc_zeroed(uint64_t bytes) {
    uint64_t count = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    uint64_t phys  = page_alloc(count);
    if (!phys) {
        return NULL;
    }

    void *p = phys_to_virt(phys);
    memset(p, 0, count * PAGE_SIZE);
    return p;
}

/**
 * Switches drawing to the framebuffer's write-combining mapping, maps
 * screen memory at its public addresses and allocates the bitmap (and the
 * copy of what it shows). Needs the page allocator and the kernel's
 * page tables, so it runs after memmap_init. Without memory for the bitmap
 * the screen just has no bitmap mode (the height register reads 0).
 */
void video_map(void) {
    uint64_t text_bytes   = (uint64_t)info.cols * info.rows * sizeof(screen_cell_t);
    uint64_t bitmap_bytes = (uint64_t)info.bitmap_width * info.bitmap_height * sizeof(uint32_t);

    /* From now on draw through memmap_init's write-combining mapping. */
    fb = (uint32_t *)(uintptr_t)(MEMMAP_FB_BASE + (fb_phys & (PAGE_SIZE - 1)));

    map_public(SCREEN_REGS_BASE, &regs_page, PAGE_SIZE);
    map_public(SCREEN_TEXT_BASE, text_ram, text_bytes);

    /* The bitmap, and a second copy only the refresh uses. */
    uint32_t *bitmap = alloc_zeroed(bitmap_bytes);
    shown_bitmap     = bitmap ? alloc_zeroed(bitmap_bytes) : NULL;
    if (!shown_bitmap) {
        return;
    }
    map_public(SCREEN_BITMAP_BASE, bitmap, bitmap_bytes);
    bitmap_ram = bitmap;
}

/**
 * The display's size in pixels and cells.
 *
 * @return  the display information, valid after video_init
 */
const video_info_t *video_info(void) {
    return &info;
}

/**
 * Sets the border colour.
 *
 * @param rgb  colour as 0x00RRGGBB
 */
void video_set_border(uint32_t rgb) {
    regs->border = rgb & 0xFFFFFF;
}

/**
 * Selects what the screen shows: text memory or the bitmap, like the
 * bitmap-mode bit of the C64's VIC-II. The memory not shown keeps its
 * contents and can still be written.
 *
 * @param mode  SCREEN_MODE_TEXT or SCREEN_MODE_BITMAP
 * @return      false if bitmap mode was asked for but there is no bitmap
 */
bool video_set_mode(uint32_t mode) {
    if (mode == SCREEN_MODE_BITMAP && !bitmap_ram) {
        return false;
    }
    regs->mode = mode == SCREEN_MODE_BITMAP ? SCREEN_MODE_BITMAP : SCREEN_MODE_TEXT;
    return true;
}

/**
 * The display mode, as the mode register says.
 *
 * @return  SCREEN_MODE_TEXT or SCREEN_MODE_BITMAP
 */
uint32_t video_mode(void) {
    return regs->mode == SCREEN_MODE_BITMAP && bitmap_ram ? SCREEN_MODE_BITMAP : SCREEN_MODE_TEXT;
}

/**
 * Stores a character and its colours in a text cell. Does nothing outside
 * the text grid.
 *
 * @param col  column
 * @param row  row
 * @param ch   character code
 * @param fg   text colour, 0x00RRGGBB
 * @param bg   background colour, 0x00RRGGBB
 */
void video_put(uint32_t col, uint32_t row, uint32_t ch, uint32_t fg, uint32_t bg) {
    if (col >= info.cols || row >= info.rows) {
        return;
    }
    text_ram[row * info.cols + col] = (screen_cell_t){ ch, fg & 0xFFFFFF, bg & 0xFFFFFF, 0 };
}

/**
 * The character and colours of a text cell.
 *
 * @param col  column
 * @param row  row
 * @return     the cell, or an all-zero cell outside the text grid
 */
screen_cell_t video_get(uint32_t col, uint32_t row) {
    if (col >= info.cols || row >= info.rows) {
        return (screen_cell_t){ 0, 0, 0, 0 };
    }
    return text_ram[row * info.cols + col];
}

/**
 * Fills cells of text memory with spaces in the given colours.
 *
 * @param first  index of the first cell
 * @param count  number of cells
 * @param fg     text colour
 * @param bg     background colour
 */
static void fill_cells(uint32_t first, uint32_t count, uint32_t fg, uint32_t bg) {
    screen_cell_t blank = { ' ', fg & 0xFFFFFF, bg & 0xFFFFFF, 0 };
    for (uint32_t i = 0; i < count; i++) {
        text_ram[first + i] = blank;
    }
}

/**
 * Fills all of text memory with spaces in the given colours.
 *
 * @param fg  text colour, 0x00RRGGBB
 * @param bg  background colour, 0x00RRGGBB
 */
void video_clear(uint32_t fg, uint32_t bg) {
    fill_cells(0, info.cols * info.rows, fg, bg);
}

/**
 * Moves every text row up by one and clears the bottom row.
 *
 * @param fg  text colour for the new bottom row
 * @param bg  background colour for the new bottom row
 */
void video_scroll_up(uint32_t fg, uint32_t bg) {
    uint32_t keep = (info.rows - 1) * info.cols;

    memmove(text_ram, text_ram + info.cols, keep * sizeof(screen_cell_t));
    fill_cells(keep, info.cols, fg, bg);
}

/**
 * Moves and shows or hides the cursor.
 *
 * @param col      column
 * @param row      row
 * @param visible  show the cell with its colours swapped
 */
void video_set_cursor(uint32_t col, uint32_t row, bool visible) {
    regs->cursor_col = col;
    regs->cursor_row = row;
    regs->cursor_on  = visible;
}

/**
 * Sets one pixel of the bitmap. Does nothing outside the bitmap or before
 * video_map.
 *
 * @param x    column, 0 to bitmap_width - 1
 * @param y    row, 0 to bitmap_height - 1
 * @param rgb  colour as 0x00RRGGBB
 */
void video_plot(uint32_t x, uint32_t y, uint32_t rgb) {
    if (bitmap_ram && x < info.bitmap_width && y < info.bitmap_height) {
        bitmap_ram[(size_t)y * info.bitmap_width + x] = rgb & 0xFFFFFF;
    }
}

/**
 * The colour of one pixel of the bitmap.
 *
 * @param x  column
 * @param y  row
 * @return   colour as 0x00RRGGBB, or 0 outside the bitmap
 */
uint32_t video_get_pixel(uint32_t x, uint32_t y) {
    if (!bitmap_ram || x >= info.bitmap_width || y >= info.bitmap_height) {
        return 0;
    }
    return bitmap_ram[(size_t)y * info.bitmap_width + x];
}

/**
 * Fills all of the bitmap with one colour.
 *
 * @param rgb  colour as 0x00RRGGBB
 */
void video_bitmap_clear(uint32_t rgb) {
    if (!bitmap_ram) {
        return;
    }

    size_t n = (size_t)info.bitmap_width * info.bitmap_height;
    for (size_t i = 0; i < n; i++) {
        bitmap_ram[i] = rgb & 0xFFFFFF;
    }
}

/**
 * Draws a straight line into the bitmap, both ends included, with
 * Bresenham's algorithm. Pixels outside the bitmap are skipped, so the
 * ends may lie off screen, but only within +/-VIDEO_COORD_MAX: that keeps
 * the arithmetic from overflowing and the loop short.
 *
 * @param x0   start column
 * @param y0   start row
 * @param x1   end column
 * @param y1   end row
 * @param rgb  colour as 0x00RRGGBB
 * @return     false, drawing nothing, if a coordinate is out of range
 */
bool video_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t rgb) {
    const int32_t m = VIDEO_COORD_MAX;
    if (x0 < -m || x0 > m || y0 < -m || y0 > m || x1 < -m || x1 > m || y1 < -m || y1 > m) {
        return false;
    }

    /* The error term tracks how far the drawn pixels are from the true line;
     * each step moves along x, along y or both, whichever keeps it smallest. */
    int32_t dx  = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy  = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int32_t sx  = x0 < x1 ? 1 : -1;
    int32_t sy  = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy;
    for (;;) {
        video_plot((uint32_t)x0, (uint32_t)y0, rgb);
        if (x0 == x1 && y0 == y1) {
            return true;
        }
        int32_t e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}
