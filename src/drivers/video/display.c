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
 * The depths the card shows: what its extension says from version 3 of
 * the interface on, all three the KERNAL draws in before that.
 *
 * @return  DISPLAY_DEPTH_* bits
 */
static uint32_t card_depths(void) {
    const kxt_tag_t *tag = card->device->extension;
    if (tag && tag->api >= 3) {
        return card->depths;
    }
    return DISPLAY_DEPTH_8 | DISPLAY_DEPTH_16 | DISPLAY_DEPTH_32;
}

/**
 * A depth as its DISPLAY_DEPTH_* bit (the same bits as KERNAL_DEPTH_*).
 *
 * @param depth  bits per pixel
 * @return       its bit; 0 for a depth no card shows
 */
static uint32_t depth_bit(uint32_t depth) {
    return depth == 8    ? DISPLAY_DEPTH_8
           : depth == 16 ? DISPLAY_DEPTH_16
           : depth == 32 ? DISPLAY_DEPTH_32
                         : 0;
}

/**
 * Whether a bitmap can be a mode of the card's own: a depth and a width the
 * card shows exactly, within its largest mode, and room below the text screen.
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
    uint32_t step  = card->width_step ? card->width_step : 1; /* 0: no step to keep to */
    return (card_depths() & depth_bit(depth)) && width % step == 0 && width <= card->max_width
           && height <= card->max_height && bytes <= text_mode.start;
}

/**
 * How many displays there are: the card, or else the firmware's screen.
 * A second card is not taken (video_display_add), so it is not one.
 *
 * @return  1
 */
int64_t video_display_count(void) {
    return 1;
}

/**
 * Describes the display the screen is on, for SHOW DISPLAYS.
 *
 * @param out  receives the description
 */
void video_display_get(video_display_t *out) {
    const video_info_t *v = video_info();
    if (!card) {
        *out =
            (video_display_t){ "GOP", "", "UEFI FRAMEBUFFER", v->memory, v->width, v->height, 32 };
        return;
    }

    /* Until the first refresh has set a mode, the card shows the text screen's. */
    const kxt_tag_t      *tag  = card->device->extension;
    const display_mode_t *mode = shown.width ? &shown : &text_mode;
    *out                       = (video_display_t){
        .id        = card->device->id,
        .extension = tag ? tag->name : "",
        .model     = tag && tag->api >= 3 && card->model ? card->model : "",
        .memory    = card->vram_size,
        .width     = mode->width,
        .height    = mode->height,
        .depth     = mode->depth,
    };
}

/**
 * The largest real mode in a depth: the widest bitmap SIXTYFOUR takes
 * (SCREEN_BITMAP_MAX) that the card shows, as tall as fits below the text
 * screen in its memory.
 *
 * @param depth  bits per pixel
 * @return       the mode; all 0 if the card has none in this depth
 */
static kernal_display_mode_t largest_mode(uint32_t depth) {
    uint32_t w = card->max_width < SCREEN_BITMAP_MAX ? card->max_width : SCREEN_BITMAP_MAX;
    uint32_t h = card->max_height < SCREEN_BITMAP_MAX ? card->max_height : SCREEN_BITMAP_MAX;
    w -= card->width_step ? w % card->width_step : 0;

    /* Fewer rows where the whole height does not fit. */
    uint64_t rows = w ? text_mode.start / ((uint64_t)w * (depth / 8)) : 0;
    h             = rows < h ? (uint32_t)rows : h;
    if (!w || !h || !display_can_show(w, h, depth)) {
        return (kernal_display_mode_t){ 0 };
    }
    return (kernal_display_mode_t){ w, h, depth_bit(depth), 0 };
}

/**
 * The modes of the display the screen is on: the sizes its extension
 * names, each with the depths a bitmap of that size is a real mode in.
 * The firmware's screen has none: every bitmap there is drawn into it.
 *
 * @param info  receives the modes, cleared first
 */
void video_display_modes(kernal_display_info_t *info) {
    memset(info, 0, sizeof *info);
    if (!card) {
        info->depths = KERNAL_DEPTH_32; /* no real modes: the largest stay 0 */
        return;
    }

    info->width_step = card->width_step;
    info->depths     = card_depths();
    for (uint32_t i = 0; i < 3; i++) {
        info->largest[i] = largest_mode(8u << i);
    }
    if (!card->device->extension || card->device->extension->api < 3 || !card->sizes) {
        return; /* an extension that names no modes */
    }
    for (uint32_t i = 0; i < card->size_count && info->mode_count < KERNAL_DISPLAY_MODES_MAX; i++) {
        uint32_t w = card->sizes[i].width, h = card->sizes[i].height, depths = 0;
        for (uint32_t depth = 8; depth <= 32; depth *= 2) {
            depths |= display_can_show(w, h, depth) ? depth_bit(depth) : 0;
        }
        if (depths) {
            info->modes[info->mode_count++] = (kernal_display_mode_t){ w, h, depths, 0 };
        }
    }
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
 * Has the card show a native bitmap's page. Another page of the same
 * bitmap differs only in its start: the extension moves where the card
 * reads, a real page flip.
 *
 * @param bitmap  its size, depth and pitch
 * @param start   the page's offset in VRAM
 */
void display_show_bitmap(const video_bitmap_t *bitmap, uint64_t start) {
    display_mode_t mode = { bitmap->width, bitmap->height, bitmap->depth, bitmap->pitch, start };
    show(&mode);
}

/**
 * Whether a native bitmap's pages fit on the card: all of them below the
 * text screen in VRAM, and the last starting where the card can start a
 * mode (display_t.max_start_rows).
 *
 * @param pitch      bytes per row
 * @param pages      how many pages
 * @param page_size  bytes from one page to the next
 * @return           true if they fit
 */
bool display_fits_pages(uint32_t pitch, uint32_t pages, uint32_t page_size) {
    uint64_t last = (uint64_t)(pages - 1) * page_size;
    if (!card || !pages || !pitch) {
        return false;
    }
    return last + page_size <= text_mode.start && last / pitch <= card->max_start_rows;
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
