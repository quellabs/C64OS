/*
 * The graphics card, when a display extension has added one (docs/display.md).
 * Without one the screen stays the framebuffer the firmware set up, in its
 * one mode, and nothing here does anything.
 *
 * With one, the card's memory (VRAM) is split in two: a bitmap the card can
 * show as a mode of its own (a native bitmap) lives at its start, and the
 * text screen, in the mode the firmware booted with, sits as high up as
 * the card can reach. Each keeps its picture while the other is shown; a
 * switch is a mode set. The refresh asks for the mode it wants on every
 * tick, and the card is told only when that changes.
 */
#include "drivers/video/video_internal.h"
#include "drivers/kxt.h"
#include "kernel/memmap.h"
#include "lib/lib.h"

static display_t     *card;      /* NULL: only the firmware's framebuffer */
static display_mode_t text_mode; /* the text screen's mode, at its part of VRAM */
static display_mode_t shown;     /* what the card was last told to show */
static uint32_t       shown_palette[256];
static bool           palette_sent; /* false: shown_palette is not in the card yet */

/**
 * Sends the card's extension a request and waits for it.
 *
 * @param command  CMD_DISPLAY_*
 * @param offset   as the command says
 * @param length   as the command says
 * @param data     as the command says
 * @return         the request's error, IO_OK if it worked
 */
static int32_t send(uint32_t command, uint64_t offset, uint64_t length, void *data) {
    io_request_t request = {
        .device  = card->device,
        .unit    = card->unit,
        .command = command,
        .offset  = offset,
        .length  = length,
        .data    = data,
    };
    return kxt_do_io(&request);
}

/**
 * Takes a graphics card a display extension found (api->display_add): moves
 * the text screen to its part of the card's memory. Only the first card is
 * taken, and only if it holds the firmware's framebuffer.
 *
 * @param device   the card
 * @param display  what the extension knows of it; kept for good
 * @return         false if the screen stays where it is
 */
bool video_display_add(device_t *device, display_t *display) {
    if (card || !display->width_step || !video_move_text(display, &text_mode)) {
        return false;
    }

    /* The next refresh sets the text mode, with the text screen's start. */
    display->device = device;
    shown           = (display_mode_t){ 0 };
    palette_sent    = false;
    card            = display;
    return true;
}

/**
 * Whether a bitmap can be a mode of the card's own: a width the card
 * shows exactly, within its largest mode, and room below the text screen.
 *
 * @param width   pixels across
 * @param height  pixels down
 * @param depth   bits per pixel
 * @return        true if a bitmap of this size can live in VRAM
 */
bool display_can_show(uint32_t width, uint32_t height, uint32_t depth) {
    if (!card) {
        return false;
    }

    uint64_t bytes = (uint64_t)width * (depth / 8) * height;
    return width % card->width_step == 0 && width <= card->max_width && height <= card->max_height
           && bytes <= text_mode.start;
}

/**
 * Where a native bitmap's pixels are: the start of VRAM, through the
 * kernel's write-combining mapping of it.
 *
 * @return  the kernel's pointer to them
 */
uint8_t *display_vram(void) {
    return (uint8_t *)(uintptr_t)MEMMAP_FB_BASE;
}

/**
 * Has the card show a mode, unless it shows it already. A mode the extension
 * refuses is not asked for again until another one has been.
 *
 * @param want  the mode
 */
static void show(const display_mode_t *want) {
    if (!card || memcmp(want, &shown, sizeof shown) == 0) {
        return;
    }
    shown = *want;
    send(CMD_DISPLAY_SET_MODE, 0, 0, &shown);
}

/**
 * Has the card show the text screen, which an offscreen bitmap is drawn
 * into as well.
 */
void display_show_text(void) {
    show(&text_mode);
}

/**
 * Has the card show a native bitmap, from the start of VRAM.
 *
 * @param bitmap  its size, depth and pitch
 */
void display_show_bitmap(const video_bitmap_t *bitmap) {
    display_mode_t mode = { bitmap->width, bitmap->height, bitmap->depth, bitmap->pitch, 0 };
    show(&mode);
}

/**
 * Brings the card's palette up to date with the registers' palette: sends
 * the entries from the first that changed to the last.
 *
 * @param palette  the 256 colours, 0x00RRGGBB
 */
void display_set_palette(const uint32_t *palette) {
    if (!card) {
        return;
    }

    /* Find the changed entries; all of them the first time. */
    uint32_t first = 0, last = 255;
    if (palette_sent) {
        while (first < 256 && palette[first] == shown_palette[first]) {
            first++;
        }
        if (first == 256) {
            return;
        }
        while (palette[last] == shown_palette[last]) {
            last--;
        }
    }

    memcpy(shown_palette, palette, sizeof shown_palette);
    palette_sent = true;
    send(CMD_DISPLAY_PALETTE, first, last - first + 1, &shown_palette[first]);
}
