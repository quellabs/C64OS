/*
 * TDialog: a grey window that can be moved and closed but not sized, and
 * usually runs modally. ESC cancels it, RETURN presses its default button;
 * TV_CM_OK, TV_CM_CANCEL, TV_CM_YES and TV_CM_NO end it.
 */
#include "tvision/tvision.h"

/* cpGrayDialog: entries 32 to 63 of the program's palette. */
static const char dialog_palette[] =
    "\x20\x21\x22\x23\x24\x25\x26\x27\x28\x29\x2A\x2B\x2C\x2D\x2E\x2F"
    "\x30\x31\x32\x33\x34\x35\x36\x37\x38\x39\x3A\x3B\x3C\x3D\x3E\x3F";

/**
 * TDialog::getPalette: the grey dialog's colours.
 *
 * @param v  the dialog
 * @return   its palette
 */
static tv_palette_t dialog_get_palette(const tv_view_t *v) {
    (void)v;
    return tv_palette(dialog_palette, sizeof dialog_palette - 1);
}

/**
 * Turns an event into another one put back for later, and clears it.
 *
 * @param v        the dialog
 * @param e        the event
 * @param what     TV_EV_COMMAND or TV_EV_BROADCAST
 * @param command  the command
 */
static void replace_event(tv_view_t *v, tv_event_t *e, uint16_t what, uint16_t command) {
    tv_event_t put      = { .what = what };
    put.message.command = command;
    tv_put_event(v, &put);
    tv_clear_event(v, e);
}

/**
 * TDialog::handleEvent: ESC cancels, RETURN asks the default button; the
 * answer commands end a modal dialog.
 *
 * @param v  the dialog
 * @param e  the event
 */
static void dialog_handle_event(tv_view_t *v, tv_event_t *e) {
    tv_window_handle_event(v, e);
    if (e->what == TV_EV_KEYDOWN && e->key.key_code == KEY_CLEAR) {
        replace_event(v, e, TV_EV_COMMAND, TV_CM_CANCEL);
    } else if (e->what == TV_EV_KEYDOWN && e->key.key_code == KEY_RETURN) {
        replace_event(v, e, TV_EV_BROADCAST, TV_CM_DEFAULT);
    } else if (e->what == TV_EV_COMMAND && (v->state & TV_SF_MODAL)) {
        uint16_t c = e->message.command;
        if (c == TV_CM_OK || c == TV_CM_CANCEL || c == TV_CM_YES || c == TV_CM_NO) {
            tv_end_modal(v, c);
            tv_clear_event(v, e);
        }
    }
}

/**
 * TDialog::valid: cancelling is always allowed; anything else asks the
 * views.
 *
 * @param v        the dialog
 * @param command  the command
 * @return         true if allowed
 */
static bool dialog_valid(tv_view_t *v, uint16_t command) {
    return command == TV_CM_CANCEL || tv_group_valid(v, command);
}

const tv_vtable_t tv_dialog_vtable = {
    .base         = &tv_window_vtable,
    .name         = "TDialog",
    .handle_event = dialog_handle_event,
    .get_palette  = dialog_get_palette,
    .valid        = dialog_valid,
};

/**
 * Sets up a dialog (TDialog's constructor): grey, without a number, moved
 * and closed but not sized or zoomed, staying where it is when its owner
 * changes size.
 *
 * @param d       the dialog, its memory set to 0
 * @param bounds  its place in its owner-to-be
 * @param title   its title, copied
 */
void tv_dialog_init(tv_dialog_t *d, const tv_rect_t *bounds, const char *title) {
    tv_window_init(&d->window, bounds, title, TV_WN_NO_NUMBER);
    d->window.group.view.vt        = &tv_dialog_vtable;
    d->window.group.view.grow_mode = 0;
    d->window.flags                = TV_WF_MOVE | TV_WF_CLOSE;
    d->window.palette              = TV_WP_GRAY_WINDOW;
}

/**
 * Makes a dialog.
 *
 * @param bounds  its place in its owner-to-be
 * @param title   its title, copied
 * @return        the dialog, or NULL without memory
 */
tv_dialog_t *tv_dialog_new(const tv_rect_t *bounds, const char *title) {
    tv_dialog_t *d = tv_alloc_zero(sizeof *d);
    if (d) {
        tv_dialog_init(d, bounds, title);
    }
    return d;
}

/**
 * Runs a dialog modally on the desktop and destroys it
 * (TProgram::executeDialog): its views' data are set from data first and
 * copied back unless it was cancelled.
 *
 * @param d     the dialog; NULL gives TV_CM_CANCEL
 * @param data  the record for its views' data, or NULL
 * @return      the command that ended it
 */
uint16_t tv_execute_dialog(tv_dialog_t *d, void *data) {
    if (!d) {
        return TV_CM_CANCEL;
    }
    tv_view_t *v = &d->window.group.view;
    if (data) {
        tv_set_data(v, data);
    }
    uint16_t command = tv_exec_view(&tv_desk_top->group, v);
    if (command != TV_CM_CANCEL && data) {
        tv_get_data(v, data);
    }
    tv_destroy(v);
    return command;
}
