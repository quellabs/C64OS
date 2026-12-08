#ifndef SIXTYFOUR_GFX_FONT_H
#define SIXTYFOUR_GFX_FONT_H

#include <stdint.h>

/* 8x8 glyphs for character codes 0-127; bit 0 of each row byte is the leftmost pixel. */
extern const uint8_t font8x8[128][8];

#endif
