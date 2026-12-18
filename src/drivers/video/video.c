#include "drivers/video/video_internal.h"
#include "drivers/timer.h"
#include "gfx/font.h"
#include "lib/lib.h"
#include "arch/x86_64/cpu.h"
#include "arch/x86_64/paging.h"
#include "kernel/memmap.h"
#include "kernel/pages.h"
#include "kernel/panic.h"

#define MAX_COLS     256
#define MAX_ROWS     160
#define MAX_CELLS    (MAX_COLS * MAX_ROWS)
#define MAX_SCALE    8
#define TARGET_LINES 360 /* scale = screen height / TARGET_LINES, so ~45 rows of text */
#define NO_CELL      VIDEO_NO_CELL
#define BLINK_TICKS  20 /* the cursor's half cycle: a third of a second at 60 Hz */

/* The largest text grid must fit its room in the memory map. */
_Static_assert(MAX_CELLS * sizeof(screen_cell_t) <= SCREEN_TEXT_ROOM, "text memory too big");

/* The first task's screen memory, which must exist from boot, before the
 * page allocator: the registers (one page) and text memory, in the kernel
 * image. video_map also maps them at their public addresses. The bitmap
 * (bitmap.c) comes later. */
static union {
    screen_regs_t regs;
    uint8_t       page[PAGE_SIZE];
} regs_page __attribute__((aligned(PAGE_SIZE)));

static screen_cell_t text_ram[MAX_CELLS] __attribute__((aligned(PAGE_SIZE)));

static video_screen_t *screen;     /* the running task's (video_use) */
static video_screen_t *on_monitor; /* the visible task's (video_show) */

/* What the framebuffer shows now, to compare screen memory with. */
static screen_cell_t shown_text[MAX_CELLS];
static uint32_t      shown_mode, shown_border, shown_cursor = NO_CELL;
static bool          shown_valid; /* false: redraw everything next frame */
static volatile bool held;        /* no refresh now (video_hold) */
static video_view_t  view;        /* what the monitor shows (video_view) */

/* The cursor registers as the refresh last saw them, and the tick its
 * blink cycle began at. */
static uint32_t blink_col, blink_row, blink_on;
static uint64_t blink_start;

static video_info_t   info;
static pixel_format_t format;
static uint32_t      *fb;                 /* framebuffer base */
static uint64_t       fb_phys;            /* its physical address */
static uint32_t       pitch;              /* pixels per scan line */
static uint32_t       cell;               /* cell size in pixels */
static uint32_t       origin_x, origin_y; /* top-left of the text area */

/**
 * The size of text memory.
 *
 * @return  its bytes
 */
static uint64_t text_bytes(void) {
    return (uint64_t)info.cols * info.rows * sizeof(screen_cell_t);
}

/**
 * Sets up the screen memory of the first task, which exists from boot. Its
 * bitmap comes with video_map.
 *
 * @param s  the task's screen
 */
void video_boot_screen(video_screen_t *s) {
    s->regs               = &regs_page.regs;
    s->text               = text_ram;
    s->bitmap.cursor_cell = NO_CELL;
}

/**
 * Makes a task's screen memory the one every function here works on: the
 * running task's.
 *
 * @param s  the state; kept in use until the next call
 */
void video_use(video_screen_t *s) {
    screen = s;
    bitmap_use(&s->bitmap);
}

/**
 * Puts a task's screen on the monitor, from the next refresh on.
 *
 * @param s  the task's screen; shown until the next call
 */
void video_show(video_screen_t *s) {
    on_monitor = s;
}

/**
 * Puts the running task's screen on the monitor, for the panic screen.
 */
void video_show_running(void) {
    bar_forget();
    held               = false;
    screen->pointer.on = false;
    video_show(screen);
}

/**
 * Allocates the screen memory of a new task, but for its bitmap, which
 * comes with video_map.
 *
 * @param s  the task's screen, all zero
 * @return   false, allocating nothing, if there is not enough memory
 */
