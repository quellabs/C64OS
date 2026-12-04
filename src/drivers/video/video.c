#include "drivers/video/video.h"
#include "drivers/video/font.h"
#include "lib/lib.h"
#include "arch/x86_64/paging.h"
#include "kernel/pages.h"

#define MAX_COLS     256
#define MAX_ROWS     160
#define MAX_SCALE    8
#define TARGET_LINES 360 /* scale = screen height / TARGET_LINES, so ~45 rows of text */

/* Default palette: the C64's 16 colours (0xRRGGBB, "Pepto" measurements). */
static const uint32_t palette_rgb[16] = {
    0x000000, 0xFFFFFF, 0x68372B, 0x70A4B2, 0x6F3D86, 0x588D43, 0x352879, 0xB8C76F,
    0x6F4F25, 0x433900, 0x9A6759, 0x444444, 0x6C6C6C, 0x9AD284, 0x6C5EB5, 0x959595,
};

static uint8_t screen_ram[MAX_COLS * MAX_ROWS];
static uint8_t color_ram[MAX_COLS * MAX_ROWS];

/* Bitmap RAM: one 0x00RRGGBB pixel per logical pixel, rows of bitmap_width. */
static uint32_t *bitmap_ram;

static video_info_t   info;
static video_mode_t   mode = VIDEO_MODE_TEXT;
static pixel_format_t format;
static uint32_t      *fb;                 /* framebuffer base */
static uint32_t       pitch;              /* pixels per scan line */
static uint32_t       cell;               /* cell size in pixels */
static uint32_t       origin_x, origin_y; /* top-left of the text area */
static uint32_t       palette_px[16];     /* palette in the framebuffer's pixel format */

static uint32_t cursor_col, cursor_row;
static bool     cursor_visible;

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
 * Renders one cell from screen and colour RAM into the framebuffer, in
 * reverse video if the cursor is on it. Draws nothing in bitmap mode.
 *
 * @param col  column
 * @param row  row
 */
static void draw_cell(uint32_t col, uint32_t row) {
    /* In bitmap mode screen RAM is only stored, not shown. */
    if (mode != VIDEO_MODE_TEXT) {
        return;
    }

    size_t  idx  = (size_t)row * info.cols + col;
    uint8_t ch   = screen_ram[idx];
    uint8_t attr = color_ram[idx];

    if (cursor_visible && col == cursor_col && row == cursor_row) {
        attr = (uint8_t)((attr << 4) | (attr >> 4)); /* reverse video */
    }

    uint32_t       fg    = palette_px[attr & 0x0F];
    uint32_t       bg    = palette_px[attr >> 4];
    const uint8_t *glyph = font8x8[ch < 128 ? ch : '?'];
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
 * Renders every cell of the text area.
 */
static void redraw_all(void) {
    for (uint32_t r = 0; r < info.rows; r++) {
        for (uint32_t c = 0; c < info.cols; c++) {
            draw_cell(c, r);
        }
    }
}

/**
 * Converts a colour to the framebuffer's pixel format.
 *
 * @param rgb  colour as 0x00RRGGBB
 * @return     the same colour as a framebuffer pixel
 */
static uint32_t rgb_to_px(uint32_t rgb) {
    if (format == PIXEL_BGRX) {
        return rgb; /* bytes B,G,R,x == 0x00RRGGBB little-endian */
    }
    return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb >> 16) & 0xFF);
}

/**
 * Converts the palette to the framebuffer's pixel format.
 */
static void convert_palette(void) {
    for (int i = 0; i < 16; i++) {
        palette_px[i] = rgb_to_px(palette_rgb[i]);
    }
}

/**
 * Renders all of bitmap RAM into the text area of the framebuffer, each
 * logical pixel as a square of scale by scale framebuffer pixels.
 */
static void redraw_bitmap(void) {
    for (uint32_t y = 0; y < info.bitmap_height; y++) {
        const uint32_t *src = bitmap_ram + (size_t)y * info.bitmap_width;

        /* One bitmap row becomes scale identical framebuffer lines. Each is
         * written from bitmap RAM, never copied from the framebuffer, which
         * can be very slow to read. */
        for (uint32_t s = 0; s < info.scale; s++) {
            uint32_t *dst = fb + (size_t)(origin_y + y * info.scale + s) * pitch + origin_x;
            for (uint32_t x = 0; x < info.bitmap_width; x++) {
                uint32_t px = rgb_to_px(src[x]);
                for (uint32_t k = 0; k < info.scale; k++) {
                    *dst++ = px;
                }
            }
        }
    }
}

