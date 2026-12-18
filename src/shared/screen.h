/*
 * Screen memory: the video chip's registers, text memory and bitmap, at
 * fixed addresses in the public memory map (docs/memory-map.md).
 *
 * These are ordinary RAM that programs read and write directly (or with
 * PEEK and POKE). Like a video chip that reads its memory every frame, the
 * kernel scans them 60 times a second and redraws whatever changed, so a
 * write shows up on screen within one frame without any call.
 *
 * Text memory's colours are 0x00RRGGBB: any colour. As bytes in memory
 * (little-endian) that is blue, green, red, then an unused byte.
 *
 * The bitmap has the size and depth a program asks for (KERNAL_GFX_SET),
 * which the kernel scales up to fill the screen, and one or more pages of
 * that size, one after another: the screen shows the visible page, and the
 * kernel's text goes to the work page (FreeBASIC's SCREENSET). Its pixels
 * are, by depth:
 *   32 bits: 0x00RRGGBB, as in text memory;
 *   16 bits: RGB565 (red in the top 5 bits, green 6, blue the low 5);
 *    8 bits: an index into the palette in the registers, 256 colours as
 *            0x00RRGGBB, which starts as the VGA's (and FreeBASIC's) default.
 */
#ifndef SIXTYFOUR_SHARED_SCREEN_H
#define SIXTYFOUR_SHARED_SCREEN_H

#include <stdint.h>

/* Registers and text memory sit low, so their addresses are short to type;
 * the bitmap sits high, with room for four pages of the largest bitmap
 * (4096x4096 at 32 bits, 64 MiB each). */
#define SCREEN_REGS_BASE   0x00001000ULL /* screen_regs_t, in a 4 KiB page */
#define SCREEN_TEXT_BASE   0x00010000ULL /* screen_cell_t[rows * cols], row by row */
#define SCREEN_TEXT_ROOM   0x000F0000ULL /* 960 KiB, up to 0x00100000 */
#define SCREEN_BITMAP_BASE 0xD0000000ULL /* height rows of pitch bytes, top row first */
#define SCREEN_BITMAP_ROOM 0x10000000ULL /* 256 MiB, up to the framebuffer */

/* The bitmap's size and depth limits (KERNAL_GFX_SET). */
#define SCREEN_BITMAP_MIN 8    /* pixels, both ways: room for one character */
#define SCREEN_BITMAP_MAX 4096 /* pixels, both ways */
#define SCREEN_PAGES_MAX  256  /* pages; all of them must fit in SCREEN_BITMAP_ROOM */

/* Display modes (screen_regs_t.mode). */
#define SCREEN_MODE_TEXT   0 /* the screen shows text memory */
#define SCREEN_MODE_BITMAP 1 /* the screen shows the bitmap */

/* One character cell of text memory: 16 bytes, so cell n starts at n * 16. */
typedef struct {
    uint32_t ch;       /* +0  character code; codes 0-255 are code page 437, others show '?' */
    uint32_t fg;       /* +4  text colour, 0x00RRGGBB */
    uint32_t bg;       /* +8  background colour, 0x00RRGGBB */
    uint32_t reserved; /* +12 keep 0: room for attributes later */
} screen_cell_t;

/* The registers. The read-only ones are put back every frame if written. */
typedef struct {
    uint32_t mode;         /* +0x00 SCREEN_MODE_*; anything else means text */
    uint32_t border;       /* +0x04 border colour, 0x00RRGGBB */
    uint32_t cursor_col;   /* +0x08 the cursor's cell */
    uint32_t cursor_row;   /* +0x0C */
    uint32_t cursor_on;    /* +0x10 nonzero: the cursor cell blinks with its colours swapped */
    uint32_t cols;         /* +0x14 text columns (read-only) */
    uint32_t rows;         /* +0x18 text rows (read-only) */
    uint32_t width;        /* +0x1C bitmap width in pixels (read-only) */
    uint32_t height;       /* +0x20 bitmap height in pixels (read-only; 0: no bitmap) */
    uint32_t depth;        /* +0x24 bits per bitmap pixel: 8, 16 or 32 (read-only) */
    uint32_t pitch;        /* +0x28 bytes per bitmap row (read-only) */
    uint32_t pages;        /* +0x2C bitmap pages (read-only); page n is at
                            SCREEN_BITMAP_BASE + n * page_size */
    uint32_t page_size;    /* +0x30 bytes from one page to the next (read-only) */
    uint32_t work_page;    /* +0x34 the page the kernel's text goes to; a page
                            there is not is put back */
    uint32_t visible_page; /* +0x38 the page the screen shows, from the next
                              frame on; a page there is not is put back */
    uint32_t reserved[49];
    uint32_t palette[256]; /* +0x100 the 8-bit bitmap's colours, 0x00RRGGBB */
} screen_regs_t;

_Static_assert(__builtin_offsetof(screen_regs_t, palette) == 0x100, "palette at +0x100");

#endif
