/*
 * TFrame: a window's border, and the window's background inside it. A
 * selected window's frame has its icons (the close box, the zoom box, the
 * corner to size it with); the style gives the lines: in the classic
 * style a double line for the selected window and a single one for any
 * other, in GEOS's a striped title bar for the selected window and thin
 * lines all round a dialog. One being dragged is a passive frame in the
 * icon colour. The title is centred in the top line, the window's number
 * near its right end. With the mouse: the close box closes the window,
 * the zoom box or a double click on the top line zooms it, dragging the
 * top line moves it and dragging the corner sizes it.
 */
#include "tvision/tvision.h"

static const char frame_palette[] = "\x01\x01\x02\x02\x03";
static const char drag_icon[]     = "~\xC4\xD9~";

/**
 * The window a frame belongs to.
 *
 * @param v  the frame
 * @return   its window
 */
static tv_window_t *window_of(const tv_view_t *v) {
    return (tv_window_t *)v->owner;
}

/**
 * Whether a window has its largest size: then its zoom box unzooms.
 *
 * @param w  the window
 * @return   true if it has
 */
static bool zoomed(tv_window_t *w) {
    tv_point_t min, max;
    tv_size_limits(&w->group.view, &min, &max);
    return w->group.view.size.x == max.x && w->group.view.size.y == max.y;
}

/**
 * Fills a buffer with one line of the frame: a left character, the middle
 * ones, a right one.
 *
 * @param b      the buffer
 * @param width  the frame's width
 * @param chars  left, middle and right
 * @param color  their colours
 */
static void frame_line(tv_draw_buffer_t *b, int width, const char *chars, tv_color_t color) {
    tv_move_char(b, 0, chars[1], color, width);
    tv_put_char(b, 0, chars[0]);
    tv_put_char(b, width - 1, chars[2]);
}

/**
 * Puts the title, centred, and the window's number into the top line.
 *
 * @param v      the frame
 * @param b      the top line
 * @param title  the title's colours
 */
static void put_title(const tv_view_t *v, tv_draw_buffer_t *b, tv_color_t title) {
    const tv_window_t *w = window_of(v);
    if (w->title && w->title[0]) {
        int len = (int)tv_cstr_len(w->title);
        len     = len > v->size.x - 10 ? v->size.x - 10 : len;
        int l   = (v->size.x - len) / 2;
        l       = l < 1 ? 1 : l;
        tv_move_char(b, l - 1, ' ', title, len + 2);
        for (int i = 0; i < len; i++) {
            tv_put_char(b, l + i, w->title[i]);
        }
    }
    if (w->number > 0 && w->number < 10) {
        tv_put_char(b, v->size.x - ((w->flags & TV_WF_ZOOM) ? 7 : 3), (char)('0' + w->number));
    }
}

/**
 * Puts the icons of a selected window into the top line: the close box at
 * the left, the zoom box at the right.
 *
 * @param v      the frame
 * @param b      the top line
 * @param frame  the frame's colours
 * @param icons  the icons' colours
 */
static void put_icons(const tv_view_t *v, tv_draw_buffer_t *b, tv_color_t frame, tv_color_t icons) {
    tv_window_t      *w     = window_of(v);
    const tv_style_t *style = tv_style();
    if (w->flags & TV_WF_CLOSE) {
        tv_move_cstr(b, 2, style->close_icon, frame, icons);
    }
    if (w->flags & TV_WF_ZOOM) {
        const char *zoom = zoomed(w) ? style->unzoom_icon : style->zoom_icon;
        tv_move_cstr(b, v->size.x - 5, zoom, frame, icons);
    }
}

/**
 * The style's lines for a frame: a selected dialog's, a selected
 * window's, or a passive one's.
 *
 * @param v       the frame
 * @param active  whether its window is selected (and not being dragged)
 * @return        the 7 characters
 */
static const char *frame_chars(const tv_view_t *v, bool active) {
    const tv_style_t *style = tv_style();
    if (!active) {
        return style->passive_frame;
    }
    if (style->dialog_frame && tv_is_a(&window_of(v)->group.view, &tv_dialog_vtable)) {
        return style->dialog_frame;
    }
    return style->active_frame;
}

/**
 * TFrame::draw: the border, the title and number, and for a selected
 * window its icons.
 *
 * @param v  the frame
 */
