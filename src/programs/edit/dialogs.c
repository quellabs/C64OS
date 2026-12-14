/*
 * The editor's dialogs: the keys (F1), About, Go to line, the editor's
 * options (auto indent, overwrite, tab width), and questions in message
 * boxes. Find and Replace are Turbo Vision's (src/tvision/edfind.c).
 */
#include "edit.h"
#include "lib/lib.h"
#include "tvision/tvision.h"

/* The keys, as F1 shows them. */
static const char KEYS[] = "Moving\n"
                           "  Arrows, Home, End, PgUp, PgDn: move; with Shift, select\n"
                           "  Mouse: click to put the cursor, drag to select\n"
                           "\n"
                           "Editing\n"
                           "  Return     new line, indented like the one before\n"
                           "  Tab        spaces up to the next tab stop\n"
                           "  Bksp, Del  delete the selection, or a character\n"
                           "  Ins        insert or overwrite\n"
                           "  Ctrl+Z undo  Ctrl+X cut  Ctrl+C copy  Ctrl+V paste\n"
                           "  Ctrl+A select all  Ctrl+G go to line\n"
                           "  Ctrl+F find  Ctrl+R replace  Ctrl+L search again\n"
                           "\n"
                           "Files\n"
                           "  F3 or Ctrl+O open  F2 or Ctrl+S save  Ctrl+W save as\n"
                           "  Ctrl+N new  Alt+X or Ctrl+Q quit\n"
                           "  F10 or Alt and a menu's letter: the menus";

#define KEYS_LINES 17

/**
 * Adds a button to a dialog.
 *
 * @param d        the dialog
 * @param x        its left column
 * @param y        its row
 * @param title    its title
 * @param command  its command
 */
static void add_button(tv_dialog_t *d, int x, int y, const char *title, uint16_t command) {
    tv_rect_t r = tv_rect(x, y, x + 10, y + 2);
    tv_insert(&d->window.group,
              tv_button_new(&r, title, command, command == TV_CM_OK ? TV_BF_DEFAULT : 0));
}

/**
 * Makes a dialog in the middle of the desktop, with OK, and Cancel if
 * asked, at the bottom.
 *
 * @param width   its width
 * @param height  its height
 * @param title   its title
 * @param cancel  with a Cancel button
 * @return        the dialog, or NULL without memory
 */
static tv_dialog_t *centred_dialog(int width, int height, const char *title, bool cancel) {
    tv_rect_t    r = tv_rect(0, 0, width, height);
    tv_dialog_t *d = tv_dialog_new(&r, title);
    if (d) {
        d->window.group.view.options |= TV_OF_CENTERED;
        add_button(d, cancel ? width / 2 - 11 : width / 2 - 5, height - 3, "O~K~", TV_CM_OK);
        if (cancel) {
            add_button(d, width / 2 + 1, height - 3, "Cancel", TV_CM_CANCEL);
        }
    }
    return d;
}

/**
 * Help, Keys (F1): the keys in a dialog.
 */
void show_keys(void) {
    tv_dialog_t *d = centred_dialog(64, KEYS_LINES + 6, "Keys", false);
    if (d) {
        tv_rect_t r = tv_rect(2, 2, 62, 2 + KEYS_LINES);
        tv_insert(&d->window.group, tv_static_text_new(&r, KEYS));
        tv_execute_dialog(d, NULL);
    }
}

/**
 * Help, About.
 */
void show_about(void) {
    tv_message_box("\x03SIXTYFOUR EDIT\n\n\x03The text editor of SIXTYFOUR OS",
                   TV_MF_INFORMATION | TV_MF_OK_BUTTON);
}

/**
 * Edit, Go to line: asks for a line's number in a dialog and puts the
 * cursor at its start (the last line's for a number past the end).
 *
 * @param ed  the editor
 */