bool video_new_screen(video_screen_t *s) {
    uint64_t text_pages = text_bytes() / PAGE_SIZE + 1;
    uint64_t text_phys  = page_alloc(text_pages);
    uint64_t regs_phys  = text_phys ? page_alloc(1) : 0;
    if (!regs_phys) {
        if (text_phys) {
            page_free(text_phys, text_pages);
        }
        return false;
    }

    s->regs               = phys_to_virt(regs_phys);
    s->text               = phys_to_virt(text_phys);
    s->bitmap.cursor_cell = NO_CELL;
    memset(s->regs, 0, PAGE_SIZE);
    memset(s->text, 0, text_pages * PAGE_SIZE);
    return true;
}

/**
 * Converts a colour to the framebuffer's pixel format.
 *
 * @param rgb  colour as 0x00RRGGBB; the top byte is ignored
 * @return     the same colour as a framebuffer pixel
 */
uint32_t video_rgb_to_px(uint32_t rgb) {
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
void video_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t px) {
    video_rect_t keep = bar_fb_rect();
    pointer_touch(x, y, w, h);

    /* Each line, but not where the screen bar is (bar.c). */
    for (uint32_t j = 0; j < h; j++) {
        uint32_t  spans[2][2];
        int       n   = bar_spans(keep, y + j, x, w, spans);
        uint32_t *row = fb + (size_t)(y + j) * pitch;
        for (int k = 0; k < n; k++) {
            for (uint32_t i = spans[k][0]; i < spans[k][1]; i++) {
                row[i] = px;
            }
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
    uint32_t       fg    = video_rgb_to_px(cursor ? c.bg : c.fg);
    uint32_t       bg    = video_rgb_to_px(cursor ? c.fg : c.bg);
    const uint8_t *glyph = font8x8[c.ch < FONT8X8_CODES ? c.ch : '?'];
    uint32_t       line[8 * MAX_SCALE];
    uint32_t       x   = origin_x + col * cell;
    uint32_t       y   = origin_y + row * cell;
    uint32_t      *dst = fb + (size_t)y * pitch + x;

    /* Not where the screen bar is (bar.c): it covers whole cells. */
    uint32_t spans[2][2];
    if (bar_spans(bar_fb_rect(), y, x, cell, spans) != 1 || spans[0][1] - spans[0][0] != cell) {
        return;
    }
    pointer_touch(x, y, cell, cell);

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
 * Fills the border: everything around the area the screen's contents show in.
 *
 * @param rgb  colour as 0x00RRGGBB
 * @param in   the contents' area: the text area, or where the bitmap shows
 */
static void draw_border(uint32_t rgb, video_rect_t in) {
    uint32_t px = video_rgb_to_px(rgb);

    /* Top and bottom over the full width, left and right beside the contents. */
    video_fill_rect(0, 0, info.width, in.y, px);
    video_fill_rect(0, in.y + in.h, info.width, info.height - in.y - in.h, px);
    video_fill_rect(0, in.y, in.x, in.h, px);
    video_fill_rect(in.x + in.w, in.y, info.width - in.x - in.w, in.h, px);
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
        shown_text[i].reserved = ~screen->text[i].reserved;
    }
}

/**
 * Whether the cursor is lit this frame: it is on in the registers and in
 * the lit half of its blink cycle. The cycle starts afresh, lit, when the
 * cursor moves or comes on (by the KERNAL or a program writing the
 * registers), so it stays solid while typing.
 *
 * @return  true if it is drawn
 */
static bool cursor_lit(void) {
    const screen_regs_t *r   = screen->regs;
    uint64_t             now = timer_ticks();
    if (r->cursor_col != blink_col || r->cursor_row != blink_row || r->cursor_on != blink_on) {
        blink_col   = r->cursor_col;
        blink_row   = r->cursor_row;
        blink_on    = r->cursor_on;
        blink_start = now;
    }
    return r->cursor_on && ((now - blink_start) / BLINK_TICKS) % 2 == 0;
}

/**
 * The cell the cursor is drawn on, from the registers.
 *
 * @param lit  whether the cursor is lit this frame (cursor_lit)
 * @return     the cell's index, or NO_CELL if the cursor is off, dark or
 *             off screen
 */
static uint32_t cursor_cell(bool lit) {
    if (!lit || screen->regs->cursor_col >= info.cols || screen->regs->cursor_row >= info.rows) {
        return NO_CELL;
    }
    return screen->regs->cursor_row * info.cols + screen->regs->cursor_col;
}

/**
 * Redraws the text cells that differ from what the screen shows, and the
 * cells the cursor left and entered.
 *
 * @param full  redraw every cell
 * @param lit   whether the cursor is lit this frame
 */
static void refresh_text(bool full, bool lit) {
    uint32_t n      = info.cols * info.rows;
    uint32_t cursor = cursor_cell(lit);

    if (cursor != shown_cursor) {
        invalidate_cell(shown_cursor);
        invalidate_cell(cursor);
        shown_cursor = cursor;
    }

    /* Take a copy of each cell first: a program may be writing it right now. */
    for (uint32_t i = 0; i < n; i++) {
        screen_cell_t c = screen->text[i];
        if (full || !same_cell(&c, &shown_text[i])) {
            draw_cell(i % info.cols, i / info.cols, c, i == cursor);
            shown_text[i] = c;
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
    screen->regs->cols = info.cols;
    screen->regs->rows = info.rows;
    bitmap_put_regs(screen->regs);

    if (screen->regs->mode != SCREEN_MODE_BITMAP || !bitmap_ready()) {
        screen->regs->mode = SCREEN_MODE_TEXT;
    }
    return screen->regs->mode;
}

/**
 * Notes what the monitor shows of the screen in use, for the mouse.
 *
 * @param native  whether it is a native bitmap
 */
static void note_view(bool native) {
    uint32_t width, height;
    video_contents(&width, &height);
    if (native) {
        view = (video_view_t){ width, height, 0, 0, width, height, width, height };
        return;
    }

    bool         bitmap = video_mode() == SCREEN_MODE_BITMAP;
    video_rect_t area   = bitmap ? bitmap_area() : video_text_area();
    view = (video_view_t){ info.width, info.height, area.x, area.y, area.w, area.h, width, height };
}

/**
 * Finds the darkest and the lightest colour of an 8-bit bitmap's palette.
 *
 * @param dark   receives the darkest one's index
 * @param light  receives the lightest one's
 */
static void palette_ends(uint32_t *dark, uint32_t *light) {
    uint32_t least = UINT32_MAX, most = 0;
    *dark = *light = 0;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c   = screen->regs->palette[i];
        uint32_t sum = (c >> 16 & 0xFF) + (c >> 8 & 0xFF) + (c & 0xFF);
        if (sum < least) {
            least = sum;
            *dark = i;
        }
        if (sum > most) {
            most   = sum;
            *light = i;
        }
    }
}

/**
 * Draws the screen's mouse pointer over it, or takes it off.
 *
 * @param native  whether the screen is a native bitmap; without a copy in
 *                RAM (bitmap_shadow) it has no pointer
 */
static void refresh_pointer(bool native) {
    const video_pointer_t *p = &screen->pointer;
    if (!p->on || !view.width || !view.height || (native && !bitmap_shadowed())) {
        pointer_lift();
        return;
    }

    const video_bitmap_t *b = video_bitmap();
    gfx_surface_t s    = { (uint8_t *)fb, info.width, info.height, 32, pitch * sizeof(uint32_t) };
    uint32_t      dark = 0, light = 0xFFFFFF;
    if (native) {
        s = (gfx_surface_t){ display_vram(), b->width, b->height, b->depth, b->pitch };
        if (b->depth == 8) {
            palette_ends(&dark, &light);
        } else {
            light = gfx_encode(b->depth, 0xFFFFFF);
        }
    }
    pointer_draw(&s, view.area_x + (uint32_t)((uint64_t)p->x * view.area_w / view.width),
                 view.area_y + (uint32_t)((uint64_t)p->y * view.area_h / view.height),
                 view.screen_h / TARGET_LINES, dark, light);
}

/**
 * Brings the framebuffer up to date with the screen in use: redraws the
 * border if its colour changed, and whatever changed in the memory the mode
 * shows (all of it after a mode switch). The pointer comes after.
 *
 * @param native_out  receives whether the screen shows a native bitmap
 * @return            true if it drew everything afresh
 */
static bool refresh_screen(bool *native_out) {
    /* A native bitmap is a mode of the card's own; anything else shows in
     * the text screen's mode. */
    uint32_t mode   = check_regs();
    bool     native = mode == SCREEN_MODE_BITMAP && bitmap_native();
    if (native) {
        bitmap_show_native();
    } else {
        bitmap_cursor_off();
        display_show_text();
    }

    /* The border, where there is one. */
    bool full = !shown_valid || mode != shown_mode;
    if (full) {
        pointer_forget();
    }
    if (!native && (full || screen->regs->border != shown_border)) {
        shown_border = screen->regs->border;
        draw_border(shown_border, mode == SCREEN_MODE_BITMAP ? bitmap_area() : video_text_area());
    }

    /* The cursor blinks in either mode. */
    bool lit = cursor_lit();
    if (mode == SCREEN_MODE_BITMAP) {
        bitmap_refresh(full, screen->regs->cursor_col, screen->regs->cursor_row, lit);
    } else {
        refresh_text(full, lit);
    }
    shown_mode  = mode;
    shown_valid = true;
    note_view(native);
    *native_out = native;
    return full;
}

/**
 * Brings the framebuffer up to date with the visible task's screen memory.
 * Runs on every timer tick; call it directly where interrupts are off, as
 * on the panic screen.
 */
void video_refresh(void) {
    static bool busy;
    if (busy || held || !fb) {
        return; /* already running (an interrupt during a direct call), or no screen */
    }
    busy = true;

    /* Everything here works on the screen in use. The code a tick
     * interrupts does not go on until the running task's is back. */
    video_screen_t *running = screen;
    video_screen_t *showing = on_monitor;
    video_use(showing);
    bar_begin();

    /* Another screen than the last time: all of it is new. Looked at here,
     * as a key may choose it at any moment, also during a refresh. */
    static const video_screen_t *drawn;
    if (showing != drawn) {
        drawn       = showing;
        shown_valid = false;
        bitmap_to_front(showing);
    }

    /* The screen, the bar over it, and the pointer over both. */
    bool          native;
    bool          full    = refresh_screen(&native);
    gfx_surface_t monitor = { (uint8_t *)fb, info.width, info.height, 32,
                              pitch * sizeof(uint32_t) };
    bar_end(native, full, &monitor);
    refresh_pointer(native);
    video_use(running);
    busy = false;
}

/**
 * Lays out a text grid on a screen of some size: the glyph scale for the
 * height, and the text area, with at least one cell of border on each side.
 * The text screen has this grid; the screen bar keeps to it on any screen.
 *
 * @param width   the screen's width in pixels
 * @param height  its height in pixels
 * @param scale   receives the glyph scale; a cell is 8 * scale pixels
 * @return        the text area in pixels; all zero if not even a cell fits
 */
video_rect_t video_grid(uint32_t width, uint32_t height, uint32_t *scale) {
    /* The glyph scale gives about TARGET_LINES pixel lines of text. */
    uint32_t s = height / TARGET_LINES;
    s          = s < 1 ? 1 : s > MAX_SCALE ? MAX_SCALE : s;
    *scale     = s;
    uint32_t c = 8 * s;
    if (width < 3 * c || height < 3 * c) {
        return (video_rect_t){ 0, 0, 0, 0 }; /* no room for a border plus one cell */
    }

    /* Leave at least one cell of border on every side; centre the text area. */
    uint32_t cols = width / c - 2;
    uint32_t rows = height / c - 2;
    cols          = cols > MAX_COLS ? MAX_COLS : cols;
    rows          = rows > MAX_ROWS ? MAX_ROWS : rows;
    return (video_rect_t){ (width - cols * c) / 2, (height - rows * c) / 2, cols * c, rows * c };
}

/**
 * Sets up the display on a framebuffer: picks the glyph scale for the
 * resolution and sizes the text grid (video_grid). Draws nothing yet; the
 * bitmap comes with video_map.
 *
 * @param framebuffer  the framebuffer the loader found
 * @return             false if the screen is too small for a single cell
 */
bool video_init(const framebuffer_t *framebuffer) {
    info.width  = framebuffer->width;
    info.height = framebuffer->height;
    info.memory = framebuffer->size;
    format      = framebuffer->format;
    pitch       = framebuffer->pitch;

    /* The text grid, in cells. */
    video_rect_t area = video_grid(info.width, info.height, &info.scale);
    if (area.w == 0) {
        return false;
    }
    cell      = 8 * info.scale;
    info.cols = area.w / cell;
    info.rows = area.h / cell;
    origin_x  = area.x;
    origin_y  = area.y;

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
 * @param base   the public address, page-aligned
 * @param virt   the kernel's address of the memory, page-aligned
 * @param size   bytes; rounded up to whole pages
 * @param flags  more page flags: PAGE_WC for the card's memory, or 0
 */
void video_map_public(uint64_t base, const void *virt, uint64_t size, uint64_t flags) {
    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        uint64_t phys;
        if (!paging_translate((uint64_t)(uintptr_t)virt + off, &phys)
            || !paging_map(base + off, phys, PAGE_WRITABLE | PAGE_USER | flags)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE SCREEN MEMORY");
        }
    }
}

/**
 * Switches drawing to the framebuffer's write-combining mapping, which
 * memmap_init made.
 */
void video_map_framebuffer(void) {
    fb = (uint32_t *)(uintptr_t)(MEMMAP_FB_BASE + (fb_phys & (PAGE_SIZE - 1)));
}

/**
 * Maps the running task's screen memory at its public addresses and makes
 * its first bitmap: 32-bit, 8x8 pixels per text cell, so it shows at the
 * glyph scale. Needs the task's address space in use. Without memory for
 * the bitmap the screen just has no bitmap mode (the
 * height register reads 0).
 */
void video_map(void) {
    screen->space = paging_space();
    bitmap_init_palette();
    check_regs();
    video_map_public(SCREEN_REGS_BASE, screen->regs, PAGE_SIZE, 0);
    video_map_public(SCREEN_TEXT_BASE, screen->text, text_bytes(), 0);
    video_set_bitmap(info.cols * 8, info.rows * 8, 32, 1, false);
}

/**
 * Moves the text screen into a graphics card's memory (VRAM), which then
 * replaces the framebuffer at MEMMAP_FB_BASE, all of it, write-combining.
 * The text screen goes as high as the card can show it from, so the room
 * below it is free for a native bitmap. Panics if a page table cannot be
 * allocated.
 *
 * @param card  the card
 * @param text  receives the mode that shows the text screen
 * @return      false, changing nothing, if the card does not hold the
 *              framebuffer or the screen is not 32 bits per pixel
 */
bool video_move_text(const display_t *card, display_mode_t *text) {
    uint64_t size  = card->vram_size < MEMMAP_FB_MAX ? card->vram_size : MEMMAP_FB_MAX;
    uint64_t row   = (uint64_t)pitch * 4;
    uint64_t bytes = row * info.height;
    if (fb_phys < card->vram_phys || fb_phys + bytes > card->vram_phys + size) {
        return false;
    }

    /* The highest whole row the card can start a mode at. */
    uint64_t start = (size - bytes) / row;
    start          = start > card->max_start_rows ? card->max_start_rows : start;
    start *= row;

    /* Remap with interrupts off, so the refresh never draws in between. */
    uint64_t flags = cpu_irq_save();
    for (uint64_t off = 0; off < size; off += PAGE_SIZE) {
        uint64_t old;
        paging_unmap_kernel(MEMMAP_FB_BASE + off, &old);
        if (!paging_map_kernel(MEMMAP_FB_BASE + off, card->vram_phys + off,
                               PAGE_WRITABLE | PAGE_WC)) {
            panic("?OUT OF MEMORY ERROR: CANNOT MAP THE GRAPHICS CARD");
        }
    }
    fb_phys     = card->vram_phys + start;
    fb          = (uint32_t *)(uintptr_t)(MEMMAP_FB_BASE + start);
    shown_valid = false;
    cpu_irq_restore(flags);

    *text = (display_mode_t){ info.width, info.height, 32, (uint32_t)row, start };
    return true;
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
 * The registers, for bitmap.c.
 *
 * @return  the kernel's pointer to them
 */
screen_regs_t *video_regs(void) {
    return screen->regs;
}

/**
 * Where text memory shows on the framebuffer, inside the border.
 *
 * @return  the text area
 */
video_rect_t video_text_area(void) {
    return (video_rect_t){ origin_x, origin_y, info.cols * cell, info.rows * cell };
}

/**
 * Makes the next refresh redraw everything, border included, as after the
 * bitmap changed size.
 */
void video_invalidate(void) {
    shown_valid = false;
}

/**
 * Shows the running task's mouse pointer, or not.
 *
 * @param on  true to show it
 */
void video_show_pointer(bool on) {
    screen->pointer.on = on;
    bitmap_shadow(screen, on);
}

/**
 * The size of what the running task's screen shows: the bitmap's pixels,
 * or text memory's with 8 to a cell.
 *
 * @param width   receives the pixels across
 * @param height  receives the pixels down
 */
void video_contents(uint32_t *width, uint32_t *height) {
    bool bitmap = video_mode() == SCREEN_MODE_BITMAP;
    *width      = bitmap ? video_bitmap()->width : info.cols * 8;
    *height     = bitmap ? video_bitmap()->height : info.rows * 8;
}

/**
 * What the monitor shows.
 *
 * @return  it, as of the last refresh
 */
const video_view_t *video_view(void) {
    return &view;
}

/**
 * Holds back the refresh, and with it a switch to another screen, while a
 * bitmap and its mapping are changed.
 *
 * @param hold  true to hold it back, false to let it go on
 */
void video_hold(bool hold) {
    held = hold;
}

/**
 * Character columns of what the screen shows: text memory, or the bitmap
 * in 8-pixel cells.
 *
 * @return  the number of columns
 */
uint32_t video_cols(void) {
    return video_mode() == SCREEN_MODE_BITMAP ? bitmap_cols() : info.cols;
}

/**
 * Character rows of what the screen shows: text memory, or the bitmap in
 * 8-pixel cells.
 *
 * @return  the number of rows
 */
uint32_t video_rows(void) {
    return video_mode() == SCREEN_MODE_BITMAP ? bitmap_rows() : info.rows;
}

/**
 * Sets the border colour.
 *
 * @param rgb  colour as 0x00RRGGBB
 */
void video_set_border(uint32_t rgb) {
    screen->regs->border = rgb & 0xFFFFFF;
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
    if (mode == SCREEN_MODE_BITMAP && !bitmap_ready()) {
        return false;
    }
    screen->regs->mode = mode == SCREEN_MODE_BITMAP ? SCREEN_MODE_BITMAP : SCREEN_MODE_TEXT;
    return true;
}

/**
 * The display mode, as the mode register says.
 *
 * @return  SCREEN_MODE_TEXT or SCREEN_MODE_BITMAP
 */
uint32_t video_mode(void) {
    return screen->regs->mode == SCREEN_MODE_BITMAP && bitmap_ready() ? SCREEN_MODE_BITMAP
                                                                      : SCREEN_MODE_TEXT;
}

/**
 * Stores a character and its colours in a cell of what the screen shows:
 * text memory, or the bitmap (drawn with the font). Does nothing outside
 * the grid.
 *
 * @param col  column
 * @param row  row
 * @param ch   character code
 * @param fg   text colour: 0x00RRGGBB, or the bitmap's colour form
 * @param bg   background colour, the same way
 */
void video_put(uint32_t col, uint32_t row, uint32_t ch, uint32_t fg, uint32_t bg) {
    if (video_mode() == SCREEN_MODE_BITMAP) {
        bitmap_put_char(col, row, (screen_cell_t){ ch, fg, bg, 0 });
    } else if (col < info.cols && row < info.rows) {
        screen->text[row * info.cols + col] =
            (screen_cell_t){ ch, fg & 0xFFFFFF, bg & 0xFFFFFF, 0 };
    }
}

/**
 * The character and colours of a cell of what the screen shows.
 *
 * @param col  column
 * @param row  row
 * @return     the cell, or an all-zero cell outside the grid
 */
screen_cell_t video_get(uint32_t col, uint32_t row) {
    if (video_mode() == SCREEN_MODE_BITMAP) {
        return bitmap_get_char(col, row);
    }
    if (col >= info.cols || row >= info.rows) {
        return (screen_cell_t){ 0, 0, 0, 0 };
    }
    return screen->text[row * info.cols + col];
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
        screen->text[first + i] = blank;
    }
}

/**
 * Clears what the screen shows: text memory to spaces, or the bitmap to the
 * background colour.
 *
 * @param fg  text colour: 0x00RRGGBB, or the bitmap's colour form
 * @param bg  background colour, the same way
 */
void video_clear(uint32_t fg, uint32_t bg) {
    if (video_mode() == SCREEN_MODE_BITMAP) {
        bitmap_clear_text(fg, bg);
    } else {
        fill_cells(0, info.cols * info.rows, fg, bg);
    }
}

/**
 * Clears some rows of what the screen shows: text memory's to spaces, or
 * the bitmap's to the background colour.
 *
 * @param top     the first row
 * @param bottom  the last; past the last row means up to it
 * @param fg      text colour: 0x00RRGGBB, or the bitmap's colour form
 * @param bg      background colour, the same way
 */
void video_clear_rows(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg) {
    if (video_mode() == SCREEN_MODE_BITMAP) {
        bitmap_clear_rows(top, bottom, fg, bg);
        return;
    }

    bottom = bottom < info.rows ? bottom : info.rows - 1;
    if (top <= bottom) {
        fill_cells(top * info.cols, (bottom - top + 1) * info.cols, fg, bg);
    }
}

/**
 * Moves some rows of what the screen shows up by one and clears the
 * bottom one of them: the whole screen, or the rows VIEW PRINT keeps text
 * to.
 *
 * @param top     the first row that moves; it is lost
 * @param bottom  the last; past the last row means up to it
 * @param fg      text colour for the new bottom row
 * @param bg      background colour for the new bottom row
 */
void video_scroll_up(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg) {
    if (video_mode() == SCREEN_MODE_BITMAP) {
        bitmap_scroll_up(top, bottom, fg, bg);
        return;
    }

    bottom = bottom < info.rows ? bottom : info.rows - 1;
    if (top > bottom) {
        return;
    }
    memmove(screen->text + top * info.cols, screen->text + (top + 1) * info.cols,
            (size_t)(bottom - top) * info.cols * sizeof(screen_cell_t));
    fill_cells(bottom * info.cols, info.cols, fg, bg);
}

/**
 * Moves and shows or hides the cursor.
 *
 * @param col      column
 * @param row      row
 * @param visible  show the cell with its colours swapped
 */
void video_set_cursor(uint32_t col, uint32_t row, bool visible) {
    screen->regs->cursor_col = col;
    screen->regs->cursor_row = row;
    screen->regs->cursor_on  = visible;
}
