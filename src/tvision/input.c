/*
 * Events from the keyboard and the mouse (TProgram::getEvent): a key
 * pressed becomes TV_EV_KEYDOWN; the mouse's buttons going down or up, its
 * moving and a button held become the TV_EV_MOUSE_* events. When nothing
 * happens the program is idle: it tells its views when the enabled
 * commands changed, and waits for the next frame.
 */
#include "tvision/tvision.h"

#define DOUBLE_CLICK_TICKS 15 /* a quarter second: a second click within it is double */
#define AUTO_DELAY_TICKS   12 /* a held button repeats after this ... */
#define AUTO_REPEAT_TICKS  3  /* ... every this many ticks */

static tv_event_t pending;

/* The mouse as it was, to make events of its changes. */
static struct {
    tv_point_t where, down_where;
    uint8_t    buttons;
    uint64_t   down_ticks, auto_ticks;
} mouse;

/**
 * Puts an event back, to be the next one (TProgram::putEvent).
 *
 * @param e  the event
 */
void tv_program_put_event(const tv_event_t *e) {
    pending = *e;
}

/**
 * Makes a mouse event of how the mouse changed since it was last looked at.
 *
 * @param e  receives the event, or TV_EV_NOTHING
 */
static void mouse_event(tv_event_t *e) {
    tv_point_t where;
    uint8_t    buttons;
    e->what = TV_EV_NOTHING;
    if (!tv_platform->get_mouse || !tv_platform->get_mouse(&where, &buttons)) {
        return;
    }
    uint64_t now  = tv_platform->ticks();
    bool     same = where.x == mouse.where.x && where.y == mouse.where.y;

    if (buttons && !mouse.buttons) {
        bool again = now - mouse.down_ticks <= DOUBLE_CLICK_TICKS && where.x == mouse.down_where.x
                     && where.y == mouse.down_where.y;
        e->what    = TV_EV_MOUSE_DOWN;
        e->mouse.double_click = again;
        mouse.down_ticks      = again ? 0 : now;
        mouse.down_where      = where;
        mouse.auto_ticks      = now + AUTO_DELAY_TICKS;
    } else if (!buttons && mouse.buttons) {
        e->what = TV_EV_MOUSE_UP;
    } else if (!same) {
        e->what = TV_EV_MOUSE_MOVE;
    } else if (buttons && now >= mouse.auto_ticks) {
        e->what          = TV_EV_MOUSE_AUTO;
        mouse.auto_ticks = now + AUTO_REPEAT_TICKS;
    }

    e->mouse.where   = where;
    e->mouse.buttons = buttons ? buttons : mouse.buttons;
    mouse.where      = where;
    mouse.buttons    = buttons;
}

/**
 * Makes a key event of the next key, if one was pressed.
 *
 * @param e  receives the event, or TV_EV_NOTHING
 */
static void key_event(tv_event_t *e) {
    int key = tv_platform->get_key();
    e->what = TV_EV_NOTHING;
    if (key == KEY_NONE) {
        return;
    }
    e->what          = TV_EV_KEYDOWN;
    e->key.key_code  = key;
    e->key.char_code = key >= 0x20 && key < 0x7F ? (uint8_t)key : 0;
}

/**
 * TProgram::idle: the status line follows the focused view, and the views
 * are told when the enabled commands changed.
 */
static void idle(void) {
    if (tv_status_line) {
        tv_status_line_update((tv_status_line_t *)tv_status_line);
    }
    if (tv_commands_changed()) {
        tv_message(&tv_application->group.view, TV_EV_BROADCAST, TV_CM_COMMAND_SET_CHANGED, NULL);
    }
}

/**
 * The next event (TProgram::getEvent): one put back, else the mouse's or
 * a key. The screen is drawn first if a view asked for that; with no event
 * the program is idle and waits a frame.
 *
 * @param e  receives the event; TV_EV_NOTHING if there was none
 */
void tv_program_get_event(tv_event_t *e) {
    if (pending.what != TV_EV_NOTHING) {
        *e           = pending;
        pending.what = TV_EV_NOTHING;
        return;
    }

    tv_program_redraw();
    mouse_event(e);
    if (e->what == TV_EV_NOTHING) {
        key_event(e);
    }
    if (e->what == TV_EV_NOTHING) {
        idle();
        tv_program_redraw();
        tv_platform->wait();
    }

    /* The status line sees keys and its clicks first (TProgram::getEvent). */
    bool on_status =
        tv_status_line && (e->what & TV_EV_MOUSE_DOWN) && tv_contains_mouse(tv_status_line, e);
    if (tv_status_line && ((e->what & TV_EV_KEYDOWN) || on_status)) {
        tv_handle_event(tv_status_line, e);
    }
}