void go_to_line(editor_t *ed) {
    tv_dialog_t *d = centred_dialog(34, 8, "Go to Line", true);
    if (!d) {
        return;
    }
    tv_rect_t        r  = tv_rect(18, 2, 28, 3);
    tv_input_line_t *in = tv_input_line_new(&r, 8);
    tv_insert(&d->window.group, &in->view);
    r = tv_rect(3, 2, 17, 3);
    tv_insert(&d->window.group, tv_label_new(&r, "~L~ine number", &in->view));
    tv_select(&in->view);

    char number[9] = "";
    if (tv_execute_dialog(d, number) != TV_CM_OK) {
        return;
    }
    long wanted = 0;
    for (const char *p = number; *p >= '0' && *p <= '9'; p++) {
        wanted = wanted * 10 + (*p - '0');
    }
    size_t line = tv_line_move(&ed->text->buf, 0, wanted > 0 ? wanted - 1 : 0);
    tv_editor_set_select(ed->text, line, line, true);
}

/* The options dialog's data: in the order its views were inserted. */
typedef struct {
    uint16_t checks; /* 1: auto indent, 2: overwrite */
    uint16_t tab;    /* 0, 1, 2: tab width 2, 4, 8 */
} options_t;

/**
 * Adds a cluster with its label above it.
 *
 * @param g     the dialog's group
 * @param c     the cluster
 * @param x     the label's column
 * @param text  its text
 */
static void add_cluster(tv_group_t *g, tv_view_t *c, int x, const char *text) {
    tv_rect_t r = tv_rect(x, 2, x + 12, 3);
    tv_insert(g, c);
    tv_insert(g, tv_label_new(&r, text, c));
}

/**
 * Options, Editor: auto indent, overwrite and the tab width in a dialog
 * with check boxes and radio buttons.
 *
 * @param ed  the editor
 */
void editor_options(editor_t *ed) {
    static const char *const checks[] = { "~A~uto indent", "~O~verwrite" };
    static const char *const tabs[]   = { "~2~", "~4~", "~8~" };
    tv_dialog_t             *d        = centred_dialog(42, 10, "Editor Options", true);
    if (!d) {
        return;
    }
    tv_editor_t *e  = ed->text;
    tv_rect_t    r  = tv_rect(3, 3, 22, 5);
    tv_view_t   *cb = tv_check_boxes_new(&r, checks, 2);
    add_cluster(&d->window.group, cb, 2, "~E~diting");
    r = tv_rect(25, 3, 37, 6);
    add_cluster(&d->window.group, tv_radio_buttons_new(&r, tabs, 3), 24, "~T~ab width");
    tv_select(cb);

    options_t o = { (uint16_t)((e->auto_indent ? 1 : 0) | (e->overwrite ? 2 : 0)),
                    (uint16_t)(e->tab_width == 2   ? 0
                               : e->tab_width == 8 ? 2
                                                   : 1) };
    if (tv_execute_dialog(d, &o) == TV_CM_OK) {
        e->auto_indent = (o.checks & 1) != 0;
        e->tab_width   = o.tab == 0 ? 2 : o.tab == 2 ? 8 : 4;
        tv_editor_set_overwrite(e, (o.checks & 2) != 0);
    }
}

/**
 * Asks a question in a message box.
 *
 * @param ed        the editor
 * @param question  the question, such as "Save changes?"
 * @param cancel    offer Cancel besides Yes and No
 * @return          'Y' or 'N', or 0 for Cancel (also ESC)
 */
int view_ask(editor_t *ed, const char *question, bool cancel) {
    uint16_t buttons = TV_MF_YES_BUTTON | TV_MF_NO_BUTTON | (cancel ? TV_MF_CANCEL_BUTTON : 0);
    ed->message[0]   = 0;
    uint16_t answer  = tv_message_box(question, TV_MF_CONFIRMATION | buttons);
    return answer == TV_CM_YES ? 'Y' : answer == TV_CM_NO ? 'N' : 0;
}