static void frame_draw(tv_view_t *v) {
    bool             active = (v->state & TV_SF_ACTIVE) && !(v->state & TV_SF_DRAGGING);
    const char      *chars  = frame_chars(v, active);
    tv_color_t       icons  = tv_get_color(v, 5);
    tv_color_t       frame  = (v->state & TV_SF_DRAGGING) ? icons : tv_get_color(v, active ? 3 : 1);
    tv_color_t       title  = tv_get_color(v, active ? 4 : 2);
    tv_draw_buffer_t b;

    /* The top line. */
    frame_line(&b, v->size.x, chars, frame);
    put_title(v, &b, title);
    if (active) {
        put_icons(v, &b, frame, icons);
    }
    tv_write_line(v, 0, 0, v->size.x, 1, &b);

    /* The sides with spaces between them, and the bottom line with the
     * sizing corner. */
    const char sides[3] = { chars[3], ' ', chars[3] };
    frame_line(&b, v->size.x, sides, frame);
    tv_write_line(v, 0, 1, v->size.x, v->size.y - 2, &b);
    const char bottom[3] = { chars[4], chars[5], chars[6] };
    frame_line(&b, v->size.x, bottom, frame);
    if (active && (window_of(v)->flags & TV_WF_GROW)) {
        tv_move_cstr(&b, v->size.x - 2, drag_icon, frame, icons);
    }
    tv_write_line(v, 0, v->size.y - 1, v->size.x, 1, &b);
}

/**
 * Follows the mouse while its button is down over an icon, as Turbo
 * Vision does: the icon's command goes only if it is let go over it.
 *
 * @param v      the frame
 * @param e      the mouse-down event; receives the last one
 * @param left   the icon's first column
 * @param right  the column after it
 * @return       true if the button went up over the icon
 */
static bool track_icon(tv_view_t *v, tv_event_t *e, int left, int right) {
    /* Until the button goes up; that event says where. */
    bool held = true;
    while (held) {
        held = tv_mouse_event(v, e, TV_EV_MOUSE_MOVE | TV_EV_MOUSE_AUTO);
    }
    tv_point_t m = tv_make_local(v, e->mouse.where);
    return m.y == 0 && m.x >= left && m.x < right;
}

/**
 * Sends the window a command, as an event from the frame.
 *
 * @param v        the frame
 * @param command  TV_CM_CLOSE or TV_CM_ZOOM
 */
static void send_command(tv_view_t *v, uint16_t command) {
    tv_event_t e      = { .what = TV_EV_COMMAND };
    e.message.command = command;
    e.message.info    = v->owner;
    tv_put_event(v, &e);
}

/**
 * Lets the user move or size the window with the mouse, within its
 * owner.
 *
 * @param v     the frame
 * @param e     the mouse-down event
 * @param mode  TV_DM_DRAG_MOVE or TV_DM_DRAG_GROW
 */
static void drag_window(tv_view_t *v, tv_event_t *e, uint8_t mode) {
    tv_view_t *w      = &v->owner->view;
    tv_rect_t  limits = tv_get_extent(&w->owner->view);
    tv_point_t min, max;
    tv_size_limits(w, &min, &max);
    tv_drag_view(w, e, (uint8_t)(w->drag_mode | mode), &limits, min, max);
}

/**
 * TFrame::handleEvent: the icons, moving and sizing, all with the mouse.
 *
 * @param v  the frame
 * @param e  the event
 */
static void frame_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_view_handle_event(v, e);
    if (e->what != TV_EV_MOUSE_DOWN) {
        return;
    }
    const tv_window_t *w      = window_of(v);
    tv_point_t         m      = tv_make_local(v, e->mouse.where);
    bool               active = v->state & TV_SF_ACTIVE;
    int                zx     = v->size.x - 5;

    if (m.y == 0 && active && (w->flags & TV_WF_CLOSE) && m.x >= 2 && m.x < 5) {
        if (track_icon(v, e, 2, 5)) {
            send_command(v, TV_CM_CLOSE);
        }
    } else if (m.y == 0 && active && (w->flags & TV_WF_ZOOM)
               && ((m.x >= zx && m.x < zx + 3) || e->mouse.double_click)) {
        send_command(v, TV_CM_ZOOM);
    } else if (m.y == 0 && (w->flags & TV_WF_MOVE)) {
        drag_window(v, e, TV_DM_DRAG_MOVE);
    } else if (active && m.x >= v->size.x - 2 && m.y >= v->size.y - 1 && (w->flags & TV_WF_GROW)) {
        drag_window(v, e, TV_DM_DRAG_GROW);
    }
    tv_clear_event(v, e);
}

/**
 * TFrame::getPalette: passive frame and title, active frame and title,
 * icons.
 *
 * @param v  the frame
 * @return   its palette
 */
static tv_palette_t frame_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(frame_palette, sizeof frame_palette - 1);
}

const tv_vtable_t tv_frame_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TFrame",
    .draw         = frame_draw,
    .handle_event = frame_handle_event,
    .get_palette  = frame_get_palette,
};

/**
 * Makes a frame (TFrame's constructor), following its window's size.
 *
 * @param bounds  the window's extent
 * @return        the frame, or NULL without memory
 */
tv_view_t *tv_frame_new(const tv_rect_t *bounds) {
    tv_view_t *v = tv_view_new(bounds);
    if (v) {
        v->vt        = &tv_frame_vtable;
        v->grow_mode = TV_GF_GROW_HI_X | TV_GF_GROW_HI_Y;
        v->event_mask |= TV_EV_BROADCAST;
    }
    return v;
}
