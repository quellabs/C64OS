/*
 * GFX.PRG: shows off bitmap mode. Draws a fan of lines in the 16 colours,
 * waits for a key, and ends while the bitmap is still shown: the kernel
 * brings back text mode for READY.
 */
#include "sdk/c64os.h"

static const uint32_t colors[] = {
    K_RGB_WHITE, K_RGB_RED,         K_RGB_CYAN,       K_RGB_PURPLE,
    K_RGB_GREEN, K_RGB_YELLOW,      K_RGB_ORANGE,     K_RGB_LIGHT_RED,
    K_RGB_GREY,  K_RGB_LIGHT_GREEN, K_RGB_LIGHT_BLUE, K_RGB_LIGHT_GREY,
};

#define COLOR_COUNT (sizeof colors / sizeof colors[0])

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
    k_gfx_pen(K_RGB_WHITE);
    k_gfx_line(0, 0, w - 1, 0);
    k_gfx_line(w - 1, 0, w - 1, h - 1);
    k_gfx_line(w - 1, h - 1, 0, h - 1);
    k_gfx_line(0, h - 1, 0, 0);
}

/**
 * Prints the bitmap's size, draws the fan and shows it until a key is pressed.
 *
 * @return  0, or 1 if there is no bitmap mode
 */
int main(void) {
    kernal_gfx_info_t info;
    k_gfx_info(&info);
    k_puts("BITMAP ");
    put_number(info.width);
    k_putchar('X');
    put_number(info.height);
    k_puts(", PRESS A KEY TO END.\n");

    /* Draw while the text is still shown, then switch to the finished picture. */
    k_gfx_clear(K_RGB_BLUE);
    draw_fan((int)info.width, (int)info.height);
    if (k_gfx_mode(KERNAL_MODE_BITMAP) != 0) {
        k_puts("NO BITMAP MODE.\n");
        return 1;
    }

    /* Check a pixel read back: the frame's top-left corner is white. */
    if (k_gfx_pixel(0, 0) != K_RGB_WHITE) {
        k_puts("PIXEL READ BACK FAILED.\n");
    }
    k_getkey();
    return 0;
}
