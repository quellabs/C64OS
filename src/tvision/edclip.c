/*
 * TEditor's commands: Undo, Cut, Copy, Paste, Clear (delete the
 * selection), Select all, and the search commands (edfind.c), and which of
 * them are enabled (TEditor::updateCommands): while an editor has the
 * focus, Cut, Copy and Clear when text is selected, Paste when the
 * clipboard holds some, Undo when there is something to undo. The
 * clipboard is one for all editors of the program (TEditor::clipboard).
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

static char  *clipboard;
static size_t clipboard_len;

/**
 * Copies the selection to the clipboard.
 *
 * @param e  the editor
 */
static void copy(const tv_editor_t *e) {
    size_t n    = e->sel_end - e->sel_start;
    char  *text = tv_alloc(n ? n : 1);
    if (!text) {
        return;
    }
    tv_buf_copy(&e->buf, e->sel_start, n, text);
    tv_free(clipboard);
    clipboard     = text;
    clipboard_len = n;
}

/**
 * Switches overwriting on or off; the cursor is a block while it is on.
 *
 * @param e   the editor
 * @param on  overwrite
 */
void tv_editor_set_overwrite(tv_editor_t *e, bool on) {
    e->overwrite = on;
    if (on) {
        tv_block_cursor(&e->view);
    } else {
        tv_normal_cursor(&e->view);
    }
}

/**
 * Carries out an editing command.
 *
 * @param e        the editor
 * @param command  the command
 * @return         false if it is not one of the editor's
 */
bool tv_editor_command(tv_editor_t *e, uint16_t command) {
    switch (command) {
    case TV_CM_UNDO:
        tv_editor_undo(e);
        break;
    case TV_CM_CUT:
    case TV_CM_COPY:
        if (tv_editor_has_selection(e)) {
            copy(e);
        }
        if (command == TV_CM_CUT) {
            tv_editor_delete_selection(e);
        }
        break;
    case TV_CM_PASTE:
        tv_editor_insert_text(e, clipboard ? clipboard : "", clipboard_len);
        break;
    case TV_CM_CLEAR:
        tv_editor_delete_selection(e);
        break;
    case TV_CM_SELECT_ALL:
        tv_editor_set_select(e, 0, tv_buf_length(&e->buf), false);
        break;
    default:
        return tv_editor_search_command(e, command);
    }
    return true;
}

/**
 * Enables or disables a command.
 *
 * @param command  the command
 * @param on       enable it
 */
static void set_enabled(uint16_t command, bool on) {
    if (on) {
        tv_enable_command(command);
    } else {
        tv_disable_command(command);
    }
}

/**
 * Enables or disables the editor's commands (TEditor::updateCommands).
 *
 * @param e        the editor
 * @param focused  whether it has the focus; if not, they are all disabled
 */
void tv_editor_update_commands(const tv_editor_t *e, bool focused) {
    bool selected = focused && tv_editor_has_selection(e);
    set_enabled(TV_CM_SELECT_ALL, focused);
    set_enabled(TV_CM_FIND, focused);
    set_enabled(TV_CM_REPLACE, focused);
    set_enabled(TV_CM_SEARCH_AGAIN, focused);
    set_enabled(TV_CM_CUT, selected);
    set_enabled(TV_CM_COPY, selected);
    set_enabled(TV_CM_CLEAR, selected);
    set_enabled(TV_CM_PASTE, focused && clipboard_len > 0);
    set_enabled(TV_CM_UNDO, focused && e->undo.valid);
}
