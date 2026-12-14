/*
 * Events as views see them: getting the next one (from the program),
 * waiting for mouse or key events, sending a message to a view, and
 * dragging a view with the mouse or the keyboard.
 */
#include "tvision/tvision.h"

/**
 * The next event, from the program (TView::getEvent).
 *
 * @param v  the view that asks
 * @param e  receives the event; TV_EV_NOTHING if there is none yet
 */
void tv_get_event(tv_view_t *v, tv_event_t *e) {
    (void)v;
    tv_program_get_event(e);
}

/**
 * Puts an event back, to be the next one (TView::putEvent).
 *
 * @param v  the view
 * @param e  the event
 */
void tv_put_event(tv_view_t *v, const tv_event_t *e) {
    (void)v;
    tv_program_put_event(e);
}

/**
 * Waits for a mouse event of some kinds, or the button going up
 * (TView::mouseEvent).
 *
 * @param v     the view
 * @param e     receives the event
 * @param mask  the kinds, TV_EV_MOUSE_*
 * @return      false if the button went up
 */
bool tv_mouse_event(tv_view_t *v, tv_event_t *e, uint16_t mask) {
    do {
        tv_get_event(v, e);
    } while (!(e->what & (mask | TV_EV_MOUSE_UP)));
    return e->what != TV_EV_MOUSE_UP;
}

/**
 * Waits for a key (TView::keyEvent).
 *
 * @param v  the view
 * @param e  receives the key event
 */
void tv_key_event(tv_view_t *v, tv_event_t *e) {
    do {
        tv_get_event(v, e);
    } while (e->what != TV_EV_KEYDOWN);
}

/**
 * Sends a view a command or broadcast and says whether it dealt with it
 * (message).
 *
 * @param receiver  the view; NULL sends nothing
 * @param what      TV_EV_COMMAND or TV_EV_BROADCAST
 * @param command   the command
 * @param info      what goes with it
 * @return          the view that dealt with it, or NULL if none did
 */
void *tv_message(tv_view_t *receiver, uint16_t what, uint16_t command, void *info) {
    if (!receiver) {
        return NULL;
    }
    tv_event_t e      = { .what = what };
    e.message.command = command;
    e.message.info    = info;
    tv_handle_event(receiver, &e);
    return e.what == TV_EV_NOTHING ? e.message.info : NULL;
}

/* What a drag keeps: the view's limits and the area it must stay in. */
typedef struct {
    tv_view_t *v;
    uint8_t    mode;
    tv_rect_t  limits;
    tv_point_t min, max;
} drag_t;

/**
 * Keeps a number between two others.
 *
 * @param value  the number
 * @param lo     the smallest it may be
 * @param hi     the largest
 * @return       the number, kept in range
 */
static int clamp(int value, int lo, int hi) {
    if (value < lo) {
        return lo;
    }
    return value > hi ? hi : value;
}

/**
 * Moves and sizes the dragged view, kept within the limits: at least one
 * column of it in the area unless the mode limits that side too.
 *
 * @param d     the drag
 * @param where  the new top-left corner, in the owner
 * @param size   the new size
 */
static void move_grow(drag_t *d, tv_point_t where, tv_point_t size) {
    size.x  = clamp(size.x, d->min.x, d->max.x);
    size.y  = clamp(size.y, d->min.y, d->max.y);
    where.x = clamp(where.x, d->limits.a.x - size.x + 1, d->limits.b.x - 1);
    where.y = clamp(where.y, d->limits.a.y - size.y + 1, d->limits.b.y - 1);
    if (d->mode & TV_DM_LIMIT_LO_X) {
        where.x = where.x < d->limits.a.x ? d->limits.a.x : where.x;
    }
    if (d->mode & TV_DM_LIMIT_LO_Y) {
        where.y = where.y < d->limits.a.y ? d->limits.a.y : where.y;
    }
    if (d->mode & TV_DM_LIMIT_HI_X) {
        where.x = where.x + size.x > d->limits.b.x ? d->limits.b.x - size.x : where.x;
    }
    if (d->mode & TV_DM_LIMIT_HI_Y) {
        where.y = where.y + size.y > d->limits.b.y ? d->limits.b.y - size.y : where.y;
    }
    tv_locate(d->v, tv_rect(where.x, where.y, where.x + size.x, where.y + size.y));
}

