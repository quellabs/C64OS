/*
 * GFX.PRG: shows off the graphics modes. Four screens, one key apart:
 *   320x200 at 8 bits: the 256 colours of the default palette;
 *   640x480 at 16 bits: a colour gradient;
 *   400x300 at 32 bits: a fan of lines;
 *   2000x1200 at 32 bits: larger than the screen, so shrunk to fit.
 * Each prints its size into the bitmap, as FreeBASIC does in graphics
 * modes, and checks a pixel read back. It ends while the bitmap is still
 * shown: the kernel brings back text mode and the old bitmap for READY.
 */
#include <stdbool.h>
#include "sdk/sixtyfour.h"

static const uint32_t colors[] = {
    K_WHITE,  K_RED,       K_CYAN, K_PURPLE,      K_GREEN,      K_YELLOW,
    K_ORANGE, K_LIGHT_RED, K_GREY, K_LIGHT_GREEN, K_LIGHT_BLUE, K_LIGHT_GREY,
};

#define COLOR_COUNT (sizeof colors / sizeof colors[0])

static int failures;

/**
 * Prints a number in decimal.
 *
 * @param value  the number
 */
static void put_number(uint64_t value) {
    char digits[21];
    int  n = 0;

    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (n > 0) {
        k_putchar(digits[--n]);
    }
}

/**
 * Makes a bitmap, shows it and prints its size into it.
 *
 * @param w      width
 * @param h      height
 * @param depth  bits per pixel
 * @return       false if the kernel refused it
 */
static bool open_screen(uint32_t w, uint32_t h, uint32_t depth) {
    if (k_gfx_set(w, h, depth) != 0 || k_gfx_mode(SCREEN_MODE_BITMAP) != 0) {
        k_puts("CANNOT SET THE MODE.\n");
        return false;
    }

    put_number(w);
    k_putchar('X');
    put_number(h);
    k_puts(", ");
    put_number(depth);
    k_puts(" BITS\n");
    return true;
}

/**
 * Checks that a pixel reads back as expected, and says so if not.
 *
 * @param x       column
 * @param y       row
 * @param expect  the colour it should have
 */
static void check_pixel(int x, int y, uint32_t expect) {
    if (k_gfx_pixel(x, y) != (int64_t)expect) {
        k_puts("PIXEL READ BACK FAILED.\n");
        failures++;
    }
}

/**
 * The 8-bit screen: one band per palette colour, 16 rows of 16 bands.
 */
static void palette_screen(void) {
    if (!open_screen(320, 200, 8)) {
        return;
    }

    /* Below the text line: 16 rows of 16 colours, each band 20x11 pixels. */
    for (int i = 0; i < 256; i++) {
        int x = (i % 16) * 20, y = 16 + (i / 16) * 11;
        k_gfx_pen((uint32_t)i);
        for (int j = 0; j < 10; j++) {
            k_gfx_line(x, y + j, x + 18, y + j);
        }
    }
    check_pixel(20 * 4, 16, 4); /* colour 4 at the start of the first row */
    k_getkey();
}

/**
 * The 16-bit screen: red grows to the right, green downwards. Colours are
 * given as 0x00RRGGBB and kept to 5-6-5 bits.
 */
static void gradient_screen(void) {
    if (!open_screen(640, 480, 16)) {
        return;
    }

    for (int y = 16; y < 480; y++) {
        for (int x = 0; x < 640; x++) {
            uint32_t r = (uint32_t)x * 255 / 639, g = (uint32_t)(y - 16) * 255 / 463;
            k_gfx_pen((r << 16) | (g << 8) | 0x40);
            k_gfx_plot(x, y);
        }
    }
    check_pixel(639, 479, 0xFFFF42); /* 0x40 blue reads back as 5 bits: 0x42 */
    k_getkey();
}

/**
 * Draws lines from the bottom corners to points along the top edge, and a
 * frame around the bitmap.
 *
 * @param w  bitmap width
 * @param h  bitmap height
 */
static void draw_fan(int w, int h) {
    /* One line from each bottom corner to every 16th pixel of the top. */
    for (int x = 0, i = 0; x < w; x += 16, i++) {
        k_gfx_pen(colors[i % COLOR_COUNT]);
        k_gfx_line(0, h - 1, x, 0);
        k_gfx_line(w - 1, h - 1, w - 1 - x, 0);
    }

    /* The frame: four lines along the edges. */
    k_gfx_pen(K_WHITE);
    k_gfx_line(0, 0, w - 1, 0);
    k_gfx_line(w - 1, 0, w - 1, h - 1);
    k_gfx_line(w - 1, h - 1, 0, h - 1);
    k_gfx_line(0, h - 1, 0, 0);
}

/**
 * A 32-bit screen with the fan.
 *
 * @param w  width
 * @param h  height
 */
static void fan_screen(uint32_t w, uint32_t h) {
    if (!open_screen(w, h, 32)) {
        return;
    }
    draw_fan((int)w, (int)h);
    check_pixel((int)w - 1, (int)h - 1, K_WHITE);
    k_getkey();
}

/**
 * Shows the four screens.
 *
 * @return  0, or 1 if a pixel did not read back right
 */
int main(void) {
    k_puts("FOUR GRAPHICS SCREENS, A KEY FOR EACH.\n");
    palette_screen();
    gradient_screen();
    fan_screen(400, 300);
    fan_screen(2000, 1200);
    return failures ? 1 : 0;
}
