/*
 * TButton: a button that sends a command when it is pressed; green with
 * a shadow in the classic style, white with round ends in the Workbench
 * style. It is
 * pressed: clicked, its shortcut typed (ALT+letter, or the letter when
 * the focused view does not take it), SPACE while it is focused, or
 * RETURN in its dialog while it is the default one. A button whose
 * command is disabled is shown so and does nothing.
 */
#include "tvision/tvision.h"

/* cpButton: normal, default and selected text, disabled, the shortcut
 * (normal, default, selected), the shadow. */
static const char button_palette[] = "\x0A\x0B\x0C\x0D\x0E\x0E\x0E\x0F";

#define SHADOW_TOP    '\xDC' /* lower half block: the shadow's top right */
#define SHADOW_SIDE   '\xDB' /* full block */
#define SHADOW_BOTTOM '\xDF' /* upper half block */

/**
 * The text and shortcut colours a button is drawn in now.
 *
 * @param v         the button
 * @param shortcut  receives the shortcut's colours
 * @return          the text's colours
 */
static tv_color_t button_colors(const tv_view_t *v, tv_color_t *shortcut) {
    const tv_button_t *b    = (const tv_button_t *)v;
    int                text = 1, key = 5;
    if (v->state & TV_SF_DISABLED) {
        text = key = 4;
    } else if ((v->state & TV_SF_ACTIVE) && (v->state & TV_SF_SELECTED)) {
        text = 3;
        key  = 7;
    } else if ((v->state & TV_SF_ACTIVE) && b->am_default) {
        text = 2;
        key  = 6;
    }
    *shortcut = tv_get_color(v, key);
    return tv_get_color(v, text);
}

/**
 * Puts a button's title into a row, centred or at the left.
 *
 * @param v      the button
 * @param b      the row
 * @param at     the column the title area starts at
 * @param color  the text's colours
 * @param key    the shortcut's colours
 * @return       the column after the title
 */
static int put_title(const tv_view_t *v, tv_draw_buffer_t *b, int at, tv_color_t color,
                     tv_color_t key) {
    const tv_button_t *bt  = (const tv_button_t *)v;
    int                s   = v->size.x - 1;
    int                len = (int)tv_cstr_len(bt->title);
    int                l   = (bt->flags & TV_BF_LEFT_JUST) ? 1 : (s - len - 1) / 2;
    int                x   = at + (l < 1 ? 1 : l);
    tv_move_cstr(b, x, bt->title, color, key);
    return x + len;
}

/**
 * Draws a button with round ends, in the Workbench style: half blocks at
 * either end make it start and stop half a cell in. The focused button
 * has a triangle inside either end; a pressed one is in the pressed
 * colour (the text colour of colour 8, around the button). The last row
 * is the dialog's background: there is no shadow.
 *
 * @param v     the button
 * @param down  pressed
 */
static void draw_rounded(tv_view_t *v, bool down) {
    const tv_button_t *bt = (const tv_button_t *)v;
    tv_color_t         key, color = button_colors(v, &key);
    tv_color_t         around = tv_get_color(v, 8);
    int                s = v->size.x - 1, title_row = v->size.y / 2 - 1;
    bool               focused = (v->state & TV_SF_ACTIVE) && (v->state & TV_SF_SELECTED);
    tv_draw_buffer_t   b;

    /* Pressed, the body takes the pressed colour; the ends follow it. */
    if (down) {
        color.bg = key.bg = around.fg;
    }
    tv_color_t ends = { color.bg, around.bg };

    for (int y = 0; y <= v->size.y - 2; y++) {
        tv_move_char(&b, 0, ' ', color, v->size.x);
        tv_move_char(&b, 0, '\xDE', ends, 1); /* right half block */
        tv_move_char(&b, s, '\xDD', ends, 1); /* left half block */
        if (y == title_row && bt->title) {
            int end = put_title(v, &b, 1, color, key);
            if (focused && end < s - 1) {
                tv_put_char(&b, 1, '\x10');
                tv_put_char(&b, s - 1, '\x11');
            }
        }
        tv_write_line(v, 0, y, v->size.x, 1, &b);
    }
    tv_move_char(&b, 0, ' ', around, v->size.x);
    tv_write_line(v, 0, v->size.y - 1, v->size.x, 1, &b);
}