/**
 * Drags with the mouse until its button goes up: moving keeps the point
 * grabbed under the pointer, growing moves the bottom-right corner.
 *
 * @param d  the drag
 * @param e  the mouse-down event that started it
 */
static void drag_with_mouse(drag_t *d, tv_event_t *e) {
    tv_view_t *v     = d->v;
    tv_point_t mouse = tv_make_local(&v->owner->view, e->mouse.where);
    tv_point_t grab  = tv_point(v->origin.x - mouse.x, v->origin.y - mouse.y);
    if (d->mode & TV_DM_DRAG_GROW) {
        grab = tv_point(v->size.x - mouse.x, v->size.y - mouse.y);
    }

    while (tv_mouse_event(v, e, TV_EV_MOUSE_MOVE)) {
        mouse = tv_make_local(&v->owner->view, e->mouse.where);
        if (d->mode & TV_DM_DRAG_MOVE) {
            move_grow(d, tv_point(mouse.x + grab.x, mouse.y + grab.y), v->size);
        } else {
            move_grow(d, v->origin, tv_point(mouse.x + grab.x, mouse.y + grab.y));
        }
    }
}

/**
 * Drags with the keys: the arrows move the view, SHIFT with them sizes it
 * (each if the mode allows it), RETURN keeps where it is, ESC puts it
 * back.
 *
 * @param d  the drag
 * @param e  receives the keys
 */
static void drag_with_keys(drag_t *d, tv_event_t *e) {
    tv_view_t *v     = d->v;
    tv_rect_t  saved = tv_get_bounds(v);
    for (;;) {
        tv_key_event(v, e);
        int        key  = e->key.key_code;
        bool       grow = key & KEY_SHIFT_FLAG;
        int        k    = KEY_UNSHIFTED(key);
        tv_point_t d1 =
            tv_point((k == KEY_RIGHT) - (k == KEY_LEFT), (k == KEY_DOWN) - (k == KEY_UP));
        if (key == KEY_RETURN) {
            return;
        }
        if (key == KEY_CLEAR) {
            tv_locate(v, saved);
            return;
        }
        if (grow && (d->mode & TV_DM_DRAG_GROW)) {
            move_grow(d, v->origin, tv_point(v->size.x + d1.x, v->size.y + d1.y));
        } else if (!grow && (d->mode & TV_DM_DRAG_MOVE)) {
            move_grow(d, tv_point(v->origin.x + d1.x, v->origin.y + d1.y), v->size);
        }
    }
}

/**
 * Lets the user move or size a view (TView::dragView): with the mouse if
 * a mouse event started it, else with the keys.
 *
 * @param v       the view
 * @param e       the event that started it
 * @param mode    TV_DM_DRAG_MOVE or TV_DM_DRAG_GROW, and TV_DM_LIMIT_* flags
 * @param limits  the area, in the owner, the view must stay in
 * @param min     its smallest size
 * @param max     its largest size
 */
void tv_drag_view(tv_view_t *v, tv_event_t *e, uint8_t mode, const tv_rect_t *limits,
                  tv_point_t min, tv_point_t max) {
    drag_t d = { v, mode, *limits, min, max };
    tv_set_state(v, TV_SF_DRAGGING, true);
    if (e->what == TV_EV_MOUSE_DOWN) {
        drag_with_mouse(&d, e);
    } else {
        drag_with_keys(&d, e);
    }
    tv_set_state(v, TV_SF_DRAGGING, false);
}
