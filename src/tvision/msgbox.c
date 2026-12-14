/*
 * Message boxes (messageBox): a small dialog with a text and up to four
 * buttons, Yes, No, OK and Cancel, run modally in the middle of the
 * desktop. The first button is the default one.
 */
#include "tvision/tvision.h"

#define BOX_WIDTH     40
#define BOX_HEIGHT    9
#define BUTTON_WIDTH  10
#define BUTTON_HEIGHT 2
#define BUTTON_GAP    2

static const char *const titles[] = { "Warning", "Error", "Information", "Confirm" };

static const char *const button_titles[]   = { "~Y~es", "~N~o", "O~K~", "Cancel" };
static const uint16_t    button_commands[] = { TV_CM_YES, TV_CM_NO, TV_CM_OK, TV_CM_CANCEL };

/**
 * Puts the buttons the options name into the dialog, centred in a row
 * above its bottom line.
 *
 * @param d        the dialog
 * @param options  TV_MF_*_BUTTON flags
 */
static void add_buttons(tv_dialog_t *d, uint16_t options) {
    tv_view_t *buttons[4];
    int        count = 0, width = -BUTTON_GAP;
    for (int i = 0; i < 4; i++) {
        if (options & (TV_MF_YES_BUTTON << i)) {
            tv_rect_t r = tv_rect(0, 0, BUTTON_WIDTH, BUTTON_HEIGHT);
            buttons[count++] =
                tv_button_new(&r, button_titles[i], button_commands[i], TV_BF_NORMAL);
            width += BUTTON_WIDTH + BUTTON_GAP;
        }
    }

    tv_view_t *v = &d->window.group.view;
    int        x = (v->size.x - width) / 2;
    for (int i = 0; i < count; i++) {
        if (buttons[i]) {
            buttons[i]->origin = tv_point(x, v->size.y - 3);
            tv_insert(&d->window.group, buttons[i]);
        }
        x += BUTTON_WIDTH + BUTTON_GAP;
    }
}

/**
 * Shows a message box in the middle of the desktop and waits for the
 * answer (messageBox).
 *
 * @param text     the message; \x03 at a line's start centres it
 * @param options  one of TV_MF_WARNING, _ERROR, _INFORMATION and
 *                 _CONFIRMATION (the title), and TV_MF_*_BUTTON flags
 * @return         the command of the button pressed; TV_CM_CANCEL for ESC
 */
uint16_t tv_message_box(const char *text, uint16_t options) {
    tv_rect_t    r = tv_rect(0, 0, BOX_WIDTH, BOX_HEIGHT);
    tv_dialog_t *d = tv_dialog_new(&r, titles[options & 3]);
    if (!d) {
        return TV_CM_CANCEL;
    }
    d->window.group.view.options |= TV_OF_CENTERED;

    tv_rect_t t = tv_rect(3, 2, BOX_WIDTH - 2, BOX_HEIGHT - 3);
    tv_insert(&d->window.group, tv_static_text_new(&t, text));
    add_buttons(d, options);
    tv_select_next(&d->window.group, false);
    return tv_execute_dialog(d, NULL);
}
