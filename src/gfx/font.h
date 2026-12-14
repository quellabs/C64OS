#ifndef SIXTYFOUR_GFX_FONT_H
#define SIXTYFOUR_GFX_FONT_H

#include <stdint.h>

/* The character codes the font has a glyph for: all of code page 437. */
#define FONT8X8_CODES 256

/* 8x8 glyphs for character codes 0-255 (code page 437); bit 0 of each row byte is the leftmost
 * pixel. */
extern const uint8_t font8x8[FONT8X8_CODES][8];

#endif