/**
 * Draws a button up or pressed down (TButton::drawState): the text
 * centred on the middle row, the shadow right of it and below it; a
 * pressed button moves a column right and loses its shadow. A style with
 * round buttons draws them so instead.
 *
 * @param v     the button
 * @param down  pressed
 */
static void draw_state(tv_view_t *v, bool down) {
    if (tv_style()->rounded_buttons) {
        draw_rounded(v, down);
        return;
    }
    const tv_button_t *bt = (const tv_button_t *)v;
    tv_color_t         key, color = button_colors(v, &key);
    tv_color_t         shadow = tv_get_color(v, 8);
    int                s = v->size.x - 1, title_row = v->size.y / 2 - 1;
    tv_draw_buffer_t   b;

    for (int y = 0; y <= v->size.y - 2; y++) {
        tv_move_char(&b, 0, ' ', color, v->size.x);
        tv_put_color(&b, 0, shadow);
        if (down) {
            tv_put_color(&b, 1, shadow);
        } else {
            tv_put_color(&b, s, shadow);
            tv_put_char(&b, s, y == 0 ? SHADOW_TOP : SHADOW_SIDE);
        }
        if (y == title_row && bt->title) {
            put_title(v, &b, down ? 2 : 1, color, key);
        }
        tv_write_line(v, 0, y, v->size.x, 1, &b);
    }

    tv_move_char(&b, 0, ' ', shadow, 2);
    tv_move_char(&b, 2, down ? ' ' : SHADOW_BOTTOM, shadow, s - 1);
    tv_write_line(v, 0, v->size.y - 1, v->size.x, 1, &b);
}

/**
 * TButton::draw: the button as it is, up or pressed.
 *
 * @param v  the button
 */
static void button_draw(tv_view_t *v) {
    draw_state(v, ((tv_button_t *)v)->down);
}

/**
 * Presses a button (TButton::press): sends its command, as an event or a
 * broadcast to its owner.
 *
 * @param b  the button
 */
void tv_button_press(tv_button_t *b) {
    tv_view_t *v = &b->view;
    tv_message(&v->owner->view, TV_EV_BROADCAST, TV_CM_RECORD_HISTORY, NULL);
    if (b->flags & TV_BF_BROADCAST) {
        tv_message(&v->owner->view, TV_EV_BROADCAST, b->command, b);
        return;
    }
    tv_event_t e      = { .what = TV_EV_COMMAND };
    e.message.command = b->command;
    e.message.info    = b;
    tv_put_event(v, &e);
}

/**
 * Follows the mouse while its button is down: the button shows pressed
 * while the mouse is on it, and is pressed if let go there.
 *
 * @param b  the button
 * @param e  the mouse-down event
 */
static void track_mouse(tv_button_t *b, tv_event_t *e) {
    tv_view_t *v     = &b->view;
    tv_rect_t  click = tv_rect(1, 0, v->size.x, v->size.y - 1);
    do {
        bool on = tv_rect_contains(&click, tv_make_local(v, e->mouse.where));
        if (on != b->down) {
            b->down = on;
            tv_draw_view(v);
        }
    } while (tv_mouse_event(v, e, TV_EV_MOUSE_MOVE));

    if (b->down) {
        b->down = false;
        tv_draw_view(v);
        tv_button_press(b);
    }
}

/**
 * Whether a key presses a button: its shortcut with ALT, the shortcut
 * alone after the focused view passed it on, or SPACE while it is focused.
 *
 * @param b  the button
 * @param e  the key event
 * @return   true if it does
 */
static bool presses(const tv_button_t *b, const tv_event_t *e) {
    char c     = b->title ? tv_hot_key(b->title) : 0;
    int  ch    = e->key.char_code;
    int  upper = ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
    if (c && e->key.key_code == KEY_ALT(c)) {
        return true;
    }
    if (c && b->view.owner->phase == TV_PH_POST_PROCESS && upper == c) {
        return true;
    }
    return (b->view.state & TV_SF_FOCUSED) && ch == ' ';
}

/**
 * The broadcasts a button answers: RETURN's default press, the default
 * moving to and from a focused button, and its command being enabled or
 * disabled.
 *
 * @param b  the button
 * @param e  the broadcast
 */