/**
 * Sets up the text display on a framebuffer: picks the glyph scale for the
 * resolution, sizes the text grid with at least one cell of border on each
 * side, and converts the palette to the framebuffer's pixel format. Draws
 * nothing yet.
 *
 * @param framebuffer  the framebuffer the loader found
 * @return             false if the screen is too small for a single cell
 */
bool video_init(const framebuffer_t *framebuffer) {
    fb          = phys_to_virt(framebuffer->base);
    pitch       = framebuffer->pitch;
    info.width  = framebuffer->width;
    info.height = framebuffer->height;

    /* The glyph scale gives about TARGET_LINES pixel lines of text. */
    info.scale = info.height / TARGET_LINES;
    if (info.scale < 1) {
        info.scale = 1;
    }
    if (info.scale > MAX_SCALE) {
        info.scale = MAX_SCALE;
    }
    cell = 8 * info.scale;
    if (info.width < 3 * cell || info.height < 3 * cell) {
        return false; /* no room for a border plus at least one cell */
    }

    /* Leave at least one cell of border on every side; centre the text area. */
    info.cols = info.width / cell - 2;
    info.rows = info.height / cell - 2;
    if (info.cols > MAX_COLS) {
        info.cols = MAX_COLS;
    }
    if (info.rows > MAX_ROWS) {
        info.rows = MAX_ROWS;
    }
    origin_x = (info.width - info.cols * cell) / 2;
    origin_y = (info.height - info.rows * cell) / 2;

    /* The bitmap covers the text area in unscaled pixels: 8x8 per cell. */
    info.bitmap_width  = info.cols * 8;
    info.bitmap_height = info.rows * 8;

    format = framebuffer->format;
    convert_palette();
    return true;
}

/**
 * Allocates bitmap RAM and clears it to black. Needs the page allocator, so
 * it runs after video_init, once memory management is up. Until it has run,
 * bitmap mode is not available.
 *
 * @return  false if there was not enough memory
 */
bool video_bitmap_init(void) {
    size_t   bytes = (size_t)info.bitmap_width * info.bitmap_height * sizeof(uint32_t);
    uint64_t count = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;

    uint64_t phys = page_alloc(count);
    if (!phys) {
        return false;
    }
    bitmap_ram = phys_to_virt(phys);
    memset(bitmap_ram, 0, bytes);
    return true;
}

/**
 * Selects what the text area shows: screen and colour RAM, or bitmap RAM,
 * like the bitmap-mode bit of the VIC-II. The memory not shown keeps its
 * contents and can still be written; switching back shows it as it is.
 *
 * @param new_mode  VIDEO_MODE_TEXT or VIDEO_MODE_BITMAP
 * @return          false if bitmap mode was asked for but has no memory
 */
bool video_set_mode(video_mode_t new_mode) {
    if (new_mode == VIDEO_MODE_BITMAP && !bitmap_ram) {
        return false;
    }

    /* Repaint the whole text area from the memory that is now shown. */
    mode = new_mode;
    if (mode == VIDEO_MODE_BITMAP) {
        redraw_bitmap();
    } else {
        redraw_all();
    }
    return true;
}

/**
 * The current display mode.
 *
 * @return  VIDEO_MODE_TEXT or VIDEO_MODE_BITMAP
 */
video_mode_t video_mode(void) {
    return mode;
}

/**
 * Sets one pixel of bitmap RAM, and draws it if bitmap mode is on. Does
 * nothing outside the bitmap or before video_bitmap_init.
 *
 * @param x    column, 0 to bitmap_width - 1
 * @param y    row, 0 to bitmap_height - 1
 * @param rgb  colour as 0x00RRGGBB
 */
