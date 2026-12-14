/*
 * TBackground, the desktop's pattern, and TDeskTop, the group the windows
 * live in, between the menu bar and the status line.
 */
#include "tvision/tvision.h"

#define PATTERN 0xB0 /* code page 437's light shade */

static const char background_palette[] = "\x01";

/**
 * TBackground::draw: fills the view with the pattern.
 *
 * @param v  the background
 */
static void background_draw(tv_view_t *v) {
    tv_draw_buffer_t b;
    tv_move_char(&b, 0, (char)((tv_background_t *)v)->pattern, tv_get_color(v, 1), v->size.x);
    tv_write_line(v, 0, 0, v->size.x, v->size.y, &b);
}

/**
 * TBackground::getPalette: the desktop's colour.
 *
 * @param v  the background
 * @return   its palette
 */
static tv_palette_t background_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(background_palette, sizeof background_palette - 1);
}

const tv_vtable_t tv_background_vtable = {
    .base        = &tv_view_vtable,
    .name        = "TBackground",
    .draw        = background_draw,
    .get_palette = background_get_palette,
};

/**
 * Makes a background.
 *
 * @param bounds   its place in the desktop
 * @param pattern  the character it is filled with
 * @return         the background, or NULL without memory
 */
tv_view_t *tv_background_new(const tv_rect_t *bounds, uint8_t pattern) {
    tv_background_t *b = tv_alloc_zero(sizeof *b);
    if (!b) {
        return NULL;
    }
    tv_view_init(&b->view, bounds);
    b->view.vt        = &tv_background_vtable;
    b->view.grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
    b->pattern        = pattern;
    return &b->view;
}

/**
 * TDeskTop::handleEvent: TV_CM_NEXT brings the window behind to the
 * front, TV_CM_PREV sends the front one to the back.
 *
 * @param v  the desktop
 * @param e  the event
 */
static void desk_top_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_desk_top_t *d = (tv_desk_top_t *)v;
    tv_group_handle_event(v, e);
    if (e->what != TV_EV_COMMAND) {
        return;
    }

    tv_view_t *current = d->group.current;
    if (e->message.command == TV_CM_NEXT) {
        if (tv_valid(v, TV_CM_RELEASED_FOCUS)) {
            tv_select_next(&d->group, false);
        }
    } else if (e->message.command == TV_CM_PREV) {
        if (current && tv_valid(v, TV_CM_RELEASED_FOCUS)) {
            tv_put_in_front_of(current, d->background);
        }
    } else {
        return;
    }
    tv_clear_event(v, e);
}

const tv_vtable_t tv_desk_top_vtable = {
    .base         = &tv_group_vtable,
    .name         = "TDeskTop",
    .handle_event = desk_top_handle_event,
};

/**
 * Makes a desktop with its background.
 *
 * @param bounds  its place in the program
 * @return        the desktop, or NULL without memory
 */
tv_desk_top_t *tv_desk_top_new(const tv_rect_t *bounds) {
    tv_desk_top_t *d = tv_alloc_zero(sizeof *d);
    if (!d) {
        return NULL;
    }
    tv_group_init(&d->group, bounds);
    d->group.view.vt        = &tv_desk_top_vtable;
    d->group.view.grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;

    tv_rect_t extent = tv_get_extent(&d->group.view);
    d->background    = tv_background_new(&extent, PATTERN);
    tv_insert(&d->group, d->background);
    return d;
}