static void button_broadcast(tv_button_t *b, tv_event_t *e) {
    tv_view_t *v       = &b->view;
    uint16_t   command = e->message.command;
    if (command == TV_CM_DEFAULT && b->am_default && !(v->state & TV_SF_DISABLED)) {
        tv_button_press(b);
        tv_clear_event(v, e);
    } else if ((command == TV_CM_GRAB_DEFAULT || command == TV_CM_RELEASE_DEFAULT)
               && (b->flags & TV_BF_DEFAULT)) {
        b->am_default = command == TV_CM_RELEASE_DEFAULT;
        tv_draw_view(v);
    } else if (command == TV_CM_COMMAND_SET_CHANGED) {
        tv_set_state(v, TV_SF_DISABLED, !tv_command_enabled(b->command));
        tv_draw_view(v);
    }
}

/**
 * TButton::handleEvent: clicks (on the button, not its shadow), keys and
 * broadcasts.
 *
 * @param v  the button
 * @param e  the event
 */
static void button_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_button_t *b     = (tv_button_t *)v;
    tv_rect_t    click = tv_rect(1, 0, v->size.x - 1, v->size.y - 1);
    if (e->what == TV_EV_MOUSE_DOWN
        && !tv_rect_contains(&click, tv_make_local(v, e->mouse.where))) {
        tv_clear_event(v, e);
    }
    if (b->flags & TV_BF_GRAB_FOCUS) {
        tv_view_handle_event(v, e);
    }

    if (e->what == TV_EV_MOUSE_DOWN) {
        if (!(v->state & TV_SF_DISABLED)) {
            track_mouse(b, e);
        }
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_KEYDOWN && presses(b, e)) {
        tv_button_press(b);
        tv_clear_event(v, e);
    } else if (e->what == TV_EV_BROADCAST) {
        button_broadcast(b, e);
    }
}

/**
 * TButton::setState: redraws when selected or active changes; a button
 * that is not the default takes the default while it is focused.
 *
 * @param v       the button
 * @param state   a TV_SF_* flag
 * @param enable  set it, or clear it
 */
static void button_set_state(tv_view_t *v, uint16_t state, bool enable) {
    tv_button_t *b = (tv_button_t *)v;
    tv_view_set_state(v, state, enable);
    if ((state & TV_SF_FOCUSED) && !(b->flags & TV_BF_DEFAULT) && v->owner) {
        tv_message(&v->owner->view, TV_EV_BROADCAST,
                   enable ? TV_CM_GRAB_DEFAULT : TV_CM_RELEASE_DEFAULT, b);
        b->am_default = enable;
    }
}

/**
 * TButton::getPalette: the button colours.
 *
 * @param v  the button
 * @return   its palette
 */
static tv_palette_t button_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(button_palette, sizeof button_palette - 1);
}

/**
 * TButton::shutDown: frees the title.
 *
 * @param v  the button
 */
static void button_shutdown(tv_view_t *v) {
    tv_free(((tv_button_t *)v)->title);
}

const tv_vtable_t tv_button_vtable = {
    .base         = &tv_view_vtable,
    .name         = "TButton",
    .draw         = button_draw,
    .handle_event = button_handle_event,
    .get_palette  = button_get_palette,
    .set_state    = button_set_state,
    .shutdown     = button_shutdown,
};

/**
 * Makes a button (TButton's constructor): selectable, seeing keys before
 * and after the focused view, and broadcasts; disabled while its command
 * is.
 *
 * @param bounds   its place in its owner-to-be: usually 10 or more by 2
 * @param title    its text, with ~ around the shortcut; copied
 * @param command  the command it sends
 * @param flags    TV_BF_* flags
 * @return         the button, or NULL without memory
 */
tv_view_t *tv_button_new(const tv_rect_t *bounds, const char *title, uint16_t command,
                         uint8_t flags) {
    tv_button_t *b = tv_alloc_zero(sizeof *b);
    if (!b) {
        return NULL;
    }
    tv_view_init(&b->view, bounds);
    b->view.vt = &tv_button_vtable;
    b->view.options |=
        TV_OF_SELECTABLE | TV_OF_FIRST_CLICK | TV_OF_PRE_PROCESS | TV_OF_POST_PROCESS;
    b->view.event_mask |= TV_EV_BROADCAST;
    b->title      = tv_strdup(title);
    b->command    = command;
    b->flags      = flags;
    b->am_default = (flags & TV_BF_DEFAULT) != 0;
    if (!tv_command_enabled(command)) {
        b->view.state |= TV_SF_DISABLED;
    }
    return &b->view;
}