void video_plot(uint32_t x, uint32_t y, uint32_t rgb) {
    if (!bitmap_ram || x >= info.bitmap_width || y >= info.bitmap_height) {
        return;
    }

    bitmap_ram[(size_t)y * info.bitmap_width + x] = rgb & 0xFFFFFF;
    if (mode == VIDEO_MODE_BITMAP) {
        fill_rect(origin_x + x * info.scale, origin_y + y * info.scale, info.scale, info.scale,
                  rgb_to_px(rgb));
    }
}

/**
 * The colour of one pixel of bitmap RAM.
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
 * Fills all of bitmap RAM with one colour, and draws it if bitmap mode is on.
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
    if (mode == VIDEO_MODE_BITMAP) {
        fill_rect(origin_x, origin_y, info.bitmap_width * info.scale,
                  info.bitmap_height * info.scale, rgb_to_px(rgb));
    }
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
 * Fills the border around the text area with a colour.
 *
 * @param color  palette index, 0-15
 */
void video_set_border(uint8_t color) {
    uint32_t px     = palette_px[color & 0x0F];
    uint32_t text_w = info.cols * cell, text_h = info.rows * cell;

    /* Top and bottom over the full width, left and right beside the text. */
    fill_rect(0, 0, info.width, origin_y, px);
    fill_rect(0, origin_y + text_h, info.width, info.height - origin_y - text_h, px);
    fill_rect(0, origin_y, origin_x, text_h, px);
    fill_rect(origin_x + text_w, origin_y, info.width - origin_x - text_w, text_h, px);
}

/**
 * Stores a character and its colours in a cell and draws it. Does nothing
 * outside the text grid.
 *
 * @param col   column
 * @param row   row
 * @param ch    character code
 * @param attr  colours: foreground in the low nibble, background in the high
 */
void video_put(uint32_t col, uint32_t row, uint8_t ch, uint8_t attr) {
    if (col >= info.cols || row >= info.rows) {
        return;
    }

    size_t idx = (size_t)row * info.cols + col;

    screen_ram[idx] = ch;
    color_ram[idx]  = attr;
    draw_cell(col, row);
}

/**
 * The character in a cell.
 *
 * @param col  column
 * @param row  row
 * @return     the character code, or 0 outside the text grid
 */
uint8_t video_get_char(uint32_t col, uint32_t row) {
    return (col < info.cols && row < info.rows) ? screen_ram[row * info.cols + col] : 0;
}

/**
 * The colours of a cell.
 *
 * @param col  column
 * @param row  row
 * @return     the attribute, or 0 outside the text grid
 */
uint8_t video_get_attr(uint32_t col, uint32_t row) {
    return (col < info.cols && row < info.rows) ? color_ram[row * info.cols + col] : 0;
}

/**
 * Fills the whole text area with spaces in the given colours.
 *
 * @param attr  colours for every cell
 */
void video_clear(uint8_t attr) {
    size_t n = (size_t)info.cols * info.rows;
    memset(screen_ram, ' ', n);
    memset(color_ram, attr, n);
    redraw_all();
}

/**
 * Moves every row up by one and clears the bottom row.
 *
 * @param fill_attr  colours for the new bottom row
 */
void video_scroll_up(uint8_t fill_attr) {
    size_t row_bytes = info.cols;
    size_t keep      = (size_t)(info.rows - 1) * row_bytes;

    memmove(screen_ram, screen_ram + row_bytes, keep);
    memmove(color_ram, color_ram + row_bytes, keep);
    memset(screen_ram + keep, ' ', row_bytes);
    memset(color_ram + keep, fill_attr, row_bytes);
    redraw_all();
}

/**
 * Moves and shows or hides the cursor, redrawing the cells it leaves and enters.
 *
 * @param col      column
 * @param row      row
 * @param visible  draw the cell in reverse video
 */
void video_set_cursor(uint32_t col, uint32_t row, bool visible) {
    uint32_t old_col = cursor_col, old_row = cursor_row;
    bool     was_visible = cursor_visible;

    cursor_col     = col;
    cursor_row     = row;
    cursor_visible = visible;

    /* Redraw where it was (now without it) and where it is. */
    if (was_visible && old_col < info.cols && old_row < info.rows) {
        draw_cell(old_col, old_row);
    }
    if (col < info.cols && row < info.rows) {
        draw_cell(col, row);
    }
}

/**
 * Draws a straight line into bitmap RAM, both ends included, with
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
