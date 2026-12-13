/*
 * Video "chip": draws screen memory (shared/screen.h) onto a linear 32-bit
 * framebuffer (found by the boot stage; on UEFI machines via GOP).
 *
 * Screen memory is plain RAM: registers, text memory with a character and
 * two colours per cell, and a bitmap with one colour per pixel. The kernel
 * writes text through the functions below, programs write it directly at its
 * public addresses (drawing into the bitmap with src/gfx), and video_refresh, run on every timer tick, compares it
 * with what is on screen and redraws what changed. Nothing is drawn at the
 * moment of writing.
 *
 * There is one text mode and any number of graphics modes. The text grid
 * follows the screen resolution: glyphs are 8x8 pixels, scaled up by a whole
 * factor so the screen has roughly 45 text rows whatever the resolution. The
 * bitmap has the size and depth a program sets (video_set_bitmap), and is
 * scaled up to fill the text area, by a whole factor where it fits. The mode
 * register selects which of the two the screen shows; the other keeps its
 * contents and can still be written. The border shows in both modes.
 *
 * The text functions (video_put and the rest) work on whatever is shown:
 * text memory, or in bitmap mode the bitmap, where characters are drawn with
 * the 8x8 font in a grid of 8x8-pixel cells, as FreeBASIC prints in its
 * graphics modes. Bitmap colours are in the bitmap's form: a palette index
 * at 8 bits, otherwise 0x00RRGGBB.
 *
 * With a display extension (docs/display.md) the screen moves into the
 * graphics card's memory, and a bitmap the card can show as a mode of its
 * own (a native bitmap) is that memory: shown, the card switches to its
 * size and depth, without a border, and nothing is copied or scanned. Only
 * the visible task's is there: the others' wait in RAM (bitmap_to_front).
 *
 * Every task has screen memory of its own (video_screen_t in its task_t); the
 * functions work on the one video_use named last, the running task's. The
 * refresh draws the one video_show named last, the visible task's: the others
 * go on writing their own, unseen.
 *
 * The mouse pointer (video_show_pointer, for mouse.c) is drawn over it all,
 * and under it the screen bar (video_set_bar, for screens.c), the KERNAL's
 * own, which is in no screen's memory.
 *
 * video.c holds the framebuffer, text memory and the refresh; bitmap.c the
 * bitmap; display.c the graphics card; pointer.c the pointer; bar.c the bar.
 */
#ifndef SIXTYFOUR_VIDEO_H
#define SIXTYFOUR_VIDEO_H

#include <stdbool.h>
#include <stdint.h>
#include "shared/boot_info.h" /* framebuffer_t, pixel_format_t */
#include "shared/kernal.h"    /* kernal_device_info_t, kernal_display_info_t */
#include "shared/kxt.h"
#include "shared/screen.h"

/* The kernel's own colours (0x00RRGGBB); any other colour works as well. */
#define COLOR_BLACK      0x000000
#define COLOR_WHITE      0xFFFFFF
#define COLOR_RED        0x68372B
#define COLOR_BLUE       0x352879
#define COLOR_LIGHT_BLUE 0x6C5EB5

typedef struct {
    uint32_t width, height; /* framebuffer size in pixels */
    uint32_t cols, rows;    /* text memory's grid size in cells */
    uint32_t scale;         /* glyph magnification (cell = 8*scale pixels) */
    uint64_t memory;        /* the framebuffer's size in bytes */
} video_info_t;

typedef struct {
    uint32_t width, height; /* in pixels; 0 if there is no bitmap */
    uint32_t depth;         /* bits per pixel: 8, 16 or 32 */
    uint32_t pitch;         /* bytes per row */
    uint32_t pages;         /* pages of that size, one after another */
    uint32_t page_size;     /* bytes from one page to the next: whole memory pages */
    bool     native;        /* in the graphics card's memory, shown as a mode of its own */
} video_bitmap_t;

/* The memory behind one bitmap: its pixels, every page one after another,
 * a copy of what the screen shows of the visible page (only the refresh
 * uses it), and the characters drawn into each page. A native bitmap's
 * pixels are the graphics card's memory, shown as they are, with no copy,
 * while its screen is on the monitor, and RAM while another is. With the
 * mouse pointer on, or several pages, they stay in RAM, and have the copy
 * too (bitmap_shadow).
 * Sizes are in memory pages (PAGE_SIZE). */
