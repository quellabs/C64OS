/*
 * Screen memory: the video chip's registers, text memory and bitmap, at
 * fixed addresses in the public memory map (docs/memory-map.md).
 *
 * These are ordinary RAM that programs read and write directly (or with
 * PEEK and POKE). Like a video chip that reads its memory every frame, the
 * kernel scans them 60 times a second and redraws whatever changed, so a
 * write shows up on screen within one frame without any call.
 *
 * Colours are 0x00RRGGBB everywhere: any colour, no palette. As bytes in
 * memory (little-endian) that is blue, green, red, then an unused byte.
 */
#ifndef C64OS_SHARED_SCREEN_H
#define C64OS_SHARED_SCREEN_H

#include <stdint.h>

/* Registers and text memory sit low, so their addresses are short to type;
 * the bitmap sits high, with room for a full-resolution bitmap later. */
#define SCREEN_REGS_BASE   0x00001000ULL /* screen_regs_t, in a 4 KiB page */
#define SCREEN_TEXT_BASE   0x00010000ULL /* screen_cell_t[rows * cols], row by row */
#define SCREEN_TEXT_ROOM   0x000F0000ULL /* 960 KiB, up to 0x00100000 */
#define SCREEN_BITMAP_BASE 0xD0000000ULL /* uint32_t[height * width] colours, row by row */
#define SCREEN_BITMAP_ROOM 0x10000000ULL /* 256 MiB, up to the framebuffer */

/* Display modes (screen_regs_t.mode). */
#define SCREEN_MODE_TEXT   0 /* the screen shows text memory */
#define SCREEN_MODE_BITMAP 1 /* the screen shows the bitmap */

/* One character cell of text memory: 16 bytes, so cell n starts at n * 16. */
typedef struct {
    uint32_t ch;       /* +0  character code; codes 0-127 have glyphs, others show '?' */
    uint32_t fg;       /* +4  text colour, 0x00RRGGBB */
    uint32_t bg;       /* +8  background colour, 0x00RRGGBB */
    uint32_t reserved; /* +12 keep 0: room for attributes later */
} screen_cell_t;

/* The registers. The read-only ones are put back every frame if written. */
typedef struct {
    uint32_t mode;       /* +0x00 SCREEN_MODE_*; anything else means text */
    uint32_t border;     /* +0x04 border colour, 0x00RRGGBB */
    uint32_t cursor_col; /* +0x08 the cursor's cell */
    uint32_t cursor_row; /* +0x0C */
    uint32_t cursor_on;  /* +0x10 nonzero: the cursor cell shows with its colours swapped */
    uint32_t cols;       /* +0x14 text columns (read-only) */
    uint32_t rows;       /* +0x18 text rows (read-only) */
    uint32_t width;      /* +0x1C bitmap width in pixels, 8 per column (read-only) */
    uint32_t height;     /* +0x20 bitmap height in pixels, 8 per row (read-only; 0: no bitmap) */
} screen_regs_t;

#endif