typedef struct {
    uint8_t       *ram;  /* where the pixels are now: home, or the card's memory */
    uint8_t       *home; /* RAM for them */
    uint8_t       *shown;
    screen_cell_t *cells;
    uint64_t       ram_pages, shown_pages, cell_pages;
    bool           native;
} bitmap_mem_t;

/* A task's bitmap. Its fields are for bitmap.c. */
typedef struct {
    bitmap_mem_t   mem;
    video_bitmap_t geometry; /* all zero until the first video_set_bitmap */
    uint32_t       cols, rows;
    bool           pointer; /* its program shows the mouse pointer */

    /* The work and the visible page, as the registers last named them. */
    uint32_t work, visible;

    /* The cursor of a native bitmap is drawn into its pixels: the cell and
     * page it is on, what its pixels were, and what the cursor made them. */
    uint32_t cursor_cell;
    uint32_t cursor_page;
    uint32_t cursor_saved[64], cursor_drawn[64];
} bitmap_t;

/* A task's mouse pointer. */
typedef struct {
    bool     on;
    uint32_t x, y; /* the pixel it points at (video_contents) */
} video_pointer_t;

/* What the monitor shows, as of the last refresh: how large it is and where
 * on it the visible task's contents are. */
typedef struct {
    uint32_t screen_w, screen_h;             /* the monitor's pixels */
    uint32_t area_x, area_y, area_w, area_h; /* the contents, in those */
    uint32_t width, height;                  /* the contents, in their own (video_contents) */
} video_view_t;

/* A task's screen memory: the registers, text memory and the bitmap. */
typedef struct {
    screen_regs_t  *regs; /* one page */
    screen_cell_t  *text;
    bitmap_t        bitmap;
    video_pointer_t pointer;
    uint64_t        space; /* the address space they are mapped in (paging_space) */
} video_screen_t;

void video_boot_screen(video_screen_t *s);
bool video_new_screen(video_screen_t *s);
void video_use(video_screen_t *s);
void video_show(video_screen_t *s);
void video_show_running(void);

bool                video_init(const framebuffer_t *fb);
void                video_map_framebuffer(void);
void                video_map(void);
void                video_refresh(void);
const video_info_t *video_info(void);
uint32_t            video_cols(void);
uint32_t            video_rows(void);

void                video_show_pointer(bool on);
void                video_contents(uint32_t *width, uint32_t *height);
const video_view_t *video_view(void);

void     video_set_border(uint32_t rgb);
bool     video_set_mode(uint32_t mode);
uint32_t video_mode(void);

void          video_put(uint32_t col, uint32_t row, uint32_t ch, uint32_t fg, uint32_t bg);
screen_cell_t video_get(uint32_t col, uint32_t row);
void          video_clear(uint32_t fg, uint32_t bg);
void          video_clear_rows(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg);
void          video_scroll_up(uint32_t top, uint32_t bottom, uint32_t fg, uint32_t bg);
void          video_set_cursor(uint32_t col, uint32_t row, bool visible);

/* The display the screen is on, as SHOW DISPLAYS lists it. */
typedef struct {
    const char *id;        /* its device ID, "PCI 00:02.0"; "GOP": the firmware's screen */
    const char *extension; /* the extension that drives it; "" for none */
    const char *model;     /* its name; may be "" */
    uint64_t    memory;    /* bytes */
    uint32_t    width, height, depth; /* the mode it shows now */
} video_display_t;

bool video_bitmap_valid(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages);
bool video_set_bitmap(uint32_t width, uint32_t height, uint32_t depth, uint32_t pages, bool native);
bool video_copy_text(uint32_t from, uint32_t to);
const video_bitmap_t *video_bitmap(void);

/* What the screen bar shows: a line of text, centred, each character in a
 * style of its own. */
#define VIDEO_BAR_MAX 96

enum {
    VIDEO_BAR_TEXT,
    VIDEO_BAR_DIM,
    VIDEO_BAR_MARK
};

typedef struct {
    uint32_t length; /* characters; 0: no bar */
    char     text[VIDEO_BAR_MAX];
    uint8_t  style[VIDEO_BAR_MAX]; /* VIDEO_BAR_* */
} video_bar_t;

void video_set_bar(const video_bar_t *bar);

bool    video_display_add(device_t *device, display_t *display);
int64_t video_display_count(void);
void    video_display_get(video_display_t *out);
void    video_display_modes(kernal_display_info_t *info);

#endif
